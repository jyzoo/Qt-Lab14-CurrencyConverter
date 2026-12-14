#include "exchangeio.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSaveFile>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <QElapsedTimer>
#include <cmath>

namespace {
void setStats(IoStats *stats, qint64 bytes, qint64 elapsed, int count, int skipped = 0)
{
    if (!stats) return;
    stats->bytes = bytes;
    stats->microseconds = elapsed / 1000;
    stats->records = count;
    stats->skipped = skipped;
}
bool writeBytes(const QString &path, const QByteArray &bytes, QString *error)
{
    const QFileInfo info(path);
    if (!QDir().mkpath(info.absolutePath())) {
        if (error) *error = QStringLiteral("Не удалось создать каталог: %1").arg(info.absolutePath());
        return false;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        if (error) *error = file.errorString();
        return false;
    }
    return true;
}
bool readBytes(const QString &path, QByteArray *bytes, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) *error = QStringLiteral("Не удалось открыть «%1»: %2").arg(path, file.errorString());
        return false;
    }
    *bytes = file.readAll();
    if (file.error() != QFileDevice::NoError) {
        if (error) *error = QStringLiteral("Ошибка чтения «%1»: %2").arg(path, file.errorString());
        return false;
    }
    return true;
}
bool validRecord(const ConversionRecord &r)
{
    return !r.id.trimmed().isEmpty() && r.timestamp.isValid()
        && r.from.size() == 3 && r.to.size() == 3
        && std::isfinite(r.amount) && r.amount >= 0.0
        && std::isfinite(r.rate) && r.rate > 0.0
        && std::isfinite(r.result) && r.result >= 0.0;
}
QString csvEscape(const QString &value)
{
    QString out = value;
    out.replace(QStringLiteral("\""), QStringLiteral("\"\""));
    return QStringLiteral("\"") + out + QStringLiteral("\"");
}
bool parseCsvLine(const QString &line, QStringList *fields)
{
    fields->clear();
    QString field;
    bool quoted = false;
    for (qsizetype i = 0; i < line.size(); ++i) {
        const QChar ch = line.at(i);
        if (quoted) {
            if (ch == QLatin1Char('"')) {
                if (i + 1 < line.size() && line.at(i + 1) == QLatin1Char('"')) {
                    field += QLatin1Char('"'); ++i;
                } else quoted = false;
            } else field += ch;
        } else if (ch == QLatin1Char(',')) {
            fields->append(field); field.clear();
        } else if (ch == QLatin1Char('"') && field.isEmpty()) quoted = true;
        else field += ch;
    }
    if (quoted) return false;
    fields->append(field);
    return true;
}
}

