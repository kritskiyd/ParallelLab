#include "RunSeriesDialog.h"
#include "RunSamplesTable.h"
#include "ui/theme/IconProvider.h"
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QProgressBar>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

namespace pl {
namespace {
QString stepText(SeriesStepState state) {
    switch (state) {
    case SeriesStepState::Planned:
        return QStringLiteral("Запланировано");
    case SeriesStepState::Running:
        return QStringLiteral("Выполняется");
    case SeriesStepState::Completed:
        return QStringLiteral("Выполнено");
    case SeriesStepState::Failed:
        return QStringLiteral("Ошибка");
    case SeriesStepState::Cancelled:
        return QStringLiteral("Отменено");
    case SeriesStepState::Skipped:
        return QStringLiteral("Не выполнено");
    }
    return {};
}

QString seriesText(SeriesState state) {
    switch (state) {
    case SeriesState::Ready:
        return {};
    case SeriesState::Running:
        return QStringLiteral("Серия выполняется");
    case SeriesState::Completed:
        return QStringLiteral("Серия выполнена");
    case SeriesState::PartialFailure:
        return QStringLiteral("Серия завершена с ошибками");
    case SeriesState::Failed:
        return QStringLiteral("Серия завершилась ошибкой");
    case SeriesState::Cancelled:
        return QStringLiteral("Серия отменена");
    }
    return {};
}

QString parallelismText(const RunConfiguration &configuration, Technology technology) {
    if (configuration.openMpThreads)
        return QStringLiteral("Потоки: %1").arg(*configuration.openMpThreads);
    if (configuration.mpiProcesses)
        return QStringLiteral("Процессы: %1").arg(*configuration.mpiProcesses);
    if (configuration.cudaLaunch) {
        const auto &launch = *configuration.cudaLaunch;
        const auto dimensions = [](const std::array<int, 3> &axis) {
            return QStringLiteral("%1×%2×%3").arg(axis[0]).arg(axis[1]).arg(axis[2]);
        };
        return QStringLiteral("Grid %1, Block %2").arg(dimensions(launch.grid), dimensions(launch.block));
    }
    return technology == Technology::CudaTranslator || technology == Technology::CudaNative
               ? QStringLiteral("Grid и Block из исходника")
               : QStringLiteral("—");
}
} // namespace

RunSeriesDialog::RunSeriesDialog(ExecutionService &execution, const Experiment &experiment,
                                 const QString &selectedImplementationId,
                                 const RunConfiguration &configuration,
                                 const ToolchainConfiguration &toolchain,
                                 std::function<bool()> prepareSources, QWidget *parent)
    : QDialog(parent), series_(execution), experiment_(experiment), configuration_(configuration),
      toolchain_(toolchain), prepareSources_(std::move(prepareSources)) {
    setObjectName("runSeriesDialog");
    setWindowTitle(QStringLiteral("Серия запусков"));
    resize(820, 660);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(ThemeManager::Space16, ThemeManager::Space12, ThemeManager::Space16,
                               ThemeManager::Space12);
    layout->setSpacing(ThemeManager::Space8);
    auto *choose = new QLabel(QStringLiteral("Реализации"));
    choose->setObjectName("sectionTitle");
    implementations_ = new QListWidget;
    implementations_->setObjectName("seriesImplementations");
    implementations_->setAccessibleName(choose->text());
    implementations_->setMaximumHeight(104);
    for (const auto &implementation : experiment_.implementations) {
        auto *item = new QListWidgetItem(implementation.displayName(), implementations_);
        item->setToolTip(technologyName(implementation.technology));
        const bool available = execution.canExecute(implementation.technology, toolchain_);
        item->setCheckState(implementation.id == selectedImplementationId && available ? Qt::Checked
                                                                                       : Qt::Unchecked);
        if (!available) {
            item->setText(item->text() + QStringLiteral(" · окружение не готово"));
            item->setFlags(item->flags() & ~(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable));
        }
    }
    layout->addWidget(choose);
    layout->addWidget(implementations_);

    auto *parameters = new QFormLayout;
    parameters->setHorizontalSpacing(ThemeManager::Space16);
    parameters->setVerticalSpacing(ThemeManager::Space4);
    parameter_ = new QComboBox;
    parameter_->setObjectName("seriesParameter");
    parameter_->addItem(QStringLiteral("Без перебора"), int(SeriesParameter::Fixed));
    parameter_->addItem(QStringLiteral("Размер задачи N"), int(SeriesParameter::ProblemSize));
    parameter_->addItem(QStringLiteral("Потоки OpenMP"), int(SeriesParameter::OpenMpThreads));
    parameter_->addItem(QStringLiteral("Процессы MPI"), int(SeriesParameter::MpiProcesses));
    parameters->addRow(QStringLiteral("Изменяемый параметр"), parameter_);
    values_ = new QLineEdit;
    values_->setObjectName("seriesValues");
    values_->setPlaceholderText(QStringLiteral("Например, 128, 256, 512"));
    values_->setMaxLength(1600);
    parameters->addRow(QStringLiteral("Значения через запятую"), values_);
    layout->addLayout(parameters);

    total_ = new QLabel;
    total_->setObjectName("seriesTotal");
    layout->addWidget(total_);
    table_ = new QTableWidget;
    table_->setObjectName("seriesPlan");
    table_->setAccessibleName(QStringLiteral("План серии"));
    table_->setColumnCount(5);
    table_->setHorizontalHeaderLabels({QStringLiteral("Реализация"), QStringLiteral("Размер N"),
                                       QStringLiteral("Параллелизм"), QStringLiteral("Повторы"),
                                       QStringLiteral("Статус")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setShowGrid(false);
    table_->setAlternatingRowColors(true);
    table_->verticalHeader()->setDefaultSectionSize(28);
    layout->addWidget(table_, 2);
    auto *repeatHeading = new QLabel(QStringLiteral("Повторы выбранной конфигурации"));
    repeatHeading->setObjectName("sectionTitle");
    layout->addWidget(repeatHeading);
    repeatTable_ = new QTableWidget;
    repeatTable_->setObjectName("seriesSamples");
    repeatTable_->setAccessibleName(repeatHeading->text());
    repeatTable_->setColumnCount(5);
    repeatTable_->setHorizontalHeaderLabels(
        {QStringLiteral("Повтор"), QStringLiteral("Статус"), QStringLiteral("Код выхода"),
         QStringLiteral("Время измерения, мс"), QStringLiteral("Длительность процесса, мс")});
    repeatTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    repeatTable_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    repeatTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    repeatTable_->setShowGrid(false);
    repeatTable_->setAlternatingRowColors(true);
    repeatTable_->verticalHeader()->setDefaultSectionSize(28);
    layout->addWidget(repeatTable_, 1);

    summary_ = new QLabel;
    summary_->setObjectName("seriesSummary");
    summary_->setTextFormat(Qt::PlainText);
    summary_->setWordWrap(true);
    layout->addWidget(summary_);
    diagnostic_ = new QLabel;
    diagnostic_->setObjectName("errorLabel");
    diagnostic_->setTextFormat(Qt::PlainText);
    diagnostic_->setWordWrap(true);
    layout->addWidget(diagnostic_);
    progress_ = new QProgressBar;
    progress_->setObjectName("seriesProgress");
    progress_->setAccessibleName(QStringLiteral("Прогресс по выполнениям"));
    progress_->setFormat(QStringLiteral("Обработано выполнений: %v из %m"));
    progress_->hide();
    layout->addWidget(progress_);

    auto *buttons = new QDialogButtonBox;
    start_ = buttons->addButton(QStringLiteral("Запустить серию"), QDialogButtonBox::AcceptRole);
    start_->setObjectName("startSeriesButton");
    start_->setIcon(IconProvider::icon(IconName::Play, ThemeRole::OnAccent));
    start_->setDefault(true);
    cancel_ = buttons->addButton(QStringLiteral("Остановить серию"), QDialogButtonBox::ActionRole);
    cancel_->setObjectName("cancelSeriesButton");
    cancel_->setIcon(IconProvider::icon(IconName::Stop));
    cancel_->hide();
    close_ = buttons->addButton(QStringLiteral("Закрыть"), QDialogButtonBox::RejectRole);
    layout->addWidget(buttons);
    connect(implementations_, &QListWidget::itemChanged, this, &RunSeriesDialog::rebuildPlan);
    connect(parameter_, &QComboBox::currentIndexChanged, this, &RunSeriesDialog::rebuildPlan);
    connect(values_, &QLineEdit::textChanged, this, &RunSeriesDialog::rebuildPlan);
    connect(table_, &QTableWidget::itemSelectionChanged, this, &RunSeriesDialog::showStepDetails);
    connect(start_, &QPushButton::clicked, this, &RunSeriesDialog::start);
    connect(cancel_, &QPushButton::clicked, this, &RunSeriesDialog::reject);
    connect(close_, &QPushButton::clicked, this, &RunSeriesDialog::reject);
    connect(&series_, &RunSeriesService::changed, this, &RunSeriesDialog::refreshProgress);
    rebuildPlan();
}

void RunSeriesDialog::rebuildPlan() {
    if (series_.state() != SeriesState::Ready)
        return;
    QVector<SeriesStep> basePlan;
    QHash<QString, const Implementation *> projects;
    table_->setRowCount(0);
    for (int index = 0; index < implementations_->count(); ++index) {
        if (implementations_->item(index)->checkState() != Qt::Checked)
            continue;
        const auto &implementation = experiment_.implementations.at(index);
        auto configuration = configuration_;
        if (implementation.technology == Technology::OpenMP)
            configuration.openMpThreads = configuration.openMpThreads.value_or(1);
        else
            configuration.openMpThreads.reset();
        if (implementation.technology == Technology::MPI)
            configuration.mpiProcesses = configuration.mpiProcesses.value_or(1);
        else
            configuration.mpiProcesses.reset();
        if (implementation.technology != Technology::CudaTranslator)
            configuration.cudaLaunch.reset();
        basePlan.append({implementation.id, configuration});
        projects.insert(implementation.id, &implementation);
    }

    const auto parameter = static_cast<SeriesParameter>(parameter_->currentData().toInt());
    values_->setEnabled(parameter != SeriesParameter::Fixed);
    QList<int> values;
    QString error;
    if (parameter != SeriesParameter::Fixed && !values_->text().trimmed().isEmpty()) {
        for (const auto &part : values_->text().split(',')) {
            bool isInteger = false;
            const int value = part.trimmed().toInt(&isInteger);
            if (!isInteger) {
                error = QStringLiteral("Введите целые числа через запятую.");
                break;
            }
            values.append(value);
        }
    }
    plan_ = error.isEmpty() ? RunSeriesService::sweep(experiment_, basePlan, parameter, values, error)
                            : QVector<SeriesStep>{};
    plannedExecutions_ = 0;
    for (const auto &step : plan_) {
        const auto &configuration = step.configuration;
        const auto *project = projects.value(step.implementationId);
        plannedExecutions_ += configuration.repetitions;
        const int row = table_->rowCount();
        table_->insertRow(row);
        const QStringList cells{project->displayName(), QString::number(configuration.size),
                                parallelismText(configuration, project->technology),
                                QString::number(configuration.repetitions),
                                stepText(SeriesStepState::Planned)};
        for (int column = 0; column < cells.size(); ++column) {
            auto *item = new QTableWidgetItem(cells.at(column));
            item->setToolTip(cells.at(column));
            table_->setItem(row, column, item);
        }
    }
    total_->setText(QStringLiteral("План серии · конфигураций: %1 · выполнений: %2")
                        .arg(plan_.size())
                        .arg(plannedExecutions_));
    summary_->setText(QStringLiteral("Тайм-аут: %1 с · аргументы: %2")
                          .arg(configuration_.timeoutMs / 1000)
                          .arg(configuration_.arguments.isEmpty() ? QStringLiteral("нет")
                                                                  : configuration_.arguments.join(" | ")));
    if (error.isEmpty())
        error = series_.validate(experiment_, plan_, toolchain_);
    diagnostic_->setText(error);
    start_->setEnabled(error.isEmpty());
    if (table_->rowCount() > 0)
        table_->setCurrentCell(0, 0);
    showStepDetails();
}

void RunSeriesDialog::start() {
    if (!prepareSources_())
        return;
    QString error;
    if (!series_.start(experiment_, plan_, toolchain_, &error))
        diagnostic_->setText(error);
}

void RunSeriesDialog::reject() {
    if (!series_.busy()) {
        QDialog::reject();
        return;
    }
    cancel_->setEnabled(false);
    series_.cancel();
}

void RunSeriesDialog::refreshProgress() {
    implementations_->setEnabled(false);
    parameter_->setEnabled(false);
    values_->setEnabled(false);
    start_->hide();
    cancel_->setVisible(series_.busy());
    close_->setEnabled(!series_.busy());
    summary_->setText(seriesText(series_.state()));
    progress_->setVisible(true);
    progress_->setMaximum(plannedExecutions_);
    progress_->setValue(series_.finishedRepetitions());
    const auto &steps = series_.steps();
    for (int row = 0; row < table_->rowCount(); ++row) {
        auto *item = table_->item(row, 4);
        item->setText(stepText(steps.at(row).state));
        item->setToolTip(steps.at(row).diagnostic.isEmpty() ? item->text() : steps.at(row).diagnostic);
    }
    showStepDetails();
}

void RunSeriesDialog::showStepDetails() {
    const auto row = table_->currentRow();
    if (row < 0 || row >= plan_.size()) {
        repeatTable_->setRowCount(0);
        return;
    }
    const auto &steps = series_.steps();
    const auto *step = row < steps.size() ? &steps.at(row) : nullptr;
    const auto repetitions = plan_.at(row).configuration.repetitions;
    if (repetitions < 1 || repetitions > RunConfiguration::maxRepetitions) {
        repeatTable_->setRowCount(0);
        return;
    }
    const bool finished =
        step && step->state != SeriesStepState::Planned && step->state != SeriesStepState::Running;
    fillRunSamplesTable(*repeatTable_, step ? step->samples : QVector<RunSample>{}, repetitions, finished,
                        step ? step->activeRepetition : 0);
    if (step)
        diagnostic_->setText(step->diagnostic);
}
} // namespace pl
