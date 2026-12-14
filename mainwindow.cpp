#include "mainwindow.h"

#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QFileDialog>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QSet>
#include <QDoubleSpinBox>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QWidget>
#include <QSaveFile>
#include <QFile>

namespace {
constexpr int kMaxRecords = 500;
QString fmt(double number, int precision = 2) { return QLocale().toString(number, 'f', precision); }
QString formatName(int f) { return f == 0 ? QStringLiteral("JSON") : f == 1 ? QStringLiteral("XML") : QStringLiteral("CSV"); }
QString suffix(int f) { return f == 0 ? QStringLiteral("json") : f == 1 ? QStringLiteral("xml") : QStringLiteral("csv"); }
}

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent)
{
    setupUi();
    m_client.onLogLine = [this](const QString &line) { log(line); };
    m_client.onRatesReady = [this](const RateTable &table, bool fromCache, bool stale) {
        setRates(table, fromCache, stale);
    };
    m_client.onRequestFailed = [this](const QString &message) {
        m_status->setText(QStringLiteral("Ошибка сети: %1").arg(message));
        log(QStringLiteral("[HTTP] %1").arg(message));
    };
    loadJournal();
    refreshJournal();
    QSettings settings;
    const QString preferred = settings.value(QStringLiteral("baseCurrency"), QStringLiteral("USD")).toString();
    if (m_from->findText(preferred) >= 0) m_from->setCurrentText(preferred);
    m_client.requestRates();
    log(QStringLiteral("[INIT] файлы приложения: %1")
            .arg(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)));
}

