#include "session.h"
#include "ncmclient.h"
#include "perf.h"
#include "store.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSettings>
#include <QTimeZone>
#include <QTimer>
#include <QUrlQuery>

namespace {
constexpr int PollMs = 2000;
constexpr int KeepAliveCheckMs = 60 * 60 * 1000;
constexpr int StartupRefreshDelayMs = 5000;
constexpr qint64 RefreshIntervalSecs = 24 * 60 * 60;
constexpr qint64 TransientBackoffSecs = 6 * 60 * 60;
constexpr auto LastRefreshKey = "session/lastRefreshedAt";

// 按名字扫 cookie，兼容 Set-Cookie、请求头、表格复制与 URL 编码粘贴
QMap<QString, QString> authCookies(const QString &raw)
{
    static const QRegularExpression pair(QStringLiteral("(?:^|[;,\\s])(MUSIC_U|__csrf|NMTID)\\s*[=:]\\s*\"?([^\";,\\s]+)\"?"));
    static const QRegularExpression spaced(QStringLiteral("(?:^|[;,\\s])MUSIC_U\\s+([^\";,\\s]+)"));
    QMap<QString, QString> cookies;
    for (auto it = pair.globalMatch(raw); it.hasNext();) {
        const auto m = it.next(); cookies.insert(m.captured(1), m.captured(2));
    }
    if (!cookies.contains(QStringLiteral("MUSIC_U")))
        if (const auto m = spaced.match(raw); m.hasMatch()) cookies.insert(QStringLiteral("MUSIC_U"), m.captured(1));
    return cookies;
}

void appendCookies(QJsonArray &jar, const QString &raw)
{
    const auto cookies = authCookies(raw);
    for (auto it = cookies.cbegin(); it != cookies.cend(); ++it) jar.append(QJsonObject{{it.key(), it.value()}});
}

QMap<QString, QString> credentialsFrom(const QString &raw)
{
    QString text = raw.trimmed();
    if (!text.contains(u'=') && text.contains(QLatin1String("%3D"), Qt::CaseInsensitive)) text = QUrl::fromPercentEncoding(text.toUtf8());
    auto cookies = authCookies(text);
    const bool bare = cookies.isEmpty() && !text.contains(u'=') && !text.contains(u';')
        && !text.contains(u',') && !text.contains(u' ') && !text.contains(u'\t');
    if (bare && !text.isEmpty() && text != QLatin1String("MUSIC_U")) cookies.insert(QStringLiteral("MUSIC_U"), text);
    return cookies.contains(QStringLiteral("MUSIC_U")) ? cookies : QMap<QString, QString>();
}
} // namespace

Session::Session(NcmClient *client, Store *store, QObject *parent, std::function<QDateTime()> clock)
    : QObject(parent), m_client(client), m_store(store), m_clock(std::move(clock))
{
    if (!m_clock) m_clock = [] { return QDateTime::currentDateTimeUtc(); };
    if (const qint64 secs = QSettings().value(QLatin1String(LastRefreshKey)).toLongLong(); secs > 0)
        m_lastRefreshedAt = QDateTime::fromSecsSinceEpoch(secs, QTimeZone::utc());
    m_timer = new QTimer(this); m_timer->setInterval(PollMs);
    connect(m_timer, &QTimer::timeout, this, &Session::poll);
    m_keepAliveTimer = new QTimer(this); m_keepAliveTimer->setInterval(KeepAliveCheckMs);
    connect(m_keepAliveTimer, &QTimer::timeout, this, &Session::checkRefresh);
    connect(m_store, &Store::sessionExpiredChanged, this, [this] {
        if (!m_store->sessionExpired()) { m_expiredRefreshAttempted = false; return; }
        if (!m_refreshing && !m_expiredRefreshAttempted && m_client->hasMusicU()) {
            m_expiredRefreshAttempted = true;
            doRefresh(false);
        }
    });
    connect(m_store, &Store::loggedOut, this, &Session::clearRefreshState);
}

void Session::setState(const QString &state)
{
    if (state == m_state) return;
    m_state = state; qCDebug(lcPerf) << "login state" << state; emit stateChanged();
}

void Session::stopQr(bool clearQr)
{
    ++m_generation; m_polling = false; m_timer->stop(); m_unikey.clear();
    if (clearQr && !m_qrContent.isEmpty()) { m_qrContent.clear(); emit qrContentChanged(); }
}

