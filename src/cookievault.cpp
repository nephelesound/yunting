#include "cookievault.h"

#include <qt6keychain/keychain.h>

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#ifdef Q_OS_UNIX
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#include <QLoggingCategory>
#include <QStandardPaths>
#include <utility>

Q_LOGGING_CATEGORY(lcVault, "yunting.vault", QtWarningMsg)

namespace {
// 钥匙串任务不挂在 vault 名下：qtkeychain 回调可能晚于 vault 销毁到达，task 自己 autoDelete，connect 以 vault 为上下文。
template <typename Job>
Job *keychainJob(const QString &service, const QString &key) { auto *j = new Job(service); j->setKey(key); return j; }
QString serviceOverride() { return qEnvironmentVariable("YUNTING_KEYCHAIN_SERVICE"); }
} // namespace

CookieVault::CookieVault(QObject *parent)
    : QObject(parent),
      m_fallbackPath(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                     + (serviceOverride().isEmpty() ? QStringLiteral("/cookies.json") : "/cookies-" + serviceOverride() + ".json")),
      m_service(serviceOverride().isEmpty() ? QCoreApplication::applicationName() : serviceOverride()),
      m_key(QStringLiteral("cookies"))
{
    if (QFile::exists(QStringLiteral("/.flatpak-info")) && qEnvironmentVariableIsEmpty("QTKEYCHAIN_BACKEND"))
        qputenv("QTKEYCHAIN_BACKEND", "libsecret");
}

void CookieVault::enqueue(const Op &op) { m_pending.append(op); pump(); }
void CookieVault::load() { enqueue({false, false, {}}); }
void CookieVault::save(const QByteArray &json) { enqueue({true, false, json}); }

void CookieVault::pump()
{
    if (m_busy) return;
    if (m_mode == Mode::Undecided) {
        if (m_probeInFlight) return;
        const bool serveFirstRead = !m_pending.isEmpty() && !m_pending.first().write && !m_pending.first().migration;
        m_probeInFlight = true;
        auto *probe = keychainJob<QKeychain::ReadPasswordJob>(m_service, m_key);
        connect(probe, &QKeychain::ReadPasswordJob::finished, this, [this, probe, serveFirstRead] {
            m_probeInFlight = false;
            const bool ok = probe->error() == QKeychain::NoError || probe->error() == QKeychain::EntryNotFound;
            m_mode = ok ? Mode::Keychain : Mode::File;
            if (!ok) logFallback(probe->errorString().toUtf8().constData());
            m_busy = false;
            if (ok && serveFirstRead && !m_pending.isEmpty() && !m_pending.first().write && !m_pending.first().migration) {
                m_pending.removeFirst();
                const QByteArray data = probe->error() == QKeychain::NoError ? probe->binaryData() : QByteArray();
                pump(); emit loaded(data); return;
            }
            pump();
        });
        probe->start(); m_busy = true; return;
    }

    while (!m_pending.isEmpty() && m_mode == Mode::File) {
        const Op op = m_pending.takeFirst();
        if (op.migration) { emit migrated(); continue; }
        if (op.write) { emit saved(writeFile(op.json)); continue; }
        bool ok = false; const QByteArray data = loadFile(&ok);
        if (ok) emit loaded(data); else emit loadFailed();
    }
    if (m_pending.isEmpty()) return;
    const Op op = m_pending.takeFirst();
    if (!op.write) return readKeychain();
    if (op.migration) writeMigrated(op.json); else runSave(op.json);
}

void CookieVault::migrate()
{
    QFile legacy(m_fallbackPath);
    if (!legacy.open(QIODevice::ReadOnly)) return void(emit migrated());
    const QByteArray json = legacy.readAll();
    const bool readError = legacy.error() != QFileDevice::NoError;
    legacy.close();
    if (readError) { qCWarning(lcVault) << "cannot read legacy cookie file:" << legacy.errorString(); return; }
    enqueue({true, true, json});
}

