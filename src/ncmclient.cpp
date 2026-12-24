#include "ncmclient.h"

#include "clientidentity.h"
#include "cookievault.h"
#include "crypto.h"
#include "json_util.h"
#include "perf.h"

#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QtConcurrent/QtConcurrentRun>
#include <QLoggingCategory>
#include <QNetworkAccessManager>
#include <QNetworkCookie>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <utility>

Q_LOGGING_CATEGORY(lcNet, "yunting.net", QtWarningMsg)

namespace {
constexpr auto Referer = "https://music.163.com";
constexpr int MaxRetries = 3;
const int RetryDelaysMs[] = {500, 1000, 2000};

void insertObjectStrings(const QJsonObject &o, QMap<QString, QString> &jar)
{
    for (auto it = o.constBegin(); it != o.constEnd(); ++it) jar.insert(it.key(), it.value().toString());
}

QByteArray jarToJson(const QMap<QString, QString> &jar)
{
    QJsonObject o; for (auto it = jar.constBegin(); it != jar.constEnd(); ++it) o.insert(it.key(), it.value());
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

QMap<QString, QString> jarFromJson(const QByteArray &json)
{
    const QJsonDocument doc = QJsonDocument::fromJson(json);
    QMap<QString, QString> jar;
    if (doc.isObject()) insertObjectStrings(doc.object(), jar);
    else for (const QJsonValue &v : doc.array()) insertObjectStrings(v.toObject(), jar);
    return jar;
}

QNetworkRequest makeNcmRequest(const QUrl &url, const QString &cookie = {}, bool sameOriginRedirect = true)
{
    QNetworkRequest req(url);
    req.setRawHeader("Referer", Referer);
    req.setRawHeader("User-Agent", ncm::client::userAgent().toUtf8());
    req.setTransferTimeout(15 * 1000);
    // Manual Cookie header bypasses Qt's cookie domain isolation: forbid cross-origin redirects and auto cookies.
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                     sameOriginRedirect ? QNetworkRequest::SameOriginRedirectPolicy : QNetworkRequest::ManualRedirectPolicy);
    req.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    req.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    if (!cookie.isEmpty()) req.setRawHeader("Cookie", cookie.toUtf8());
    return req;
}

void decodeReply(QNetworkReply *reply, bool networkFailure, const char *verb, const QString &path,
                 qint64 elapsedMs, bool allowQrCodes, NcmClient::ResponseCallback deliver)
{
    const QByteArray raw = reply->readAll();
    auto finish = [=](const QJsonDocument &doc) {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const NcmClient::Response r{doc, !doc.isNull(), !doc.isNull() && status > 0 && status < 400, networkFailure, status};
        if (reply->error() != QNetworkReply::NoError) qWarning() << verb << "failed:" << reply->error() << reply->url().toString(QUrl::RemoveQuery);
        else if (!r.parsed) qWarning() << "bad JSON from" << reply->url().toString(QUrl::RemoveQuery) << raw.left(200);
        else if (r.doc.isObject()) {
            const QJsonObject o = r.doc.object(); const int code = o.value("code").toInt(200);
            if (allowQrCodes && path == QLatin1String("api/login/qrcode/client/login"))
                qCDebug(lcNet).noquote() << "QR poll path=" << path << "code=" << code << "status=" << r.httpStatus;
            else if (o.contains(QStringLiteral("code")) && code != 200)
                qCWarning(lcNet).noquote() << verb << "rejected path=" << path << "code=" << code
                                           << "message=" << o.value("message").toString(o.value("msg").toString()) << "status=" << r.httpStatus;
        }
        if (elapsedMs >= 0)
            qCDebug(lcPerf).nospace() << "http method=" << verb << " path=" << path
                                      << " status=" << r.httpStatus << " ms=" << elapsedMs << " network=" << r.networkFailure;
        deliver(r);
    };
    if (raw.size() < 64 * 1024) return finish(QJsonDocument::fromJson(raw));
    QtConcurrent::run([raw] { return QJsonDocument::fromJson(raw); }).then(reply, std::move(finish));
}

bool retryable(const NcmClient::Response &r)
{
    const QJsonObject o = r.doc.object();
    const bool reject = o.contains(QStringLiteral("code")) && o.value(QStringLiteral("code")).toInt() != 200;
    return (r.networkFailure || r.httpStatus >= 500) && !reject;
}
} // namespace

