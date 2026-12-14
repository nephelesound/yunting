#include "sdk/sdk_json.h"

#include <QJsonDocument>

namespace ncm::sdk {
namespace {
template <typename T, typename Pred, typename Conv>
T readTyped(JsonReader *self, const QJsonObject &obj, const char *key, const char *expected, T fallback, Pred &&pred, Conv &&conv)
{
    const QJsonValue v = obj.value(QLatin1String(key));
    if (v.isUndefined() || v.isNull()) return fallback;
    if (!pred(v)) { const QString p = fieldPath(self->path(), key); self->fail(p + QStringLiteral(": expected ") + QLatin1String(expected), p); return fallback; }
    return conv(v);
}
} // namespace

qint64 numericId(const QJsonObject &object, const char *key)
{
    const QJsonValue v = object.value(QLatin1String(key));
    if (v.isDouble()) return static_cast<qint64>(v.toDouble());
    if (v.isString()) { bool ok = false; const qint64 id = v.toString().toLongLong(&ok); return ok ? id : 0; }
    return 0;
}
QString optionalString(const QJsonObject &object, const char *key) { const QJsonValue v = object.value(QLatin1String(key)); return v.isString() ? v.toString() : QString(); }
QJsonObject decodeJsonObject(const QString &encoded)
{
    if (encoded.isEmpty()) return {};
    const QJsonDocument doc = QJsonDocument::fromJson(encoded.toUtf8());
    return doc.isObject() ? doc.object() : QJsonObject{};
}
QStringList objectNameList(const QJsonArray &objects)
{
    QStringList names; names.reserve(objects.size());
    for (const QJsonValue &v : objects) if (const QString n = v.toObject().value(QStringLiteral("name")).toString(); !n.isEmpty()) names.append(n);
    return names;
}

JsonReader::JsonReader(const QJsonObject &object, QString path) : m_object(object), m_path(std::move(path)) {}
QString JsonReader::childPath(const char *key) const { return m_path.isEmpty() ? QString::fromLatin1(key) : m_path + QLatin1Char('.') + QString::fromLatin1(key); }
void JsonReader::fail(QString message, QString path) { if (m_error.isEmpty()) { m_error = std::move(message); m_errorPath = path.isEmpty() ? m_path : std::move(path); } }
void JsonReader::typeError(const char *key, const char *expected) { const QString p = childPath(key); fail(p + QStringLiteral(": expected ") + QLatin1String(expected), p); }
bool JsonReader::has(const char *key) const { return m_object.contains(QLatin1String(key)); }
QString JsonReader::string(const char *key, QString fallback) { return readTyped(this, m_object, key, "string", std::move(fallback), [](const QJsonValue &v) { return v.isString(); }, [](const QJsonValue &v) { return v.toString(); }); }
double JsonReader::number(const char *key, double fallback) { return readTyped(this, m_object, key, "number", fallback, [](const QJsonValue &v) { return v.isDouble(); }, [](const QJsonValue &v) { return v.toDouble(); }); }
qint64 JsonReader::integer(const char *key, qint64 fallback) { return static_cast<qint64>(number(key, static_cast<double>(fallback))); }
bool JsonReader::boolean(const char *key, bool fallback) { return readTyped(this, m_object, key, "boolean", fallback, [](const QJsonValue &v) { return v.isBool(); }, [](const QJsonValue &v) { return v.toBool(); }); }
bool JsonReader::truthy(const char *key) const { const QJsonValue v = m_object.value(QLatin1String(key)); return v.isBool() ? v.toBool() : v.isDouble() ? v.toDouble() != 0 : (!v.isNull() && !v.isUndefined()); }
QJsonArray JsonReader::array(const char *key) { return readTyped(this, m_object, key, "array", QJsonArray{}, [](const QJsonValue &v) { return v.isArray(); }, [](const QJsonValue &v) { return v.toArray(); }); }
QJsonObject JsonReader::object(const char *key) { return readTyped(this, m_object, key, "object", QJsonObject{}, [](const QJsonValue &v) { return v.isObject(); }, [](const QJsonValue &v) { return v.toObject(); }); }
QStringList JsonReader::stringList(const char *key)
{
    const QJsonArray values = array(key); QStringList out; out.reserve(values.size());
    for (qsizetype i = 0; i < values.size(); ++i) {
        if (!values.at(i).isString()) { const QString p = indexedPath(childPath(key), i); fail(p + QStringLiteral(": expected string"), p); return out; }
        out.append(values.at(i).toString());
    }
    return out;
}

} // namespace ncm::sdk
