#include "powerinhibitor.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QLoggingCategory>
#include <QUuid>

Q_LOGGING_CATEGORY(lcPower, "yunting.power")

namespace {
constexpr auto kPortalService = "org.freedesktop.portal.Desktop";
constexpr auto kPortalPath = "/org/freedesktop/portal/desktop";
constexpr auto kInhibitInterface = "org.freedesktop.portal.Inhibit";
constexpr auto kRequestInterface = "org.freedesktop.portal.Request";
constexpr uint kInhibitSuspend = 4, kInhibitIdle = 8;

QString requestPathFor(const QString &token)
{
    QString sender = QDBusConnection::sessionBus().baseService();
    if (sender.startsWith(u':')) sender.remove(0, 1);
    sender.replace(u'.', u'_');
    return QStringLiteral("/org/freedesktop/portal/desktop/request/%1/%2").arg(sender, token);
}
} // namespace

PowerInhibitor::PowerInhibitor(QObject *parent, const QString &sleepReason, const QString &screenReason)
    : QObject(parent), m_sleep{kInhibitSuspend, sleepReason}, m_screen{kInhibitIdle, screenReason}
{}

PowerInhibitor::~PowerInhibitor()
{
    for (auto it = m_handles.cbegin(); it != m_handles.cend(); ++it)
        QDBusConnection::sessionBus().send(QDBusMessage::createMethodCall(
            QLatin1String(kPortalService), it.key(), QLatin1String(kRequestInterface), QStringLiteral("Close")));
}

void PowerInhibitor::setPreventSleep(bool on)
{
    if (m_sleep.wanted == on) return;
    m_sleep.wanted = on; reconcile(m_sleep); emit preventSleepChanged();
}

void PowerInhibitor::setKeepScreenOn(bool on)
{
    if (m_screen.wanted == on) return;
    m_screen.wanted = on; reconcile(m_screen); emit keepScreenOnChanged();
}

void PowerInhibitor::reconcile(Inhibition &inhibition)
{
    if (inhibition.wanted && !inhibition.active && !inhibition.pending) request(inhibition);
    else if (!inhibition.wanted && inhibition.active) closeHandle(inhibition.handle);
}

void PowerInhibitor::request(Inhibition &inhibition)
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) { qCInfo(lcPower) << "no session bus, not inhibiting" << inhibition.reason; return; }
    const QString token = QUuid::createUuid().toString(QUuid::Id128), path = requestPathFor(token);
    if (path.isEmpty() || !bus.connect(QLatin1String(kPortalService), path, QLatin1String(kRequestInterface),
                                       QStringLiteral("Response"), this, SLOT(onResponse(uint,QVariantMap)))) {
        qCInfo(lcPower) << "cannot listen for portal response" << path; return;
    }
    m_handles.insert(path, &inhibition);
    QDBusMessage call = QDBusMessage::createMethodCall(QLatin1String(kPortalService), QLatin1String(kPortalPath),
                                                       QLatin1String(kInhibitInterface), QStringLiteral("Inhibit"));
    call << QString() << inhibition.flags << QVariantMap{{QStringLiteral("handle_token"), token}, {QStringLiteral("reason"), inhibition.reason}};
    inhibition.pending = true;
    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(call), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, &inhibition, path](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        if (!m_handles.contains(path)) return;
        inhibition.pending = false;
        const QDBusPendingReply<QDBusObjectPath> reply = *w;
        const QString handle = reply.isError() ? QString() : reply.value().path();
        if (reply.isError() || handle.isEmpty()) {
            forgetHandle(path);
            if (reply.isError()) qCInfo(lcPower) << "inhibit unavailable:" << reply.error().message();
            return;
        }
        if (handle != path) {
            forgetHandle(path);
            if (!QDBusConnection::sessionBus().connect(QLatin1String(kPortalService), handle, QLatin1String(kRequestInterface),
                                                       QStringLiteral("Response"), this, SLOT(onResponse(uint,QVariantMap)))) {
                closeHandle(handle); return;
            }
            m_handles.insert(handle, &inhibition);
        }
        inhibition.handle = handle;
        qCDebug(lcPower) << "portal inhibit requested" << inhibition.reason << handle;
        if (!inhibition.wanted) closeHandle(handle);
    });
}

void PowerInhibitor::onResponse(uint response, const QVariantMap &results)
{
    const QString path = message().path();
    const auto it = m_handles.find(path);
    if (it == m_handles.cend()) return;
    Inhibition *inhibition = it.value();
    inhibition->pending = false;
    if (response == 0) {
        inhibition->active = true; inhibition->handle = path;
        qCDebug(lcPower) << "inhibited" << inhibition->reason;
        if (!inhibition->wanted) closeHandle(path);
    } else {
        inhibition->active = false; forgetHandle(path);
        qCInfo(lcPower) << "portal denied inhibition" << inhibition->reason << response << results.value(QStringLiteral("reason"));
    }
}

void PowerInhibitor::closeHandle(QString path)
{
    if (path.isEmpty()) return;
    if (const auto it = m_handles.find(path); it != m_handles.cend()) it.value()->active = it.value()->pending = false;
    forgetHandle(path);
    QDBusConnection::sessionBus().send(QDBusMessage::createMethodCall(
        QLatin1String(kPortalService), path, QLatin1String(kRequestInterface), QStringLiteral("Close")));
    qCDebug(lcPower) << "released portal inhibition" << path;
}

void PowerInhibitor::forgetHandle(QString path)
{
    if (const auto it = m_handles.find(path); it != m_handles.cend()) {
        if (it.value()->handle == path) it.value()->handle.clear();
        m_handles.erase(it);
    }
    QDBusConnection::sessionBus().disconnect(QLatin1String(kPortalService), path, QLatin1String(kRequestInterface),
                                             QStringLiteral("Response"), this, SLOT(onResponse(uint,QVariantMap)));
}