NcmClient::NcmClient(QObject *parent, bool loadCookies)
    : QObject(parent), m_vault(new CookieVault(this)), m_nam(new QNetworkAccessManager(this))
{
    m_clock.start();
    if (!loadCookies) { m_ready = true; m_persist = false; return; }
    m_vault->migrate();
    connect(m_vault, &CookieVault::loaded, this, [this](const QByteArray &data) {
        if (!m_authDirty && m_jar.isEmpty()) m_jar = jarFromJson(data);
        m_ready = true;
        if (m_authDirty) persistJar();
        emit ready();
    });
    connect(m_vault, &CookieVault::loadFailed, this, [] { qCWarning(lcNet) << "cannot read cookie store; credentials stay untouched this run"; });
    m_vault->load();
}

QMap<QString, QString> NcmClient::importGtk4Cookies()
{
    QFile src(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/netease-cloud-music-gtk4/cookies.json");
    if (!src.open(QIODevice::ReadOnly)) { qWarning() << "cannot read gtk4 cookie file:" << src.errorString(); return {}; }
    const QJsonDocument doc = QJsonDocument::fromJson(src.readAll());
    if (!doc.isArray()) { qWarning() << "gtk4 cookie file is not a list"; return {}; }
    QMap<QString, QString> jar;
    for (const QJsonValue &v : doc.array()) {
        const QString pair = v.toObject().value("raw_cookie").toString().section(u';', 0, 0), name = pair.section(u'=', 0, 0).trimmed();
        if (name == "MUSIC_U" || name == "__csrf" || name == "NMTID") jar.insert(name, pair.mid(name.length() + 1));
    }
    return jar;
}

int NcmClient::importGtk4()
{
    const QMap<QString, QString> jar = importGtk4Cookies();
    if (jar.isEmpty()) return -1;
    m_jar = jar; QEventLoop loop; bool settled = false, stored = false;
    connect(m_vault, &CookieVault::saved, &loop, [&](bool ok) { settled = true; stored = ok; loop.quit(); });
    m_vault->save(jarToJson(m_jar));
    if (!settled) loop.exec();
    return stored ? m_jar.size() : -1;
}

void NcmClient::persistJar()
{
    if (!m_persist) return;
    if (!m_ready) { m_authDirty = true; return; }
    m_vault->save(jarToJson(m_jar));
}

void NcmClient::keepSetCookies(QNetworkReply *reply, quint64 generation)
{
    if (!m_ready || generation != m_authGeneration) return;
    const auto cookies = reply->header(QNetworkRequest::SetCookieHeader).value<QList<QNetworkCookie>>();
    bool changed = false;
    const auto take = [&](const char *wanted, bool bumpGeneration) {
        for (const QNetworkCookie &c : cookies) {
            const QString val = QString::fromLatin1(c.value());
            if (c.name() == wanted && !val.isEmpty() && m_jar.value(QLatin1String(wanted)) != val) {
                m_jar.insert(QLatin1String(wanted), val); changed = true;
                if (bumpGeneration) ++m_authGeneration;
            }
        }
    };
    take("MUSIC_U", true); take("__csrf", false);
    if (hasMusicU()) take("NMTID", false);
    if (changed) persistJar();
}

QString NcmClient::fallbackPath() const { return m_vault->fallbackPath(); }
bool NcmClient::hasMusicU() const { return !m_jar.value("MUSIC_U").isEmpty(); }
bool NcmClient::flushCredentials(int timeoutMs) { return m_vault->waitForPending(timeoutMs); }

void NcmClient::adoptCookies(const QJsonDocument &jarDoc)
{
    ++m_authGeneration;
    for (const QJsonValue &v : jarDoc.array()) insertObjectStrings(v.toObject(), m_jar);
    persistJar();
}

void NcmClient::clearAuthCookies()
{
    ++m_authGeneration;
    for (const char *name : {"MUSIC_U", "__csrf", "NMTID"}) m_jar.remove(QLatin1String(name));
    persistJar();
}

void NcmClient::replaceAuthCookies(const QMap<QString, QString> &credentials)
{
    ++m_authGeneration;
    for (const char *name : {"MUSIC_U", "__csrf", "NMTID"}) {
        const QString v = credentials.value(QLatin1String(name));
        if (v.isEmpty()) m_jar.remove(QLatin1String(name)); else m_jar.insert(QLatin1String(name), v);
    }
    persistJar();
}

void NcmClient::postRaw(const QUrl &url, const QByteArray &body, const QString &cookie,
                        ResponseCallback callback, bool keepCookies, bool read, int attempt)
{
    QNetworkRequest req = makeNcmRequest(url, cookie);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-www-form-urlencoded"));
    qCDebug(lcNet).noquote() << "POST" << url.path();
    m_traffic.admit(QStringLiteral("POST"), url.path(), {}, m_clock.elapsed());
    QElapsedTimer timer; timer.start();
    const quint64 authGeneration = m_authGeneration;
    QNetworkReply *reply = m_nam->post(req, body);
    connect(reply, &QNetworkReply::finished, this, [=, this] {
        decodeReply(reply, isNetworkError(*reply), "POST", url.path(), timer.elapsed(), false,
                    [=, this](const Response &response) {
            if (read && attempt < MaxRetries && callbackContextAlive() && retryable(response)) {
                QTimer::singleShot(RetryDelaysMs[attempt], this, [=, this] {
                    if (callbackContextAlive()) postRaw(url, body, cookie, callback, keepCookies, true, attempt + 1);
                });
                return;
            }
            if (keepCookies) keepSetCookies(reply, authGeneration);
            emit requestFinished(response.ok, response.networkFailure);
            if (callback && callbackContextAlive()) callback(response);
        });
    });
}

void NcmClient::postWeapi(const QString &path, const QJsonObject &payload, bool personal, GetCallback cb, bool keepCookies)
{ postWeapi(path, payload, personal, [cb](const Response &r) { if (cb) cb(r.doc, r.ok); }, keepCookies); }
void NcmClient::postWeapi(const QString &path, const QJsonObject &payload, bool personal, ResponseCallback cb, bool keepCookies)
{ sendWeapi(path, payload, personal, std::move(cb), keepCookies, false); }
void NcmClient::queryWeapi(const QString &path, const QJsonObject &payload, bool personal, GetCallback cb)
{ queryWeapi(path, payload, personal, [cb](const Response &r) { if (cb) cb(r.doc, r.ok); }); }
void NcmClient::queryWeapi(const QString &path, const QJsonObject &payload, bool personal, ResponseCallback cb)
{ sendWeapi(path, payload, personal, std::move(cb), true, true); }

void NcmClient::sendWeapi(const QString &path, const QJsonObject &payload, bool personal, ResponseCallback cb, bool keepCookies, bool read)
{
    const QString csrf = m_jar.value(QStringLiteral("__csrf"));
    QJsonObject body = payload; QUrl url(m_apiBase + QStringLiteral("weapi/") + path);
    if (!csrf.isEmpty()) { body.insert(QStringLiteral("csrf_token"), csrf); url.setQuery(ncm::query({{"csrf_token", csrf}})); }
    const QByteArray form = ncm::weapiForm(body).toLatin1();
    if (form.isEmpty()) { if (cb && callbackContextAlive()) cb(Response{}); return; }
    postRaw(url, form, cookieHeader(personal), std::move(cb), keepCookies, read);
}

void NcmClient::postForm(const QString &path, const QUrlQuery &form, bool personal, ResponseCallback cb)
{ postFormWithContext(path, form, personal, QString(), std::move(cb)); }

void NcmClient::postFormWithContext(const QString &path, const QUrlQuery &form, bool personal, const QString &cookieContext, ResponseCallback cb)
{ postRaw(QUrl(m_apiBase + path), ncm::formEncoded(form), cookieHeader(personal, cookieContext), std::move(cb)); }

void NcmClient::postForm(const QString &path, const QUrlQuery &form, bool personal, GetCallback cb)
{ postForm(path, form, personal, [cb = std::move(cb)](const Response &r) { if (cb) cb(r.doc, r.ok); }); }

QString NcmClient::cookieHeader(bool personal, const QString &contextOverride) const { return cookieHeader(personal ? m_jar : QMap<QString, QString>(), contextOverride); }

QString NcmClient::cookieHeader(const QMap<QString, QString> &credentials, const QString &contextOverride)
{
    QString header;
    for (const char *name : {"MUSIC_U", "__csrf", "NMTID"})
        if (const QString v = credentials.value(QLatin1String(name)); !v.isEmpty())
            header += (header.isEmpty() ? QString() : QLatin1String("; ")) + QLatin1String(name) + u'=' + v;
    const QString context = contextOverride.isEmpty() ? ncm::client::cookieContext() : contextOverride;
    if (!context.isEmpty()) header += (header.isEmpty() ? QString() : QStringLiteral("; ")) + context;
    if (!credentials.value(QStringLiteral("MUSIC_U")).isEmpty())
        header += (header.isEmpty() ? QString() : QStringLiteral("; ")) + QStringLiteral("__remember_me=true");
    return header;
}

void NcmClient::postClientLog(const QByteArray &multipart, const QString &boundary, const QString &cookie, GetCallback cb)
{ postClientLogAttempt(multipart, boundary, cookie, cb, 0); }

void NcmClient::postClientLogAttempt(const QByteArray &multipart, const QString &boundary, const QString &cookie, GetCallback cb, int attempt)
{
    QNetworkRequest req(QUrl(QStringLiteral("https://clientlog3.music.163.com/api/clientlog/encrypt/upload?multiupload=true")));
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("multipart/form-data; boundary=%1").arg(boundary));
    req.setRawHeader("Referer", "https://music.163.com/di");
    req.setRawHeader("User-Agent", "Mozilla/5.0 (Windows NT 10.0; WOW64) AppleWebKit/537.36 (KHTML, like Gecko) Safari/537.36 Chrome/91.0.4472.164 NeteaseMusicDesktop/3.1.37");
    req.setRawHeader("Accept-Encoding", "identity"); req.setRawHeader("Accept-Language", "zh-CN,zh;q=0.8");
    req.setRawHeader("Cookie", cookie.toUtf8()); req.setTransferTimeout(15 * 1000);
    m_traffic.admit(QStringLiteral("POST"), req.url().path(), {}, m_clock.elapsed());
    QNetworkReply *reply = m_nam->post(req, multipart);
    connect(reply, &QNetworkReply::finished, this, [this, reply, cb, multipart, boundary, cookie, attempt] {
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool canRetry = attempt < 2 && (reply->error() == QNetworkReply::NoError ? status >= 500 : isNetworkError(*reply));
        if (canRetry && callbackContextAlive()) {
            reply->deleteLater();
            QTimer::singleShot(200 * (attempt + 1), this, [=, this] {
                if (callbackContextAlive()) postClientLogAttempt(multipart, boundary, cookie, cb, attempt + 1);
            });
            return;
        }
        const QByteArray bytes = reply->readAll(); const QJsonDocument doc = QJsonDocument::fromJson(bytes);
        const bool ok = reply->error() == QNetworkReply::NoError && doc.isObject();
        if (!ok) qWarning() << "clientlog upload failed:" << reply->errorString() << status << bytes.left(300);
        if (cb && callbackContextAlive()) cb(ok ? doc : QJsonDocument(), ok);
        reply->deleteLater();
    });
}

