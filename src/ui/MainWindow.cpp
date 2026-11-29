#include "MainWindow.h"
#include "analysis/RunAnalysisWidget.h"
#include "experiments/ExperimentDialog.h"
#include "inspection/InspectionPanel.h"
#include "theme/IconProvider.h"
#include "theme/ThemeManager.h"
#include "workspace/RunSamplesTable.h"
#include "workspace/RunSeriesDialog.h"
#include "workspace/WorkspaceWidget.h"
#include <QCloseEvent>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSplitter>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QVBoxLayout>
namespace pl {
namespace {
QString pickExperimentManifest(QWidget *parent, const QString &directory) {
    QFileDialog chooser(parent, QStringLiteral("Открыть эксперимент"), directory,
                        QStringLiteral("Манифест эксперимента (experiment.json)"));
    chooser.setObjectName("experimentFileDialog");
    chooser.setAcceptMode(QFileDialog::AcceptOpen);
    chooser.setFileMode(QFileDialog::ExistingFile);
    chooser.setOption(QFileDialog::ReadOnly);
    return chooser.exec() == QDialog::Accepted ? chooser.selectedFiles().value(0) : QString{};
}

constexpr int experimentPathRole = Qt::UserRole + 1;
QString knownValue(const QString &value) {
    return value.isEmpty() ? QStringLiteral("Неизвестно") : value;
}
QString memoryText(const SystemSnapshot &snapshot) {
    return snapshot.ramBytes
               ? QString::number(*snapshot.ramBytes / 1073741824.0, 'f', 1) + QStringLiteral(" ГиБ")
               : QStringLiteral("Неизвестно");
}
QStringList systemLines(const SystemSnapshot &snapshot) {
    const auto unknown = QStringLiteral("Неизвестно");
    const auto nvidia = !snapshot.nvidiaGpuDetected   ? unknown
                        : *snapshot.nvidiaGpuDetected ? QStringLiteral("Обнаружен")
                                                      : QStringLiteral("Не обнаружен");
    return {QStringLiteral("Процессор: ") + knownValue(snapshot.cpuModel),
            QStringLiteral("Физических ядер: ") +
                (snapshot.physicalCores ? QString::number(*snapshot.physicalCores) : unknown),
            QStringLiteral("Логических ядер: ") +
                (snapshot.logicalCores > 0 ? QString::number(snapshot.logicalCores) : unknown),
            QStringLiteral("Оперативная память: ") + memoryText(snapshot),
            QStringLiteral("ОС: ") + knownValue(snapshot.osName),
            QStringLiteral("Ядро ОС: ") + knownValue(snapshot.osVersion),
            QStringLiteral("Архитектура: ") + knownValue(snapshot.architecture),
            QStringLiteral("GPU: ") + knownValue(snapshot.gpuModel),
            QStringLiteral("NVIDIA GPU: ") + nvidia};
}
class EmptyTable final : public QTableWidget {
  public:
    using QTableWidget::QTableWidget;

  protected:
    void paintEvent(QPaintEvent *event) override {
        QTableWidget::paintEvent(event);
        if (rowCount() == 0) {
            QPainter painter(viewport());
            painter.setPen(QColor("#617080"));
            painter.drawText(viewport()->rect(), Qt::AlignCenter, QStringLiteral("Записей пока нет"));
        }
    }
};
class RunStatusDelegate final : public QStyledItemDelegate {
  public:
    using QStyledItemDelegate::QStyledItemDelegate;

