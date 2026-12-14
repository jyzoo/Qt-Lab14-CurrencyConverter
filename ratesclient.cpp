#include "ratesclient.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QNetworkRequest>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimer>

RatesClient::RatesClient(QObject *parent, const QUrl &endpoint, const QString &cacheFile)
    : QObject(parent), m_endpoint(endpoint.isEmpty()
          ? QUrl(QStringLiteral("https://open.er-api.com/v6/latest/USD")) : endpoint),
      m_cacheFile(cacheFile)
{
}

qint64 RatesClient::maxAgeSeconds() { return 3600; }

QString RatesClient::cachePath() const
{
    if (!m_cacheFile.isEmpty()) return m_cacheFile;
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(dir).filePath(QStringLiteral("rates.json"));
}

void RatesClient::requestRates(bool forceNetwork)
{
    ++m_requestId;
    const quint64 requestId = m_requestId;
    if (m_pending) {
        m_pending->setProperty("ratesCancelled", true);
        m_pending->abort();
    }
    if (!forceNetwork) {
        RateTable cached;
        QString error;
        if (loadCache(&cached, &error, false)) {
            if (onLogLine) onLogLine(QStringLiteral("[CACHE] использована свежая таблица курсов"));
            if (onRatesReady) onRatesReady(cached, true, false);
            return;
        }
        if (onLogLine) onLogLine(QStringLiteral("[CACHE] %1; запрашиваем сеть").arg(error));
    }
    QNetworkRequest request(m_endpoint);
    request.setRawHeader("User-Agent", "CurrencyConverter/1.0 (educational project)");
    request.setRawHeader("Accept", "application/json");
    request.setTransferTimeout(15000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    if (onLogLine) onLogLine(QStringLiteral("[HTTP] GET %1").arg(m_endpoint.toString()));
    QNetworkReply *reply = m_manager.get(request);
    m_pending = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, requestId] {
        if (reply->property("ratesCancelled").toBool() || requestId != m_requestId) {
            reply->deleteLater();
            return;
        }
        if (m_pending == reply) m_pending.clear();
        const auto networkError = reply->error();
        const QString networkText = reply->errorString();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray body = reply->readAll();
        reply->deleteLater();
        if (onLogLine) onLogLine(QStringLiteral("[HTTP] код %1, тело %2 байт").arg(status).arg(body.size()));
        if (networkError != QNetworkReply::NoError || status != 200) {
            fail(QStringLiteral("Ошибка получения курсов (HTTP %1): %2").arg(status).arg(networkText));
            return;
        }
        QJsonParseError parse{};
        const QJsonDocument doc = QJsonDocument::fromJson(body, &parse);
        if (parse.error != QJsonParseError::NoError || !doc.isObject()) {
            fail(QStringLiteral("Ответ сервиса не является корректным JSON: %1").arg(parse.errorString()));
            return;
        }
        QString error;
        const RateTable table = RateTable::fromApiJson(doc.object(), &error);
        if (!table.valid) { fail(error); return; }
        saveCache(table);
        if (onRatesReady) onRatesReady(table, false, false);
    });
}

bool RatesClient::loadCache(RateTable *table, QString *error, bool allowStale) const
{
    QFile file(cachePath());
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) *error = QStringLiteral("Кэш курсов отсутствует или недоступен: %1").arg(file.errorString());
        return false;
    }
    QJsonParseError parse{};
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parse);
    if (parse.error != QJsonParseError::NoError || !doc.isObject()) {
        if (error) *error = QStringLiteral("Кэш повреждён: %1").arg(parse.errorString());
        return false;
    }
    const RateTable parsed = RateTable::fromJson(doc.object());
    if (!parsed.valid) {
        if (error) *error = QStringLiteral("Кэш не содержит таблицу поддерживаемой версии.");
        return false;
    }
    const qint64 age = parsed.ageSeconds();
    if (age < 0 || (age > maxAgeSeconds() && !allowStale)) {
        if (error) *error = age < 0 ? QStringLiteral("Некорректное время получения кэша.")
                                   : QStringLiteral("Кэш устарел (%1 с, предел %2 с).")
                                         .arg(age).arg(maxAgeSeconds());
        return false;
    }
    if (table) *table = parsed;
    if (error) error->clear();
    return true;
}

void RatesClient::saveCache(const RateTable &table)
{
    const QString path = cachePath();
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        if (onLogLine) onLogLine(QStringLiteral("[CACHE] не удалось создать каталог кэша"));
        return;
    }
    const QByteArray bytes = QJsonDocument(table.toJson()).toJson(QJsonDocument::Indented);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        if (onLogLine) onLogLine(QStringLiteral("[CACHE] запись не завершена: %1").arg(file.errorString()));
        return;
    }
    if (onLogLine) onLogLine(QStringLiteral("[CACHE] сохранено %1 байт").arg(bytes.size()));
}

void RatesClient::fail(const QString &message)
{
    if (onLogLine) onLogLine(QStringLiteral("[ERROR] %1").arg(message));
    RateTable stale;
    QString staleError;
    if (loadCache(&stale, &staleError, true) && stale.ageSeconds() > maxAgeSeconds()) {
        if (onLogLine) onLogLine(QStringLiteral("[CACHE] показаны устаревшие курсы; возраст %1 ч")
                                     .arg(stale.ageSeconds() / 3600.0, 0, 'f', 1));
        if (onRatesReady) onRatesReady(stale, true, true);
        if (onRequestFailed) onRequestFailed(message + QStringLiteral(" Устаревший кэш показан с предупреждением."));
        return;
    }
    if (onRequestFailed) onRequestFailed(message);
}
