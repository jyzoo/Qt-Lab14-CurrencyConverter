#pragma once

#include <QDateTime>
#include <QList>
#include <QString>

struct ConversionRecord
{
    QString id;
    QDateTime timestamp;
    QString from;
    QString to;
    double amount = 0.0;
    double rate = 0.0;
    double result = 0.0;
};

struct IoStats
{
    qint64 bytes = 0;
    qint64 microseconds = 0;
    int records = 0;
    int skipped = 0;
};

namespace ExchangeIO {
bool saveJson(const QList<ConversionRecord> &records, const QString &path, IoStats *stats, QString *error);
bool loadJson(const QString &path, QList<ConversionRecord> *records, IoStats *stats, QString *error);
bool saveXml(const QList<ConversionRecord> &records, const QString &path, IoStats *stats, QString *error);
bool loadXml(const QString &path, QList<ConversionRecord> *records, IoStats *stats, QString *error);
bool saveCsv(const QList<ConversionRecord> &records, const QString &path, IoStats *stats, QString *error);
bool loadCsv(const QString &path, QList<ConversionRecord> *records, IoStats *stats, QString *error);
bool parseRecord(const QJsonObject &object, ConversionRecord *record);
QJsonObject toJson(const ConversionRecord &record);
QString stableRecordId(const ConversionRecord &record);
}
