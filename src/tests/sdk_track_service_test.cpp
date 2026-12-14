// One implementation of the song-detail fetch: batching, one callback, and the
// failure of any batch failing the whole result. Local TCP server only.
#include "sdk/track_service.h"
#include "test_http.h"

#include "ncmclient.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QTest>
#include <QUrlQuery>

#include <algorithm>
#include <optional>
#include <utility>

using namespace ncm::sdk;
using namespace ncm::test;

class SdkTrackServiceTest : public QObject {
    Q_OBJECT

    static void setupServer(FakeHttpServer &api, QList<QJsonArray> &batches, int failBatch = -1)
    {
        api.handler = [&api, &batches, failBatch](const HttpRequest &req, const FakeHttpServer::Responder &respond) {
            const QJsonArray ids = QJsonDocument::fromJson(
                req.urlQuery().queryItemValue(QStringLiteral("c")).toUtf8()).array();
            batches.append(ids);
            if (api.requests.size() - 1 == failBatch) {
                respond(200, "{\"code\":500,\"message\":\"boom\"}");
                return;
            }
            QJsonArray songs;
            for (const QJsonValue &value : ids) {
                const qint64 id = static_cast<qint64>(value.toObject().value(QStringLiteral("id")).toDouble());
                songs.append(QJsonObject{
                    {"id", static_cast<double>(id)},
                    {"name", QStringLiteral("song-%1").arg(id)},
                    {"dt", 1000.0},
                    {"ar", QJsonArray{}},
                    {"al", QJsonObject{}},
                });
            }
            respond(200, compactJson(QJsonObject{{"code", 200}, {"songs", songs}}));
        };
    }

    static QList<qint64> ids(int count)
    {
        QList<qint64> out;
        out.reserve(count);
        for (int i = 0; i < count; ++i)
            out.append(1000 + i);
        return out;
    }

private slots:
    void moreThan250IdsUseSeveralRequestsAndOneCallback()
    {
        FakeHttpServer api; QList<QJsonArray> batches; setupServer(api, batches);
        QVERIFY(api.listen(QHostAddress::LocalHost));
        NcmClient client(nullptr, false); client.setApiBase(api.baseUrl());
        int callbacks = 0; std::optional<Result<QList<Track>>> result;
        fetchSongDetails(client, ids(300), false, nullptr, [&](Result<QList<Track>> v) { ++callbacks; result = std::move(v); });
        QVERIFY(waitUntil([&] { return result.has_value(); }, 3000) && callbacks == 1 && api.requests.size() == 2);
        QList<int> sizes;
        for (const QJsonArray &batch : std::as_const(batches)) sizes.append(int(batch.size()));
        std::sort(sizes.begin(), sizes.end());
        QCOMPARE(sizes, (QList<int>{50, 250}));
        QVERIFY(result->ok() && result->value->size() == 300 && result->value->first().id == 1000 && result->value->last().id == 1299);
    }

    void oneFailingBatchFailsTheWholeResult()
    {
        FakeHttpServer api; QList<QJsonArray> batches; setupServer(api, batches, 1);
        QVERIFY(api.listen(QHostAddress::LocalHost));
        NcmClient client(nullptr, false); client.setApiBase(api.baseUrl());
        int callbacks = 0; std::optional<Result<QList<Track>>> result;
        fetchSongDetails(client, ids(300), false, nullptr, [&](Result<QList<Track>> v) { ++callbacks; result = std::move(v); });
        QVERIFY(waitUntil([&] { return result.has_value(); }, 3000) && callbacks == 1 && api.requests.size() == 2);
        QVERIFY(!result->ok() && result->error.kind == ErrorKind::Api && result->error.code == 500
                && result->error.endpoint == QStringLiteral("api/v3/song/detail"));
    }
};

QTEST_GUILESS_MAIN(SdkTrackServiceTest)
#include "sdk_track_service_test.moc"
