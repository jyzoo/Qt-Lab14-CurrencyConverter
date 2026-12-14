#include "ratesdata.h"

#include <QJsonValue>
#include <QTimeZone>
#include <algorithm>
#include <cmath>

RateTable RateTable::fromApiJson(const QJsonObject &root, QString *error)
{
    const auto fail = [error](const QString &message) {
        if (error) *error = message;
        return RateTable{};
    };
    if (root.isEmpty()) return fail(QStringLiteral("Пустой ответ сервиса курсов."));
    const QString result = root.value(QStringLiteral("result")).toString();
    if (!result.isEmpty() && result != QStringLiteral("success"))
        return fail(QStringLiteral("Сервис курсов сообщил об ошибке: %1")
                        .arg(root.value(QStringLiteral("error-type")).toString()));
    const QString base = root.value(QStringLiteral("base_code")).toString().trimmed().toUpper();
    const QJsonObject ratesObject = root.value(QStringLiteral("rates")).toObject();
    if (base.isEmpty() || ratesObject.isEmpty())
        return fail(QStringLiteral("В ответе отсутствует base_code или таблица rates."));
    RateTable table;
    table.base = base;
    for (auto it = ratesObject.begin(); it != ratesObject.end(); ++it) {
        const double value = it.value().toDouble(-1.0);
        if (it.key().size() == 3 && std::isfinite(value) && value > 0.0)
            table.rates.insert(it.key().toUpper(), value);
    }
    table.rates.insert(table.base, 1.0);
    if (table.rates.size() < 2)
        return fail(QStringLiteral("Сервис не вернул пригодных курсов."));
    const qint64 unixTime = qint64(root.value(QStringLiteral("time_last_update_unix")).toDouble());
    table.updatedAt = unixTime > 0 ? QDateTime::fromSecsSinceEpoch(unixTime, QTimeZone::UTC)
                                   : QDateTime::currentDateTimeUtc();
    table.fetchedAt = QDateTime::currentDateTimeUtc();
    table.valid = true;
    if (error) error->clear();
    return table;
}

RateTable RateTable::fromJson(const QJsonObject &object)
{
    RateTable table;
    if (object.value(QStringLiteral("formatVersion")).toInt(-1) != 1) return table;
    table.base = object.value(QStringLiteral("base")).toString().trimmed().toUpper();
    const QJsonObject ratesObject = object.value(QStringLiteral("rates")).toObject();
    for (auto it = ratesObject.begin(); it != ratesObject.end(); ++it) {
        const double value = it.value().toDouble(-1.0);
        if (it.key().size() == 3 && std::isfinite(value) && value > 0.0)
            table.rates.insert(it.key().toUpper(), value);
    }
    table.updatedAt = QDateTime::fromString(object.value(QStringLiteral("updatedAt")).toString(), Qt::ISODate);
    table.fetchedAt = QDateTime::fromString(object.value(QStringLiteral("fetchedAt")).toString(), Qt::ISODate);
    table.valid = !table.base.isEmpty() && table.rates.contains(table.base)
        && table.rates.size() > 1 && table.updatedAt.isValid() && table.fetchedAt.isValid();
    return table;
}

QJsonObject RateTable::toJson() const
{
    QJsonObject rateObject;
    QStringList keys = rates.keys();
    std::sort(keys.begin(), keys.end());
    for (const QString &key : keys) rateObject.insert(key, rates.value(key));
    return {{QStringLiteral("formatVersion"), 1}, {QStringLiteral("base"), base},
            {QStringLiteral("updatedAt"), updatedAt.toUTC().toString(Qt::ISODate)},
            {QStringLiteral("fetchedAt"), fetchedAt.toUTC().toString(Qt::ISODate)},
            {QStringLiteral("rates"), rateObject}};
}

QStringList RateTable::currencies() const
{
    QStringList list = rates.keys();
    std::sort(list.begin(), list.end());
    return list;
}

qint64 RateTable::ageSeconds() const
{
    return fetchedAt.isValid() ? fetchedAt.secsTo(QDateTime::currentDateTimeUtc()) : -1;
}

bool RateTable::convert(double amount, const QString &from, const QString &to,
                        double *result, double *usedRate, QString *error) const
{
    const QString source = from.trimmed().toUpper();
    const QString target = to.trimmed().toUpper();
    if (!valid || !std::isfinite(amount) || amount < 0.0) {
        if (error) *error = QStringLiteral("Нужна корректная таблица курсов и неотрицательная сумма.");
        return false;
    }
    if (!rates.contains(source) || !rates.contains(target)) {
        if (error) *error = QStringLiteral("Для выбранной валюты нет курса.");
        return false;
    }
    const double multiplier = rates.value(target) / rates.value(source);
    const double converted = amount * multiplier;
    if (!std::isfinite(converted)) {
        if (error) *error = QStringLiteral("Результат конвертации выходит за допустимый диапазон.");
        return false;
    }
    if (result) *result = converted;
    if (usedRate) *usedRate = multiplier;
    if (error) error->clear();
    return true;
}
