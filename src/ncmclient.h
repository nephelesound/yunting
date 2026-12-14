#pragma once
// NcmClient is the sole network boundary for plaintext/weapi requests to music.163.com; Store normalizes JSON.
#include "traffic.h"

#include <QElapsedTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QUrl>
#include <QUrlQuery>
#include <functional>

class CookieVault;
class QNetworkAccessManager;
class QNetworkReply;

class NcmClient : public QObject {
    Q_OBJECT
public:
    using GetCallback = std::function<void(const QJsonDocument &doc, bool ok)>;
    struct Response { QJsonDocument doc; bool parsed = false; bool ok = false; bool networkFailure = false; int httpStatus = 0; };
    using ResponseCallback = std::function<void(const Response &response)>;
    // Failure classification strictly from transport & NCM business code (301 session, 250 risk, -460/405 rate limit).
    enum class Failure { None, Offline, SessionExpired, DeviceRisk, RateLimited, Rejected };
    static Failure failureOf(const Response &response);

    explicit NcmClient(QObject *parent = nullptr, bool loadCookies = true);

    static QMap<QString, QString> importGtk4Cookies();
    int importGtk4();
    bool hasMusicU() const;
    QString fallbackPath() const;
    void adoptCookies(const QJsonDocument &jarDoc);
    void clearAuthCookies();
    void replaceAuthCookies(const QMap<QString, QString> &credentials);

    void postFormWithContext(const QString &path, const QUrlQuery &form, bool personal,
                             const QString &cookieContext, ResponseCallback callback);
    void get(const QString &path, const QUrlQuery &query, bool personal, GetCallback callback);
    void getWithCredentials(const QString &path, const QMap<QString, QString> &credentials, GetCallback callback);
    void resolveRedirect(const QUrl &url, std::function<void(const QUrl &target)> callback);

    void postWeapi(const QString &path, const QJsonObject &payload, bool personal, GetCallback callback, bool keepCookies = true);
    void postWeapi(const QString &path, const QJsonObject &payload, bool personal, ResponseCallback callback, bool keepCookies = true);
    void queryWeapi(const QString &path, const QJsonObject &payload, bool personal, GetCallback callback);
    void queryWeapi(const QString &path, const QJsonObject &payload, bool personal, ResponseCallback callback);
    void postForm(const QString &path, const QUrlQuery &form, bool personal, GetCallback callback);
    void postForm(const QString &path, const QUrlQuery &form, bool personal, ResponseCallback callback);

    void postClientLog(const QByteArray &multipart, const QString &boundary, const QString &cookie, GetCallback callback);
    void postClientLogAttempt(const QByteArray &multipart, const QString &boundary,
                              const QString &cookie, GetCallback callback, int attempt);
    QMap<QString, QString> cookieJar() const { return m_jar; }

    void setCallbackContext(QObject *context);
    bool callbackContextAlive() const;
    void setApiBase(const QString &base);
    bool flushCredentials(int timeoutMs = 2000);
    bool isReady() const { return m_ready; }
    QString trafficSummary() const { return m_traffic.summary(m_clock.elapsed()); }

signals:
    void ready();
    void requestFinished(bool ok, bool networkFailure);

private:
    void startGet(const QString &path, const QUrlQuery &query, bool personal,
                  int attempt, bool retrying, GetCallback callback,
                  const QMap<QString, QString> &credentials = {});
    static bool isNetworkError(const QNetworkReply &reply);
    void postRaw(const QUrl &url, const QByteArray &body, const QString &cookie, ResponseCallback callback,
                 bool keepCookies = true, bool read = false, int attempt = 0);
    void sendWeapi(const QString &path, const QJsonObject &payload, bool personal,
                   ResponseCallback callback, bool keepCookies, bool read);
    void persistJar();
    void keepSetCookies(class QNetworkReply *reply, quint64 generation);
    QString cookieHeader(bool personal, const QString &context = {}) const;
    static QString cookieHeader(const QMap<QString, QString> &credentials, const QString &context);

    CookieVault *m_vault;
    QNetworkAccessManager *m_nam;
    TrafficMeter m_traffic;
    QElapsedTimer m_clock;
    QString m_apiBase = QStringLiteral("https://music.163.com/");
    QMap<QString, QString> m_jar;
    bool m_ready = false;
    bool m_contextSet = false;
    quint64 m_authGeneration = 0; // Guards against stale Set-Cookie restoring cleared credentials.
    QPointer<QObject> m_callbackContext;
    bool m_persist = true;        // False for --anonymous so ephemeral cookies never overwrite login state.
    bool m_authDirty = false;     // Login/logout occurred before initial vault load completed.
};