void Session::start()
{
    stopQr(true);
    const quint64 generation = m_generation;
    setState(QStringLiteral("waiting"));
    const QString type = qrType();
    m_client->get("api/login/qrcode/unikey", QUrlQuery{{QStringLiteral("type"), type}}, false,
                  [this, generation, type](const QJsonDocument &doc, bool ok) {
        if (generation != m_generation) return;
        const QString unikey = ok ? doc.object().value("unikey").toString() : QString();
        if (unikey.isEmpty()) { qWarning() << "cannot get login qrcode"; return setState(QStringLiteral("error")); }
        m_unikey = unikey; m_unikeyType = type;
        m_qrContent = QStringLiteral("https://music.163.com/login?codekey=") + unikey;
        emit qrContentChanged(); m_timer->start(); poll();
    });
}

void Session::cancel() { ++m_cookieGeneration; stopQr(); setState(QStringLiteral("idle")); }

void Session::setLoginMode(const QString &mode)
{
    if ((mode != QLatin1String("client") && mode != QLatin1String("web")) || mode == m_loginMode) return;
    m_loginMode = mode; emit loginModeChanged();
    if (m_state == QLatin1String("waiting") || m_state == QLatin1String("scanned")) start();
}

void Session::recordRefreshedNow()
{
    const QDateTime now = m_clock();
    m_lastRefreshedAt = now;
    m_lastAttemptAt = {};
    m_retryBackoffSecs = 0;
    m_expiredRefreshAttempted = false;
    QSettings().setValue(QLatin1String(LastRefreshKey), now.toSecsSinceEpoch());
}

void Session::clearRefreshState()
{
    ++m_refreshGeneration;
    m_refreshing = false;
    m_expiredRefreshAttempted = false;
    m_lastRefreshedAt = {};
    m_lastAttemptAt = {};
    m_retryBackoffSecs = 0;
    QSettings().remove(QLatin1String(LastRefreshKey));
}

void Session::startKeepAlive()
{
    m_keepAliveTimer->start();
    QTimer::singleShot(StartupRefreshDelayMs, this, &Session::checkRefresh);
}

void Session::checkRefresh()
{
    if (!m_client->isReady() || !m_client->hasMusicU() || m_store->sessionExpired() || m_refreshing) return;
    const QDateTime now = m_clock();
    if (m_lastAttemptAt.isValid() && m_lastAttemptAt.secsTo(now) < m_retryBackoffSecs) return;
    if (m_lastRefreshedAt.isValid() && m_lastRefreshedAt.secsTo(now) < RefreshIntervalSecs) return;
    doRefresh(true);
}

void Session::refreshSession() { doRefresh(false); }

void Session::doRefresh(bool proactive)
{
    if (m_refreshing) return;
    if (!m_client->hasMusicU()) {
        if (!proactive) emit refreshFailed(QStringLiteral("请先登录"));
        return;
    }
    m_refreshing = true;
    const quint64 generation = ++m_refreshGeneration;
    m_lastAttemptAt = m_clock();
    m_retryBackoffSecs = TransientBackoffSecs;
    const QString oldMusicU = m_client->cookieJar().value(QStringLiteral("MUSIC_U"));
    m_client->postWeapi(QStringLiteral("login/token/refresh"), {}, true,
                        [this, generation, proactive, oldMusicU](const NcmClient::Response &r) {
        if (generation != m_refreshGeneration) return;
        const NcmClient::Failure failure = NcmClient::failureOf(r);
        if (failure == NcmClient::Failure::None && m_client->hasMusicU()) {
            m_refreshing = false;
            const bool renewed = m_client->cookieJar().value(QStringLiteral("MUSIC_U")) != oldMusicU;
            qInfo().noquote() << "session refresh ok proactive=" << proactive << "music_u_renewed=" << renewed;
            recordRefreshedNow();
            if (!proactive || m_store->sessionExpired()) m_store->refresh();
            emit refreshed();
            return;
        }
        qWarning().noquote() << "session refresh failed proactive=" << proactive
                             << "status=" << r.httpStatus << "network=" << r.networkFailure
                             << "code=" << r.doc.object().value(QStringLiteral("code")).toInt();
        if (proactive) {
            if (failure == NcmClient::Failure::SessionExpired) return verifyAfterRefreshRejected(generation);
            m_refreshing = false;
            return;
        }
        m_refreshing = false;
        if (failure == NcmClient::Failure::SessionExpired) {
            m_expiredRefreshAttempted = true;
            m_store->markSessionExpired();
            emit refreshFailed(QStringLiteral("登录已过期，请重新登录"));
            return;
        }
        emit refreshFailed(QStringLiteral("登录状态刷新失败，请重新登录"));
    });
}

