// 应用入口：定义应用身份，然后把命令行与界面启动交给 Cli::run（src/cli.cpp）。
// QML 编进可执行文件的 Qt 资源（qrc:/qt/qml/org/nephelesound/yunting/），资源清单见 CMakeLists.txt。
#include "cli.h"
#include "colortone.h"
#include "link_parser.h"
#include "uifont.h"

#include <KAboutData>
#include <QApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDir>
#include <QIcon>
#include <QQuickWindow>
#include <QSGRendererInterface>

#include <cstdio>
#include <malloc.h>
#include <optional>

namespace {

void boundMallocArenas() { mallopt(M_ARENA_MAX, 4); mallopt(M_TRIM_THRESHOLD, 256 * 1024); }

bool plainLaunch(int argc, char *argv[])
{
    for (int i = 1; i < argc; ++i)
        if (argv[i][0] == '-') return false;
    return true;
}

bool linkWithoutDisplay(int argc, char *argv[])
{
    const QByteArray platform = qgetenv("QT_QPA_PLATFORM");
    if (platform.startsWith("offscreen") || platform.startsWith("minimal")
        || !qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY") || !qEnvironmentVariableIsEmpty("DISPLAY"))
        return false;
    for (int i = 1; i < argc; ++i)
        if (findLink(QString::fromLocal8Bit(argv[i])).found()) return true;
    return false;
}

std::optional<int> forwardToRunningInstance()
{
    const QString service = QStringLiteral("io.github.nephelesound.Yunting");
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected() || !bus.interface()->isServiceRegistered(service)) return std::nullopt;
    QVariantMap platformData;
    if (const QString token = qEnvironmentVariable("XDG_ACTIVATION_TOKEN"); !token.isEmpty())
        platformData.insert(QStringLiteral("activation-token"), token);
    if (const QString startup = qEnvironmentVariable("DESKTOP_STARTUP_ID"); !startup.isEmpty())
        platformData.insert(QStringLiteral("desktop-startup-id"), startup);
    QDBusMessage call = QDBusMessage::createMethodCall(service, QStringLiteral("/io/github/nephelesound/Yunting"),
                                                       QStringLiteral("org.kde.KDBusService"), QStringLiteral("CommandLine"));
    call << QCoreApplication::arguments() << QDir::currentPath() << platformData;
    const QDBusMessage reply = bus.call(call, QDBus::Block, 10000);
    if (reply.type() != QDBusMessage::ReplyMessage) {
        std::fprintf(stderr, "云听已在运行，但没有回应：%s\n", qPrintable(reply.errorMessage()));
        return 1;
    }
    return reply.arguments().value(0).toInt();
}

} // namespace

int main(int argc, char *argv[])
{
    boundMallocArenas();
    if (linkWithoutDisplay(argc, argv)) {
        QCoreApplication app(argc, argv);
        if (const auto rc = forwardToRunningInstance()) return *rc;
        std::fprintf(stderr, "没有图形环境，云听也没有在运行，链接没法打开\n");
        return 1;
    }
    const bool plain = plainLaunch(argc, argv);
    QQuickWindow::setDefaultAlphaBuffer(true);
    QApplication app(argc, argv);
    // MV 使用 MpvAbstractItem，需在 QApplication 构造之后固定 OpenGL（避免 KDE 主题切 Vulkan）
    QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
    if (plain) if (const auto rc = forwardToRunningInstance()) return *rc;

    KAboutData about(QStringLiteral("yunting"), QStringLiteral("云听"), QStringLiteral(YUNTING_VERSION),
                     QStringLiteral("为 KDE Plasma 打造的网易云音乐客户端"),
                     KAboutLicense::GPL_V3, QStringLiteral("© 2026 sudoskys"));
    about.setLicense(KAboutLicense::GPL_V3, KAboutLicense::OrLaterVersions);
    about.setOtherText(QStringLiteral("「网易云音乐」名称与商标，以及通过其接口获取的内容，归各自权利人所有。"));
    about.setHomepage(QStringLiteral("https://github.com/nephelesound/yunting"));
    about.setBugAddress(QByteArrayLiteral("https://github.com/nephelesound/yunting/issues"));
    about.setOrganizationDomain(QByteArrayLiteral("nephelesound.github.io"));
    about.setDesktopFileName(QStringLiteral("io.github.nephelesound.Yunting"));
    about.addAuthor(QStringLiteral("Nephele Sound"), QStringLiteral("维护"), QString(),
                    QStringLiteral("https://github.com/nephelesound"));
    KAboutData::setApplicationData(about);
    ColorTone::apply();
    UiFont::unifyCjk();
    QIcon appIcon = QIcon::fromTheme(QStringLiteral("io.github.nephelesound.Yunting"));
    if (appIcon.isNull()) appIcon = QIcon(QStringLiteral(":/io.github.nephelesound.Yunting.svg"));
    app.setWindowIcon(appIcon);
    return Cli::run(app);
}