void MainWindow::setupUi()
{
    setWindowTitle(QStringLiteral("Конвертер валют — JSON, XML и кэш"));
    resize(1050, 800);
    auto *central = new QWidget(this);
    auto *root = new QVBoxLayout(central);

    auto *buttons = new QHBoxLayout;
    auto *fetch = new QPushButton(QStringLiteral("Обновить курсы"), central);
    auto *cache = new QPushButton(QStringLiteral("Показать кэш"), central);
    auto *demo = new QPushButton(QStringLiteral("Демо без сети"), central);
    auto *compare = new QPushButton(QStringLiteral("Сравнить форматы"), central);
    buttons->addWidget(fetch); buttons->addWidget(cache); buttons->addWidget(demo);
    buttons->addStretch(); buttons->addWidget(compare); root->addLayout(buttons);
    auto *attribution = new QLabel(QStringLiteral("Курсы: <a href=\"https://www.exchangerate-api.com\">Rates By Exchange Rate API</a>"), central);
    attribution->setOpenExternalLinks(true);
    root->addWidget(attribution);

    auto *convertBox = new QFormLayout;
    auto *currencyRow = new QHBoxLayout;
    m_amount = new QDoubleSpinBox(central); m_amount->setRange(0, 1e12); m_amount->setDecimals(4); m_amount->setValue(100);
    m_from = new QComboBox(central); m_to = new QComboBox(central);
    for (QComboBox *box : {m_from, m_to}) {
        box->addItems({QStringLiteral("USD"), QStringLiteral("EUR"), QStringLiteral("RUB"),
                       QStringLiteral("GBP"), QStringLiteral("JPY"), QStringLiteral("CNY")});
        box->setEditable(true); box->setMaxVisibleItems(15);
    }
    m_to->setCurrentText(QStringLiteral("RUB"));
    auto *convertButton = new QPushButton(QStringLiteral("Конвертировать"), central);
    currencyRow->addWidget(m_amount); currencyRow->addWidget(m_from); currencyRow->addWidget(new QLabel(QStringLiteral("→"), central));
    currencyRow->addWidget(m_to); currencyRow->addWidget(convertButton);
    convertBox->addRow(QStringLiteral("Сумма / из / в:"), currencyRow);
    root->addLayout(convertBox);
    m_result = new QLabel(QStringLiteral("Введите сумму и выберите валюты"), central);
    m_result->setStyleSheet(QStringLiteral("font-size: 19px; font-weight: bold;")); root->addWidget(m_result);
    m_ratesInfo = new QLabel(QStringLiteral("Курсы ещё не загружены"), central); m_ratesInfo->setWordWrap(true); root->addWidget(m_ratesInfo);

    root->addWidget(new QLabel(QStringLiteral("Таблица курсов относительно базовой валюты"), central));
    m_ratesTable = new QTableWidget(central); m_ratesTable->setColumnCount(2);
    m_ratesTable->setHorizontalHeaderLabels({QStringLiteral("Валюта"), QStringLiteral("Курс к базе")});
    m_ratesTable->horizontalHeader()->setStretchLastSection(true); m_ratesTable->setMaximumHeight(160); root->addWidget(m_ratesTable);

    auto *io = new QHBoxLayout;
    for (int f = 0; f < 3; ++f) {
        auto *exportButton = new QPushButton(QStringLiteral("Экспорт %1").arg(formatName(f)), central);
        auto *importButton = new QPushButton(QStringLiteral("Импорт %1").arg(formatName(f)), central);
        connect(exportButton, &QPushButton::clicked, this, [this, f] { doExport(static_cast<Format>(f)); });
        connect(importButton, &QPushButton::clicked, this, [this, f] { doImport(static_cast<Format>(f)); });
        io->addWidget(exportButton); io->addWidget(importButton);
    }
    auto *clear = new QPushButton(QStringLiteral("Очистить журнал"), central); io->addStretch(); io->addWidget(clear); root->addLayout(io);
    root->addWidget(new QLabel(QStringLiteral("Журнал конвертаций"), central));
    m_journal = new QTableWidget(central); m_journal->setColumnCount(6);
    m_journal->setHorizontalHeaderLabels({QStringLiteral("Время"), QStringLiteral("Из"), QStringLiteral("В"),
        QStringLiteral("Сумма"), QStringLiteral("Курс"), QStringLiteral("Результат")});
    m_journal->setEditTriggers(QAbstractItemView::NoEditTriggers); m_journal->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    root->addWidget(m_journal, 1);
    root->addWidget(new QLabel(QStringLiteral("Сравнение сериализации (одинаковый набор записей)"), central));
    m_comparison = new QTableWidget(central); m_comparison->setColumnCount(6); m_comparison->setRowCount(3);
    m_comparison->setHorizontalHeaderLabels({QStringLiteral("Формат"), QStringLiteral("Байт"), QStringLiteral("Запись, мкс"),
        QStringLiteral("Чтение, мкс"), QStringLiteral("Записей"), QStringLiteral("Пропущено")});
    m_comparison->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents); m_comparison->setMaximumHeight(150); root->addWidget(m_comparison);
    m_status = new QLabel(QStringLiteral("Ожидание данных"), central); m_status->setWordWrap(true); root->addWidget(m_status);
    m_log = new QPlainTextEdit(central); m_log->setReadOnly(true); m_log->setMaximumHeight(120); m_log->setMaximumBlockCount(1000); root->addWidget(m_log);
    setCentralWidget(central);

    connect(fetch, &QPushButton::clicked, this, [this] { m_client.requestRates(true); });
    connect(cache, &QPushButton::clicked, this, [this] {
        RateTable table; QString error;
        if (!m_client.loadCache(&table, &error, true)) QMessageBox::information(this, QStringLiteral("Кэш"), error);
        else setRates(table, true, table.ageSeconds() > RatesClient::maxAgeSeconds());
    });
    connect(demo, &QPushButton::clicked, this, [this] { useDemo(); });
    connect(compare, &QPushButton::clicked, this, [this] { compareFormats(); });
    connect(convertButton, &QPushButton::clicked, this, [this] { convert(true); });
    connect(m_amount, &QDoubleSpinBox::editingFinished, this, [this] { convert(); });
    connect(clear, &QPushButton::clicked, this, [this] { clearJournal(); });
}

