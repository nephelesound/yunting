#include "../ncbl.h"

#include <QDateTime>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QTest>
#include <QtEndian>
#include <zstd.h>

namespace {
template <typename T>
T le(const QByteArray &d, int off) { return qFromLittleEndian<T>(d.constData() + off); }

struct Frame { quint16 length = 0; quint32 sequence = 0; QByteArray cipher; };

QList<Frame> readFrames(const QByteArray &data, int offset)
{
    QList<Frame> frames;
    while (offset < data.size()) {
        if (offset + 6 > data.size()) return {};
        const quint16 len = le<quint16>(data, offset); const quint32 seq = le<quint32>(data, offset + 2);
        offset += 6;
        if (offset + len > data.size()) return {};
        frames.append({len, seq, data.mid(offset, len)});
        offset += len;
    }
    return frames;
}

QByteArray decryptAndDecompress(const QList<Frame> &frames, const QByteArray &key, quint32 counter, const QByteArray &nonce, qsizetype expectedSize)
{
    QByteArray comp; for (const Frame &f : frames) comp += Ncbl::chacha20(key, counter, nonce, f.cipher);
    const unsigned long long size = ZSTD_getFrameContentSize(comp.constData(), size_t(comp.size()));
    if (size != static_cast<unsigned long long>(expectedSize)) return {};
    QByteArray out(int(size), Qt::Uninitialized);
    return ZSTD_isError(ZSTD_decompress(out.data(), size_t(out.size()), comp.constData(), size_t(comp.size()))) ? QByteArray{} : out;
}

int verifyHeader(const QByteArray &c, const QByteArray &meta, const QByteArray &uuid, const QByteArray &keyB, quint32 firstSeq, quint32 lastSeq)
{
    if (c.size() <= 70 || c.left(4) != "NCBL" || le<quint32>(c, 4) != 3u) return -1;
    const int metaOffset = le<quint16>(c, 8);
    if (metaOffset != 74 + int(meta.size()) || c.mid(10, 16) != uuid || c.mid(26, 32) != keyB) return -1;
    if (le<quint16>(c, 70) != quint16(0x4343) || le<quint16>(c, 72) != int(meta.size())) return -1;
    if (Ncbl::chacha20(keyB, le<quint32>(uuid, 12) >> 2, uuid.left(12), c.mid(74, int(meta.size()))) != meta) return -1;
    if (le<quint32>(c, 58) != firstSeq || le<quint32>(c, 62) != lastSeq || int(le<quint32>(c, 66)) != int(c.size()) - metaOffset) return -1;
    return metaOffset;
}
} // namespace

class NcblTest : public QObject {
    Q_OBJECT
private slots:
    void chachaRfc8439Vector()
    {
        const QByteArray key = QByteArray::fromHex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f"),
                         plain = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it.",
                         expected = QByteArray::fromHex(
                             "6e2e359a2568f98041ba0728dd0d6981e97e7aec1d4360c20a27afccfd9fae0bf91b65c5524733ab8f593dabcd62b3571639d624e65152ab8f530c359f0861d8"
                             "07ca0dbf500d6a6156a38e088a22b65e52bc514d16ccf806818ce91ab77937365af90bbf74a35be6b40b8eedf2785e42874d");
        QVERIFY(expected.size() == plain.size() && Ncbl::chacha20(key, 1, QByteArray::fromHex("000000000000004a00000000"), plain) == expected);
    }

    void chachaLengthAndKeyRules()
    {
        const QByteArray key(32, 'k'), nonce(12, 'n'), plain = "0123456789 abcdefghijklmnopqrstuvwxyz", cipher = Ncbl::chacha20(key, 7, nonce, plain);
        QVERIFY(cipher.size() == plain.size() && Ncbl::chacha20(key, 7, nonce, cipher) == plain
                && Ncbl::chacha20(key, 7, nonce, {}).isEmpty() && Ncbl::chacha20(QByteArray(31, 'k'), 7, nonce, plain).isEmpty()
                && Ncbl::chacha20(key, 7, QByteArray(11, 'n'), plain).isEmpty());
    }

    void rsaWrapKnownValues()
    {
        QCOMPARE(Ncbl::rsaWrap(QByteArray(31, '\0')).size(), 0);
        QCOMPARE(Ncbl::rsaWrap(QByteArray(32, '\0')).toHex(), QByteArray("0000000000000000000000000000000000000000000000000000000000000000"));
        QByteArray one(32, '\0'); one[31] = '\x01';
        QCOMPARE(Ncbl::rsaWrap(one).toHex(), QByteArray("0000000000000000000000000000000000000000000000000000000000000001"));
        QByteArray twoTo248(32, '\0'); twoTo248[0] = '\x01';
        QCOMPARE(Ncbl::rsaWrap(twoTo248).toHex(), QByteArray("2383728d8a577bb96baadf19009e3ad08688cbf04a74aa45ffb8889c2da30560"));
        QByteArray sample(32, '\0'); for (int i = 0; i < 32; ++i) sample[i] = char(i);
        QCOMPARE(Ncbl::rsaWrap(sample).toHex(), QByteArray("dda20437ce173c34273cb03bffb85db8f3ce53bc2f1334a752303d26890094af"));
    }