void NcmClient::setCallbackContext(QObject *context) { m_callbackContext = context; m_contextSet = context != nullptr; }
bool NcmClient::callbackContextAlive() const { return !m_contextSet || !m_callbackContext.isNull(); }
void NcmClient::setApiBase(const QString &base) { m_apiBase = base; }

NcmClient::Failure NcmClient::failureOf(const Response &r)
{
    if (r.networkFailure) return Failure::Offline;
    const QJsonObject obj = r.doc.object();
    if (obj.contains(QStringLiteral("code"))) {
        switch (obj.value(QStringLiteral("code")).toInt()) {
        case 200: return r.ok ? Failure::None : Failure::Rejected;
        case 301: return Failure::SessionExpired;
        case 250: return Failure::DeviceRisk;
        case -460: case 405: return Failure::RateLimited;
        default: return Failure::Rejected;
        }
    }
    return (!r.ok || r.httpStatus >= 400) ? Failure::Rejected : Failure::None;
}

bool NcmClient::isNetworkError(const QNetworkReply &reply)
{
    return reply.attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 0 && reply.error() != QNetworkReply::NoError;
}

void NcmClient::get(const QString &path, const QUrlQuery &query, bool personal, GetCallback cb) { startGet(path, query, personal, 0, false, std::move(cb)); }
void NcmClient::getWithCredentials(const QString &path, const QMap<QString, QString> &credentials, GetCallback cb) { startGet(path, {}, true, 0, false, std::move(cb), credentials); }

