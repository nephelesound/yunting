#include "querycache.h"
#include "perf.h"

#include <QCborValue>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStringList>
#include <QTimer>
#include <QUuid>
#include <QtConcurrent/QtConcurrentRun>

namespace {
constexpr qint64 kDay = 24 * 60 * 60, kValueLimit = 50 * 1024 * 1024, kTouchResolution = 60;
constexpr char kCacheHeader[] = "YTC2";

std::optional<QVariant> decodeValue(const QByteArray &stored)
{
    if (!stored.startsWith(kCacheHeader)) return std::nullopt;
    QCborParserError err{};
    const QCborValue val = QCborValue::fromCbor(stored.mid(sizeof(kCacheHeader) - 1), &err);
    if (err.error != QCborError::NoError || err.offset != stored.size() - qsizetype(sizeof(kCacheHeader) - 1)) return std::nullopt;
    return val.isNull() ? QVariant::fromValue(nullptr) : val.toVariant();
}

QByteArray encodeValue(const QVariant &v) { return QByteArray(kCacheHeader, sizeof(kCacheHeader) - 1) + QCborValue::fromVariant(v).toCbor(); }

qint64 totalBytes(QSqlDatabase &db)
{
    QSqlQuery q(db);
    return (q.exec(QStringLiteral("SELECT COALESCE(SUM(LENGTH(value)), 0) FROM entries")) && q.next()) ? q.value(0).toLongLong() : 0;
}
} // namespace

QueryCache::QueryCache(const QString &diskPath, QObject *parent)
    : QObject(parent), m_diskPath(diskPath)
{
    removeLegacyFile();
    openDatabase();
    connect(&m_writer, &QFutureWatcherBase::finished, this, &QueryCache::finishWrite);
}

QueryCache::~QueryCache()
{
    if (m_connection.isEmpty()) return;
    finishWrite();
    {
        QSqlDatabase db = QSqlDatabase::database(m_connection, false);
        if (!m_dirty.isEmpty() || !m_touched.isEmpty()) takeBatch().write(db);
        db.close();
    }
    QSqlDatabase::removeDatabase(m_connection);
}

// 新鲜期按 key 种类决定；过期仍先给旧值再后台重取（query）。
qint64 QueryCache::freshFor(const QString &key)
{
    if (key.startsWith(QLatin1String("lyrics:")) || key.startsWith(QLatin1String("lyricsNew:"))) return -1;
    if (key.startsWith(QLatin1String("album:"))) return 30 * kDay;
    if (key.startsWith(QLatin1String("artistSongs:")) || key.startsWith(QLatin1String("mv:"))) return 7 * kDay;
    if (key.startsWith(QLatin1String("playlist:"))) return 10 * 60;
    if (key.startsWith(QLatin1String("search"))) return 5 * 60;
    if (key.startsWith(QLatin1String("commentCursor:"))) return 60 * 60;
    if (key.startsWith(QLatin1String("comments:")) || key.startsWith(QLatin1String("playlistComments:"))) return key.count(u':') >= 2 ? 60 * 60 : kDay;
    return kDay;
}

bool QueryCache::persistent(const QString &key) { return !key.startsWith(QLatin1String("search")) && !key.startsWith(QLatin1String("wiki:")); }

bool QueryCache::isFresh(const QString &key, const Entry &entry)
{
    const qint64 ttl = freshFor(key);
    return ttl < 0 || QDateTime::currentSecsSinceEpoch() - entry.fetchedAt < ttl;
}

std::optional<QueryCache::Entry> QueryCache::read(const QString &key) const
{
    if (const auto it = m_entries.constFind(key); it != m_entries.constEnd()) return *it;
    if (m_connection.isEmpty()) return std::nullopt;
    QSqlQuery query(QSqlDatabase::database(m_connection, false));
    query.prepare(QStringLiteral("SELECT value, fetched_at, last_used FROM entries WHERE key = ?"));
    query.addBindValue(key);
    if (!query.exec() || !query.next()) return std::nullopt;
    const QByteArray raw = query.value(0).toByteArray();
    const auto value = decodeValue(raw);
    if (!value) return std::nullopt;
    Entry entry{*value, query.value(1).toLongLong(), query.value(2).toLongLong()};
    m_entries.insert(key, entry);
    return entry;
}

void QueryCache::touch(const QString &key, Entry entry)
{
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    const bool persistUse = persistent(key) && now - entry.lastUsed >= kTouchResolution;
    entry.lastUsed = now; m_entries.insert(key, entry);
    if (persistUse) { m_touched.insert(key); scheduleFlush(); }
}