    void containerRoundTrip()
    {
        const QByteArray meta = R"({"MUSIC_U":"fake","WNMCID":"abcdef.1.01.0"})", body = QByteArrayLiteral("listening record payload ").repeated(400);
        const Ncbl::Detail::ContainerInput in{QByteArray::fromHex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f"),
                                              QByteArray::fromHex("00112233445546778899aabbccddeeff"), 0x4321};
        const QByteArray c = Ncbl::Detail::container(meta, body, in);
        const int metaOffset = verifyHeader(c, meta, in.uuid, Ncbl::rsaWrap(in.keyA), in.sequence, in.sequence);
        QVERIFY(metaOffset > 0);
        const QList<Frame> frames = readFrames(c, metaOffset);
        QVERIFY(frames.size() == 1 && frames.first().sequence == quint32(in.sequence)
                && decryptAndDecompress(frames, in.keyA, le<quint32>(in.uuid, 12) >> 2, in.uuid.left(12), body.size()) == body);
    }

    void containerFramesLargeBody()
    {
        const QByteArray meta = R"({"os":"pc"})";
        QByteArray body(2 * 0x8000 + 777, Qt::Uninitialized);
        QRandomGenerator random(0x5EED1234u); for (char &b : body) b = char(random.generate() & 0xFF);
        const Ncbl::Detail::ContainerInput in{QByteArray(32, 'A'), QByteArray::fromHex("00112233445546778899aabbccddeeff"), 0xFFFF};
        const QByteArray c = Ncbl::Detail::container(meta, body, in);
        const int metaOffset = le<quint16>(c, 8); const QList<Frame> frames = readFrames(c, metaOffset);
        QCOMPARE(frames.size(), 3);
        for (int i = 0; i < int(frames.size()) - 1; ++i) QVERIFY(int(frames.at(i).length) == 0x8000 && frames.at(i).sequence == 0xFFFFu + quint32(i));
        QVERIFY(frames.last().length > 0 && frames.last().length <= 0x8000 && frames.last().sequence == 0xFFFFu + quint32(frames.size() - 1)
                && verifyHeader(c, meta, in.uuid, Ncbl::rsaWrap(in.keyA), 0xFFFFu, 0xFFFFu + quint32(frames.size() - 1)) == metaOffset
                && decryptAndDecompress(frames, in.keyA, le<quint32>(in.uuid, 12) >> 2, in.uuid.left(12), body.size()) == body);
    }

    void containerEmptyBody()
    {
        const QByteArray meta = R"({"os":"pc"})";
        const Ncbl::Detail::ContainerInput in{QByteArray(32, 'A'), QByteArray::fromHex("00112233445546778899aabbccddeeff"), 0x0102};
        const QByteArray c = Ncbl::Detail::container(meta, {}, in);
        const int metaOffset = verifyHeader(c, meta, in.uuid, Ncbl::rsaWrap(in.keyA), 0x0102, 0x0102);
        QVERIFY(metaOffset > 0);
        const QList<Frame> frames = readFrames(c, metaOffset);
        QVERIFY(frames.size() == 1 && frames.first().length == 0 && frames.first().cipher.isEmpty()
                && frames.first().sequence == quint32(0x0102) && int(c.size()) - metaOffset == 6);
    }

    void encryptRandomContainer()
    {
        const QByteArray meta = R"({"os":"pc","appver":"3.1.37.205354"})", body = QByteArrayLiteral("record").repeated(100),
                         c = Ncbl::encrypt(meta, body), uuid = c.mid(10, 16), keyB = c.mid(26, 32), other = Ncbl::encrypt(meta, body);
        QVERIFY((quint8(uuid.at(6)) & 0xF0) == 0x40 && (quint8(uuid.at(8)) & 0xC0) == 0x80
                && verifyHeader(c, meta, uuid, keyB, le<quint32>(c, 58), le<quint32>(c, 62)) > 0 && le<quint32>(c, 58) == le<quint32>(c, 62)
                && (other.mid(10, 16) != uuid || other.mid(26, 32) != keyB));
    }

    void multipartShape()
    {
        const QByteArray payload = QByteArrayLiteral("\x00\x01") + "fake-encrypted-payload";
        const Ncbl::Bytes bytes = Ncbl::multipart(payload);
        const auto match = QRegularExpression("^op_(\\d{5})_0_(\\d+)$").match(bytes.fileName); bool ok = false;
        QVERIFY(QRegularExpression("^[0-9a-f]{32}$").match(bytes.boundary).hasMatch() && match.hasMatch());
        const int number = match.captured(1).toInt(); const qulonglong suffix = match.captured(2).toULongLong(&ok);
        const QByteArray b = bytes.boundary.toLatin1();
        QVERIFY(number >= 10000 && number <= 99999 && ok && suffix <= 0xFFFFFFFFull
                && bytes.body == "--" + b + "\r\nContent-Disposition: form-data; name=\"file\"; filename=\"" +
                    bytes.fileName.toLatin1() + "\"\r\nContent-Type: multipart/form-data\r\n\r\n" + payload + "\r\n--" + b + "--\r\n");
    }