namespace ExchangeIO {
QJsonObject toJson(const ConversionRecord &r)
{
    return {{QStringLiteral("id"), r.id},
            {QStringLiteral("timestamp"), r.timestamp.toUTC().toString(Qt::ISODateWithMs)},
            {QStringLiteral("from"), r.from}, {QStringLiteral("to"), r.to},
            {QStringLiteral("amount"), r.amount}, {QStringLiteral("rate"), r.rate},
            {QStringLiteral("result"), r.result}};
}

bool parseRecord(const QJsonObject &o, ConversionRecord *r)
{
    const auto number = [&o](const QString &key, double *value) {
        const QJsonValue v = o.value(key);
        if (!v.isDouble()) return false;
        *value = v.toDouble();
        return std::isfinite(*value);
    };
    if (!o.value(QStringLiteral("id")).isString()
        || !o.value(QStringLiteral("timestamp")).isString()
        || !o.value(QStringLiteral("from")).isString()
        || !o.value(QStringLiteral("to")).isString()) return false;
    ConversionRecord item;
    item.id = o.value(QStringLiteral("id")).toString();
    item.timestamp = QDateTime::fromString(o.value(QStringLiteral("timestamp")).toString(), Qt::ISODateWithMs);
    if (!item.timestamp.isValid())
        item.timestamp = QDateTime::fromString(o.value(QStringLiteral("timestamp")).toString(), Qt::ISODate);
    item.from = o.value(QStringLiteral("from")).toString().toUpper();
    item.to = o.value(QStringLiteral("to")).toString().toUpper();
    if (!number(QStringLiteral("amount"), &item.amount)
        || !number(QStringLiteral("rate"), &item.rate)
        || !number(QStringLiteral("result"), &item.result) || !validRecord(item)) return false;
    if (r) *r = item;
    return true;
}

QString stableRecordId(const ConversionRecord &r)
{
    const QByteArray data = r.timestamp.toUTC().toString(Qt::ISODateWithMs).toUtf8() + '\n'
        + r.from.toUtf8() + '\n' + r.to.toUtf8() + '\n'
        + QByteArray::number(r.amount, 'g', 17) + '\n'
        + QByteArray::number(r.rate, 'g', 17) + '\n'
        + QByteArray::number(r.result, 'g', 17);
    return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

bool saveJson(const QList<ConversionRecord> &records, const QString &path, IoStats *stats, QString *error)
{
    QElapsedTimer timer; timer.start();
    QJsonArray array;
    for (const auto &record : records) {
        if (!validRecord(record)) { if (error) *error = QStringLiteral("Журнал содержит некорректную запись."); return false; }
        array.append(toJson(record));
    }
    const QByteArray bytes = QJsonDocument(QJsonObject{{QStringLiteral("formatVersion"), 1},
                                                       {QStringLiteral("records"), array}}).toJson(QJsonDocument::Indented);
    if (!writeBytes(path, bytes, error)) return false;
    setStats(stats, bytes.size(), timer.nsecsElapsed(), records.size());
    return true;
}

bool loadJson(const QString &path, QList<ConversionRecord> *records, IoStats *stats, QString *error)
{
    QElapsedTimer timer; timer.start();
    QByteArray bytes;
    if (!readBytes(path, &bytes, error)) return false;
    QJsonParseError parse{};
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &parse);
    if (parse.error != QJsonParseError::NoError || !doc.isObject()) {
        if (error) *error = QStringLiteral("Некорректный JSON: %1").arg(parse.errorString());
        return false;
    }
    const QJsonObject root = doc.object();
    if (root.value(QStringLiteral("formatVersion")).toInt(-1) != 1 || !root.value(QStringLiteral("records")).isArray()) {
        if (error) *error = QStringLiteral("Неизвестная версия JSON или отсутствует массив records.");
        return false;
    }
    QList<ConversionRecord> loaded;
    int skipped = 0;
    for (const QJsonValue &value : root.value(QStringLiteral("records")).toArray()) {
        ConversionRecord item;
        if (value.isObject() && parseRecord(value.toObject(), &item)) loaded.append(item);
        else ++skipped;
    }
    *records = loaded;
    setStats(stats, bytes.size(), timer.nsecsElapsed(), loaded.size(), skipped);
    return true;
}

bool saveXml(const QList<ConversionRecord> &records, const QString &path, IoStats *stats, QString *error)
{
    QElapsedTimer timer; timer.start();
    QByteArray bytes;
    QXmlStreamWriter writer(&bytes);
    writer.setAutoFormatting(true);
    writer.writeStartDocument(); writer.writeStartElement(QStringLiteral("conversions"));
    writer.writeAttribute(QStringLiteral("formatVersion"), QStringLiteral("1"));
    for (const auto &r : records) {
        if (!validRecord(r)) { if (error) *error = QStringLiteral("Журнал содержит некорректную запись."); return false; }
        writer.writeStartElement(QStringLiteral("conversion"));
        writer.writeAttribute(QStringLiteral("id"), r.id);
        writer.writeTextElement(QStringLiteral("timestamp"), r.timestamp.toUTC().toString(Qt::ISODateWithMs));
        writer.writeTextElement(QStringLiteral("from"), r.from);
        writer.writeTextElement(QStringLiteral("to"), r.to);
        writer.writeTextElement(QStringLiteral("amount"), QString::number(r.amount, 'g', 17));
        writer.writeTextElement(QStringLiteral("rate"), QString::number(r.rate, 'g', 17));
        writer.writeTextElement(QStringLiteral("result"), QString::number(r.result, 'g', 17));
        writer.writeEndElement();
    }
    writer.writeEndElement(); writer.writeEndDocument();
    if (writer.hasError() || !writeBytes(path, bytes, error)) return false;
    setStats(stats, bytes.size(), timer.nsecsElapsed(), records.size());
    return true;
}

bool loadXml(const QString &path, QList<ConversionRecord> *records, IoStats *stats, QString *error)
{
    QElapsedTimer timer; timer.start();
    QByteArray bytes;
    if (!readBytes(path, &bytes, error)) return false;
    QXmlStreamReader reader(bytes);
    QList<ConversionRecord> loaded;
    int skipped = 0;
    bool rootSeen = false;
    while (!reader.atEnd()) {
        reader.readNext();
        if (reader.isStartElement() && !rootSeen) {
            rootSeen = true;
            if (reader.name() != QStringLiteral("conversions")
                || reader.attributes().value(QStringLiteral("formatVersion")) != QStringLiteral("1")) {
                if (error) *error = QStringLiteral("Неизвестная структура или версия XML.");
                return false;
            }
        } else if (reader.isStartElement() && reader.name() == QStringLiteral("conversion")) {
            QJsonObject object;
            object.insert(QStringLiteral("id"), reader.attributes().value(QStringLiteral("id")).toString());
            while (reader.readNextStartElement()) {
                const QString name = reader.name().toString();
                object.insert(name, reader.readElementText());
            }
            for (const QString &key : {QStringLiteral("amount"), QStringLiteral("rate"), QStringLiteral("result")}) {
                bool ok = false; const double value = object.value(key).toString().toDouble(&ok);
                if (ok) object.insert(key, value);
            }
            ConversionRecord item;
            if (parseRecord(object, &item)) loaded.append(item); else ++skipped;
        }
    }
    if (reader.hasError() || !rootSeen) {
        if (error) *error = QStringLiteral("XML повреждён: %1").arg(reader.errorString());
        return false;
    }
    *records = loaded;
    setStats(stats, bytes.size(), timer.nsecsElapsed(), loaded.size(), skipped);
    return true;
}

bool saveCsv(const QList<ConversionRecord> &records, const QString &path, IoStats *stats, QString *error)
{
    QElapsedTimer timer; timer.start();
    QStringList lines{QStringLiteral("id,timestamp,from,to,amount,rate,result")};
    for (const auto &r : records) {
        if (!validRecord(r)) { if (error) *error = QStringLiteral("Журнал содержит некорректную запись."); return false; }
        lines << QStringList{csvEscape(r.id), csvEscape(r.timestamp.toUTC().toString(Qt::ISODateWithMs)),
                             csvEscape(r.from), csvEscape(r.to), QString::number(r.amount, 'g', 17),
                             QString::number(r.rate, 'g', 17), QString::number(r.result, 'g', 17)}.join(QLatin1Char(','));
    }
    const QByteArray bytes = (lines.join(QLatin1Char('\n')) + QLatin1Char('\n')).toUtf8();
    if (!writeBytes(path, bytes, error)) return false;
    setStats(stats, bytes.size(), timer.nsecsElapsed(), records.size());
    return true;
}

bool loadCsv(const QString &path, QList<ConversionRecord> *records, IoStats *stats, QString *error)
{
    QElapsedTimer timer; timer.start();
    QByteArray bytes;
    if (!readBytes(path, &bytes, error)) return false;
    const QString text = QString::fromUtf8(bytes);
    const QStringList lines = text.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    if (lines.isEmpty()) { if (error) *error = QStringLiteral("CSV пуст."); return false; }
    QStringList header;
    if (!parseCsvLine(lines.first().trimmed(), &header)
        || header != QStringList{QStringLiteral("id"), QStringLiteral("timestamp"), QStringLiteral("from"),
                                 QStringLiteral("to"), QStringLiteral("amount"), QStringLiteral("rate"), QStringLiteral("result")}) {
        if (error) *error = QStringLiteral("CSV содержит неизвестный или повреждённый заголовок.");
        return false;
    }
    QList<ConversionRecord> loaded;
    int skipped = 0;
    for (qsizetype i = 1; i < lines.size(); ++i) {
        QStringList fields;
        if (!parseCsvLine(lines.at(i).trimmed(), &fields) || fields.size() != 7) { ++skipped; continue; }
        QJsonObject o;
        o.insert(QStringLiteral("id"), fields.at(0)); o.insert(QStringLiteral("timestamp"), fields.at(1));
        o.insert(QStringLiteral("from"), fields.at(2)); o.insert(QStringLiteral("to"), fields.at(3));
        for (int j = 0; j < 3; ++j) {
            bool ok = false; const double value = fields.at(4 + j).toDouble(&ok);
            if (!ok) { ++skipped; goto next_line; }
            o.insert(j == 0 ? QStringLiteral("amount") : j == 1 ? QStringLiteral("rate") : QStringLiteral("result"), value);
        }
        {
            ConversionRecord item;
            if (parseRecord(o, &item)) loaded.append(item); else ++skipped;
        }
        next_line:;
    }
    *records = loaded;
    setStats(stats, bytes.size(), timer.nsecsElapsed(), loaded.size(), skipped);
    return true;
}
}