void MainWindow::setRates(const RateTable &table, bool fromCache, bool staleWarning)
{
    m_rates = table;
    const QString source = fromCache ? QStringLiteral("кэш") : QStringLiteral("сеть");
    refreshRatesInfo(source, staleWarning);
    const QString oldFrom = m_from->currentText(), oldTo = m_to->currentText();
    m_from->clear(); m_to->clear();
    const QStringList currencies = m_rates.currencies();
    m_from->addItems(currencies); m_to->addItems(currencies);
    if (m_from->findText(oldFrom) >= 0) m_from->setCurrentText(oldFrom);
    if (m_to->findText(oldTo) >= 0) m_to->setCurrentText(oldTo);
    m_ratesTable->setRowCount(currencies.size());
    for (int i = 0; i < currencies.size(); ++i) {
        m_ratesTable->setItem(i, 0, new QTableWidgetItem(currencies.at(i)));
        m_ratesTable->setItem(i, 1, new QTableWidgetItem(QString::number(m_rates.rates.value(currencies.at(i)), 'g', 12)));
    }
    QSettings settings; settings.setValue(QStringLiteral("baseCurrency"), m_rates.base);
    m_status->setText(staleWarning ? QStringLiteral("Показаны устаревшие курсы; возраст %1 ч")
                                         .arg(m_rates.ageSeconds() / 3600.0, 0, 'f', 1)
                                   : QStringLiteral("Курсы загружены из источника: %1").arg(source));
    convert();
}

void MainWindow::refreshRatesInfo(const QString &source, bool stale)
{
    m_ratesInfo->setText(QStringLiteral("База: %1 · обновлено сервисом: %2 · получено: %3 · источник: %4 · возраст: %5 мин%6")
        .arg(m_rates.base, m_rates.updatedAt.toLocalTime().toString(QStringLiteral("dd.MM.yyyy HH:mm")),
             m_rates.fetchedAt.toLocalTime().toString(QStringLiteral("dd.MM.yyyy HH:mm")), source,
             QString::number(m_rates.ageSeconds() / 60.0, 'f', 1), stale ? QStringLiteral(" (устарело)") : QString()));
}

void MainWindow::convert(bool addToJournal)
{
    if (!m_rates.valid) { m_result->setText(QStringLiteral("Сначала загрузите или выберите демонстрационные курсы")); return; }
    double result = 0.0, rate = 0.0; QString error;
    if (!m_rates.convert(m_amount->value(), m_from->currentText(), m_to->currentText(), &result, &rate, &error)) {
        m_result->setText(error); return;
    }
    m_result->setText(QStringLiteral("%1 %2 = %3 %4  (1 %2 = %5 %4)")
        .arg(fmt(m_amount->value(), 4), m_from->currentText().toUpper(), fmt(result), m_to->currentText().toUpper(), fmt(rate, 6)));
    if (addToJournal) {
        ConversionRecord r;
        r.timestamp = QDateTime::currentDateTimeUtc(); r.from = m_from->currentText().toUpper(); r.to = m_to->currentText().toUpper();
        r.amount = m_amount->value(); r.rate = rate; r.result = result; r.id = ExchangeIO::stableRecordId(r);
        m_records.append(r); while (m_records.size() > kMaxRecords) m_records.removeFirst();
        refreshJournal(); saveJournal();
    }
}

void MainWindow::useDemo()
{
    QJsonObject rates{{QStringLiteral("EUR"), 0.92}, {QStringLiteral("GBP"), 0.79},
                      {QStringLiteral("JPY"), 150.25}, {QStringLiteral("CNY"), 7.18},
                      {QStringLiteral("RUB"), 91.4}};
    const QJsonObject sample{{QStringLiteral("result"), QStringLiteral("success")},
        {QStringLiteral("base_code"), QStringLiteral("USD")},
        {QStringLiteral("time_last_update_unix"), double(QDateTime::currentDateTimeUtc().toSecsSinceEpoch())},
        {QStringLiteral("rates"), rates}};
    QString error; const RateTable table = RateTable::fromApiJson(sample, &error);
    if (!table.valid) { QMessageBox::warning(this, QStringLiteral("Демо"), error); return; }
    log(QStringLiteral("[DEMO] разобран встроенный набор курсов без сети")); setRates(table, false);
}