void NcmClient::resolveRedirect(const QUrl &url, std::function<void(const QUrl &target)> cb)
{
    if (!m_traffic.admit(QStringLiteral("GET"), url.host() + url.path(), url.query(), m_clock.elapsed()))
        return void(QTimer::singleShot(0, this, [this, cb] { if (callbackContextAlive()) cb({}); }));
    const QNetworkRequest req = makeNcmRequest(url, {}, false);
    qCDebug(lcNet).noquote() << "GET" << url.host() + url.path() << "(redirect)";
    QNetworkReply *reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, cb] {
        reply->deleteLater();
        const QVariant loc = reply->attribute(QNetworkRequest::RedirectionTargetAttribute);
        if (!loc.isValid()) qWarning() << "short link did not redirect:" << reply->error();
        if (callbackContextAlive()) cb(loc.isValid() ? reply->url().resolved(loc.toUrl()) : QUrl());
    });
}

void NcmClient::startGet(const QString &path, const QUrlQuery &query, bool personal, int attempt, bool retrying, GetCallback cb, const QMap<QString, QString> &credentials)
{
    QUrl url(m_apiBase + path); url.setQuery(query);
    const QString cookie = credentials.isEmpty() ? cookieHeader(personal) : cookieHeader(credentials, {});
    const QNetworkRequest req = makeNcmRequest(url, cookie);
    if (!m_traffic.admit(QStringLiteral("GET"), path, query.toString(), m_clock.elapsed()))
        return void(QTimer::singleShot(0, this, [this, cb] { if (cb && callbackContextAlive()) cb(QJsonDocument(), false); }));
    qCDebug(lcNet).noquote() << "GET" << url.path() << (retrying ? QStringLiteral("(retry %1)").arg(attempt) : QString{});
    const quint64 authGeneration = m_authGeneration;
    QNetworkReply *reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [=, this] {
        decodeReply(reply, isNetworkError(*reply), "GET", path, -1, true,
                    [=, this](const Response &r) {
            if (attempt < MaxRetries && callbackContextAlive() && retryable(r)) {
                QTimer::singleShot(RetryDelaysMs[attempt], this, [=, this] {
                    if (callbackContextAlive()) startGet(path, query, personal, attempt + 1, true, cb, credentials);
                });
                return;
            }
            if (credentials.isEmpty()) keepSetCookies(reply, authGeneration);
            emit requestFinished(r.ok, r.networkFailure);
            if (cb && callbackContextAlive()) cb(r.doc, r.ok);
        });
    });
}
