#include "clouduploader.h"
#include "ncmclient.h"
#include "test_http.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryFile>
#include <QTest>
#include <QUrlQuery>

using namespace ncm::test;

namespace {
const char *Check = "/api/cloud/upload/check", *ImportCheck = "/api/cloud/upload/check/v2", *Import = "/api/cloud/user/song/import",
           *Token = "/weapi/nos/token/alloc", *Lbs = "/lbs", *Upload = "/jd-musicrep-privatecloud-audio-public/obj%2F1.mp3",
           *Info = "/api/upload/cloud/info/v2", *Publish = "/weapi/cloud/pub/v2";
QJsonArray songsInForm(const QUrlQuery &f) { return QJsonDocument::fromJson(f.queryItemValue("songs", QUrl::FullyDecoded).toUtf8()).array(); }
} // namespace

class CloudUploadTest : public QObject {
    Q_OBJECT
    static void upload(FakeHttpServer &srv, const QByteArray &audio, QString *err, double *id)
    {
        QTemporaryFile f; QVERIFY(f.open() && f.write(audio) == audio.size() && f.flush());
        NcmClient c(nullptr, false); c.setApiBase(srv.baseUrl());
        CloudUploader u(&c); u.setTestLbs(QUrl(srv.originUrl() + QLatin1String(Lbs)));
        QSignalSpy fin(&u, &CloudUploader::finished), fail(&u, &CloudUploader::failed);
        u.upload(f.fileName()); QTRY_COMPARE_WITH_TIMEOUT(fin.count() + fail.count(), 1, 5000); QVERIFY(!u.busy());
        if (!fail.isEmpty()) *err = fail.first().first().toString(); else *id = fin.first().first().toDouble();
    }

private slots:
    void uploads_data()
    {
        QTest::addColumn<QJsonValue>("resourceId"); QTest::addColumn<int>("publishCode");
        QTest::newRow("numeric-resource-id") << QJsonValue(qint64(123456789012345678)) << 200;
        QTest::newRow("string-resource-id") << QJsonValue(QStringLiteral("resource-id")) << 201;
        QTest::newRow("publish-rejected") << QJsonValue(QStringLiteral("resource-id")) << 523;
    }
    void uploads()
    {
        QFETCH(QJsonValue, resourceId); QFETCH(int, publishCode);
        FakeHttpServer srv; QVERIFY(srv.listen(QHostAddress::LocalHost));
        QByteArray uploadedAudio, uploadToken; QUrlQuery infoForm; int tokens = 0; QStringList paths;
        srv.handler = [&](const HttpRequest &req, const FakeHttpServer::Responder &r) {
            const QString path = QString::fromLatin1(req.path); paths.append(path);
            QJsonObject reply{{"code", 200}};
            if (path == Check) { reply.insert("needUpload", true); reply.insert("songId", "opaque-check-id"); }
            else if (path == Token && ++tokens == 1) reply.insert("result", QJsonObject{{"resourceId", resourceId}, {"objectKey", "unused-key"}, {"token", "unused-token"}});
            else if (path == Token) reply.insert("result", QJsonObject{{"resourceId", "transfer-resource-id"}, {"objectKey", "obj/1.mp3"}, {"token", "audio-token"}});
            else if (path == Lbs) reply = {{"upload", QJsonArray{srv.originUrl()}}};
            else if (path == Upload) { uploadedAudio = req.body; uploadToken = req.header("x-nos-token"); return r(200, {}); }
            else if (path == Info) { infoForm = req.form(); reply.insert("songId", "12345"); }
            else if (path == Publish) reply.insert("code", publishCode);
            else reply.insert("code", 404);
            r(200, compactJson(reply));
        };
        const QByteArray audio(1024, 'a'); QString err; double id = 0;
        upload(srv, audio, &err, &id); if (QTest::currentTestFailed()) return;
        QVERIFY(paths == (QStringList{Check, Token, Token, Lbs, Upload, Info, Publish}) && uploadedAudio == audio && uploadToken == "audio-token"
                && infoForm.queryItemValue("songid") == "opaque-check-id"
                && infoForm.queryItemValue("resourceId") == (resourceId.isString() ? resourceId.toString() : QString::number(resourceId.toInteger())));
        if (publishCode == 523) QVERIFY2(err.contains("523"), qPrintable(err)); else { QVERIFY2(err.isEmpty(), qPrintable(err)); QCOMPARE(id, 12345.0); }
    }
    void imports_data()
    {
        QTest::addColumn<int>("importStatus"); QTest::addColumn<bool>("importConfirmed");
        QTest::newRow("importable") << 0 << true; QTest::newRow("already-in-cloud") << 1 << true;
        QTest::newRow("import-refused") << 2 << false; QTest::newRow("import-unconfirmed") << 0 << false;
    }
    void imports()
    {
        QFETCH(int, importStatus); QFETCH(bool, importConfirmed);
        FakeHttpServer srv; QVERIFY(srv.listen(QHostAddress::LocalHost));
        QUrlQuery importCheckForm, importForm; QStringList paths;
        srv.handler = [&](const HttpRequest &req, const FakeHttpServer::Responder &r) {
            const QString path = QString::fromLatin1(req.path); paths.append(path);
            QJsonObject reply{{"code", 200}};
            if (path == Check) reply.insert("needUpload", false);
            else if (path == ImportCheck) { importCheckForm = req.form(); reply.insert("data", QJsonArray{QJsonObject{{"upload", importStatus}, {"songId", "opaque-import-id"}}}); }
            else if (path == Import) {
                importForm = req.form(); QJsonArray ok;
                if (importConfirmed) ok.append(QJsonObject{{"songId", "opaque-import-id"}, {"song", QJsonObject{{"songId", "67890"}}}});
                reply.insert("data", QJsonObject{{"successSongs", ok}});
            } else reply.insert("code", 404);
            r(200, compactJson(reply));
        };
        const QByteArray audio(1024, 'a'); QString err; double id = 0;
        upload(srv, audio, &err, &id); if (QTest::currentTestFailed()) return;
        const bool refused = importStatus == 2;
        QCOMPARE(paths, (refused ? QStringList{Check, ImportCheck} : QStringList{Check, ImportCheck, Import}));
        const QJsonObject checked = songsInForm(importCheckForm).first().toObject();
        QVERIFY(checked.value("songId").toInt() == -2 && checked.value("fileSize").toInteger() == audio.size());
        if (!refused) { const QJsonArray imp = songsInForm(importForm); QVERIFY(imp.size() == 1 && imp.first().toObject().value("songId") == "opaque-import-id"); }
        if (importConfirmed) { QVERIFY2(err.isEmpty(), qPrintable(err)); QCOMPARE(id, 67890.0); } else QVERIFY(!err.isEmpty());
    }
    void rejectsMissingFileWithoutRequest()
    {
        NcmClient c(nullptr, false); CloudUploader u(&c); QSignalSpy fail(&u, &CloudUploader::failed);
        u.upload(QStringLiteral("/definitely/not/a/file.mp3")); QVERIFY(fail.count() == 1 && !fail.first().first().toString().isEmpty());
    }
    void helperNamesAreStable()
    {
        QVERIFY(CloudUploader::fileSuffix("/tmp/a.FLAC") == "flac" && CloudUploader::songNameFromPath("/tmp/a b.mp3") == "a b"
                && CloudUploader::objectNameFromPath("/tmp/a b.mp3") == "ab" && CloudUploader::contentTypeForPath("/tmp/a.flac") == "audio/flac");
    }
};

QTEST_GUILESS_MAIN(CloudUploadTest)
#include "cloud_upload_test.moc"
