#pragma once

#include "ratesdata.h"
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPointer>
#include <QObject>
#include <functional>

class RatesClient final : public QObject
{
public:
    explicit RatesClient(QObject *parent = nullptr, const QUrl &endpoint = QUrl(),
                         const QString &cacheFile = QString());
    std::function<void(const RateTable &, bool, bool)> onRatesReady;
    std::function<void(const QString &)> onRequestFailed;
    std::function<void(const QString &)> onLogLine;
    void requestRates(bool forceNetwork = false);
    bool loadCache(RateTable *table, QString *error, bool allowStale = false) const;
    QString cachePath() const;
    static qint64 maxAgeSeconds();
private:
    void fail(const QString &message);
    void saveCache(const RateTable &table);
    QNetworkAccessManager m_manager;
    QPointer<QNetworkReply> m_pending;
    QUrl m_endpoint;
    QString m_cacheFile;
    quint64 m_requestId = 0;
};
