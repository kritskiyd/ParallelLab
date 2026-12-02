#include "RunAnalysisWidget.h"
#include "RunChartWidget.h"
#include "services/RunComparison.h"
#include "ui/theme/ThemeManager.h"
#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QLabel>
#include <QScrollArea>
#include <QSet>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QTableWidget>
#include <QVBoxLayout>
#include <cmath>

namespace pl {
namespace {
enum class PlotAxis { Size, Workers, Time, Speedup, Efficiency };

QTableWidget *runTable(const QStringList &headers, const QString &name) {
    auto *table = new QTableWidget;
    table->setColumnCount(headers.size());
    table->setHorizontalHeaderLabels(headers);
    table->setAccessibleName(name);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setAlternatingRowColors(true);
    table->setShowGrid(false);
    table->setWordWrap(false);
    table->verticalHeader()->setDefaultSectionSize(30);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table->horizontalHeader()->setStretchLastSection(true);
    table->verticalHeader()->hide();
    return table;
}

QString medianText(const RunResult &run) {
    return run.representativeTimeMs && std::isfinite(*run.representativeTimeMs) &&
                   *run.representativeTimeMs >= 0 && run.status == ExecutionState::Completed
               ? QString::number(*run.representativeTimeMs, 'f', 3)
               : QStringLiteral("—");
}

QString parametersText(const RunResult &run) {
    QStringList parts{QStringLiteral("N = %1").arg(run.configuration.size)};
    if (const auto workers = parallelWorkers(run)) {
        const auto kind =
            run.technology == Technology::OpenMP ? QStringLiteral("потоки") : QStringLiteral("процессы");
        parts << QStringLiteral("p = %1 (%2)").arg(*workers).arg(kind);
    }
    return parts.join(QStringLiteral(" · "));
}

QString baselineText(const RunResult &run) {
    return QStringLiteral("%1 · N = %2 · %3 мс")
        .arg(run.createdAt.toLocalTime().toString("dd.MM.yyyy HH:mm:ss"))
        .arg(run.configuration.size)
        .arg(medianText(run));
}

const RunResult *findMatchingBaseline(const RunResult &run, const QVector<const RunResult *> &candidates,
                                      QString &issue) {
    QVector<const RunResult *> matches;
    QVector<const RunResult *> sameSeries;
    QString rejected;
    for (const auto *candidate : candidates) {
        if (candidate->experimentId != run.experimentId || candidate->configuration.size != run.configuration.size)
            continue;
        const auto incompatibility = comparisonIssue(*candidate, run);
        if (!incompatibility.isEmpty()) {
            if (rejected.isEmpty())
                rejected = incompatibility;
            continue;
        }
        matches.append(candidate);
        if (!run.seriesId.isEmpty() && candidate->seriesId == run.seriesId)
            sameSeries.append(candidate);
    }
    if (sameSeries.size() == 1)
        return sameSeries.first();
    if (matches.size() == 1)
        return matches.first();
    if (matches.size() > 1)
        issue = QStringLiteral("Несколько баз Sequential C++ для N = %1. Выберите одну.")
                    .arg(run.configuration.size);
    else if (!rejected.isEmpty())
        issue = QStringLiteral("У базы для N = %1 другие условия. %2").arg(run.configuration.size).arg(rejected);
    else
        issue = QStringLiteral("Отметьте успешный Sequential C++ с N = %1.").arg(run.configuration.size);
    return nullptr;
}

QString curveKey(const RunResult &run, bool sizeAxis) {
    QStringList fields{run.experimentId, run.implementationId, run.sourceHash, run.compilerVersion,
                       run.compilerFlags.join(' '), run.snapshot.toolVersions.value("cudaDevice").toString()};
    if (sizeAxis)
        fields << QString::number(parallelWorkers(run).value_or(0));
    if (run.configuration.cudaLaunch)
        fields << QString::fromUtf8(QJsonDocument(run.configuration.cudaLaunch->toJson()).toJson(QJsonDocument::Compact));
    return fields.join(QChar(u'\0'));
}
} // namespace

RunAnalysisWidget::RunAnalysisWidget(QWidget *parent) : QWidget(parent) {
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(ThemeManager::Space24, ThemeManager::Space16, ThemeManager::Space24,
                               ThemeManager::Space16);
    layout->setSpacing(ThemeManager::Space12);
    auto *title = new QLabel(QStringLiteral("Анализ"));
    title->setObjectName("pageTitle");
    layout->addWidget(title);

    auto *selectionPanel = new QFrame;
    selectionPanel->setProperty("panel", true);
    auto *selectionLayout = new QVBoxLayout(selectionPanel);
    selectionLayout->setContentsMargins(ThemeManager::Space12, ThemeManager::Space12,
                                        ThemeManager::Space12, ThemeManager::Space12);
    auto *selectionTitle = new QLabel(QStringLiteral("Запуски для сравнения"));
    selectionTitle->setObjectName("sectionTitle");
    selectionLayout->addWidget(selectionTitle);
    prompt_ = new QLabel;
    prompt_->setObjectName("analysisPrompt");
    prompt_->setProperty("muted", true);
    prompt_->setWordWrap(true);
    selectionLayout->addWidget(prompt_);
    available_ = runTable({QStringLiteral("Выбрать"), QStringLiteral("Дата"), QStringLiteral("Технология"),
                           QStringLiteral("Режим"), QStringLiteral("Размер N"), QStringLiteral("Медиана, мс"),
                           QStringLiteral("Статус")},
                          QStringLiteral("Сохранённые запуски для анализа"));
    available_->setObjectName("analysisAvailableRuns");
    available_->horizontalHeader()->setStretchLastSection(false);
    available_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    selectionLayout->addWidget(available_);
    auto *method = new QLabel(QStringLiteral("Медиана времени процесса от запуска до завершения, мс"));
    method->setWordWrap(true);
    method->setObjectName("mutedLabel");
    selectionLayout->addWidget(method);
    auto *baselineRow = new QHBoxLayout;
    auto *baselineLabel = new QLabel(QStringLiteral("База Sequential C++"));
    baseline_ = new QComboBox;
    baseline_->setObjectName("analysisBaseline");
    baseline_->setAccessibleName(baselineLabel->text());
    baseline_->setToolTip(QStringLiteral("Подбор по условиям для каждого N или выбор одной последовательной записи."));
    baseline_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    baselineLabel->setBuddy(baseline_);
    baselineRow->addWidget(baselineLabel);
    baselineRow->addWidget(baseline_, 1);
    auto *formula = new QLabel(QStringLiteral("S = Tseq / Tpar · E = S / p × 100%"));
    formula->setProperty("muted", true);
    baselineRow->addWidget(formula);
    selectionLayout->addLayout(baselineRow);
    layout->addWidget(selectionPanel);
    comparison_ =
        runTable({QStringLiteral("Технология"), QStringLiteral("Режим"), QStringLiteral("Параметры"),
                  QStringLiteral("Время, мс"), QStringLiteral("Сопоставимость"),
                  QStringLiteral("Ускорение, раз"), QStringLiteral("Эффективность, %")},
                 QStringLiteral("Сравнение выбранных запусков"));
    comparison_->setObjectName("analysisComparison");
    comparison_->horizontalHeader()->setStretchLastSection(false);
    comparison_->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
    auto *tabs = new QTabWidget;
    tabs->setObjectName("analysisTabs");
    auto *tablePage = new QWidget;
    auto *tableLayout = new QVBoxLayout(tablePage);
    comparisonEmpty_ = new QLabel(QStringLiteral("Выберите запуски выше, чтобы увидеть результаты сравнения."));
    comparisonEmpty_->setProperty("muted", true);
    comparisonEmpty_->setAlignment(Qt::AlignCenter);
    comparisonEmpty_->setWordWrap(true);
    tableLayout->addWidget(comparisonEmpty_, 1);
    tableLayout->addWidget(comparison_, 1);

    conditions_ = new QLabel;
    conditions_->setObjectName("analysisConditions");
    conditions_->setTextFormat(Qt::PlainText);
    conditions_->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    conditions_->setWordWrap(true);
    conditionScroll_ = new QScrollArea;
    conditionScroll_->setWidgetResizable(true);
    conditionScroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    conditionScroll_->setMaximumHeight(104);
    conditionScroll_->setWidget(conditions_);
    tableLayout->addWidget(conditionScroll_, 0);
    tabs->addTab(tablePage, QStringLiteral("Таблица"));

    auto *chartPage = new QWidget;
    auto *chartLayout = new QVBoxLayout(chartPage);
    auto *axisRow = new QHBoxLayout;
    auto *xLabel = new QLabel(QStringLiteral("Ось X"));
    horizontalAxis_ = new QComboBox;
    horizontalAxis_->setObjectName("analysisHorizontalAxis");
    horizontalAxis_->setAccessibleName(xLabel->text());
    horizontalAxis_->addItem(QStringLiteral("Размер задачи N, эл."), int(PlotAxis::Size));
    horizontalAxis_->addItem(QStringLiteral("Параллелизм p, потоки/процессы"), int(PlotAxis::Workers));
    xLabel->setBuddy(horizontalAxis_);
    auto *yLabel = new QLabel(QStringLiteral("Ось Y"));
    verticalAxis_ = new QComboBox;
    verticalAxis_->setObjectName("analysisVerticalAxis");
    verticalAxis_->setAccessibleName(yLabel->text());
    verticalAxis_->addItem(QStringLiteral("Время процесса, мс"), int(PlotAxis::Time));
    verticalAxis_->addItem(QStringLiteral("Ускорение S, раз"), int(PlotAxis::Speedup));
    verticalAxis_->addItem(QStringLiteral("Эффективность E, %"), int(PlotAxis::Efficiency));
    yLabel->setBuddy(verticalAxis_);
    axisRow->addWidget(xLabel);
    axisRow->addWidget(horizontalAxis_, 1);
    axisRow->addWidget(yLabel);
    axisRow->addWidget(verticalAxis_, 1);
    chartLayout->addLayout(axisRow);
    chart_ = new RunChartWidget;
    chartLayout->addWidget(chart_, 1);
    pointCount_ = new QLabel;
    pointCount_->setObjectName("analysisPointCount");
    pointCount_->setWordWrap(true);
    chartLayout->addWidget(pointCount_);
    tabs->addTab(chartPage, QStringLiteral("График"));
    layout->addWidget(tabs, 1);
    connect(available_, &QTableWidget::itemChanged, this, [this] { updateSelection(); });
    connect(baseline_, &QComboBox::currentIndexChanged, this, [this] { updateSelection(); });
    connect(comparison_, &QTableWidget::itemSelectionChanged, this, [this] { showConditions(); });
    connect(horizontalAxis_, &QComboBox::currentIndexChanged, this, [this] { updateChart(); });
    connect(verticalAxis_, &QComboBox::currentIndexChanged, this, [this] { updateChart(); });
    updateSelection();
}

void RunAnalysisWidget::setRuns(const QVector<RunResult> &runs) {
    QSet<QString> checked;
    for (int index : selected_)
        checked.insert(runs_.at(index).id);
    const QSignalBlocker block(available_);
    runs_.clear();
    measurementIssues_.clear();
    available_->setRowCount(0);
    for (const auto &run : runs) {
        if (!supportsComparison(run.technology))
            continue;
        const int row = available_->rowCount();
        runs_.append(run);
        measurementIssues_.append(measurementIssue(run));
        available_->insertRow(row);
        auto *check = new QTableWidgetItem;
        check->setFlags(Qt::ItemIsSelectable | Qt::ItemIsUserCheckable | Qt::ItemIsEnabled);
        check->setCheckState(checked.contains(run.id) ? Qt::Checked : Qt::Unchecked);
        available_->setItem(row, 0, check);
        const QStringList cells{run.createdAt.toLocalTime().toString("dd.MM HH:mm:ss"),
                                technologyName(run.technology),
                                computeModeName(run.technology),
                                QString::number(run.configuration.size),
                                medianText(run),
                                stateName(run.status)};
        for (int column = 0; column < cells.size(); ++column)
            available_->setItem(row, column + 1, new QTableWidgetItem(cells.at(column)));
    }
    updateSelection();
}

void RunAnalysisWidget::updateSelection() {
    selected_.clear();
    const RunResult *reference = nullptr;
    const RunResult *baseline = nullptr;
    const auto baselineId = baseline_->currentData().toString();
    const QSignalBlocker blockBaseline(baseline_);
    baseline_->clear();
    baseline_->addItem(QStringLiteral("Автоподбор для каждого N"));
    QVector<const RunResult *> candidates;
    for (int row = 0; row < available_->rowCount(); ++row) {
        if (available_->item(row, 0)->checkState() != Qt::Checked)
            continue;
        selected_.append(row);
        if (!measurementIssues_.at(row).isEmpty())
            continue;
        const auto &run = runs_.at(row);
        if (!reference)
            reference = &run;
        if (run.technology == Technology::Sequential) {
            candidates.append(&run);
            baseline_->addItem(baselineText(run), run.id);
            if (run.id == baselineId) {
                baseline_->setCurrentIndex(baseline_->count() - 1);
                baseline = &run;
            }
        }
    }
    baseline_->setEnabled(baseline_->count() > 1);
    if (baseline)
        reference = baseline;
    prompt_->setText(runs_.isEmpty() ? QStringLiteral("В истории пока нет запусков для анализа.")
                                     : QStringLiteral("Отметьте сохранённые запуски для сравнения."));
    available_->setVisible(!runs_.isEmpty());
    available_->setFixedHeight(available_->horizontalHeader()->sizeHint().height() +
                               qMin(5, available_->rowCount()) * available_->verticalHeader()->defaultSectionSize() +
                               2 * available_->frameWidth());
    comparisonEmpty_->setVisible(selected_.isEmpty());
    comparison_->setVisible(!selected_.isEmpty());
    const QSignalBlocker block(comparison_);
    comparison_->setRowCount(selected_.size());
    plotRows_.clear();
    for (int row = 0; row < selected_.size(); ++row) {
        const auto index = selected_.at(row);
        const auto &run = runs_.at(index);
        auto status = measurementIssues_.at(index);
        const bool measured = status.isEmpty();
        const bool comparableAtSameSize = measured && reference && comparisonIssue(*reference, run).isEmpty();
        const bool comparableAtDifferentSizes =
            measured && reference && comparisonIssue(*reference, run, true).isEmpty();
        QString baselineIssue;
        const RunResult *runBaseline = nullptr;
        if (measured && run.technology != Technology::Sequential) {
            if (baseline) {
                baselineIssue = comparisonIssue(*baseline, run);
                if (baselineIssue.isEmpty())
                    runBaseline = baseline;
            } else {
                runBaseline = findMatchingBaseline(run, candidates, baselineIssue);
            }
        }
        if (runBaseline) {
            status = QStringLiteral("Сопоставимы");
        } else if (!baselineIssue.isEmpty()) {
            status = baselineIssue;
        } else if (measured && reference) {
            status = comparisonIssue(*reference, run);
            if (&run == reference && status.isEmpty())
                status = baseline ? QStringLiteral("Базовый Sequential C++")
                                  : QStringLiteral("Запись для сверки условий");
            if (status.isEmpty())
                status = QStringLiteral("Сопоставимы");
        }
        const auto speedup = runBaseline ? computeSpeedup(*runBaseline, run) : std::nullopt;
        const auto efficiency = computeEfficiencyPercent(run, speedup);
        plotRows_.append({index, runBaseline, speedup, efficiency, comparableAtSameSize,
                          comparableAtDifferentSizes, baselineIssue});
        const QStringList cells{technologyName(run.technology),
                                computeModeName(run.technology),
                                parametersText(run),
                                medianText(run),
                                status,
                                speedup ? QString::number(*speedup, 'f', 3) : QStringLiteral("—"),
                                efficiency ? QString::number(*efficiency, 'f', 3) : QStringLiteral("—")};
        for (int column = 0; column < cells.size(); ++column) {
            auto *item = new QTableWidgetItem(cells.at(column));
            const auto usedBase = runBaseline && (column == 4 || column == 5 || column == 6);
            item->setToolTip(usedBase ? QStringLiteral("База Sequential C++ · %1").arg(baselineText(*runBaseline))
                                      : cells.at(column));
            comparison_->setItem(row, column, item);
        }
    }
    if (!selected_.isEmpty() && comparison_->currentRow() < 0)
        comparison_->selectRow(0);
    showConditions();
    updateChart();
}

void RunAnalysisWidget::updateChart() {
    QVector<RunPlotPoint> points;
    QSet<int> sizes;
    QString unmatched;
    bool hasWorkers = false;
    const bool sizeAxis = static_cast<PlotAxis>(horizontalAxis_->currentData().toInt()) == PlotAxis::Size;
    const auto metric = static_cast<PlotAxis>(verticalAxis_->currentData().toInt());
    for (const auto &row : plotRows_) {
        const auto &run = runs_.at(row.runIndex);
        const auto workers = parallelWorkers(run);
        hasWorkers |= workers.has_value();
        const auto x = sizeAxis ? std::optional<int>{run.configuration.size} : workers;
        if (!x || *x < 1 || (metric == PlotAxis::Efficiency && !workers))
            continue;
        if (metric != PlotAxis::Time && unmatched.isEmpty() && !row.baselineIssue.isEmpty())
            unmatched = row.baselineIssue;
        if (!(sizeAxis ? row.comparableAtDifferentSizes : row.comparableAtSameSize))
            continue;
        std::optional<double> y;
        switch (metric) {
        case PlotAxis::Time:
            y = run.representativeTimeMs;
            break;
        case PlotAxis::Speedup:
            y = row.speedup;
            break;
        case PlotAxis::Efficiency:
            y = row.efficiency;
            break;
        default:
            break;
        }
        if (!y)
            continue;
        sizes.insert(run.configuration.size);
        auto key = curveKey(run, sizeAxis);
        auto details = QStringLiteral("%1 · %2").arg(parametersText(run),
                                                     run.createdAt.toLocalTime().toString("dd.MM.yyyy HH:mm:ss"));
        if (row.baseline && metric != PlotAxis::Time) {
            key += QChar(u'\0') + curveKey(*row.baseline, sizeAxis);
            details += QStringLiteral("\nБаза Sequential C++ · %1").arg(baselineText(*row.baseline));
        }
        points.append({run.technology, QPointF(*x, *y), std::move(key), std::move(details)});
    }
    QString hint;
    if (plotRows_.isEmpty())
        hint = QStringLiteral("Отметьте запуски в списке выше.");
    else if (!hasWorkers && (!sizeAxis || metric == PlotAxis::Efficiency))
        hint = QStringLiteral("Для этой метрики или оси нужны запуски OpenMP или MPI с указанным p.");
    else if (!unmatched.isEmpty())
        hint = unmatched;
    else if (!sizeAxis)
        hint = QStringLiteral("Для графика по p выберите OpenMP или MPI с одинаковым N.");
    else if (points.isEmpty() && metric != PlotAxis::Time)
        hint = QStringLiteral("Отметьте параллельный запуск и базу Sequential C++ с одинаковыми условиями.");
    else if (points.isEmpty())
        hint = QStringLiteral("Отметьте запуски с подтверждёнными результатами и сопоставимыми условиями.");
    else if (metric == PlotAxis::Time && sizes.size() > 1)
        hint = QStringLiteral("Для сравнения проектов нужны замеры при одинаковом N. "
                              "Линия показывает серию замеров одного проекта на разных N.");
    auto summary = QStringLiteral("Точек: %1 из %2 выбранных запусков").arg(points.size()).arg(plotRows_.size());
    if (!hint.isEmpty() && !points.isEmpty())
        summary += QStringLiteral(" · ") + hint;
    pointCount_->setText(summary);
    pointCount_->setVisible(!plotRows_.isEmpty());
    chart_->setData(horizontalAxis_->currentText(), verticalAxis_->currentText(), std::move(points), hint);
}

void RunAnalysisWidget::showConditions() {
    const auto row = comparison_->currentRow();
    const bool hasSelection = row >= 0 && row < selected_.size();
    conditionScroll_->setVisible(hasSelection);
    if (!hasSelection) {
        conditions_->clear();
        return;
    }
    const auto &run = runs_.at(selected_.at(row));
    const auto &configuration = run.configuration;
    const auto textOrDash = [](const QString &text) {
        return text.isEmpty() ? QStringLiteral("Не указано") : text;
    };
    const auto compiler = run.technology == Technology::CudaNative ? QStringLiteral("nvcc") : QStringLiteral("GCC");
    auto text =
        QStringLiteral("Эксперимент «%1» · %2 · %3 · повторы: %4\n"
                       "Аргументы: %5 · версия %6: %7 · CPU: %8 · ОС: %9")
            .arg(run.experimentName, parametersText(run), executionEnvironmentName(configuration.environment))
            .arg(configuration.repetitions)
            .arg(textOrDash(configuration.arguments.join(" | ")), compiler, textOrDash(run.compilerVersion),
                 textOrDash(run.snapshot.cpuModel), textOrDash(run.snapshot.osName));
    if (run.technology == Technology::CudaNative) {
        text += QStringLiteral("\nУстройство CUDA: %1")
                    .arg(textOrDash(run.snapshot.toolVersions.value("cudaDevice").toString()));
    } else if (run.technology == Technology::CudaTranslator) {
        if (configuration.cudaLaunch) {
            const auto dimensions = [](const std::array<int, 3> &axis) {
                return QStringLiteral("%1 × %2 × %3").arg(axis[0]).arg(axis[1]).arg(axis[2]);
            };
            text += QStringLiteral("\nВиртуальный Grid: %1 · Block: %2")
                        .arg(dimensions(configuration.cudaLaunch->grid),
                             dimensions(configuration.cudaLaunch->block));
        } else {
            text += QStringLiteral("\nВиртуальные Grid и Block заданы в исходнике.");
        }
    }
    conditions_->setText(text);
}
} // namespace pl
