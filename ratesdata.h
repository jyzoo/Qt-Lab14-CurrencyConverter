#pragma once

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QStringList>

struct RateTable
{
    QString base;
    QHash<QString, double> rates;
    QDateTime updatedAt;
    QDateTime fetchedAt;
    bool valid = false;

    static RateTable fromApiJson(const QJsonObject &root, QString *error = nullptr);
    static RateTable fromJson(const QJsonObject &object);
    QJsonObject toJson() const;
    QStringList currencies() const;
    qint64 ageSeconds() const;
    bool convert(double amount, const QString &from, const QString &to,
                 double *result, double *usedRate, QString *error = nullptr) const;
};
