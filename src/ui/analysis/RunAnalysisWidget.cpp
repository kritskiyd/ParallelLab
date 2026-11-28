#include "RunAnalysisWidget.h"
#include "services/RunComparison.h"
#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QSet>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QVBoxLayout>
#include <cmath>

namespace pl {
namespace {
QTableWidget *runTable(const QStringList &headers, const QString &name) {
    auto *table = new QTableWidget;
    table->setColumnCount(headers.size());
    table->setHorizontalHeaderLabels(headers);
    table->setAccessibleName(name);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setAlternatingRowColors(true);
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
} // namespace

RunAnalysisWidget::RunAnalysisWidget(QWidget *parent) : QWidget(parent) {
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 22, 24, 22);
    layout->setSpacing(12);
    auto *title = new QLabel(QStringLiteral("Анализ"));
    title->setObjectName("pageTitle");
    layout->addWidget(title);

    prompt_ = new QLabel;
    prompt_->setObjectName("analysisPrompt");
    prompt_->setWordWrap(true);
    layout->addWidget(prompt_);
    available_ = runTable({QStringLiteral("Выбрать"), QStringLiteral("Дата"), QStringLiteral("Технология"),
                           QStringLiteral("Режим"), QStringLiteral("Размер N"), QStringLiteral("Медиана, мс"),
                           QStringLiteral("Статус")},
                          QStringLiteral("Сохранённые запуски для анализа"));
    available_->setObjectName("analysisAvailableRuns");
    layout->addWidget(available_, 1);
    auto *method = new QLabel(QStringLiteral("Медиана времени процесса от запуска до завершения, мс"));
    method->setWordWrap(true);
    layout->addWidget(method);
    auto *baselineRow = new QHBoxLayout;
    auto *baselineLabel = new QLabel(QStringLiteral("База Sequential C++"));
    baseline_ = new QComboBox;
    baseline_->setObjectName("analysisBaseline");
    baseline_->setAccessibleName(baselineLabel->text());
    baseline_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    baselineLabel->setBuddy(baseline_);
    baselineRow->addWidget(baselineLabel);
    baselineRow->addWidget(baseline_, 1);
    auto *formula = new QLabel(QStringLiteral("S = Tseq / Tpar · E = S / p × 100%"));
    formula->setWordWrap(true);
    baselineRow->addWidget(formula);
    layout->addLayout(baselineRow);
    comparison_ =
        runTable({QStringLiteral("Технология"), QStringLiteral("Режим"), QStringLiteral("Параметры"),
                  QStringLiteral("Время, мс"), QStringLiteral("Сопоставимость"),
                  QStringLiteral("Ускорение, раз"), QStringLiteral("Эффективность, %")},
                 QStringLiteral("Сравнение выбранных запусков"));
    comparison_->setObjectName("analysisComparison");
    comparison_->horizontalHeader()->setStretchLastSection(false);
    comparison_->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
    layout->addWidget(comparison_, 1);

    conditions_ = new QLabel;
    conditions_->setObjectName("analysisConditions");
    conditions_->setTextFormat(Qt::PlainText);
    conditions_->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    conditions_->setWordWrap(true);
    layout->addWidget(conditions_);
    connect(available_, &QTableWidget::itemChanged, this, [this] { updateSelection(); });
    connect(baseline_, &QComboBox::currentIndexChanged, this, [this] { updateSelection(); });
    connect(comparison_, &QTableWidget::itemSelectionChanged, this, [this] { showConditions(); });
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
    baseline_->addItem(QStringLiteral("Выберите последовательный запуск"));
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
            baseline_->addItem(QStringLiteral("%1 · N = %2 · %3 мс")
                                   .arg(run.createdAt.toLocalTime().toString("dd.MM.yyyy HH:mm:ss"))
                                   .arg(run.configuration.size)
                                   .arg(medianText(run)),
                               run.id);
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
    const QSignalBlocker block(comparison_);
    comparison_->setRowCount(selected_.size());
    for (int row = 0; row < selected_.size(); ++row) {
        const auto index = selected_.at(row);
        const auto &run = runs_.at(index);
        auto status = measurementIssues_.at(index);
        if (status.isEmpty() && reference) {
            status = comparisonIssue(*reference, run);
            if (&run == reference && status.isEmpty())
                status = baseline ? QStringLiteral("Базовый Sequential C++")
                                  : QStringLiteral("Запись для сверки условий");
            if (status.isEmpty())
                status = QStringLiteral("Сопоставимы");
        }
        const auto speedup = baseline ? computeSpeedup(*baseline, run) : std::nullopt;
        const auto efficiency = computeEfficiencyPercent(run, speedup);
        const QStringList cells{technologyName(run.technology),
                                computeModeName(run.technology),
                                parametersText(run),
                                medianText(run),
                                status,
                                speedup ? QString::number(*speedup, 'f', 3) : QStringLiteral("—"),
                                efficiency ? QString::number(*efficiency, 'f', 3) : QStringLiteral("—")};
        for (int column = 0; column < cells.size(); ++column) {
            auto *item = new QTableWidgetItem(cells.at(column));
            item->setToolTip(cells.at(column));
            comparison_->setItem(row, column, item);
        }
    }
    if (!selected_.isEmpty() && comparison_->currentRow() < 0)
        comparison_->selectRow(0);
    showConditions();
}

void RunAnalysisWidget::showConditions() {
    const auto row = comparison_->currentRow();
    if (row < 0 || row >= selected_.size()) {
        conditions_->clear();
        return;
    }
    const auto &run = runs_.at(selected_.at(row));
    const auto &configuration = run.configuration;
    const auto textOrDash = [](const QString &text) {
        return text.isEmpty() ? QStringLiteral("Не указано") : text;
    };
    auto text =
        QStringLiteral("Эксперимент «%1» · %2 · %3 · повторы: %4\n"
                       "Аргументы: %5 · версия GCC: %6 · CPU: %7 · ОС: %8")
            .arg(run.experimentName, parametersText(run), executionEnvironmentName(configuration.environment))
            .arg(configuration.repetitions)
            .arg(textOrDash(configuration.arguments.join(" | ")), textOrDash(run.compilerVersion),
                 textOrDash(run.snapshot.cpuModel), textOrDash(run.snapshot.osName));
    if (run.technology == Technology::CudaTranslator) {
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
