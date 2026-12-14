#include "ncbl.h"

#include <QDateTime>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QStringList>
#include <QtEndian>

#include <openssl/bn.h>
#include <openssl/rand.h>
#include <zstd.h>

#include <algorithm>
#include <cstring>
#include <limits>
#include <memory>

namespace Ncbl {
namespace {
constexpr char kModulusHex[] = "fd90bd466ff9bc8a3fec2fbcf263b90d5c564879fa5d7aab89b31c1d5cb4139d";
constexpr int kFrameSize = 0x8000, kHeaderSize = 70;
constexpr quint16 kMetaType = 0x4343;

using BnPtr = std::unique_ptr<BIGNUM, decltype(&BN_free)>;
using BnCtxPtr = std::unique_ptr<BN_CTX, decltype(&BN_CTX_free)>;

quint32 loadLe32(const char *p) { return qFromLittleEndian<quint32>(p); }
void appendLe16(QByteArray &out, quint16 v) { char b[2]; qToLittleEndian(v, b); out.append(b, 2); }
void appendLe32(QByteArray &out, quint32 v) { char b[4]; qToLittleEndian(v, b); out.append(b, 4); }
void writeLe16(QByteArray &out, int off, quint16 v) { qToLittleEndian(v, out.data() + off); }
void writeLe32(QByteArray &out, int off, quint32 v) { qToLittleEndian(v, out.data() + off); }

QByteArray randomBytes(int count)
{
    QByteArray out(count, Qt::Uninitialized);
    return RAND_bytes(reinterpret_cast<unsigned char *>(out.data()), count) == 1 ? out : QByteArray{};
}

inline quint32 rotl(quint32 v, int b) { return (v << b) | (v >> (32 - b)); }

inline void quarterRound(quint32 &a, quint32 &b, quint32 &c, quint32 &d)
{
    a += b; d = rotl(d ^ a, 16); c += d; b = rotl(b ^ c, 12);
    a += b; d = rotl(d ^ a, 8);  c += d; b = rotl(b ^ c, 7);
}

void chacha20Block(const quint32 in[16], quint32 out[16])
{
    quint32 x[16];
    std::copy(in, in + 16, x);
    for (int r = 0; r < 10; ++r) {
        quarterRound(x[0], x[4], x[8], x[12]); quarterRound(x[1], x[5], x[9], x[13]);
        quarterRound(x[2], x[6], x[10], x[14]); quarterRound(x[3], x[7], x[11], x[15]);
        quarterRound(x[0], x[5], x[10], x[15]); quarterRound(x[1], x[6], x[11], x[12]);
        quarterRound(x[2], x[7], x[8], x[13]);  quarterRound(x[3], x[4], x[9], x[14]);
    }
    for (int i = 0; i < 16; ++i) out[i] = x[i] + in[i];
}
} // namespace

QByteArray chacha20(const QByteArray &key, quint32 counter, const QByteArray &nonce, const QByteArray &data)
{
    if (key.size() != 32 || nonce.size() != 12) return {};
    quint32 state[16] = {0x61707865, 0x3320646e, 0x79622d32, 0x6b206574};
    for (int i = 0; i < 8; ++i) state[4 + i] = loadLe32(key.constData() + 4 * i);
    for (int i = 0; i < 3; ++i) state[13 + i] = loadLe32(nonce.constData() + 4 * i);

    QByteArray out = data;
    quint32 block[16];
    for (qsizetype off = 0; off < out.size(); off += 64) {
        state[12] = counter++;
        chacha20Block(state, block);
        char stream[64];
        for (int i = 0; i < 16; ++i) qToLittleEndian(block[i], stream + 4 * i);
        const qsizetype count = std::min<qsizetype>(64, out.size() - off);
        for (qsizetype i = 0; i < count; ++i) out[off + i] = char(out.at(off + i) ^ stream[i]);
    }
    return out;
}

QByteArray rsaWrap(const QByteArray &key)
{
    if (key.size() != 32) return {};
    BIGNUM *modRaw = nullptr;
    if (BN_hex2bn(&modRaw, kModulusHex) == 0) { BN_free(modRaw); return {}; }
    BnPtr mod(modRaw, &BN_free), exp(BN_new(), &BN_free), res(BN_new(), &BN_free);
    BnPtr msg(BN_bin2bn(reinterpret_cast<const unsigned char *>(key.constData()), int(key.size()), nullptr), &BN_free);
    BnCtxPtr ctx(BN_CTX_new(), &BN_CTX_free);
    if (!msg || !exp || !res || !ctx || BN_set_word(exp.get(), 65537) != 1 || BN_mod_exp(res.get(), msg.get(), exp.get(), mod.get(), ctx.get()) != 1)
        return {};
    QByteArray out(32, Qt::Uninitialized);
    return BN_bn2binpad(res.get(), reinterpret_cast<unsigned char *>(out.data()), 32) == 32 ? out : QByteArray{};
}

QByteArray Detail::container(const QByteArray &meta, const QByteArray &body, const ContainerInput &input)
{
    if (input.keyA.size() != 32 || input.uuid.size() != 16) return {};
    const QByteArray keyB = rsaWrap(input.keyA), nonce = input.uuid.left(12);
    const quint32 counter = loadLe32(input.uuid.constData() + 12) >> 2;
    if (keyB.size() != 32 || meta.size() > 0xFFFF - kHeaderSize - 4) return {};
    const QByteArray metaCipher = chacha20(keyB, counter, nonce, meta);
    if (metaCipher.size() != meta.size()) return {};
    QByteArray metaBlock; metaBlock.reserve(metaCipher.size() + 4);
    appendLe16(metaBlock, kMetaType); appendLe16(metaBlock, quint16(metaCipher.size())); metaBlock.append(metaCipher);

    QByteArray compressed;
    if (!body.isEmpty()) {
        const size_t bound = ZSTD_compressBound(size_t(body.size()));
        if (bound > size_t(std::numeric_limits<int>::max())) return {};
        compressed.resize(int(bound));
        const size_t written = ZSTD_compress(compressed.data(), size_t(compressed.size()), body.constData(), size_t(body.size()), 3);
        if (ZSTD_isError(written)) return {};
        compressed.resize(int(written));
    }

    QByteArray frames; quint32 seq = input.sequence; qsizetype off = 0;
    do { // 空 body 也必须写一个 0 长度帧（只有帧头），不能跳过。
        const qsizetype chunk = std::min<qsizetype>(kFrameSize, compressed.size() - off);
        const QByteArray cipher = chacha20(input.keyA, counter, nonce, compressed.mid(off, chunk));
        if (cipher.size() != chunk) return {};
        appendLe16(frames, quint16(cipher.size())); appendLe32(frames, seq++); frames.append(cipher);
        off += chunk;
    } while (off < compressed.size());

    const int metaOffset = kHeaderSize + int(metaBlock.size());
    if (quint64(frames.size()) > 0xFFFFFFFFu || metaOffset > 0xFFFF) return {};
    QByteArray out(kHeaderSize, '\0');
    std::memcpy(out.data(), "NCBL", 4);
    writeLe32(out, 4, 3); writeLe16(out, 8, quint16(metaOffset));
    std::memcpy(out.data() + 10, input.uuid.constData(), 16);
    std::memcpy(out.data() + 26, keyB.constData(), 32);
    writeLe32(out, 58, input.sequence); writeLe32(out, 62, seq - 1); writeLe32(out, 66, quint32(frames.size()));
    return out + metaBlock + frames;
}

QByteArray encrypt(const QByteArray &meta, const QByteArray &body)
{
    QByteArray keyA = randomBytes(32), uuid = randomBytes(16);
    if (keyA.size() != 32 || uuid.size() != 16) return {};
    if (quint8(keyA.at(0)) >= 0xA3) keyA[0] = char(0xA2); // m 必须小于模数（首字节 0xfd）
    uuid[6] = char((quint8(uuid.at(6)) & 0x0F) | 0x40);
    uuid[8] = char((quint8(uuid.at(8)) & 0x3F) | 0x80);
    return Detail::container(meta, body, {keyA, uuid, QRandomGenerator::system()->bounded(0x10000u)});
}

Bytes multipart(const QByteArray &payload)
{
    const QByteArray random = randomBytes(16);
    if (random.size() != 16) return {};
    Bytes out; out.boundary = QString::fromLatin1(random.toHex());
    QRandomGenerator *rng = QRandomGenerator::system();
    out.fileName = QStringLiteral("op_%1_0_%2").arg(rng->bounded(10000u, 100000u)).arg(rng->generate());
    out.body = "--" + out.boundary.toLatin1() + "\r\nContent-Disposition: form-data; name=\"file\"; filename=\"" + out.fileName.toLatin1()
        + "\"\r\nContent-Type: multipart/form-data\r\n\r\n" + payload + "\r\n--" + out.boundary.toLatin1() + "--\r\n";
    return out;
}

Context context(const QMap<QString, QString> &jar)
{
    static const QString cid = QStringLiteral("%1.%2.01.0")
        .arg(QStringLiteral("%1").arg(QRandomGenerator::system()->generate() & 0xFFFFFFu, 6, 16, QLatin1Char('0')),
             QString::number(QDateTime::currentMSecsSinceEpoch()));
    const QPair<QString, QString> entries[] = {
        {QStringLiteral("JSESSIONID-WYYY"), {}}, {QStringLiteral("MUSIC_U"), jar.value(QStringLiteral("MUSIC_U"))},
        {QStringLiteral("NMTID"), jar.value(QStringLiteral("NMTID"))}, {QStringLiteral("WEVNSM"), QStringLiteral("1.0.0")},
        {QStringLiteral("WNMCID"), cid}, {QStringLiteral("__csrf"), jar.value(QStringLiteral("__csrf"))},
        {QStringLiteral("__remember_me"), QStringLiteral("true")}, {QStringLiteral("_iuqxldmzr_"), QStringLiteral("33")},
        {QStringLiteral("_ntes_nnid"), QStringLiteral(",")}, {QStringLiteral("_ntes_nuid"), {}},
        {QStringLiteral("appver"), QStringLiteral("3.1.37.205354")}, {QStringLiteral("channel"), QStringLiteral("netease")},
        {QStringLiteral("clientSign"), {}}, {QStringLiteral("deviceId"), {}}, {QStringLiteral("mode"), {}},
        {QStringLiteral("ntes_kaola_ad"), QStringLiteral("1")}, {QStringLiteral("os"), QStringLiteral("pc")},
        {QStringLiteral("osver"), QStringLiteral("Microsoft-Windows-10-Professional-build-19045-64bit")},
    };
    QStringList header; QJsonObject meta;
    for (const auto &[k, v] : entries) { header << k + u'=' + v; if (k != QLatin1String("__remember_me")) meta.insert(k, v); }
    return {header.join(QStringLiteral("; ")), QJsonDocument(meta).toJson(QJsonDocument::Compact), cid};
}

QByteArray records(const QList<QPair<qint64, QByteArray>> &items)
{
    QByteArray out; for (const auto &[k, v] : items) out += QByteArray::number(k) + '\x01' + v; return out;
}

QJsonObject plv(const Song &song, const Context &)
{
    return {
        {QStringLiteral("mode"), QStringLiteral("circulation")}, {QStringLiteral("download"), 0},
        {QStringLiteral("alg"), QString()}, {QStringLiteral("status"), QStringLiteral("front")},
        {QStringLiteral("id"), QString::number(song.id, 'f', 0)}, {QStringLiteral("bitrate"), song.bitrate},
        {QStringLiteral("type"), QStringLiteral("song")}, {QStringLiteral("is_listentogether"), 0},
        {QStringLiteral("source"), song.sourceName}, {QStringLiteral("is_heart"), 0},
        {QStringLiteral("resource_ratio"), QString()}, {QStringLiteral("resource_time"), song.duration},
        {QStringLiteral("musiceffect_id"), QString()}, {QStringLiteral("app_mode"), 2},
        {QStringLiteral("bitrate_level"), song.level}, {QStringLiteral("vipType"), QString()},
        {QStringLiteral("fee"), song.fee}, {QStringLiteral("file"), 4}, {QStringLiteral("rightSource"), 0},
        {QStringLiteral("sourceId"), song.sourceId}, {QStringLiteral("sourcetype"), song.sourceType},
        {QStringLiteral("libra_abt"), QString()}, {QStringLiteral("channel"), QStringLiteral("netease")}, {QStringLiteral("curStartChannel"), QString()},
    };
}

QJsonObject pld(const Song &song, const Context &ctx, int playedSeconds)
{
    QJsonObject out = plv(song, ctx);
    out.insert(QStringLiteral("time"), playedSeconds); out.insert(QStringLiteral("realtime"), playedSeconds);
    out.insert(QStringLiteral("musiceffect_id"), QStringLiteral("1001")); out.insert(QStringLiteral("app_mode"), 1);
    out.insert(QStringLiteral("lyriceffect"), QStringLiteral("default")); out.insert(QStringLiteral("displayMode"), QStringLiteral("classic"));
    out.insert(QStringLiteral("end"), QStringLiteral("interrupt"));
    return out;
}
} // namespace Ncbl
