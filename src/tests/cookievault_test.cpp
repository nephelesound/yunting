#include "../cookievault.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

class CookieVaultTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent"); }

    void vaultDestroyedWhileKeychainJobInFlight()
    {
        QTemporaryDir d; qputenv("XDG_DATA_HOME", d.path().toUtf8());
        for (int i = 0; i < 5; ++i) { auto *v = new CookieVault; v->load(); QCoreApplication::processEvents(); delete v; }
        QTest::qWait(500);
    }
    void serviceOverrideLeavesTheDailyFileAlone()
    {
        QTemporaryDir d; qputenv("XDG_DATA_HOME", d.path().toUtf8());
        const QString daily = d.filePath(QCoreApplication::applicationName() + "/cookies.json");
        QVERIFY(QDir().mkpath(QFileInfo(daily).path()));
        QFile f(daily); QVERIFY(f.open(QIODevice::WriteOnly)); f.write(R"({"MUSIC_U":"daily"})"); f.close();
        qputenv("YUNTING_KEYCHAIN_SERVICE", "yunting-test"); CookieVault v; qunsetenv("YUNTING_KEYCHAIN_SERVICE");
        QVERIFY(v.fallbackPath() != daily);
        v.migrate(); QTest::qWait(200);
        QVERIFY2(QFile::exists(daily), "换了服务名的迁移删掉了日常的凭据文件");
    }
    void fallbackFileRoundTrip()
    {
        QTemporaryDir d; qputenv("XDG_DATA_HOME", d.path().toUtf8());
        const QByteArray jar = R"({"MUSIC_U":"x","NMTID":"y"})";
        CookieVault v; QCOMPARE(v.fallbackPath(), d.filePath(QCoreApplication::applicationName() + "/cookies.json"));
        QEventLoop loop; connect(&v, &CookieVault::saved, &loop, [&](bool ok) { QVERIFY(ok); loop.quit(); });
        v.save(jar); loop.exec();
        QFile f(v.fallbackPath());
        const auto mask = QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ReadOther | QFileDevice::WriteOther;
        QVERIFY(f.exists() && (f.permissions() & mask) == (QFileDevice::ReadOwner | QFileDevice::WriteOwner) && f.open(QIODevice::ReadOnly) && f.readAll() == jar);
        CookieVault reopened; QByteArray got; connect(&reopened, &CookieVault::loaded, &loop, [&](const QByteArray &data) { got = data; loop.quit(); });
        reopened.load(); loop.exec(); QCOMPARE(got, jar);
    }
    void unreadableFallbackFileFailsLoudly()
    {
        QTemporaryDir d; qputenv("XDG_DATA_HOME", d.path().toUtf8());
        CookieVault v; QVERIFY(QDir().mkpath(QFileInfo(v.fallbackPath()).path()));
        QFile f(v.fallbackPath()); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("{}"); f.close();
        QVERIFY(f.setPermissions(QFileDevice::Permissions()));
        QEventLoop loop; int loaded = 0, failed = 0;
        connect(&v, &CookieVault::loaded, &loop, [&] { ++loaded; loop.quit(); });
        connect(&v, &CookieVault::loadFailed, &loop, [&] { ++failed; loop.quit(); });
        v.load(); loop.exec(); QVERIFY(failed == 1 && loaded == 0);
    }
    void failedFallbackWriteIsReported()
    {
        QTemporaryDir d; qputenv("XDG_DATA_HOME", d.path().toUtf8());
        CookieVault v; QVERIFY(QDir().mkpath(v.fallbackPath()));
        QEventLoop loop; int savedOk = -1;
        connect(&v, &CookieVault::saved, &loop, [&](bool ok) { savedOk = ok ? 1 : 0; loop.quit(); });
        v.save("{}"); loop.exec(); QCOMPARE(savedOk, 0);
    }
    void fileModeMigrationLeavesSavedToSave()
    {
        QTemporaryDir d; qputenv("XDG_DATA_HOME", d.path().toUtf8());
        CookieVault probe; QVERIFY(QDir().mkpath(QFileInfo(probe.fallbackPath()).path()));
        QFile leg(probe.fallbackPath()); QVERIFY(leg.open(QIODevice::WriteOnly)); leg.write(R"({"MUSIC_U":"old"})"); leg.close();
        CookieVault v; QList<bool> saves; int mig = 0;
        connect(&v, &CookieVault::saved, this, [&](bool ok) { saves << ok; });
        connect(&v, &CookieVault::migrated, this, [&] { ++mig; });
        v.migrate(); v.save(R"({"MUSIC_U":"new"})");
        QTRY_COMPARE(saves.size(), 1); QTest::qWait(50);
        QVERIFY(saves == QList<bool>{true} && mig == 1 && leg.open(QIODevice::ReadOnly) && leg.readAll() == QByteArray(R"({"MUSIC_U":"new"})"));
    }
    void migrateWithoutFileEmitsOnce()
    {
        QTemporaryDir d; qputenv("XDG_DATA_HOME", d.path().toUtf8());
        CookieVault v; QEventLoop loop; int count = 0;
        connect(&v, &CookieVault::migrated, &loop, [&] { ++count; loop.quit(); });
        v.migrate(); if (count == 0) loop.exec();
        QVERIFY(count == 1 && !QFile::exists(d.filePath(QCoreApplication::applicationName() + "/cookies.json")));
    }
};

QTEST_GUILESS_MAIN(CookieVaultTest)
#include "cookievault_test.moc"
