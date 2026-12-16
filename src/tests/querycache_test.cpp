#include "../querycache.h"

#include <QDateTime>
#include <QFile>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>

using namespace Qt::StringLiterals;

class QueryCacheTest : public QObject {
    Q_OBJECT

    struct FakeFetch {
        int calls = 0; bool hold = false; QueryCache::Done pending; QVariant next = 1; bool ok = true;
        QueryCache::Fetcher fn() { return [this](QueryCache::Done d) { ++calls; if (hold) pending = d; else d(next, ok); }; }
    };

    static bool withDatabase(const QString &path, const std::function<bool(QSqlDatabase &)> &work)
    {
        const QString conn = u"qc-"_s + QUuid::createUuid().toString(QUuid::WithoutBraces);
        bool ok = false;
        { QSqlDatabase db = QSqlDatabase::addDatabase(u"QSQLITE"_s, conn); db.setDatabaseName(path); if (db.open()) ok = work(db); }
        QSqlDatabase::removeDatabase(conn);
        return ok;
    }

    static bool seedAged(const QString &path, const QHash<QString, QVariant> &entries, qint64 ageSeconds)
    {
        { QueryCache c(path); for (auto it = entries.cbegin(); it != entries.cend(); ++it) c.remember(it.key(), it.value()); }
        return withDatabase(path, [&](QSqlDatabase &db) {
            QSqlQuery q(db); q.prepare(u"UPDATE entries SET fetched_at = ? WHERE key = ?"_s);
            for (auto it = entries.cbegin(); it != entries.cend(); ++it) {
                q.bindValue(0, QDateTime::currentSecsSinceEpoch() - ageSeconds); q.bindValue(1, it.key());
                if (!q.exec() || q.numRowsAffected() != 1) return false;
            }
            return true;
        });
    }

private slots:
    void otherFormatFileIsDiscarded()
    {
        QTemporaryDir d; const QString p = d.filePath("cache.db");
        { QueryCache c(p); c.remember("lyrics:7", "[00:36.19]la"); }
        QVERIFY(withDatabase(p, [](QSqlDatabase &db) { return QSqlQuery(db).exec(u"PRAGMA user_version = 1"_s); }));
        QVERIFY(!QueryCache(p).peek("lyrics:7").isValid());
    }
    void legacyJsonCacheIsRemoved()
    {
        QTemporaryDir d; const QString leg = d.filePath("queries.json");
        QFile f(leg); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("{\"_format\":2}"); f.close();
        QueryCache c(d.filePath("queries.db")); QVERIFY(!QFile::exists(leg));
    }
    void freshHitDoesNotFetchAgain()
    {
        QTemporaryDir d; QueryCache c(d.filePath("cache.db")); FakeFetch f; QVariantList got;
        const auto del = [&](const QVariant &v) { got.append(v); };
        c.query("playlist:1", f.fn(), del); c.query("playlist:1", f.fn(), del);
        QVERIFY(f.calls == 1 && got == (QVariantList{1, 1}));
    }
    void refreshNeverServesOrKeepsCachedValue()
    {
        QTemporaryDir d; QueryCache c(d.filePath("cache.db")); c.remember("mvUrl:7", "old");
        FakeFetch f; f.next = "new"; QVariantList got;
        c.refresh("mvUrl:7", f.fn(), [&](const QVariant &v) { got.append(v); });
        QVERIFY(f.calls == 1 && got == (QVariantList{"new"}) && c.peek("mvUrl:7") == "old");
    }
    void concurrentRequestsShareOneFetch()
    {
        QTemporaryDir d; QueryCache c(d.filePath("cache.db")); FakeFetch f; f.hold = true; int a = 0, b = 0;
        c.query("search:x", f.fn(), [&](const QVariant &) { ++a; }); c.query("search:x", f.fn(), [&](const QVariant &) { ++b; });
        QCOMPARE(f.calls, 1); f.pending(42, true); QVERIFY(a == 1 && b == 1);
    }
    void staleValueRevalidates_data()
    {
        QTest::addColumn<bool>("succeeds"); QTest::addColumn<QVariantList>("expectedGot"); QTest::addColumn<QVariant>("expectedCached");
        QTest::newRow("fails-keeps-old") << false << QVariantList{"old"} << QVariant("old");
        QTest::newRow("succeeds-replaces") << true << QVariantList{"old", "new"} << QVariant("new");
    }
    void staleValueRevalidates()
    {
        QFETCH(bool, succeeds); QFETCH(QVariantList, expectedGot); QFETCH(QVariant, expectedCached);
        QTemporaryDir d; const QString p = d.filePath("cache.db"); QVERIFY(seedAged(p, {{"playlist:1", "old"}}, 2 * 86400));
        QueryCache c(p); FakeFetch f; f.ok = succeeds; f.next = "new"; QVariantList got;
        c.query("playlist:1", f.fn(), [&](const QVariant &v) { got.append(v); });
        QVERIFY(f.calls == 1 && got == expectedGot && c.peek("playlist:1") == expectedCached);
    }
    void freshnessFollowsKeyKind()
    {
        QTemporaryDir d; const QString p = d.filePath("cache.db"); QVERIFY(seedAged(p, {{"album:9", "old"}}, 20 * 86400));
        { QueryCache c(p); FakeFetch f; QVariantList got; c.query("album:9", f.fn(), [&](const QVariant &v) { got.append(v); }); QVERIFY(f.calls == 0 && got == (QVariantList{"old"})); }
        QVERIFY(seedAged(p, {{"album:9", "old"}}, 31 * 86400));
        QueryCache c(p); FakeFetch f; f.next = "new"; QVariantList got;
        c.query("album:9", f.fn(), [&](const QVariant &v) { got.append(v); });
        QVERIFY(f.calls == 1 && got == (QVariantList{"old", "new"}) && c.peek("album:9") == "new");
    }
    void missingKeyFetchesAndFailureDeliversNothing()
    {
        QTemporaryDir d; QueryCache c(d.filePath("cache.db")); FakeFetch f; f.ok = false; int n = 0;
        c.query("playlist:9", f.fn(), [&](const QVariant &) { ++n; });
        QVERIFY(f.calls == 1 && n == 0 && !c.peek("playlist:9").isValid());
    }
    void clearDropsPersonalData()
    {
        QTemporaryDir d; const QString p = d.filePath("cache.db");
        { QueryCache c(p); c.remember("playlist:1", "private"); c.remember("lyrics:1", "public"); c.clear(); QVERIFY(!c.peek("playlist:1").isValid() && !c.peek("lyrics:1").isValid()); }
        QVERIFY(!QueryCache(p).peek("playlist:1").isValid());
    }
    void clearIgnoresInFlightResult()
    {
        QTemporaryDir d; QueryCache c(d.filePath("cache.db")); FakeFetch f; f.hold = true; int n = 0;
        c.query("playlist:1", f.fn(), [&](const QVariant &) { ++n; }); c.clear(); f.pending("old account", true);
        QVERIFY(n == 0 && !c.peek("playlist:1").isValid());
    }
    void lyricsSurviveRestartButSearchDoesNot()
    {
        QTemporaryDir d; const QString p = d.filePath("cache.db");
        { QueryCache c(p); c.remember("lyrics:7", "la la"); for (const char *k : {"search:secret", "searchUsers:someone", "searchRadios:station"}) c.remember(k, "result"); }
        QueryCache r(p); QCOMPARE(r.peek("lyrics:7"), QVariant("la la"));
        for (const char *k : {"search:secret", "searchUsers:someone", "searchRadios:station"}) QVERIFY(!r.peek(k).isValid());
    }
    void forgetMakesTheNextQueryRefetch()
    {
        QTemporaryDir d; QueryCache c(d.filePath("cache.db")); FakeFetch f; int n = 0;
        c.remember("playlist:1", "old"); c.forget("playlist:1"); c.query("playlist:1", f.fn(), [&](const QVariant &) { ++n; });
        QVERIFY(f.calls == 1 && n == 1);
    }
    void delayedWritePreservesNewerChanges()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("cache.db");
        {
            QueryCache cache(path);
            QVERIFY(withDatabase(path, [&](QSqlDatabase &db) {
                // 占住写锁，让第一批数据在后台等待，期间仍可更新同一个 key。
                if (!QSqlQuery(db).exec(u"BEGIN IMMEDIATE"_s)) return false;
                cache.remember("playlist:1", "old");
                cache.remember("playlist:2", "removed");
                cache.remember("playlist:3", "kept");
                QTest::qWait(2300);
                cache.remember("playlist:1", "new");
                if (!db.rollback()) return false;
                cache.forget("playlist:2");
                QSqlQuery query(db);
                return query.exec(u"SELECT key FROM entries ORDER BY key"_s)
                    && query.next() && query.value(0) == "playlist:1"
                    && query.next() && query.value(0) == "playlist:3" && !query.next();
            }));
            QCOMPARE(cache.peek("playlist:1"), QVariant("new"));
        }
        QueryCache reopened(path);
        QCOMPARE(reopened.peek("playlist:1"), QVariant("new"));
        QVERIFY(!reopened.peek("playlist:2").isValid());
        QCOMPARE(reopened.peek("playlist:3"), QVariant("kept"));
    }
    void binaryRoundTripPreservesTypesAndNulls()
    {
        QTemporaryDir d; const QString p = d.filePath("cache.db");
        const QVariantMap payload{{"id", 123456.0}, {"name", u"晴天"_s}, {"ok", true}, {"empty", QVariant::fromValue(nullptr)},
                                  {"nested", QVariantList{QVariantMap{{"k", u"v"_s}, {"n", 42.5}}}}};
        { QueryCache c(p); c.remember("complex:1", payload); }
        QueryCache r(p); const QVariant first = r.peek("complex:1"), warm = r.peek("complex:1"); const QVariantMap m = first.toMap();
        QVERIFY(first == warm && m.value("id").toDouble() == 123456.0 && m.value("name") == "晴天" && m.value("ok").toBool()
                && m.value("empty").isNull() && m.value("nested").toList().first().toMap().value("n").toDouble() == 42.5);
    }
};

QTEST_GUILESS_MAIN(QueryCacheTest)
#include "querycache_test.moc"