    void contextShape()
    {
        const Ncbl::Context ctx = Ncbl::context({{"MUSIC_U", "fake-music-u"}, {"__csrf", "fake-csrf"}, {"NMTID", "fake-nmtid"}});
        QVERIFY(QRegularExpression("^[0-9a-f]{6}\\.\\d+\\.01\\.0$").match(ctx.cid).hasMatch());
        QCOMPARE(ctx.cookie, QStringLiteral(
            "JSESSIONID-WYYY=; MUSIC_U=fake-music-u; NMTID=fake-nmtid; WEVNSM=1.0.0; WNMCID=%1; __csrf=fake-csrf; "
            "__remember_me=true; _iuqxldmzr_=33; _ntes_nnid=,; _ntes_nuid=; appver=3.1.37.205354; channel=netease; "
            "clientSign=; deviceId=; mode=; ntes_kaola_ad=1; os=pc; osver=Microsoft-Windows-10-Professional-build-19045-64bit").arg(ctx.cid));
        const QJsonObject expectedMeta{
            {"JSESSIONID-WYYY", ""}, {"MUSIC_U", "fake-music-u"}, {"NMTID", "fake-nmtid"}, {"WEVNSM", "1.0.0"}, {"WNMCID", ctx.cid},
            {"__csrf", "fake-csrf"}, {"_iuqxldmzr_", "33"}, {"_ntes_nnid", ","}, {"_ntes_nuid", ""}, {"appver", "3.1.37.205354"},
            {"channel", "netease"}, {"clientSign", ""}, {"deviceId", ""}, {"mode", ""}, {"ntes_kaola_ad", "1"},
            {"os", "pc"}, {"osver", "Microsoft-Windows-10-Professional-build-19045-64bit"},
        };
        QVERIFY(QJsonDocument::fromJson(ctx.meta).object() == expectedMeta && ctx.meta == QJsonDocument(expectedMeta).toJson(QJsonDocument::Compact)
                && !expectedMeta.contains("__remember_me") && qAbs(ctx.cid.section(u'.', 1, 1).toLongLong() - QDateTime::currentMSecsSinceEpoch()) < 5000);
    }

    void contextCidStable()
    {
        const Ncbl::Context a = Ncbl::context({{"MUSIC_U", "fake-music-u"}}), b = Ncbl::context({{"MUSIC_U", "fake-music-u"}});
        QVERIFY(a.cid == b.cid && b.cookie == a.cookie && a.cookie.contains("WNMCID=" + a.cid)
                && QJsonDocument::fromJson(a.meta).object().value("WNMCID").toString() == a.cid);
    }

    void recordsShape()
    {
        const QByteArray a = QByteArrayLiteral("_plv\x01{}"), b = QByteArrayLiteral("_pld\x01[]");
        QCOMPARE(Ncbl::records({{1700000000123, a}, {1700000000456, b}}),
                 QByteArrayLiteral("1700000000123\x01") + a + QByteArrayLiteral("1700000000456\x01") + b);
    }

    void plvAndPldFields()
    {
        const Ncbl::Song song{1234567890123.0, "unused name", "unused artist", 320000, "exhigh", 8, 245, "id-from-playlist", "track", "list"};
        const Ncbl::Context ctx;
        QJsonObject base{
            {"mode", "circulation"}, {"download", 0}, {"alg", ""}, {"status", "front"}, {"id", "1234567890123"}, {"bitrate", 320000},
            {"type", "song"}, {"is_listentogether", 0}, {"source", "list"}, {"is_heart", 0}, {"resource_ratio", ""}, {"resource_time", 245},
            {"musiceffect_id", ""}, {"app_mode", 2}, {"bitrate_level", "exhigh"}, {"vipType", ""}, {"fee", 8}, {"file", 4}, {"rightSource", 0},
            {"sourceId", "id-from-playlist"}, {"sourcetype", "track"}, {"libra_abt", ""}, {"channel", "netease"}, {"curStartChannel", ""},
        };
        QCOMPARE(Ncbl::plv(song, ctx), base);
        for (auto &[k, v] : std::initializer_list<std::pair<QStringView, QJsonValue>>{
                 {u"musiceffect_id", "1001"}, {u"app_mode", 1}, {u"time", 180}, {u"realtime", 180},
                 {u"lyriceffect", "default"}, {u"displayMode", "classic"}, {u"end", "interrupt"}}) base[k] = v;
        QCOMPARE(Ncbl::pld(song, ctx, 180), base);
    }
};

QTEST_MAIN(NcblTest)
#include "ncbl_test.moc"
