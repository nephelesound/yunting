#include "colortone.h"

#include "materialyou.h"

#include <KColorScheme>
#include <KSharedConfig>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QGuiApplication>
#include <QStandardPaths>
#include <QTimer>
#include <QVariant>

namespace {

constexpr auto kSchemeProperty = "KDE_COLOR_SCHEME_PATH";

struct State {
    bool applied = false;
    bool refreshing = false;
    QString path;
    QFileSystemWatcher *watcher = nullptr;
    QTimer *timer = nullptr;
};

State &state()
{
    static State s;
    return s;
}

QString kdeglobalsPath() { return QStandardPaths::writableLocation(QStandardPaths::ConfigLocation) + QStringLiteral("/kdeglobals"); }

KSharedConfigPtr systemConfig()
{
    KSharedConfigPtr config = KSharedConfig::openConfig();
    config->reparseConfiguration();
    return config;
}

bool shouldSynthesize(const KSharedConfigPtr &config)
{
    if (qEnvironmentVariable("YUNTING_TONE") == QLatin1String("0") || MaterialYou::activeSchemeIsMaterialYou())
        return false;
    return ColorTone::isNeutral(KColorScheme(QPalette::Active, KColorScheme::Window, config).background().color());
}

QString schemePath(const MaterialYou::Scheme &scheme, bool dark)
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    QDir().mkpath(dir);
    const QDateTime orphaned = QDateTime::currentDateTime().addSecs(-3600);
    for (const QFileInfo &stale : QDir(dir).entryInfoList({QStringLiteral("tone-*.tmp")}, QDir::Files))
        if (stale.lastModified() < orphaned) QFile::remove(stale.absoluteFilePath());
    const QString temporary = dir + QStringLiteral("/tone-%1.tmp").arg(QCoreApplication::applicationPid());
    if (MaterialYou::writeKdeScheme(scheme, dark, temporary).isEmpty()) return {};

    QFile file(temporary);
    if (!file.open(QIODevice::ReadOnly)) return {};
    const QByteArray content = file.readAll();
    file.close();

    const QString path = dir + QStringLiteral("/tone-")
        + QString::fromLatin1(QCryptographicHash::hash(content, QCryptographicHash::Sha1).toHex().left(12))
        + QStringLiteral(".colors");
    if (QFile::exists(path) || !QFile::rename(temporary, path)) QFile::remove(temporary);
    return QFile::exists(path) ? path : QString();
}

QString synthesize(const KSharedConfigPtr &config)
{
    const QColor seed = KColorScheme(QPalette::Active, KColorScheme::Selection, config).background().color();
    const bool dark = KColorScheme(QPalette::Active, KColorScheme::Window, config).background().color().lightnessF() < 0.5;
    const QString path = schemePath(MaterialYou::schemeFor(seed, dark), dark);
    if (path.isEmpty() || (state().applied && state().path == path)) return path;

    QCoreApplication::instance()->setProperty(kSchemeProperty, path);
    QGuiApplication::setPalette(KColorScheme::createApplicationPalette(KSharedConfig::openConfig(path, KConfig::SimpleConfig)));
    state().applied = true;
    state().path = path;
    return path;
}

void clearOverride(const KSharedConfigPtr &config)
{
    if (!state().applied) return;
    QCoreApplication::instance()->setProperty(kSchemeProperty, QVariant());
    QGuiApplication::setPalette(KColorScheme::createApplicationPalette(config));
    state().applied = false;
    state().path.clear();
}

void refresh()
{
    if (state().refreshing) return;
    state().refreshing = true;
    const KSharedConfigPtr config = systemConfig();
    if (shouldSynthesize(config)) synthesize(config);
    else clearOverride(config);
    state().refreshing = false;
}

void installWatcher()
{
    if (state().watcher) return;
    auto *watcher = new QFileSystemWatcher(QCoreApplication::instance());
    auto *timer = new QTimer(watcher);
    timer->setSingleShot(true);
    timer->setInterval(200);
    state().watcher = watcher;
    state().timer = timer;

    const QString path = kdeglobalsPath(), directory = QFileInfo(path).absolutePath();
    const auto addPath = [watcher, path] {
        if (QFileInfo::exists(path) && !watcher->files().contains(path)) watcher->addPath(path);
    };
    addPath();
    if (QFileInfo::exists(directory) && !watcher->directories().contains(directory)) watcher->addPath(directory);

    const auto changed = [addPath, timer] { addPath(); timer->start(); };
    QObject::connect(watcher, &QFileSystemWatcher::fileChanged, watcher, changed);
    QObject::connect(watcher, &QFileSystemWatcher::directoryChanged, watcher, changed);
    QObject::connect(timer, &QTimer::timeout, watcher, [] { refresh(); });
}

} // namespace

namespace ColorTone {
bool isNeutral(const QColor &background) { return background.hslSaturationF() < 0.15; }

QString apply()
{
    installWatcher();
    const KSharedConfigPtr config = systemConfig();
    if (!shouldSynthesize(config)) { clearOverride(config); return {}; }
    return synthesize(config);
}
} // namespace ColorTone