  protected:
    void initStyleOption(QStyleOptionViewItem *option, const QModelIndex &index) const override {
        QStyledItemDelegate::initStyleOption(option, index);
        if (!index.data(Qt::UserRole).isValid())
            return;
        const auto state = static_cast<ExecutionState>(index.data(Qt::UserRole).toInt());
        auto role = ThemeRole::TextSecondary;
        if (state == ExecutionState::Completed)
            role = ThemeRole::Success;
        else if (state == ExecutionState::Failed || state == ExecutionState::TimedOut)
            role = ThemeRole::Error;
        else if (state == ExecutionState::Cancelled)
            role = ThemeRole::Warning;
        option->palette.setColor(QPalette::Text, ThemeManager::color(role));
    }
};
QLabel *heading(const QString &text) {
    auto *label = new QLabel(text);
    label->setObjectName("pageTitle");
    return label;
}
QLabel *section(const QString &text) {
    auto *label = new QLabel(text);
    label->setObjectName("sectionTitle");
    return label;
}
QTableWidget *table(const QStringList &headers) {
    auto *t = new EmptyTable(0, headers.size());
    t->setHorizontalHeaderLabels(headers);
    t->verticalHeader()->hide();
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setSelectionMode(QAbstractItemView::SingleSelection);
    t->setAlternatingRowColors(true);
    t->setShowGrid(false);
    t->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    t->horizontalHeader()->setStretchLastSection(true);
    t->verticalHeader()->setDefaultSectionSize(36);
    return t;
}
QVBoxLayout *pageLayout(QWidget *page) {
    auto *l = new QVBoxLayout(page);
    l->setContentsMargins(24, 22, 24, 22);
    l->setSpacing(14);
    return l;
}
QScrollArea *inspectionPage(QWidget *content) {
    auto *scroll = new QScrollArea;
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidgetResizable(true);
    scroll->setWidget(content);
    return scroll;
}
void cell(QTableWidget *t, int row, int column, const QString &text) {
    t->setItem(row, column, new QTableWidgetItem(text));
}
QString timeText(const RunResult &r) {
    return r.representativeTimeMs ? QString::number(*r.representativeTimeMs, 'f', 3)
                                  : QStringLiteral("Нет измерения");
}
QString verificationText(const RunResult &result) {
    QString message = QStringLiteral("Программа не сообщила результат проверки");
    const auto prefix = QStringLiteral("verification=");
    for (const auto &line : result.standardOutput.split('\n')) {
        const auto value = line.trimmed();
        if (value.startsWith(prefix) && value.size() > prefix.size())
            message = value.mid(prefix.size());
    }
    return message;
}
} // namespace
MainWindow::MainWindow(ExperimentService &experiments, EnvironmentService &environment,
                       ExecutionService &execution, RunHistoryService &history, SystemInfoService &system,
                       QSettings &settings, QWidget *parent, ExperimentFilePicker filePicker)
    : QMainWindow(parent), experiments_(experiments), environment_(environment), execution_(execution),
      history_(history), system_(system), settings_(settings),
      filePicker_(filePicker ? std::move(filePicker) : ExperimentFilePicker{pickExperimentManifest}) {
    setWindowTitle(QStringLiteral("ParallelLab"));
    setMinimumSize(1120, 720);
    resize(1440, 900);
    auto *central = new QWidget;
    auto *shell = new QHBoxLayout(central);
    shell->setContentsMargins(0, 0, 0, 0);
    shell->setSpacing(0);
    auto *sidebar = new QWidget;
    sidebar->setObjectName("sidebar");
    sidebar->setFixedWidth(232);
    auto *side = new QVBoxLayout(sidebar);
    side->setContentsMargins(14, 24, 14, 20);
    side->setSpacing(12);
    auto *brand = new QLabel("ParallelLab");
    brand->setObjectName("brand");
    side->addWidget(brand);
    auto *subtitle = new QLabel(QStringLiteral("Вычислительная среда"));
    subtitle->setObjectName("sidebarMuted");
    side->addWidget(subtitle);
    side->addSpacing(12);
    selector_ = new QComboBox;
    selector_->setObjectName("experimentSelector");
    selector_->setToolTip(QStringLiteral("Текущий эксперимент"));
    selector_->setMinimumContentsLength(14);
    selector_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    side->addWidget(selector_);
    connect(selector_, &QComboBox::activated, this, [this](int index) {
        const QString id = selector_->itemData(index).toString();
        const QString path = selector_->itemData(index, experimentPathRole).toString();
        selectCurrentExperiment();
        if (!path.isEmpty() && (!experiments_.current() || experiments_.current()->id != id))
            openExperiment(path);
    });
    navigation_ = new QListWidget;
    navigation_->setObjectName("navigation");
    navigation_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    navigation_->setWordWrap(true);
    navigation_->setSpacing(3);
    const QStringList labels{QStringLiteral("Главная"),         QStringLiteral("Эксперименты"),
                             QStringLiteral("Рабочая область"), QStringLiteral("Результаты"),
                             QStringLiteral("Анализ"),          QStringLiteral("Характеристики системы"),
                             QStringLiteral("Окружение"),       QStringLiteral("Настройки")};
    const QList<QStyle::StandardPixmap> icons{
        QStyle::SP_DirHomeIcon,        QStyle::SP_DirIcon,
        QStyle::SP_FileIcon,           QStyle::SP_FileDialogDetailedView,
        QStyle::SP_FileDialogListView, QStyle::SP_ComputerIcon,
        QStyle::SP_DriveNetIcon,       QStyle::SP_FileDialogContentsView};
    for (int i = 0; i < labels.size(); ++i) {
        auto *item = new QListWidgetItem(style()->standardIcon(icons[i]), labels[i], navigation_);
        item->setSizeHint(QSize(200, i == 5 ? 48 : 38));
    }
    side->addWidget(navigation_, 1);
    context_ = new QLabel;
    context_->setTextFormat(Qt::PlainText);
    context_->setObjectName("experimentContext");
    context_->setWordWrap(true);
    context_->setMinimumHeight(105);
    side->addWidget(context_);
    shell->addWidget(sidebar);
    pages_ = new QStackedWidget;
    shell->addWidget(pages_, 1);
    setCentralWidget(central);
    pages_->addWidget(makeDashboard());
    pages_->addWidget(makeExperiments());
    workspace_ = new WorkspaceWidget(experiments_);
    pages_->addWidget(workspace_);
    pages_->addWidget(makeResults());
    analysis_ = new RunAnalysisWidget;
    pages_->addWidget(analysis_);
    pages_->addWidget(makeSystem());
    pages_->addWidget(makeEnvironment());
    pages_->addWidget(makeSettings());
    connect(navigation_, &QListWidget::currentRowChanged, pages_, &QStackedWidget::setCurrentIndex);
    navigation_->setCurrentRow(0);
    connect(&experiments_, &ExperimentService::changed, this, [this](const QString &firstSourceText) {
        workspace_->refresh(firstSourceText);
        refresh();
    });
    connect(workspace_, &WorkspaceWidget::dirtyChanged, this, &MainWindow::refreshContext);
    connect(workspace_, &WorkspaceWidget::createExperimentRequested, this, &MainWindow::createExperiment);
    connect(workspace_, &WorkspaceWidget::openExperimentRequested, this, &MainWindow::chooseExperimentFile);
    connect(workspace_, &WorkspaceWidget::closeExperimentRequested, this, &MainWindow::closeExperiment);
    connect(workspace_, &WorkspaceWidget::runRequested, this, &MainWindow::run);
    connect(workspace_, &WorkspaceWidget::seriesRequested, this, &MainWindow::runSeries);
    connect(workspace_, &WorkspaceWidget::stopRequested, &execution_, &ExecutionService::cancel);
    connect(&environment_, &EnvironmentService::changed, this, &MainWindow::refreshEnvironment);
    connect(&execution_, &ExecutionService::output, workspace_, &WorkspaceWidget::appendOutput);
    connect(&execution_, &ExecutionService::stateChanged, this, [this](ExecutionState state) {
        workspace_->setExecutionState(state, selectedImplementationAvailable());
        refreshContext();
    });
    connect(&execution_, &ExecutionService::finished, this, [this](const RunResult &r) {
        workspace_->showResult(r);
        refresh();
    });
    connect(&execution_, &ExecutionService::storageError, this, [this](const QString &message) {
        QMessageBox::critical(this, QStringLiteral("Сохранение результата"), message);
    });
    statusBar()->showMessage(
        QStringLiteral("Только доверенный локальный код. Выполнение не изолировано песочницей."));
    workspace_->refresh();
    refresh();
    refreshEnvironment();
}
QWidget *MainWindow::makeDashboard() {
    auto *page = new QWidget;
    auto *layout = pageLayout(page);
    auto *row = new QHBoxLayout;
    row->addWidget(heading("ParallelLab"));
    row->addStretch();
    auto *create =
        new QPushButton(style()->standardIcon(QStyle::SP_FileIcon), QStringLiteral("Новый эксперимент"));
    create->setObjectName("primaryButton");
    connect(create, &QPushButton::clicked, this, &MainWindow::createExperiment);
    row->addWidget(create);
    layout->addLayout(row);
    auto *counts = new QHBoxLayout;
    experimentCount_ = new QLabel;
    runCount_ = new QLabel;
    experimentCount_->setObjectName("statistic");
    runCount_->setObjectName("statistic");
    counts->addWidget(experimentCount_);
    counts->addWidget(runCount_);
    counts->addStretch();
    openCurrent_ = new QPushButton(QStringLiteral("Открыть текущий"));
    connect(openCurrent_, &QPushButton::clicked, this, [this] { setPage(2); });
    counts->addWidget(openCurrent_);
    layout->addLayout(counts);
    availability_ = new QLabel;
    availability_->setObjectName("availability");
    availability_->setWordWrap(true);
    layout->addWidget(availability_);
    layout->addWidget(section(QStringLiteral("Последние эксперименты")));
    recentExperiments_ = table({QStringLiteral("Эксперимент"), QStringLiteral("Обновлён")});
    layout->addWidget(recentExperiments_, 1);
    connect(recentExperiments_, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        openExperiment(recentExperiments_->item(row, 0)->data(Qt::UserRole).toString());
    });
    layout->addWidget(section(QStringLiteral("Последние запуски")));
    recentRuns_ = table({QStringLiteral("Эксперимент"), QStringLiteral("Статус"), QStringLiteral("Время, мс"),
                         QStringLiteral("Дата")});
    layout->addWidget(recentRuns_, 1);
    connect(recentRuns_, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        setPage(3);
        results_->selectRow(row);
    });
    return page;
}
QWidget *MainWindow::makeExperiments() {
    auto *page = new QWidget;
    auto *layout = pageLayout(page);
    auto *row = new QHBoxLayout;
    row->addWidget(heading(QStringLiteral("Эксперименты")));
    row->addStretch();
    auto *open =
        new QPushButton(style()->standardIcon(QStyle::SP_DialogOpenButton), QStringLiteral("Открыть"));
    open->setObjectName("browseExperimentButton");
    connect(open, &QPushButton::clicked, this, &MainWindow::chooseExperimentFile);
    row->addWidget(open);
    auto *create = new QPushButton(QStringLiteral("Новый эксперимент"));
    create->setObjectName("primaryButton");
    connect(create, &QPushButton::clicked, this, &MainWindow::createExperiment);
    row->addWidget(create);
    layout->addLayout(row);
    experimentList_ =
        table({QStringLiteral("Название"), QStringLiteral("Обновлён"), QStringLiteral("Описание")});
    experimentList_->setObjectName("experimentList");
    layout->addWidget(experimentList_);
    connect(experimentList_, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        openExperiment(experimentList_->item(row, 0)->data(Qt::UserRole).toString());
    });
    return page;
}
QWidget *MainWindow::makeResults() {
    auto *page = new QWidget;
    auto *layout = pageLayout(page);
    layout->addWidget(heading(QStringLiteral("Результаты")));
    historyScope_ = new QLabel;
    historyScope_->setObjectName("historyScope");
    historyScope_->setTextFormat(Qt::PlainText);
    historyScope_->setWordWrap(true);
    layout->addWidget(historyScope_);
    historyError_ = new QLabel;
    historyError_->setObjectName("errorLabel");
    historyError_->setTextFormat(Qt::PlainText);
    historyError_->setWordWrap(true);
    historyError_->hide();
    layout->addWidget(historyError_);
    historyEmpty_ = new QLabel(
        QStringLiteral("Сохранённых запусков пока нет. Выполните программу или серию в рабочей области."));
    historyEmpty_->setObjectName("historyEmpty");
    historyEmpty_->setWordWrap(true);
    historyEmpty_->setProperty("panel", true);
    historyEmpty_->setContentsMargins(ThemeManager::Space16, ThemeManager::Space16, ThemeManager::Space16,
                                      ThemeManager::Space16);
    layout->addWidget(historyEmpty_);
    auto *splitter = new QSplitter(Qt::Vertical);
    splitter->setChildrenCollapsible(false);
    resultsPane_ = splitter;
    auto *historyPanel = new QFrame;
    historyPanel->setProperty("panel", true);
    auto *historyLayout = new QVBoxLayout(historyPanel);
    historyLayout->addWidget(section(QStringLiteral("История запусков")));
    results_ = table({QStringLiteral("Дата"), QStringLiteral("Эксперимент"), QStringLiteral("Технология"),
                      QStringLiteral("Статус"), QStringLiteral("Медиана, мс"), QStringLiteral("Повторы"),
                      QStringLiteral("Код"), QStringLiteral("Режим"), QStringLiteral("Серия")});
    results_->setObjectName("resultsTable");
    results_->verticalHeader()->setDefaultSectionSize(32);
    results_->setItemDelegateForColumn(3, new RunStatusDelegate(results_));
    results_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    results_->horizontalHeader()->setStretchLastSection(false);
    historyLayout->addWidget(results_, 1);

    auto *detailsSplitter = new QSplitter(Qt::Horizontal);
    detailsSplitter->setChildrenCollapsible(false);
    auto *detailsPanel = new QFrame;
    detailsPanel->setProperty("panel", true);
    auto *detailsLayout = new QVBoxLayout(detailsPanel);
    detailsLayout->addWidget(section(QStringLiteral("Подробности запуска")));
    resultDetails_ = new QPlainTextEdit;
    resultDetails_->setObjectName("resultDetails");
    resultDetails_->setReadOnly(true);
    detailsLayout->addWidget(resultDetails_, 1);
    detailsSplitter->addWidget(detailsPanel);

    samplesTable_ = table({QStringLiteral("Повтор"), QStringLiteral("Статус"), QStringLiteral("Код"),
                           QStringLiteral("Замер, мс"), QStringLiteral("Процесс, мс")});
    samplesTable_->setObjectName("samplesTable");
    samplesTable_->setAccessibleName(QStringLiteral("Измерения выбранного запуска"));
    samplesTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    samplesTable_->verticalHeader()->setDefaultSectionSize(32);
    detailsSplitter->addWidget(samplesTable_);
    detailsSplitter->setSizes({560, 430});
    splitter->addWidget(historyPanel);
    splitter->addWidget(detailsSplitter);
    splitter->setSizes({230, 360});
    samplesTable_->hide();
    layout->addWidget(splitter, 1);
    layout->addStretch(0);
    connect(results_, &QTableWidget::itemSelectionChanged, this, [this] {
        const int row = results_->currentRow();
        if (row < 0 || row >= shownResults_.size() || results_->selectedItems().isEmpty()) {
            resultDetails_->clear();
            samplesTable_->setRowCount(0);
            samplesTable_->hide();
            return;
        }
        const auto &r = shownResults_[row];
        const auto median = r.representativeTimeMs ? timeText(r) + QStringLiteral(" мс") : timeText(r);
        QStringList lines{
            r.experimentName + " | " + stateName(r.status),
            QStringLiteral("Технология: ") + technologyName(r.technology),
            QStringLiteral("Проверка результата: ") + verificationText(r),
            QStringLiteral("Медиана времени процесса: %1").arg(median),
            QStringLiteral("Метрика: wall-clock process time; включает запуск и завершение процесса."),
            QStringLiteral("\nПараметры запуска"),
            QStringLiteral("Размер матрицы N: %1").arg(r.configuration.size),
            QStringLiteral("Повторы: %1").arg(r.configuration.repetitions),
            QStringLiteral("Тайм-аут: %1 мс").arg(r.configuration.timeoutMs)};
        if (r.configuration.openMpThreads)
            lines.append(QStringLiteral("Потоки OpenMP: %1").arg(*r.configuration.openMpThreads));
        if (r.configuration.mpiProcesses)
            lines.append(QStringLiteral("Процессы MPI: %1").arg(*r.configuration.mpiProcesses));
        if (r.technology == Technology::CudaTranslator) {
            lines.append(QStringLiteral("Среда выполнения кода CUDA: CPU"));
            if (r.configuration.cudaLaunch) {
                const auto formatDimensions = [](const std::array<int, 3> &axis) {
                    return QStringLiteral("%1 × %2 × %3").arg(axis[0]).arg(axis[1]).arg(axis[2]);
                };
                lines.append(QStringLiteral("Виртуальный Grid: ") +
                             formatDimensions(r.configuration.cudaLaunch->grid));
                lines.append(QStringLiteral("Виртуальный Block: ") +
                             formatDimensions(r.configuration.cudaLaunch->block));
            } else {
                lines.append(QStringLiteral("Виртуальные Grid и Block заданы в исходнике."));
            }
        }
        const auto savedVersion = [&](const char *key, const QString &legacy = {}) {
            const auto value = r.snapshot.toolVersions.value(QLatin1String(key)).toString(legacy);
            return value.isEmpty() ? QStringLiteral("Неизвестно") : value;
        };
        lines.append(QStringList{QStringLiteral("Аргументы: ") + r.configuration.arguments.join(" | "),
                                 QStringLiteral("Код завершения: %1").arg(r.exitCode),
                                 QStringLiteral("\nКомпилятор: ") + r.compilerName,
                                 QStringLiteral("Версия GCC: ") + savedVersion("gcc", r.compilerVersion),
                                 QStringLiteral("Флаги: ") + r.compilerFlags.join(' '),
                                 QStringLiteral("SHA-256 исходников: ") + r.sourceHash});
        lines.append(QFileInfo(r.sourceDirectory).isDir()
                         ? QStringLiteral("Копия исходников: ") + r.sourceDirectory
                         : QStringLiteral("Папка копии исходников недоступна: ") + r.sourceDirectory);
        if (r.technology == Technology::OpenMP)
            lines.append(QStringLiteral("Версия OpenMP: ") + savedVersion("openMp"));
        if (r.technology == Technology::MPI)
            lines.append(QStringLiteral("Версия MPI Runtime: ") + savedVersion("mpiRuntime"));
        if (r.technology == Technology::CudaTranslator)
            lines.append(QStringLiteral("Версия CPU-транслятора: ") + savedVersion("cudaCpu"));
        if (!r.seriesId.isEmpty())
            lines.append(QStringLiteral("Идентификатор серии: ") + r.seriesId);
        lines.append(QStringLiteral("\nСохранённые характеристики системы"));
        lines.append(QStringLiteral("Снимок от: ") +
                     (r.snapshot.capturedAt.isValid()
                          ? r.snapshot.capturedAt.toLocalTime().toString(Qt::ISODate)
                          : QStringLiteral("Неизвестно")));
        lines.append(systemLines(r.snapshot));
        fillRunSamplesTable(*samplesTable_, r.samples,
                            r.seriesId.isEmpty() ? 0 : r.configuration.repetitions);
        samplesTable_->setVisible(samplesTable_->rowCount() > 0);
        lines << QStringLiteral("\nСтандартный вывод (stdout)") << r.standardOutput
              << QStringLiteral("\nОшибки (stderr)") << r.standardError << QStringLiteral("\nВывод сборки")
              << r.buildOutput;
        resultDetails_->setPlainText(lines.join('\n'));
    });
    return page;
}
QWidget *MainWindow::makeEnvironment() {
    auto *page = new QWidget;
    auto *layout = pageLayout(page);
    auto *header = new QHBoxLayout;
    header->addWidget(heading(QStringLiteral("Окружение")), 1);
    auto *check = new QPushButton(IconProvider::icon(IconName::Check, ThemeRole::OnAccent),
                                  QStringLiteral("Проверить окружение"));
    check->setObjectName("primaryButton");
    header->addWidget(check);
    layout->addLayout(header);
    connect(check, &QPushButton::clicked, this,
            [this] { environment_.check(settings_.value("compilerPath").toString()); });
    environmentCards_ =
        new InspectionPanel({QStringLiteral("GCC / C++20"), QStringLiteral("OpenMP"),
                             QStringLiteral("MPI Runtime"), QStringLiteral("CUDA-транслятор / CPU")});
    environmentCards_->setObjectName("environmentCards");
    layout->addWidget(environmentCards_);
    layout->addWidget(section(QStringLiteral("Подробная диагностика")));
    environmentInfo_ = new QLabel;
    environmentInfo_->setObjectName("environmentDiagnostics");
    environmentInfo_->setTextFormat(Qt::PlainText);
    environmentInfo_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    environmentInfo_->setWordWrap(true);
    layout->addWidget(environmentInfo_);
    layout->addStretch();
    return inspectionPage(page);
}
QWidget *MainWindow::makeSystem() {
    auto *page = new QWidget;
    auto *layout = pageLayout(page);
    layout->addWidget(heading(QStringLiteral("Характеристики системы")));
    systemCards_ =
        new InspectionPanel({QStringLiteral("Процессор"), QStringLiteral("Оперативная память"),
                             QStringLiteral("Операционная система"), QStringLiteral("Графический адаптер")});
    systemCards_->setObjectName("systemCards");
    layout->addWidget(systemCards_);
    layout->addWidget(section(QStringLiteral("Сведения об оборудовании и системе")));
    systemInfo_ = new QLabel;
    systemInfo_->setObjectName("systemInfo");
    systemInfo_->setTextFormat(Qt::PlainText);
    systemInfo_->setWordWrap(true);
    systemInfo_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(systemInfo_);
    layout->addStretch();
    return inspectionPage(page);
}
QWidget *MainWindow::makeSettings() {
    auto *page = new QWidget;
    auto *layout = pageLayout(page);
    layout->addWidget(heading(QStringLiteral("Настройки")));
    layout->addWidget(section(QStringLiteral("Компилятор GCC")));
    auto *row = new QHBoxLayout;
    compilerPath_ = new QLineEdit(settings_.value("compilerPath").toString());
    compilerPath_->setPlaceholderText(QStringLiteral("Автоматически из PATH"));
    row->addWidget(compilerPath_);
    auto *browse = new QPushButton(QStringLiteral("Обзор…"));
    connect(browse, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("Выбрать g++"));
        if (!path.isEmpty())
            compilerPath_->setText(path);
    });
    row->addWidget(browse);
    layout->addLayout(row);
    auto *save = new QPushButton(QStringLiteral("Сохранить и проверить"));
    save->setObjectName("primaryButton");
    layout->addWidget(save, 0, Qt::AlignLeft);
    connect(save, &QPushButton::clicked, this, [this] {
        settings_.setValue("compilerPath", compilerPath_->text().trimmed());
        environment_.check(compilerPath_->text().trimmed());
    });
    layout->addStretch();
    return page;
}
void MainWindow::fillExperiments(QTableWidget *t, const QVector<Experiment> &list) {
    t->setRowCount(list.size());
    for (int row = 0; row < list.size(); ++row) {
        const auto &e = list[row];
        cell(t, row, 0, e.name);
        t->item(row, 0)->setData(Qt::UserRole, QDir(e.directory).filePath("experiment.json"));
        cell(t, row, 1, e.updatedAt.toLocalTime().toString("dd.MM.yyyy HH:mm"));
        if (t->columnCount() > 2)
            cell(t, row, 2, e.description);
    }
}
void MainWindow::refreshContext() {
    const auto &current = experiments_.current();
    const auto state = workspace_->executionState();
    if (current) {
        context_->setText(QStringLiteral("Текущий эксперимент\n%1\n\n%2\n%3")
                              .arg(current->name, stateName(state),
                                   workspace_->hasChanges() ? QStringLiteral("Есть несохранённые изменения")
                                                            : QStringLiteral("Все изменения сохранены")));
    } else {
        context_->setText(QStringLiteral("Текущий эксперимент\nНе выбран"));
    }
    openCurrent_->setEnabled(current.has_value());
    workspace_->setExecutionState(state, selectedImplementationAvailable());
}
void MainWindow::refreshExperimentSelector(const QVector<Experiment> &list) {
    selector_->clear();
    selector_->setPlaceholderText(QStringLiteral("Выберите эксперимент"));
    for (const auto &e : list) {
        selector_->addItem(e.name, e.id);
        selector_->setItemData(selector_->count() - 1, QDir(e.directory).filePath("experiment.json"),
                               experimentPathRole);
    }
    selectCurrentExperiment();
}
void MainWindow::selectCurrentExperiment() {
    const auto &current = experiments_.current();
    selector_->setCurrentIndex(current ? selector_->findData(current->id) : -1);
}
void MainWindow::refresh() {
    QString error;
    const auto list = experiments_.list(&error);
    if (!error.isEmpty())
        statusBar()->showMessage(error);
    fillExperiments(experimentList_, list);
    fillExperiments(recentExperiments_, list.mid(0, 5));
    experimentCount_->setText(QStringLiteral("Эксперименты: %1").arg(list.size()));
    runCount_->setText(QStringLiteral("Запуски: %1").arg(history_.count()));
    refreshExperimentSelector(list);
    refreshContext();
    refreshResults();
    const auto snapshot = system_.capture();
    systemInfo_->setText(systemLines(snapshot).join('\n'));
    const auto topology = snapshot.logicalCores > 0
                              ? QStringLiteral("Логических ядер: %1").arg(snapshot.logicalCores)
                              : QString{};
    systemCards_->setReading(0, knownValue(snapshot.cpuModel), topology);
    systemCards_->setReading(1, memoryText(snapshot), {});
    systemCards_->setReading(2, knownValue(snapshot.osName), snapshot.architecture);
    systemCards_->setReading(3, knownValue(snapshot.gpuModel), {});
}
void MainWindow::refreshEnvironment() {
    const auto &c = environment_.toolchain();
    const bool checking = environment_.checking();
    const auto setTool = [&](int index, bool available, const QString &path, const QString &version,
                             bool missingBuildTools = false) {
        using State = InspectionPanel::State;
        if (checking) {
            environmentCards_->setReading(index, QStringLiteral("Проверяется"), {}, State::Checking);
        } else if (c.diagnostic.isEmpty()) {
            environmentCards_->setReading(index, QStringLiteral("Не проверено"), {});
        } else if (available) {
            environmentCards_->setReading(index, QStringLiteral("Доступно"), version, State::Available);
        } else if (path.isEmpty() || missingBuildTools) {
            environmentCards_->setReading(index, QStringLiteral("Не настроено"), {}, State::Missing);
        } else {
            environmentCards_->setReading(index, QStringLiteral("Обнаружена ошибка"), {}, State::Error);
        }
    };
    setTool(0, c.available, c.compilerPath, c.compilerVersion);
    setTool(1, c.openMp.available, c.openMp.path, c.openMp.version);
    setTool(2, c.mpi.available && c.hasMpiBuildTools(), c.mpi.path, c.mpi.version,
            c.mpi.available && !c.hasMpiBuildTools());
    setTool(3, c.cudaCpu.available, c.cudaCpu.path, c.cudaCpu.version);
    availability_->setText(
        environment_.checking()
            ? QStringLiteral("Проверка окружения…")
            : QStringLiteral("Sequential C++: %1    |    OpenMP: %2    |    MPI: %3")
                  .arg(c.available ? QStringLiteral("доступен") : QStringLiteral("проверьте окружение"),
                       execution_.canExecute(Technology::OpenMP, c) ? QStringLiteral("доступен")
                                                                    : QStringLiteral("проверьте окружение"),
                       execution_.canExecute(Technology::MPI, c) ? QStringLiteral("доступен")
                                                                 : QStringLiteral("проверьте окружение")));
    const auto toolText = [](const QString &name, bool available, const QString &path, const QString &version,
                             const QString &diagnostic) {
        QStringList lines{
            name + (available ? QStringLiteral(" — доступно") : QStringLiteral(" — недоступно")), diagnostic};
        if (!path.isEmpty())
            lines.append(QStringLiteral("Путь: ") + path);
        if (!version.isEmpty())
            lines.append(QStringLiteral("Версия: ") + version);
        return lines.join('\n');
    };
    QString diagnostics;
    if (environment_.checking()) {
        diagnostics = QStringLiteral("Проверяются GCC, OpenMP, MPI Runtime и CUDA-транслятор / CPU…");
    } else if (c.diagnostic.isEmpty()) {
        diagnostics = QStringLiteral("Проверка окружения ещё не выполнялась.");
    } else {
        QString mpiDiagnostics = c.mpi.diagnostic;
        if (c.mpi.available) {
#ifdef Q_OS_WIN
            mpiDiagnostics += c.hasMpiBuildTools() ? QStringLiteral("\nMicrosoft MPI SDK x64 найден.")
                                                   : QStringLiteral("\nНужен Microsoft MPI SDK x64.");
#else
            mpiDiagnostics += c.hasMpiBuildTools()
                                  ? QStringLiteral("\nОбёртка компилятора: ") + c.mpiCompilerWrapper
                                  : QStringLiteral("\nНужна обёртка компилятора Open MPI (mpic++).");
#endif
        }
        const QStringList tools{toolText(QStringLiteral("GCC / C++20"), c.available, c.compilerPath,
                                         c.compilerVersion, c.diagnostic),
                                toolText(QStringLiteral("OpenMP"), c.openMp.available, c.openMp.path,
                                         c.openMp.version, c.openMp.diagnostic),
                                toolText(QStringLiteral("MPI Runtime"), c.mpi.available, c.mpi.path,
                                         c.mpi.version, mpiDiagnostics),
                                toolText(QStringLiteral("CUDA-транслятор / CPU"), c.cudaCpu.available,
                                         c.cudaCpu.path, c.cudaCpu.version, c.cudaCpu.diagnostic)};
        diagnostics = tools.join("\n\n");
    }
    diagnostics += QStringLiteral("\n\nCUDA Native: следующий выпуск");
    environmentInfo_->setText(diagnostics);
    refreshContext();
}
void MainWindow::refreshResults() {
    QString error;
    const auto currentRow = results_->currentRow();
    const auto previousId =
        currentRow >= 0 && currentRow < shownResults_.size() ? shownResults_.at(currentRow).id : QString{};
    const auto &experiment = experiments_.current();
    shownResults_ = history_.list(experiment ? experiment->id : QString{}, &error);
    analysis_->setRuns(shownResults_);
    historyScope_->setText(experiment ? QStringLiteral("Эксперимент «%1»").arg(experiment->name)
                                      : QStringLiteral("Все эксперименты"));
    historyError_->setText(error);
    historyError_->setVisible(!error.isEmpty());
    historyEmpty_->setVisible(error.isEmpty() && shownResults_.isEmpty());
    resultsPane_->setVisible(!shownResults_.isEmpty());
    if (!error.isEmpty())
        statusBar()->showMessage(error);
    results_->setRowCount(shownResults_.size());
    results_->setColumnHidden(1, experiment.has_value());
    int nextRow = 0;
    for (int row = 0; row < shownResults_.size(); ++row) {
        const auto &r = shownResults_[row];
        if (r.id == previousId)
            nextRow = row;
        cell(results_, row, 0, r.createdAt.toLocalTime().toString("dd.MM.yyyy HH:mm:ss"));
        cell(results_, row, 1, r.experimentName);
        cell(results_, row, 2, technologyName(r.technology));
        cell(results_, row, 3, stateName(r.status));
        results_->item(row, 3)->setData(Qt::UserRole, int(r.status));
        cell(results_, row, 4, timeText(r));
        cell(results_, row, 5, QString::number(r.samples.size()));
        cell(results_, row, 6, QString::number(r.exitCode));
        cell(results_, row, 7, computeModeName(r.technology));
        cell(results_, row, 8, r.seriesId.isEmpty() ? QStringLiteral("—") : r.seriesId.left(8));
        if (!r.seriesId.isEmpty())
            results_->item(row, 8)->setToolTip(r.seriesId);
    }
    recentRuns_->setRowCount(qMin(5, shownResults_.size()));
    for (int row = 0; row < recentRuns_->rowCount(); ++row) {
        const auto &r = shownResults_[row];
        cell(recentRuns_, row, 0, r.experimentName);
        cell(recentRuns_, row, 1, stateName(r.status));
        cell(recentRuns_, row, 2, timeText(r));
        cell(recentRuns_, row, 3, r.createdAt.toLocalTime().toString("dd.MM HH:mm"));
    }
    if (!shownResults_.isEmpty()) {
        results_->clearSelection();
        results_->setCurrentCell(nextRow, 0);
        results_->selectRow(nextRow);
    } else {
        resultDetails_->clear();
        samplesTable_->setRowCount(0);
        samplesTable_->hide();
    }
}
bool MainWindow::canSwitchExperiment() {
    if (!execution_.busy())
        return true;
    statusBar()->showMessage(QStringLiteral("Остановите выполнение перед сменой эксперимента."));
    return false;
}
void MainWindow::createExperiment() {
    if (!canSwitchExperiment())
        return;
    if (!workspace_->confirmLeave())
        return;
    const QString directory = settings_
                                  .value("experimentsDirectory",
                                         QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation))
                                  .toString();
    ExperimentDialog dialog(directory, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    QString error;
    if (!experiments_.create(dialog.experimentName(), dialog.description(), dialog.directory(), &error)) {
        QMessageBox::warning(this, QStringLiteral("Создание эксперимента"), error);
        return;
    }
    settings_.setValue("experimentsDirectory", dialog.directory());
    setPage(2);
}
void MainWindow::chooseExperimentFile() {
    if (!canSwitchExperiment())
        return;
    const QString directory = experiments_.current() ? experiments_.current()->directory
                                                     : settings_.value("experimentsDirectory").toString();
    const QString path = filePicker_(this, directory);
    if (!path.isEmpty())
        openExperiment(path);
}
void MainWindow::closeExperiment() {
    if (!experiments_.current() || !canSwitchExperiment() || !workspace_->confirmLeave())
        return;
    experiments_.closeCurrent();
}
void MainWindow::openExperiment(const QString &path) {
    if (path.isEmpty() || !canSwitchExperiment())
        return;
    QString error;
    std::function<bool()> confirmSwitch;
    if (workspace_->hasChanges())
        confirmSwitch = [this] { return workspace_->confirmLeave(); };
    if (!experiments_.open(path, &error, confirmSwitch)) {
        if (!error.isEmpty()) {
            QMessageBox warning(QMessageBox::Warning, QStringLiteral("Открытие эксперимента"), error,
                                QMessageBox::Ok, this);
            warning.setTextFormat(Qt::PlainText);
            warning.exec();
        }
        return;
    }
    setPage(2);
}
bool MainWindow::selectedImplementationAvailable() const {
    const auto *implementation = workspace_->selectedImplementation();
    return implementation && execution_.canExecute(implementation->technology, environment_.toolchain());
}
bool MainWindow::confirmTrustedCode() {
    if (!settings_.value("trustedCodeAccepted", false).toBool()) {
        if (QMessageBox::warning(
                this, QStringLiteral("Выполнение локального кода"),
                QStringLiteral(
                    "Программа получит права вашей учётной записи и сможет изменять файлы. Запускайте только "
                    "доверенный код. QProcess не является песочницей. Продолжить?"),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
            return false;
        settings_.setValue("trustedCodeAccepted", true);
    }
    return true;
}
void MainWindow::run() {
    if (!selectedImplementationAvailable() || !workspace_->hasValidRunParameters() ||
        !workspace_->saveAll() || !confirmTrustedCode())
        return;
    QString error;
    if (!execution_.start(*experiments_.current(), workspace_->configuration(), environment_.toolchain(),
                          &error, workspace_->selectedImplementation()->id))
        QMessageBox::warning(this, QStringLiteral("Запуск"), error);
}
void MainWindow::runSeries() {
    if (execution_.busy() || !experiments_.current())
        return;
    const auto *implementation = workspace_->selectedImplementation();
    RunSeriesDialog dialog(
        execution_, *experiments_.current(), implementation ? implementation->id : QString{},
        workspace_->configuration(), environment_.toolchain(),
        [this] { return workspace_->saveAll() && confirmTrustedCode(); }, this);
    dialog.exec();
}
void MainWindow::setPage(int index) {
    navigation_->setCurrentRow(index);
}
void MainWindow::closeEvent(QCloseEvent *event) {
    if (execution_.busy()) {
        QMessageBox::information(
            this, QStringLiteral("Выполнение"),
            QStringLiteral("Сначала остановите программу и дождитесь сохранения результата."));
        event->ignore();
        return;
    }
    if (!workspace_->confirmLeave()) {
        event->ignore();
        return;
    }
    settings_.setValue("geometry", saveGeometry());
    event->accept();
}
} // namespace pl