void CookieVault::runSave(const QByteArray &json)
{
    auto *job = keychainJob<QKeychain::WritePasswordJob>(m_service, m_key);
    job->setBinaryData(json);
    connect(job, &QKeychain::WritePasswordJob::finished, this, [this, json](QKeychain::Job *done) {
        bool stored = done->error() == QKeychain::NoError;
        if (!stored) { logFallback(done->errorString().toUtf8().constData()); m_mode = Mode::File; stored = writeFile(json); }
        m_busy = false; pump(); emit saved(stored);
    });
    job->start(); m_busy = true;
}

void CookieVault::readKeychain()
{
    auto *job = keychainJob<QKeychain::ReadPasswordJob>(m_service, m_key);
    connect(job, &QKeychain::ReadPasswordJob::finished, this, [this, job](QKeychain::Job *done) {
        const bool err = done->error() != QKeychain::NoError && done->error() != QKeychain::EntryNotFound;
        if (err) qCWarning(lcVault) << "keychain read failed:" << done->errorString();
        const QByteArray data = done->error() == QKeychain::NoError ? job->binaryData() : QByteArray();
        m_busy = false; pump();
        if (err) emit loadFailed(); else emit loaded(data);
    });
    job->start(); m_busy = true;
}

bool CookieVault::waitForPending(int timeoutMs)
{
    QDeadlineTimer deadline(timeoutMs);
    while ((m_busy || !m_pending.isEmpty()) && !deadline.hasExpired()) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    return !m_busy && m_pending.isEmpty();
}

void CookieVault::writeMigrated(const QByteArray &json)
{
    auto *job = keychainJob<QKeychain::WritePasswordJob>(m_service, m_key);
    job->setBinaryData(json);
    connect(job, &QKeychain::WritePasswordJob::finished, this, [this](QKeychain::Job *done) {
        if (done->error() == QKeychain::NoError) {
            QFile::remove(m_fallbackPath); qCDebug(lcVault) << "cookie migration: legacy cookies.json imported into keychain";
        } else { qCWarning(lcVault) << "cookie migration write failed:" << done->errorString(); m_mode = Mode::File; }
        m_busy = false; pump(); emit migrated();
    });
    job->start(); m_busy = true;
}

bool CookieVault::writeFile(const QByteArray &json) const
{
    const QString dirPath = QFileInfo(m_fallbackPath).path();
    QDir().mkpath(dirPath);
    QFile::setPermissions(dirPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
#ifdef Q_OS_UNIX
    const QByteArray path = QFile::encodeName(m_fallbackPath);
    const int fd = ::open(path.constData(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd >= 0) {
        QFile f;
        if (f.open(fd, QIODevice::WriteOnly, QFileDevice::AutoCloseHandle)) {
            if (f.write(json) == json.size()) return true;
            qCWarning(lcVault) << "cannot write cookie file:" << m_fallbackPath << f.errorString();
            return false;
        }
        ::close(fd);
    }
#endif
    QFile f(m_fallbackPath);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        if (f.write(json) == json.size()) return true;
    }
    qCWarning(lcVault) << "cannot write cookie file:" << m_fallbackPath << f.errorString();
    return false;
}

QByteArray CookieVault::loadFile(bool *ok) const
{
    *ok = false; QFile f(m_fallbackPath);
    if (!f.exists()) { *ok = true; return {}; }
    if (!f.open(QIODevice::ReadOnly)) { qCWarning(lcVault) << "cannot read cookie file:" << m_fallbackPath << f.errorString(); return {}; }
    const QByteArray data = f.readAll();
    if (f.error() != QFileDevice::NoError || data.size() != f.size()) { qCWarning(lcVault) << "cannot read cookie file:" << m_fallbackPath << f.errorString(); return {}; }
    *ok = true; return data;
}

void CookieVault::logFallback(const char *why)
{
    if (m_fallbackLogged) return;
    m_fallbackLogged = true;
    qCWarning(lcVault) << "keychain unavailable, using cookie file" << m_fallbackPath << "(" << why << ")";
}
