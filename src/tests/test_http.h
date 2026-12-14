#pragma once

#include <QByteArray>
#include <QCoreApplication>
#include <QDataStream>
#include <QDeadlineTimer>
#include <QEventLoop>
#include <QFile>
#include <QHostAddress>
#include <QIODevice>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <QUrlQuery>
#include <functional>

namespace ncm::test {

inline bool waitUntil(const std::function<bool()> &done, int timeoutMs = 5000)
{
    QDeadlineTimer deadline(timeoutMs);
    while (!done() && !deadline.hasExpired()) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    return done();
}

inline QByteArray compactJson(const QJsonObject &o) { return QJsonDocument(o).toJson(QJsonDocument::Compact); }
inline QByteArray compactJson(const QJsonArray &a) { return QJsonDocument(a).toJson(QJsonDocument::Compact); }

inline QByteArray silentWav(int seconds, int rate = 8000)
{
    const QByteArray pcm(rate * seconds, '\x80');
    QByteArray out; QDataStream s(&out, QIODevice::WriteOnly); s.setByteOrder(QDataStream::LittleEndian);
    s.writeRawData("RIFF", 4); s << quint32(36 + pcm.size()); s.writeRawData("WAVEfmt ", 8);
    s << quint32(16) << quint16(1) << quint16(1) << quint32(rate) << quint32(rate) << quint16(1) << quint16(8);
    s.writeRawData("data", 4); s << quint32(pcm.size()); s.writeRawData(pcm.constData(), pcm.size());
    return out;
}

inline bool writeSilentWav(const QString &path, int seconds, int rate = 8000)
{
    const QByteArray wav = silentWav(seconds, rate);
    QFile file(path); return file.open(QIODevice::WriteOnly) && file.write(wav) == wav.size();
}

struct HttpRequest {
    QByteArray method, path, query, body, headers;
    QByteArray header(const QByteArray &name) const
    {
        const QByteArray prefix = name.toLower() + ':';
        for (const QByteArray &line : headers.split('\n')) if (line.toLower().startsWith(prefix)) return line.mid(prefix.size()).trimmed();
        return {};
    }
    QUrlQuery form() const { return QUrlQuery(QString::fromUtf8(body)); }
    QUrlQuery urlQuery() const { return QUrlQuery(QString::fromLatin1(query)); }
};

class FakeHttpServer : public QTcpServer {
public:
    using Request = HttpRequest;
    using Responder = std::function<void(int status, const QByteArray &body)>;
    std::function<void(const HttpRequest &, const Responder &)> handler;
    std::function<void(const HttpRequest &, QTcpSocket *)> socketHandler;
    QList<HttpRequest> requests;

    explicit FakeHttpServer(QObject *parent = nullptr) : QTcpServer(parent)
    {
        connect(this, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *sock = nextPendingConnection()) {
                auto *buffer = new QByteArray;
                connect(sock, &QTcpSocket::readyRead, this, [this, sock, buffer] {
                    buffer->append(sock->readAll());
                    const qsizetype headerEnd = buffer->indexOf("\r\n\r\n");
                    if (headerEnd < 0) return;
                    HttpRequest req; req.headers = buffer->left(headerEnd);
                    const int len = req.header("content-length").toInt();
                    if (buffer->size() < headerEnd + 4 + len) return;
                    const QList<QByteArray> parts = req.headers.left(req.headers.indexOf('\n')).trimmed().split(' ');
                    req.method = parts.value(0);
                    const QByteArray target = parts.value(1); const qsizetype q = target.indexOf('?');
                    req.path = q < 0 ? target : target.left(q); req.query = q < 0 ? QByteArray() : target.mid(q + 1);
                    req.body = buffer->mid(headerEnd + 4, len); buffer->clear(); requests.append(req);
                    if (socketHandler) return socketHandler(req, sock);
                    QPointer<QTcpSocket> g(sock);
                    const Responder respond = [g](int status, const QByteArray &body) { if (g) sendResponse(g.data(), status, body); };
                    if (handler) handler(req, respond); else respond(200, "{\"code\":200}");
                });
                connect(sock, &QTcpSocket::disconnected, sock, &QTcpSocket::deleteLater);
                connect(sock, &QTcpSocket::disconnected, this, [buffer] { delete buffer; });
            }
        });
    }

    QString baseUrl() const { return QStringLiteral("http://127.0.0.1:%1/").arg(serverPort()); }
    QString originUrl() const { return QStringLiteral("http://127.0.0.1:%1").arg(serverPort()); }
    static void sendResponse(QTcpSocket *sock, int status, const QByteArray &body,
                             const QByteArray &contentType = "application/json", const QByteArray &extraHeaders = {})
    {
        if (!sock) return;
        if (status > 0) {
            sock->write("HTTP/1.1 " + QByteArray::number(status) + " x\r\nContent-Type: " + contentType
                        + "\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\nConnection: close\r\n" + extraHeaders + "\r\n" + body);
            sock->flush();
        }
        sock->disconnectFromHost();
    }
};

template <typename ResultT>
inline void checkParseError(const ResultT &res, const QString &endpoint, const QString &path, const QString &needle = {})
{
    QVERIFY(!res.ok()); QCOMPARE(res.error.kind, decltype(res.error.kind)::Parse);
    if (!endpoint.isEmpty()) QCOMPARE(res.error.endpoint, endpoint);
    QCOMPARE(res.error.path, path);
    if (!needle.isEmpty()) QVERIFY(res.error.message.contains(needle));
}

template <typename Fn>
inline void expectParseError(Fn fn, const QJsonObject &doc, const QString &endpoint, const QString &path, const QString &needle = {})
{
    checkParseError(fn(doc), endpoint, path, needle);
}

} // namespace ncm::test