void MainWindow::refreshJournal()
{
    m_journal->setRowCount(m_records.size());
    for (int row = 0; row < m_records.size(); ++row) {
        const auto &r = m_records.at(row);
        const QStringList values{r.timestamp.toLocalTime().toString(QStringLiteral("dd.MM.yy HH:mm:ss")), r.from, r.to,
                                 fmt(r.amount, 4), QString::number(r.rate, 'g', 8), fmt(r.result, 4)};
        for (int col = 0; col < values.size(); ++col) m_journal->setItem(row, col, new QTableWidgetItem(values.at(col)));
    }
    m_journal->scrollToBottom();
}

QString MainWindow::journalPath() const
{
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath(QStringLiteral("journal.json"));
}

void MainWindow::saveJournal()
{
    const QString path = journalPath(); QDir().mkpath(QFileInfo(path).absolutePath());
    QJsonArray rows; for (const auto &r : m_records) rows.append(ExchangeIO::toJson(r));
    QSaveFile file(path);
    const QByteArray bytes = QJsonDocument(QJsonObject{{QStringLiteral("formatVersion"), 1}, {QStringLiteral("records"), rows}}).toJson(QJsonDocument::Indented);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
        log(QStringLiteral("[JOURNAL] не удалось сохранить: %1").arg(file.errorString()));
}

void MainWindow::loadJournal()
{
    QFile file(journalPath()); if (!file.exists()) return;
    QJsonParseError parse{};
    if (!file.open(QIODevice::ReadOnly)) { log(QStringLiteral("[JOURNAL] %1").arg(file.errorString())); return; }
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parse);
    if (parse.error != QJsonParseError::NoError || !doc.isObject()
        || doc.object().value(QStringLiteral("formatVersion")).toInt(-1) != 1
        || !doc.object().value(QStringLiteral("records")).isArray()) {
        log(QStringLiteral("[JOURNAL] файл повреждён или имеет неизвестную версию")); return;
    }
    for (const QJsonValue &value : doc.object().value(QStringLiteral("records")).toArray()) {
        ConversionRecord r;
        if (value.isObject() && ExchangeIO::parseRecord(value.toObject(), &r)) m_records.append(r);
    }
    while (m_records.size() > kMaxRecords) m_records.removeFirst();
    log(QStringLiteral("[JOURNAL] загружено записей: %1").arg(m_records.size()));
}

void MainWindow::doExport(Format format)
{
    if (m_records.isEmpty()) { QMessageBox::information(this, QStringLiteral("Экспорт"), QStringLiteral("Журнал пуст.")); return; }
    const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Экспорт %1").arg(formatName(format)),
        QDir::homePath() + QStringLiteral("/conversions.") + suffix(format),
        QStringLiteral("%1 (*.%2)").arg(formatName(format), suffix(format)));
    if (path.isEmpty()) return;
    IoStats stats; QString error; bool ok = false;
    if (format == Json) ok = ExchangeIO::saveJson(m_records, path, &stats, &error);
    else if (format == Xml) ok = ExchangeIO::saveXml(m_records, path, &stats, &error);
    else ok = ExchangeIO::saveCsv(m_records, path, &stats, &error);
    if (!ok) { QMessageBox::warning(this, QStringLiteral("Экспорт"), error); return; }
    log(QStringLiteral("[EXPORT] %1: %2 байт, %3 мкс, записей %4").arg(formatName(format)).arg(stats.bytes).arg(stats.microseconds).arg(stats.records));
}