void QueryCache::query(const QString &key, const Fetcher &fetch, const Deliver &deliver)
{
    const auto cached = read(key);
    const bool fresh = cached && isFresh(key, *cached);
    qCDebug(lcPerf).nospace() << "cache kind=" << key.section(u':', 0, 0) << " hit=" << cached.has_value() << " fresh=" << fresh;
    if (cached) { touch(key, *cached); deliver(cached->value); if (fresh) return; }
    startFetch(key, fetch, deliver, true);
}

void QueryCache::refresh(const QString &key, const Fetcher &fetch, const Deliver &deliver)
{
    qCDebug(lcPerf).nospace() << "cache refresh kind=" << key.section(u':', 0, 0);
    startFetch(key, fetch, deliver, false);
}

void QueryCache::startFetch(const QString &key, const Fetcher &fetch, const Deliver &deliver, bool keep)
{
    if (auto waiting = m_waiting.find(key); waiting != m_waiting.end()) { waiting->append(deliver); return; }
    m_waiting.insert(key, {deliver});
    const quint64 generation = m_generation;
    QElapsedTimer timer; timer.start();
    fetch([this, key, generation, timer, keep](const QVariant &value, bool ok) {
        if (generation != m_generation) return;
        const QList<Deliver> waiters = m_waiting.take(key);
        if (!ok) return void(emit fetchFailed(key));
        if (keep) remember(key, value);
        qCDebug(lcPerf).nospace() << "cache fetch kind=" << key.section(u':', 0, 0) << " ok=" << ok << " ms=" << timer.elapsed();
        for (const Deliver &d : waiters) d(value);
    });
}

QVariant QueryCache::peek(const QString &key) const { const auto c = read(key); return c ? c->value : QVariant(); }

void QueryCache::remember(const QString &key, const QVariant &value)
{
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    m_entries.insert(key, {value, now, now});
    if (!persistent(key)) return;
    m_dirty.insert(key); scheduleFlush();
}

void QueryCache::forget(const QString &key)
{
    finishWrite();
    m_entries.remove(key); m_dirty.remove(key); m_touched.remove(key);
    if (m_connection.isEmpty()) return;
    QSqlQuery query(QSqlDatabase::database(m_connection, false));
    query.prepare(QStringLiteral("DELETE FROM entries WHERE key = ?")); query.addBindValue(key);
    if (!query.exec()) qWarning() << "query cache: delete failed" << key << query.lastError().text();
}

