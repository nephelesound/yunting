#include "session.h"
#include "ncmclient.h"
#include "perf.h"
#include "store.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QTimer>
#include <QUrlQuery>

namespace {
constexpr int PollMs = 2000;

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

Session::Session(NcmClient *client, Store *store, QObject *parent)
    : QObject(parent), m_client(client), m_store(store)
{
    m_timer = new QTimer(this); m_timer->setInterval(PollMs);
    connect(m_timer, &QTimer::timeout, this, &Session::poll);
    connect(m_store, &Store::sessionExpiredChanged, this, [this] { if (m_store->sessionExpired() && !m_refreshing) refreshSession(); });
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

void Session::refreshSession()
{
    if (m_refreshing) return;
    if (!m_client->hasMusicU()) return void(emit refreshFailed(QStringLiteral("请先登录")));
    m_refreshing = true; const quint64 generation = ++m_refreshGeneration;
    m_client->postWeapi(QStringLiteral("login/token/refresh"), {}, true, [this, generation](const QJsonDocument &doc, bool ok) {
        if (generation != m_refreshGeneration) return;
        m_refreshing = false;
        if (!ok || doc.object().value(QStringLiteral("code")).toInt() != 200 || !m_client->hasMusicU())
            return void(emit refreshFailed(QStringLiteral("登录状态刷新失败，请重新登录")));
        m_store->refresh(); emit refreshed();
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
            m_client->replaceAuthCookies(credentials); stopQr(); setState(QStringLiteral("done")); m_store->refresh(); return;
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
            setState(QStringLiteral("done")); m_store->refresh();
        }
    });
}
