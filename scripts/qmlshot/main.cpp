// 离屏截图：加载 QML 窗口并抓图保存
#include "colortone.h"
#include "uifont.h"
#include <KLocalizedQmlContext>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMetaProperty>
#include <QQmlApplicationEngine>
#include <QQmlError>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <QUrl>

namespace {
bool isHarmlessWarning(const QQmlError &error) {
    const QString d = error.description();
    return d.contains(QLatin1String("Created graphical object was not placed in the graphics scene."))
        || d.contains(QLatin1String(": Error transferring"));
}
}

int main(int argc, char *argv[]) {
    qInstallMessageHandler([](QtMsgType, const QMessageLogContext &, const QString &msg) { fprintf(stderr, "%s\n", qPrintable(msg)); });
    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("yunting-qmlshot"));
    app.setDesktopFileName(QStringLiteral("io.github.nephelesound.Yunting"));
    ColorTone::apply();
    UiFont::unifyCjk();
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE")) QQuickStyle::setStyle(QStringLiteral("org.kde.desktop"));

    const QStringList args = app.arguments();
    if (args.size() < 3) { qCritical("usage: qmlshot <main.qml> <out.png> [w h] [-- key=value ...]"); return 2; }
    const QString qmlFile = args[1], outFile = args[2];
    const int sep = args.indexOf(QStringLiteral("--"));
    const QStringList positional = args.mid(3, sep < 0 ? -1 : sep - 3), props = sep < 0 ? QStringList() : args.mid(sep + 1);

    QQmlApplicationEngine engine;
    KLocalization::setupLocalizedContext(&engine);
    const QString prototypeDir = QFileInfo(qmlFile).absolutePath();
    QList<QQmlError> ourErrors;
    QObject::connect(&engine, &QQmlApplicationEngine::warnings, &app, [&ourErrors, prototypeDir](const QList<QQmlError> &warnings) {
        for (const QQmlError &e : warnings)
            if (e.url().toLocalFile().startsWith(prototypeDir + u'/') && !isHarmlessWarning(e)) ourErrors.append(e);
    });
    engine.load(QUrl::fromLocalFile(qmlFile));
    if (engine.rootObjects().isEmpty() || !ourErrors.isEmpty()) return 1;

    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
    if (!window) { qCritical("root object is not a window"); return 1; }
    if (positional.size() >= 2) window->resize(positional[0].toInt(), positional[1].toInt());
    for (const QString &kv : props) {
        const int eq = kv.indexOf(u'=');
        if (eq <= 0) { qCritical("invalid property assignment (expected key=value): %s", qPrintable(kv)); return 2; }
        const QString key = kv.left(eq); const QByteArray name = key.toUtf8();
        const int index = window->metaObject()->indexOfProperty(name.constData());
        if (index < 0) { qCritical("unknown property: %s", qPrintable(key)); return 2; }
        if (!window->metaObject()->property(index).isWritable() || !window->setProperty(name.constData(), kv.mid(eq + 1))) {
            qCritical("cannot set property: %s", qPrintable(key)); return 2;
        }
    }
    window->show();
    window->requestActivate();

    const int minDelay = qEnvironmentVariableIntValue("QMLSHOT_DELAY_MS") > 0 ? qEnvironmentVariableIntValue("QMLSHOT_DELAY_MS") : 2500;
    constexpr int quietMs = 400, maxDelay = 20000;
    QElapsedTimer sinceShow; sinceShow.start();
    qint64 lastFrame = 0; int frames = 0;
    QObject::connect(window, &QQuickWindow::frameSwapped, &app, [&] { lastFrame = sinceShow.elapsed(); ++frames; });
    QTimer poll; poll.setInterval(50);
    QObject::connect(&poll, &QTimer::timeout, &app, [&] {
        const qint64 now = sinceShow.elapsed();
        const bool settled = now >= minDelay && frames > 0 && now - lastFrame >= quietMs;
        if (!settled && now < maxDelay) return;
        poll.stop();
        if (!ourErrors.isEmpty()) { app.exit(1); return; }
        if (!settled) qWarning("qmlshot: still animating after %d ms, capturing anyway", maxDelay);
        const QImage img = window->grabWindow();
        if (img.isNull() || !img.save(outFile)) { qCritical("grab failed"); app.exit(1); return; }
        app.exit(0);
    });
    poll.start();
    return app.exec();
}
