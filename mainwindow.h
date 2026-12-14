#pragma once

#include "exchangeio.h"
#include "ratesclient.h"
#include <QMainWindow>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPlainTextEdit;
class QTableWidget;

class MainWindow final : public QMainWindow
{
public:
    explicit MainWindow(QWidget *parent = nullptr);
private:
    enum Format { Json, Xml, Csv };
    void setupUi();
    void setRates(const RateTable &table, bool fromCache, bool staleWarning = false);
    void refreshRatesInfo(const QString &source, bool stale = false);
    void convert(bool addToJournal = false);
    void useDemo();
    void refreshJournal();
    void saveJournal();
    void loadJournal();
    void doExport(Format format);
    void doImport(Format format);
    void compareFormats();
    void clearJournal();
    void log(const QString &line);
    QString journalPath() const;
    RatesClient m_client;
    RateTable m_rates;
    QList<ConversionRecord> m_records;
    QComboBox *m_from = nullptr;
    QComboBox *m_to = nullptr;
    QDoubleSpinBox *m_amount = nullptr;
    QLabel *m_result = nullptr;
    QLabel *m_ratesInfo = nullptr;
    QLabel *m_status = nullptr;
    QTableWidget *m_ratesTable = nullptr;
    QTableWidget *m_journal = nullptr;
    QTableWidget *m_comparison = nullptr;
    QPlainTextEdit *m_log = nullptr;
};