void MainWindow::doImport(Format format)
{
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("Импорт %1").arg(formatName(format)), QDir::homePath(),
        QStringLiteral("%1 (*.%2);;Все файлы (*)").arg(formatName(format), suffix(format)));
    if (path.isEmpty()) return;
    QList<ConversionRecord> loaded; IoStats stats; QString error; bool ok = false;
    if (format == Json) ok = ExchangeIO::loadJson(path, &loaded, &stats, &error);
    else if (format == Xml) ok = ExchangeIO::loadXml(path, &loaded, &stats, &error);
    else ok = ExchangeIO::loadCsv(path, &loaded, &stats, &error);
    if (!ok) { QMessageBox::warning(this, QStringLiteral("Импорт"), error); log(QStringLiteral("[IMPORT] %1").arg(error)); return; }
    QSet<QString> existing; for (const auto &r : m_records) existing.insert(r.id);
    int added = 0;
    for (const auto &r : loaded) if (!existing.contains(r.id)) { m_records.append(r); existing.insert(r.id); ++added; }
    while (m_records.size() > kMaxRecords) m_records.removeFirst();
    refreshJournal(); saveJournal();
    log(QStringLiteral("[IMPORT] %1: байт %2, %3 мкс, добавлено %4, пропущено %5, дублей %6")
        .arg(formatName(format)).arg(stats.bytes).arg(stats.microseconds).arg(added).arg(stats.skipped).arg(loaded.size() - added));
}

void MainWindow::compareFormats()
{
    if (m_records.isEmpty()) { QMessageBox::information(this, QStringLiteral("Сравнение"), QStringLiteral("Сначала выполните несколько конвертаций.")); return; }
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
    for (int f = 0; f < 3; ++f) {
        const Format format = static_cast<Format>(f);
        const QString path = QDir(dir).filePath(QStringLiteral("currency_compare_%1.%2").arg(f).arg(suffix(f)));
        IoStats writeStats, readStats; QString error; bool saved = false;
        if (format == Json) saved = ExchangeIO::saveJson(m_records, path, &writeStats, &error);
        else if (format == Xml) saved = ExchangeIO::saveXml(m_records, path, &writeStats, &error);
        else saved = ExchangeIO::saveCsv(m_records, path, &writeStats, &error);
        QList<ConversionRecord> restored; bool loaded = false;
        if (saved) {
            if (format == Json) loaded = ExchangeIO::loadJson(path, &restored, &readStats, &error);
            else if (format == Xml) loaded = ExchangeIO::loadXml(path, &restored, &readStats, &error);
            else loaded = ExchangeIO::loadCsv(path, &restored, &readStats, &error);
        }
        if (!saved || !loaded) { log(QStringLiteral("[COMPARE] %1: %2").arg(formatName(f), error)); continue; }
        m_comparison->setItem(f, 0, new QTableWidgetItem(formatName(f)));
        m_comparison->setItem(f, 1, new QTableWidgetItem(QString::number(writeStats.bytes)));
        m_comparison->setItem(f, 2, new QTableWidgetItem(QString::number(writeStats.microseconds)));
        m_comparison->setItem(f, 3, new QTableWidgetItem(QString::number(readStats.microseconds)));
        m_comparison->setItem(f, 4, new QTableWidgetItem(QString::number(restored.size())));
        m_comparison->setItem(f, 5, new QTableWidgetItem(QString::number(readStats.skipped)));
        bool same = restored.size() == m_records.size();
        for (int i = 0; same && i < restored.size(); ++i) same = restored.at(i).id == m_records.at(i).id;
        log(QStringLiteral("[COMPARE] %1: %2 байт; write=%3 мкс; read=%4 мкс; обратимость=%5")
            .arg(formatName(f)).arg(writeStats.bytes).arg(writeStats.microseconds).arg(readStats.microseconds)
            .arg(same ? QStringLiteral("да") : QStringLiteral("НЕТ")));
    }
    m_status->setText(QStringLiteral("Сравнение завершено; временные файлы находятся в %1").arg(dir));
}

void MainWindow::clearJournal()
{
    if (QMessageBox::question(this, QStringLiteral("Журнал"), QStringLiteral("Удалить все записи журнала?")) != QMessageBox::Yes) return;
    m_records.clear(); refreshJournal(); saveJournal(); log(QStringLiteral("[JOURNAL] журнал очищен"));
}

void MainWindow::log(const QString &line)
{
    m_log->appendPlainText(QStringLiteral("%1 %2").arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")), line));
}
