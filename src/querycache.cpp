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
}

QueryCache::~QueryCache()
{
    flush();
    if (m_connection.isEmpty()) return;
    { if (QSqlDatabase db = QSqlDatabase::database(m_connection, false); db.isOpen()) db.close(); }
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
    Entry entry{*value, query.value(1).toLongLong(), query.value(2).toLongLong(), raw.size()};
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
    m_entries.insert(key, {value, now, now, m_entries.value(key).diskBytes});
    if (!persistent(key)) return;
    m_dirty.insert(key); scheduleFlush();
}

void QueryCache::forget(const QString &key)
{
    m_entries.remove(key); m_dirty.remove(key); m_touched.remove(key);
    if (m_connection.isEmpty()) return;
    QSqlQuery query(QSqlDatabase::database(m_connection, false));
    query.prepare(QStringLiteral("DELETE FROM entries WHERE key = ?")); query.addBindValue(key);
    if (!query.exec()) qWarning() << "query cache: delete failed" << key << query.lastError().text();
    m_bytes = -1;
}

void QueryCache::clear()
{
    ++m_generation; m_entries.clear(); m_waiting.clear(); m_dirty.clear(); m_touched.clear(); m_bytes = 0;
    if (m_connection.isEmpty()) return;
    QSqlQuery query(QSqlDatabase::database(m_connection, false));
    if (!query.exec(QStringLiteral("DELETE FROM entries"))) { qWarning() << "query cache: clear failed" << m_diskPath << query.lastError().text(); m_bytes = -1; return; }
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

void QueryCache::scheduleFlush()
{
    if (m_flushScheduled) return;
    m_flushScheduled = true;
    QTimer::singleShot(2000, this, [this] { m_flushScheduled = false; flush(); });
}

void QueryCache::flush()
{
    if ((m_dirty.isEmpty() && m_touched.isEmpty()) || m_connection.isEmpty()) return;
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    if (!db.isOpen()) return;
    if (m_bytes < 0) m_bytes = totalBytes(db);
    const QSet<QString> dirty = std::exchange(m_dirty, {}), touched = std::exchange(m_touched, {});
    if (!db.transaction()) { m_dirty.unite(dirty); m_touched.unite(touched); return; }

    bool ok = true;
    if (!dirty.isEmpty()) {
        QSqlQuery old(db), write(db);
        old.prepare(QStringLiteral("SELECT LENGTH(value) FROM entries WHERE key = ?"));
        write.prepare(QStringLiteral("INSERT OR REPLACE INTO entries (key, value, fetched_at, last_used) VALUES (?, ?, ?, ?)"));
        for (const QString &key : dirty) {
            const auto it = m_entries.find(key);
            if (it == m_entries.end()) continue;
            qint64 oldBytes = it->diskBytes;
            if (oldBytes < 0) {
                oldBytes = 0; old.bindValue(0, key);
                if (old.exec() && old.next()) oldBytes = old.value(0).toLongLong();
                old.finish();
            }
            const QByteArray stored = encodeValue(it->value);
            write.bindValue(0, key); write.bindValue(1, stored); write.bindValue(2, it->fetchedAt); write.bindValue(3, it->lastUsed);
            if (!write.exec()) { qWarning() << "query cache: write failed" << key << write.lastError().text(); ok = false; break; }
            write.finish();
            it->diskBytes = stored.size(); m_bytes += stored.size() - oldBytes;
        }
    }
    if (ok && !touched.isEmpty()) {
        QSqlQuery write(db);
        write.prepare(QStringLiteral("UPDATE entries SET last_used = ? WHERE key = ?"));
        for (const QString &key : touched) {
            if (dirty.contains(key)) continue;
            const auto it = m_entries.constFind(key);
            if (it == m_entries.constEnd()) continue;
            write.bindValue(0, it->lastUsed); write.bindValue(1, key);
            if (!write.exec()) { qWarning() << "query cache: touch failed" << key << write.lastError().text(); ok = false; break; }
            write.finish();
        }
    }
    if (ok && db.commit()) { evict(db); return; }
    db.rollback(); m_dirty.unite(dirty); m_touched.unite(touched); m_bytes = -1;
}

void QueryCache::evict(QSqlDatabase &db)
{
    while (m_bytes > kValueLimit) {
        QSqlQuery select(db), remove(db);
        if (!select.exec(QStringLiteral("SELECT key, LENGTH(value) FROM entries ORDER BY last_used ASC LIMIT 64"))) return;
        QStringList keys; QVariantList keyValues; qint64 freed = 0;
        while (select.next()) { keys.append(select.value(0).toString()); keyValues.append(select.value(0)); freed += select.value(1).toLongLong(); }
        if (keys.isEmpty()) { m_bytes = 0; return; }
        select.finish();
        remove.prepare(QStringLiteral("DELETE FROM entries WHERE key IN (%1)").arg(QStringList(keys.size(), QStringLiteral("?")).join(u',')));
        for (const QVariant &key : keyValues) remove.addBindValue(key);
        if (!remove.exec()) return;
        for (const QString &key : keys) m_entries.remove(key);
        m_bytes -= freed;
    }
}
