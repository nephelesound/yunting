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

QString kdeglobalsPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::ConfigLocation)
        + QStringLiteral("/kdeglobals");
}

KSharedConfigPtr systemConfig()
{
    KSharedConfigPtr config = KSharedConfig::openConfig();
    config->reparseConfiguration();
    return config;
}

QColor systemColor(KColorScheme::ColorSet set)
{
    return KColorScheme(QPalette::Active, set, systemConfig()).background().color();
}

bool shouldSynthesize(const KSharedConfigPtr &config)
{
    if (qEnvironmentVariable("YUNTING_TONE") == QLatin1String("0"))
        return false;
    // kde-material-you-colors 在用（当前生效的是它的方案）：由它决定配色。看的是生效的方案而不是装没装：
    // 装了却选回 Breeze 时它并没有接管什么；它的深色方案背景彩度很低，按颜色看也像中性，只能认方案名
    if (MaterialYou::activeSchemeIsMaterialYou())
        return false;
    // 有色调的自定义方案保持原样，只给中性方案（Breeze 默认）生成
    return ColorTone::isNeutral(KColorScheme(QPalette::Active, KColorScheme::Window, config).background().color());
}

QString schemePath(const MaterialYou::Scheme &scheme, bool dark)
{
    // 缓存目录是几个进程共用的：并行截图的 qmlshot、--screenshot 与正在运行的应用。所以临时文件带进程号，
    // 方案文件按内容命名（同样的方案写出同样的名字，谁先写成都行），也不删任何 tone-*.colors：
    // 别的进程可能正引用着它。每换一种强调色或深浅多一份，一份约 4 KB
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    QDir().mkpath(dir);
    // 写到一半崩溃的进程留下的临时文件：活着的进程几毫秒就写完改名，放了一小时的都没人要了
    const QDateTime orphaned = QDateTime::currentDateTime().addSecs(-3600);
    for (const QFileInfo &stale : QDir(dir).entryInfoList({QStringLiteral("tone-*.tmp")}, QDir::Files)) {
        if (stale.lastModified() < orphaned)
            QFile::remove(stale.absoluteFilePath());
    }
    const QString temporary = dir + QStringLiteral("/tone-%1.tmp").arg(QCoreApplication::applicationPid());
    if (MaterialYou::writeKdeScheme(scheme, dark, temporary).isEmpty())
        return {};

    QFile file(temporary);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QByteArray content = file.readAll();
    file.close();

    const QString path = dir + QStringLiteral("/tone-")
        + QString::fromLatin1(QCryptographicHash::hash(content, QCryptographicHash::Sha1).toHex().left(12))
        + QStringLiteral(".colors");
    // 改名不成功时多半是另一个进程刚写好同一份：在就用它，不在就算失败
    if (QFile::exists(path) || !QFile::rename(temporary, path))
        QFile::remove(temporary);
    return QFile::exists(path) ? path : QString();
}

QString synthesize(const KSharedConfigPtr &config)
{
    const QColor seed = KColorScheme(QPalette::Active, KColorScheme::Selection, config).background().color();
    const QColor window = KColorScheme(QPalette::Active, KColorScheme::Window, config).background().color();
    const bool dark = window.lightnessF() < 0.5;

    const MaterialYou::Scheme scheme = MaterialYou::schemeFor(seed, dark);
    const QString path = schemePath(scheme, dark);
    if (path.isEmpty())
        return {};

    if (state().applied && state().path == path)
        return path;

    QCoreApplication::instance()->setProperty(kSchemeProperty, path);
    QGuiApplication::setPalette(
        KColorScheme::createApplicationPalette(KSharedConfig::openConfig(path, KConfig::SimpleConfig)));
    state().applied = true;
    state().path = path;
    return path;
}

void clearOverride(const KSharedConfigPtr &config)
{
    if (!state().applied)
        return;
    QCoreApplication::instance()->setProperty(kSchemeProperty, QVariant());
    QGuiApplication::setPalette(KColorScheme::createApplicationPalette(config));
    state().applied = false;
    state().path.clear();
}

void refresh()
{
    if (state().refreshing)
        return;
    state().refreshing = true;
    const KSharedConfigPtr config = systemConfig();
    if (shouldSynthesize(config))
        synthesize(config);
    else
        clearOverride(config);
    state().refreshing = false;
}

void installWatcher()
{
    if (state().watcher)
        return;
    QFileSystemWatcher *watcher = new QFileSystemWatcher(QCoreApplication::instance());
    QTimer *timer = new QTimer(watcher);
    timer->setSingleShot(true);
    timer->setInterval(200);
    state().watcher = watcher;
    state().timer = timer;

    const QString path = kdeglobalsPath();
    const auto addPath = [watcher, path] {
        if (QFileInfo::exists(path) && !watcher->files().contains(path))
            watcher->addPath(path);
    };
    addPath();
    const QString directory = QFileInfo(path).absolutePath();
    if (QFileInfo::exists(directory) && !watcher->directories().contains(directory))
        watcher->addPath(directory);

    const auto changed = [addPath, timer] {
        addPath();
        timer->start();
    };
    QObject::connect(watcher, &QFileSystemWatcher::fileChanged, watcher, changed);
    QObject::connect(watcher, &QFileSystemWatcher::directoryChanged, watcher, changed);
    QObject::connect(timer, &QTimer::timeout, watcher, [] { refresh(); });
}

} // namespace

namespace ColorTone {

bool isNeutral(const QColor &background)
{
    return background.hslSaturationF() < 0.15;
}

QString apply()
{
    installWatcher();
    const KSharedConfigPtr config = systemConfig();
    if (!shouldSynthesize(config)) {
        clearOverride(config);
        return {};
    }
    return synthesize(config);
}

} // namespace ColorTone