void Session::verifyAfterRefreshRejected(quint64 generation)
{
    m_client->get(QStringLiteral("api/nuser/account/get"), {}, true, [this, generation](const QJsonDocument &doc, bool ok) {
        if (generation != m_refreshGeneration) return;
        m_refreshing = false;
        if (!ok) return;
        const int code = doc.object().value(QStringLiteral("code")).toInt(200);
        if (code != 200 && code != 301) return;
        const double uid = doc.object().value(QStringLiteral("profile")).toObject().value(QStringLiteral("userId")).toDouble();
        if (uid > 0) {
            // Browser-copied cookies can receive 301 from login/token/refresh while remaining valid.
            qInfo().noquote() << "session refresh rejected (301) but account is still valid; backing off 24h";
            m_retryBackoffSecs = RefreshIntervalSecs;
            return;
        }
        m_expiredRefreshAttempted = true;
        m_store->markSessionExpired();
        emit refreshFailed(QStringLiteral("登录已过期，请重新登录"));
    });
}

void Session::loginWithCookie(const QString &raw)
{
    const auto credentials = credentialsFrom(raw);
    if (credentials.isEmpty()) return void(emit loginFailed(QStringLiteral("没有识别到 MUSIC_U：请粘贴整段 Cookie，或 MUSIC_U 的值")));
    stopQr(true); checkCookie(credentials, ++m_cookieGeneration);
}

void Session::checkCookie(const QMap<QString, QString> &credentials, quint64 generation)
{
    m_client->getWithCredentials(QStringLiteral("api/nuser/account/get"), credentials,
                                 [this, credentials, generation](const QJsonDocument &doc, bool ok) {
        if (generation != m_cookieGeneration) return;
        const QJsonObject root = doc.object(); const int code = root.value(QStringLiteral("code")).toInt(200);
        if (ok && root.value(QStringLiteral("profile")).toObject().value(QStringLiteral("userId")).toDouble() > 0) {
            m_client->replaceAuthCookies(credentials); recordRefreshedNow(); stopQr(); setState(QStringLiteral("done")); m_store->refresh(); return;
        }
        if (!ok) { emit loginFailed(QStringLiteral("连不上服务器，请稍后再试")); return start(); }
        if (code != 200 && code != 301) {
            qCWarning(lcPerf) << "cookie login refused by server: code=" << code;
            emit loginFailed(QStringLiteral("网易暂时拒绝了登录（%1），请稍后再试").arg(code)); return start();
        }
        const int length = credentials.value(QStringLiteral("MUSIC_U")).size();
        qCWarning(lcPerf) << "cookie login: no profile; code=" << code << "MUSIC_U length=" << length;
        emit loginFailed(length < 64
            ? QStringLiteral("Cookie 无效或已过期：只识别到 %1 个字符的 MUSIC_U，可能没有复制完整").arg(length)
            : QStringLiteral("Cookie 无效或已过期，请从浏览器重新复制"));
        start();
    });
}

void Session::poll()
{
    if (m_polling) return;
    if (m_unikey.isEmpty()) return m_timer->stop();
    const quint64 generation = m_generation; const QString unikey = m_unikey; m_polling = true;
    m_client->get("api/login/qrcode/client/login", QUrlQuery{{QStringLiteral("key"), unikey}, {QStringLiteral("type"), m_unikeyType}},
                  false, [this, generation, unikey](const QJsonDocument &doc, bool ok) {
        m_polling = false;
        if (generation != m_generation || unikey != m_unikey) return;
        const int code = ok ? doc.object().value("code").toInt() : 0;
        if (code == 800 && (m_state == QLatin1String("waiting") || m_state == QLatin1String("scanned"))) { m_timer->stop(); setState(QStringLiteral("expired")); }
        else if (code == 802 && m_state == QLatin1String("waiting")) setState(QStringLiteral("scanned"));
        else if (code == 803 && (m_state == QLatin1String("waiting") || m_state == QLatin1String("scanned"))) {
            m_timer->stop();
            const QJsonObject root = doc.object(); QJsonArray jar;
            for (const QJsonValue &c : root.value("cookieSet").toArray()) appendCookies(jar, c.toString());
            if (const QJsonValue cookie = root.value("cookie"); cookie.isString()) appendCookies(jar, cookie.toString());
            else if (cookie.isArray()) for (const QJsonValue &c : cookie.toArray()) appendCookies(jar, c.toString());
            QStringList names; for (const QJsonValue &c : jar) names.append(c.toObject().keys().value(0));
            qInfo().noquote() << "login qr success cookie keys=" << names.join(u',') << "response fields=" << root.keys().join(u',');
            m_client->adoptCookies(QJsonDocument(jar));
            if (!m_client->hasMusicU()) {
                qWarning() << "login succeeded without MUSIC_U; response fields=" << root.keys() << "cookie keys=" << names;
                return setState(QStringLiteral("expired"));
            }
            recordRefreshedNow();
            setState(QStringLiteral("done")); m_store->refresh();
        }
    });
}
