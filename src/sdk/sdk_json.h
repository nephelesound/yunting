#pragma once
// Qt JSON 之上的小型 typed reader。SDK 的所有字段读取都经过这里：
// - 缺失的字段返回给定的默认值；
// - 类型不符、必需字段缺失或自定义校验失败时，记录第一个错误与 JSON path；
// - 不做 QVariantMap 转换，调用方拿到的是明确的 QString / qint64 / QList 等类型。
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <QStringList>

namespace ncm::sdk {

// 从 [{"name": "..."}] 数组取出非空名称；SDK 的曲目/节目共用的一个实现。
QStringList objectNameList(const QJsonArray &objects);
qint64 numericId(const QJsonObject &object, const char *key);
QString optionalString(const QJsonObject &object, const char *key);
QJsonObject decodeJsonObject(const QString &encoded);

inline QString fieldPath(const QString &objectPath, const char *key)
{
    return objectPath.isEmpty() ? QString::fromLatin1(key)
                                : objectPath + QLatin1Char('.') + QLatin1String(key);
}

inline QString indexedPath(const QString &arrayPath, qsizetype index)
{
    return arrayPath + QLatin1Char('[') + QString::number(index) + QLatin1Char(']');
}

class JsonReader {
public:
    explicit JsonReader(const QJsonObject &object, QString path = {});

    bool has(const char *key) const;
    QString string(const char *key, QString fallback = {});
    double number(const char *key, double fallback = 0.0);
    qint64 integer(const char *key, qint64 fallback = 0);
    bool boolean(const char *key, bool fallback = false);
    // 接口里 sq/hr 既可能是 bool 也可能是对象：按 Python 真值语义判断（null/false/0 算没有）
    bool truthy(const char *key) const;
    QJsonArray array(const char *key);
    QJsonObject object(const char *key);
    QStringList stringList(const char *key);

    bool ok() const { return m_error.isEmpty(); }
    QString error() const { return m_error; }
    QString errorPath() const { return m_errorPath.isEmpty() ? m_path : m_errorPath; }
    QString path() const { return m_path; }
    // 解析器自己的业务校验：例如 id<=0 时调用 fail("songId must be positive")。
    void fail(QString message, QString path = {});

private:
    QJsonObject m_object;
    QString m_path;
    QString m_error;
    QString m_errorPath;
    QString childPath(const char *key) const;
    void typeError(const char *key, const char *expected);
};

} // namespace ncm::sdk