void QueryCache::clear()
{
    finishWrite();
    ++m_generation; m_entries.clear(); m_waiting.clear(); m_dirty.clear(); m_touched.clear();
    if (m_connection.isEmpty()) return;
    QSqlQuery query(QSqlDatabase::database(m_connection, false));
    if (!query.exec(QStringLiteral("DELETE FROM entries"))) { qWarning() << "query cache: clear failed" << m_diskPath << query.lastError().text(); return; }
    if (!query.exec(QStringLiteral("VACUUM"))) qWarning() << "query cache: vacuum failed" << m_diskPath << query.lastError().text();
    QFile::setPermissions(m_diskPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
}

bool QueryCache::openDatabase()
{
    QDir().mkpath(QFileInfo(m_diskPath).path());
    m_connection = QStringLiteral("querycache-%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    bool ok = false;
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connection);
        db.setDatabaseName(m_diskPath);
        if (!db.open()) qWarning() << "query cache: cannot open" << m_diskPath << db.lastError().text();
        else {
            QFile::setPermissions(m_diskPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
            QSqlQuery query(db);
            for (const char *sql : {"PRAGMA journal_mode = WAL", "PRAGMA synchronous = NORMAL", "PRAGMA temp_store = MEMORY", "PRAGMA cache_size = -8000"})
                query.exec(QLatin1String(sql));
            ok = query.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS entries (key TEXT PRIMARY KEY, value BLOB NOT NULL, fetched_at INTEGER NOT NULL, last_used INTEGER NOT NULL)"))
                 && query.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS entries_last_used ON entries(last_used)"));
            if (!ok) qWarning() << "query cache: cannot create schema" << query.lastError().text();
            else {
                int version = 0;
                if (query.exec(QStringLiteral("PRAGMA user_version")) && query.next()) version = query.value(0).toInt();
                if (version != diskFormat) { query.exec(QStringLiteral("DELETE FROM entries")); query.exec(QStringLiteral("PRAGMA user_version = %1").arg(diskFormat)); }
            }
        }
    }
    if (!ok) { QSqlDatabase::removeDatabase(m_connection); m_connection.clear(); }
    return ok;
}

void QueryCache::removeLegacyFile()
{
    const QFileInfo target(m_diskPath);
    if (target.fileName() != QLatin1String("queries.db")) return;
    if (const QString path = target.dir().filePath(QStringLiteral("queries.json")); QFileInfo::exists(path) && !QFile::remove(path))
        qWarning() << "query cache: cannot remove legacy cache" << path;
}

QueryCache::Batch QueryCache::takeBatch()
{
    Batch batch;
    for (const QString &key : std::as_const(m_dirty)) batch.values.insert(key, m_entries.value(key));
    for (const QString &key : std::as_const(m_touched))
        if (!m_dirty.contains(key)) batch.touches.insert(key, m_entries.value(key).lastUsed);
    m_dirty.clear();
    m_touched.clear();
    return batch;
}

void QueryCache::scheduleFlush()
{
    if (m_connection.isEmpty() || m_flushScheduled) return;
    m_flushScheduled = true;
    QTimer::singleShot(2000, this, [this] {
        m_flushScheduled = false;
        if (!m_writing.empty()) return scheduleFlush();
        m_writing = takeBatch();
        if (m_writing.empty()) return;

        // 只把本批变更交给后台。读连接留在主线程，写连接在工作线程内创建和销毁。
        m_writer.setFuture(QtConcurrent::run([batch = m_writing, path = m_diskPath] {
            const QString name = QUuid::createUuid().toString(QUuid::WithoutBraces);
            std::optional<QStringList> evicted;
            {
                QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
                db.setDatabaseName(path);
                if (db.open()) {
                    QSqlQuery(db).exec(QStringLiteral("PRAGMA synchronous = NORMAL"));
                    evicted = batch.write(db);
                } else qWarning() << "query cache: cannot open writer" << db.lastError().text();
            }
            QSqlDatabase::removeDatabase(name);
            return evicted;
        }));
    });
}

// 删除、退出登录和关机也从这里收尾，确保先前排队的写入不会恢复旧数据。
void QueryCache::finishWrite()
{
    if (m_writing.empty()) return;
    const auto evicted = m_writer.result();
    if (evicted) {
        for (const QString &key : *evicted) {
            if (m_dirty.contains(key)) continue;
            m_entries.remove(key);
            m_touched.remove(key);
        }
    } else {
        for (auto it = m_writing.values.cbegin(); it != m_writing.values.cend(); ++it) m_dirty.insert(it.key());
        for (auto it = m_writing.touches.cbegin(); it != m_writing.touches.cend(); ++it) m_touched.insert(it.key());
    }
    m_writing = {};
}

std::optional<QStringList> QueryCache::Batch::write(QSqlDatabase &db) const
{
    if (!db.transaction()) return std::nullopt;
    QSqlQuery write(db);
    write.prepare(QStringLiteral("INSERT OR REPLACE INTO entries (key, value, fetched_at, last_used) VALUES (?, ?, ?, ?)"));
    for (auto it = values.cbegin(); it != values.cend(); ++it) {
        write.bindValue(0, it.key()); write.bindValue(1, encodeValue(it->value));
        write.bindValue(2, it->fetchedAt); write.bindValue(3, it->lastUsed);
        if (!write.exec()) { qWarning() << "query cache: write failed" << write.lastError().text(); db.rollback(); return std::nullopt; }
        write.finish();
    }
    write.prepare(QStringLiteral("UPDATE entries SET last_used = ? WHERE key = ?"));
    for (auto it = touches.cbegin(); it != touches.cend(); ++it) {
        write.bindValue(0, it.value()); write.bindValue(1, it.key());
        if (!write.exec()) { qWarning() << "query cache: touch failed" << write.lastError().text(); db.rollback(); return std::nullopt; }
        write.finish();
    }
    if (!db.commit()) { db.rollback(); return std::nullopt; }

    QStringList evicted;
    qint64 bytes = values.isEmpty() ? 0 : totalBytes(db);
    while (bytes > kValueLimit) {
        QSqlQuery select(db), remove(db);
        if (!select.exec(QStringLiteral("SELECT key, LENGTH(value) FROM entries ORDER BY last_used ASC LIMIT 64"))) break;
        QStringList keys;
        while (bytes > kValueLimit && select.next()) {
            keys.append(select.value(0).toString());
            bytes -= select.value(1).toLongLong();
        }
        if (keys.isEmpty()) break;
        select.finish();
        remove.prepare(QStringLiteral("DELETE FROM entries WHERE key IN (%1)").arg(QStringList(keys.size(), QStringLiteral("?")).join(u',')));
        for (const QString &key : keys) remove.addBindValue(key);
        if (!remove.exec()) break;
        evicted.append(keys);
    }
    return evicted;
}
