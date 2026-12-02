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
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHeaderView>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSignalBlocker>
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
bool confirmHistoryDeletion(QWidget *parent, const QString &title, const QString &text) {
    QMessageBox dialog(QMessageBox::Warning, title, text + QStringLiteral("\n\nУдаление необратимо."),
                       QMessageBox::Yes | QMessageBox::Cancel, parent);
    dialog.setTextFormat(Qt::PlainText);
    dialog.button(QMessageBox::Yes)->setText(title);
    dialog.button(QMessageBox::Cancel)->setText(QStringLiteral("Отмена"));
    dialog.setDefaultButton(QMessageBox::Cancel);
    dialog.setEscapeButton(QMessageBox::Cancel);
    return dialog.exec() == QMessageBox::Yes;
}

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
constexpr int navGroupTitleRole = Qt::UserRole + 2;
constexpr int navGroupSeparatorRole = Qt::UserRole + 3;

class SidebarNavigationDelegate final : public QStyledItemDelegate {
  public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override {
        const int width = option.rect.width() > 0 ? option.rect.width() : 204;
        const int headerHeight = headerHeightFor(index);
        const QString text = index.data(Qt::DisplayRole).toString();
        const QFontMetrics fm(ThemeManager::baseFont());
        const int textWidth =
            qMax(80, width - (ItemLeftPadding + ThemeManager::IconSize + IconTextGap + ItemRightPadding));
        const QRect textBounds =
            fm.boundingRect(QRect(0, 0, textWidth, 1000), Qt::AlignLeft | Qt::TextWordWrap, text);
        const int bodyHeight = qMax(36, textBounds.height() + 14);
        return {width, headerHeight + bodyHeight};
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);

        const int headerHeight = headerHeightFor(index);
        if (headerHeight > 0) {
            const QRect headerRect(option.rect.left(), option.rect.top(), option.rect.width(), headerHeight);
            if (index.data(navGroupSeparatorRole).toBool()) {
                painter->setPen(ThemeManager::color(ThemeRole::SidebarBorder));
                painter->drawLine(headerRect.left() + ThemeManager::Space8, headerRect.top() + 3,
                                  headerRect.right() - ThemeManager::Space8, headerRect.top() + 3);
            }
            QFont groupFont = ThemeManager::baseFont();
            groupFont.setPixelSize(ThemeManager::FontSmallPx);
            groupFont.setWeight(QFont::DemiBold);
            painter->setFont(groupFont);
            painter->setPen(ThemeManager::color(ThemeRole::SidebarTextMuted));
            const QRect titleRect = headerRect.adjusted(ThemeManager::Space8, 0, -ThemeManager::Space8, -4);
            painter->drawText(titleRect, Qt::AlignLeft | Qt::AlignBottom,
                              index.data(navGroupTitleRole).toString());
        }

        const QRect itemRect = option.rect.adjusted(0, headerHeight, 0, 0);
        const bool selected = option.state.testFlag(QStyle::State_Selected);
        const bool hovered = option.state.testFlag(QStyle::State_MouseOver);
        const bool hasFocus = option.state.testFlag(QStyle::State_HasFocus);

        const QRectF pillRect = QRectF(itemRect).adjusted(0.5, 0.5, -0.5, -0.5);
        if (selected || hovered) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(
                ThemeManager::color(selected ? ThemeRole::SidebarSelected : ThemeRole::SidebarHover));
            painter->drawRoundedRect(pillRect, ThemeManager::Radius, ThemeManager::Radius);
        }

        if (selected) {
            if (!hasFocus) {
                painter->setPen(QPen(ThemeManager::color(ThemeRole::SidebarBorder), 1.0));
                painter->setBrush(Qt::NoBrush);
                painter->drawRoundedRect(pillRect, ThemeManager::Radius, ThemeManager::Radius);
            }
            const QRectF indicatorRect(itemRect.left() + 3, itemRect.top() + 7, 3.0, itemRect.height() - 14);
            painter->setPen(Qt::NoPen);
            painter->setBrush(ThemeManager::color(ThemeRole::Accent));
            painter->drawRoundedRect(indicatorRect, 1.5, 1.5);
        }

        if (hasFocus) {
            const QColor focusColor = ThemeManager::colorForMode(ThemeRole::FocusOnAccent, ThemeMode::Dark);
            painter->setPen(QPen(focusColor, 1.5));
            painter->setBrush(Qt::NoBrush);
            painter->drawRoundedRect(pillRect.adjusted(0.5, 0.5, -0.5, -0.5), ThemeManager::Radius,
                                     ThemeManager::Radius);
        }

        const QIcon icon = qvariant_cast<QIcon>(index.data(Qt::DecorationRole));
        const QRect iconRect(itemRect.left() + ItemLeftPadding,
                             itemRect.top() + (itemRect.height() - ThemeManager::IconSize) / 2,
                             ThemeManager::IconSize, ThemeManager::IconSize);
        if (!icon.isNull()) {
            const QIcon::Mode iconMode =
                selected ? QIcon::Selected : (hovered ? QIcon::Active : QIcon::Normal);
            icon.paint(painter, iconRect, Qt::AlignCenter, iconMode);
        }

        painter->setFont(ThemeManager::baseFont());
        const QColor textColor = (selected || hovered)
                                     ? ThemeManager::colorForMode(ThemeRole::TextPrimary, ThemeMode::Dark)
                                     : ThemeManager::color(ThemeRole::SidebarText);
        painter->setPen(textColor);
        const QRect textRect(iconRect.right() + 1 + IconTextGap, itemRect.top() + 4,
                             itemRect.right() - (iconRect.right() + 1 + IconTextGap) - ItemRightPadding,
                             itemRect.height() - 8);
        painter->drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextWordWrap,
                          index.data(Qt::DisplayRole).toString());

        painter->restore();
    }

  private:
    static constexpr int ItemLeftPadding = 14;
    static constexpr int IconTextGap = 10;
    static constexpr int ItemRightPadding = 6;

    static int headerHeightFor(const QModelIndex &index) {
        const QString groupTitle = index.data(navGroupTitleRole).toString();
        if (groupTitle.isEmpty())
            return 0;
        return index.data(navGroupSeparatorRole).toBool() ? 28 : 22;
    }
};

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
            painter.setPen(ThemeManager::color(ThemeRole::TextMuted));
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
QFrame *createPanel(int padding = ThemeManager::Space16, int spacing = ThemeManager::Space8) {
    auto *panel = new QFrame;
    panel->setProperty("panel", true);
    auto *layout = new QVBoxLayout(panel);
    layout->setContentsMargins(padding, padding, padding, padding);
    layout->setSpacing(spacing);
    return panel;
}
void updateTableEmptyState(QTableWidget *t, QWidget *emptyHint, bool compactHeight) {
    const int rows = t->rowCount();
    const bool hasRows = rows > 0;
    t->setVisible(hasRows);
    if (emptyHint)
        emptyHint->setVisible(!hasRows);
    if (compactHeight && hasRows) {
        const int headerHeight = qMax(32, t->horizontalHeader()->sizeHint().height());
        const int rowHeight = t->verticalHeader()->defaultSectionSize();
        const int frame = t->frameWidth() * 2 + 2;
        const int totalHeight = headerHeight + rows * rowHeight + frame;
        t->setMinimumHeight(totalHeight);
        t->setMaximumHeight(totalHeight);
    }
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
    t->setWordWrap(false);
    t->setTextElideMode(Qt::ElideRight);
    t->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    t->horizontalHeader()->setStretchLastSection(true);
    t->verticalHeader()->setDefaultSectionSize(36);
    return t;
}
QVBoxLayout *pageLayout(QWidget *page) {
    auto *l = new QVBoxLayout(page);
    l->setContentsMargins(ThemeManager::Space24, 20, ThemeManager::Space24, 20);
    l->setSpacing(ThemeManager::Space12);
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
    setMinimumSize(1040, 640);
    resize(1440, 900);
    auto *central = new QWidget;
    auto *shell = new QHBoxLayout(central);
    shell->setContentsMargins(0, 0, 0, 0);
    shell->setSpacing(0);
    auto *sidebar = new QWidget;
    sidebar->setObjectName("sidebar");
    sidebar->setFixedWidth(ThemeManager::SidebarWidth);
    auto *side = new QVBoxLayout(sidebar);
    side->setContentsMargins(ThemeManager::Space12, ThemeManager::Space16, ThemeManager::Space12,
                             ThemeManager::Space12);
    side->setSpacing(ThemeManager::Space8);
    auto *brandBlock = new QVBoxLayout;
    brandBlock->setContentsMargins(ThemeManager::Space4, 0, ThemeManager::Space4, 0);
    brandBlock->setSpacing(2);
    auto *brand = new QLabel(QStringLiteral("ParallelLab"));
    brand->setObjectName("brand");
    brandBlock->addWidget(brand);
    auto *subtitle = new QLabel(QStringLiteral("Среда параллельных расчётов"));
    subtitle->setObjectName("sidebarMuted");
    brandBlock->addWidget(subtitle);
    side->addLayout(brandBlock);
    selector_ = new QComboBox;
    selector_->setObjectName("experimentSelector");
    selector_->setAccessibleName(QStringLiteral("Текущий эксперимент"));
    selector_->setToolTip(QStringLiteral("Выбор эксперимента из каталога"));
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
    navigation_->setAccessibleName(QStringLiteral("Разделы приложения"));
    navigation_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    navigation_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    navigation_->setMouseTracking(true);
    navigation_->setSpacing(2);
    navigation_->setItemDelegate(new SidebarNavigationDelegate(navigation_));
    struct NavEntry {
        QString label;
        IconName icon;
        QString groupTitle;
        bool separator = false;
    };
    const QVector<NavEntry> navEntries{
        {QStringLiteral("Главная"), IconName::Home, QStringLiteral("Рабочая среда"), false},
        {QStringLiteral("Эксперименты"), IconName::Experiments, {}, false},
        {QStringLiteral("Рабочая область"), IconName::Workspace, {}, false},
        {QStringLiteral("Результаты"), IconName::Results, {}, false},
        {QStringLiteral("Анализ"), IconName::Analysis, {}, false},
        {QStringLiteral("Характеристики системы"), IconName::System, QStringLiteral("Система"), true},
        {QStringLiteral("Окружение"), IconName::Environment, {}, false},
        {QStringLiteral("Настройки"), IconName::Settings, {}, false}};
    for (const auto &entry : navEntries) {
        auto *item = new QListWidgetItem(IconProvider::icon(entry.icon, ThemeRole::SidebarText), entry.label,
                                         navigation_);
        if (!entry.groupTitle.isEmpty())
            item->setData(navGroupTitleRole, entry.groupTitle);
        if (entry.separator)
            item->setData(navGroupSeparatorRole, true);
    }
    side->addWidget(navigation_, 1);
    context_ = new QLabel;
    context_->setTextFormat(Qt::PlainText);
    context_->setObjectName("experimentContext");
    context_->setAccessibleName(QStringLiteral("Состояние текущего эксперимента"));
    context_->setWordWrap(true);
    context_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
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
    connect(&experiments_, &ExperimentService::structureChanged, this, &MainWindow::refresh);
    connect(workspace_, &WorkspaceWidget::dirtyChanged, this, &MainWindow::refreshContext);
    connect(workspace_, &WorkspaceWidget::createExperimentRequested, this, &MainWindow::createExperiment);
    connect(workspace_, &WorkspaceWidget::openExperimentRequested, this, &MainWindow::chooseExperimentFile);
    connect(workspace_, &WorkspaceWidget::closeExperimentRequested, this, &MainWindow::closeExperiment);
    connect(workspace_, &WorkspaceWidget::runRequested, this, [this] { run(false); });
    connect(workspace_, &WorkspaceWidget::compileRequested, this, [this] { run(true); });
    connect(&execution_, &ExecutionService::compilationFinished, workspace_, &WorkspaceWidget::showBuildLog);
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
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, [this] {
        navigation_->viewport()->update();
        if (settingsWarningIcon_) {
            settingsWarningIcon_->setPixmap(
                IconProvider::pixmap(IconName::Warning, QSize(ThemeManager::IconSize, ThemeManager::IconSize),
                                     ThemeRole::Warning));
        }
        syncThemeSelector();
    });
    statusBar()->showMessage(
        QStringLiteral("Только доверенный локальный код. Выполнение не изолировано песочницей."));
    workspace_->refresh();
    refresh();
    refreshEnvironment();
}
QWidget *MainWindow::makeDashboard() {
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *page = new QWidget;
    auto *layout = pageLayout(page);

    auto *header = new QHBoxLayout;
    header->setSpacing(ThemeManager::Space8);
    header->addWidget(heading(QStringLiteral("Обзор")));
    header->addStretch();
    openCurrent_ =
        new QPushButton(IconProvider::icon(IconName::Workspace), QStringLiteral("К рабочей области"));
    openCurrent_->setProperty("secondary", true);
    openCurrent_->setAccessibleName(QStringLiteral("Перейти к текущей рабочей области"));
    openCurrent_->setToolTip(QStringLiteral("Открыть текущий эксперимент в рабочей области"));
    connect(openCurrent_, &QPushButton::clicked, this, [this] { setPage(2); });
    header->addWidget(openCurrent_);
    auto *open = new QPushButton(IconProvider::icon(IconName::Open), QStringLiteral("Открыть эксперимент"));
    open->setObjectName("dashboardOpenExperimentButton");
    open->setProperty("secondary", true);
    open->setAccessibleName(QStringLiteral("Открыть эксперимент"));
    open->setToolTip(QStringLiteral("Выбрать файл experiment.json для открытия"));
    connect(open, &QPushButton::clicked, this, &MainWindow::chooseExperimentFile);
    header->addWidget(open);
    auto *create = new QPushButton(IconProvider::icon(IconName::Add, ThemeRole::OnAccent),
                                   QStringLiteral("Новый эксперимент"));
    create->setObjectName("primaryButton");
    create->setAccessibleName(QStringLiteral("Создать новый эксперимент"));
    create->setToolTip(QStringLiteral("Создать новый эксперимент в каталоге"));
    connect(create, &QPushButton::clicked, this, &MainWindow::createExperiment);
    header->addWidget(create);
    layout->addLayout(header);

    auto *metricsRow = new QHBoxLayout;
    metricsRow->setSpacing(ThemeManager::Space12);
    auto *experimentsCard = createPanel(ThemeManager::Space16, ThemeManager::Space4);
    auto *expCaption = new QLabel(QStringLiteral("Экспериментов в каталоге"));
    expCaption->setProperty("muted", true);
    experimentCount_ = new QLabel;
    experimentCount_->setObjectName("statistic");
    experimentsCard->layout()->addWidget(expCaption);
    experimentsCard->layout()->addWidget(experimentCount_);
    metricsRow->addWidget(experimentsCard, 1);

    auto *runsCard = createPanel(ThemeManager::Space16, ThemeManager::Space4);
    auto *runsCaption = new QLabel(QStringLiteral("Сохранённых запусков"));
    runsCaption->setProperty("muted", true);
    runCount_ = new QLabel;
    runCount_->setObjectName("statistic");
    runsCard->layout()->addWidget(runsCaption);
    runsCard->layout()->addWidget(runCount_);
    metricsRow->addWidget(runsCard, 1);
    layout->addLayout(metricsRow);

    availability_ = new QLabel;
    availability_->setObjectName("availability");
    availability_->setAccessibleName(QStringLiteral("Статус окружения компиляции и запуска"));
    availability_->setWordWrap(true);
    layout->addWidget(availability_);

    auto *recentExperimentsPanel = createPanel(ThemeManager::Space16, ThemeManager::Space8);
    recentExperimentsPanel->layout()->addWidget(section(QStringLiteral("Последние эксперименты")));
    recentExperimentsEmpty_ = new QLabel(QStringLiteral(
        "В каталоге пока нет экспериментов. Нажмите «Новый эксперимент» или «Открыть эксперимент»."));
    recentExperimentsEmpty_->setProperty("muted", true);
    recentExperimentsEmpty_->setWordWrap(true);
    recentExperimentsPanel->layout()->addWidget(recentExperimentsEmpty_);
    recentExperiments_ = table({QStringLiteral("Эксперимент"), QStringLiteral("Обновлён")});
    recentExperiments_->setAccessibleName(QStringLiteral("Последние эксперименты"));
    recentExperiments_->setToolTip(QStringLiteral("Дважды нажмите или нажмите Enter, чтобы открыть"));
    recentExperiments_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    recentExperiments_->horizontalHeader()->setStretchLastSection(false);
    recentExperiments_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    recentExperiments_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    recentExperiments_->installEventFilter(this);
    recentExperimentsPanel->layout()->addWidget(recentExperiments_);
    connect(recentExperiments_, &QTableWidget::cellDoubleClicked, this,
            [this](int row, int) { openExperimentFromTable(recentExperiments_, row); });
    layout->addWidget(recentExperimentsPanel);

    auto *recentRunsPanel = createPanel(ThemeManager::Space16, ThemeManager::Space8);
    recentRunsPanel->layout()->addWidget(section(QStringLiteral("Последние запуски")));
    recentRunsEmpty_ = new QLabel;
    recentRunsEmpty_->setProperty("muted", true);
    recentRunsEmpty_->setWordWrap(true);
    recentRunsPanel->layout()->addWidget(recentRunsEmpty_);
    recentRuns_ = table({QStringLiteral("Эксперимент"), QStringLiteral("Технология"), QStringLiteral("Статус"),
                         QStringLiteral("Время, мс"), QStringLiteral("Дата")});
    recentRuns_->setAccessibleName(QStringLiteral("Последние запуски"));
    recentRuns_->setToolTip(QStringLiteral("Дважды нажмите или нажмите Enter, чтобы перейти к результатам"));
    recentRuns_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    recentRuns_->horizontalHeader()->setStretchLastSection(false);
    recentRuns_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    recentRuns_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    recentRuns_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    recentRuns_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    recentRuns_->horizontalHeader()->setSectionResizeMode(4, QHeaderView::ResizeToContents);
    recentRuns_->setItemDelegateForColumn(2, new RunStatusDelegate(recentRuns_));
    recentRuns_->installEventFilter(this);
    recentRunsPanel->layout()->addWidget(recentRuns_);
    connect(recentRuns_, &QTableWidget::cellDoubleClicked, this,
            [this](int row, int) { openResultFromDashboard(row); });
    layout->addWidget(recentRunsPanel);

    layout->addStretch(1);
    scroll->setWidget(page);
    return scroll;
}
QWidget *MainWindow::makeExperiments() {
    auto *page = new QWidget;
    auto *layout = pageLayout(page);
    auto *row = new QHBoxLayout;
    row->setSpacing(ThemeManager::Space8);
    row->addWidget(heading(QStringLiteral("Эксперименты")));
    row->addStretch();
    auto *open = new QPushButton(IconProvider::icon(IconName::Open), QStringLiteral("Открыть"));
    open->setObjectName("browseExperimentButton");
    open->setAccessibleName(QStringLiteral("Открыть эксперимент из файла"));
    open->setToolTip(QStringLiteral("Выбрать файл experiment.json на диске"));
    connect(open, &QPushButton::clicked, this, &MainWindow::chooseExperimentFile);
    row->addWidget(open);
    auto *create = new QPushButton(IconProvider::icon(IconName::Add, ThemeRole::OnAccent),
                                   QStringLiteral("Новый эксперимент"));
    create->setObjectName("primaryButton");
    create->setAccessibleName(QStringLiteral("Создать новый эксперимент"));
    create->setToolTip(QStringLiteral("Создать новый эксперимент в каталоге"));
    connect(create, &QPushButton::clicked, this, &MainWindow::createExperiment);
    row->addWidget(create);
    layout->addLayout(row);
    experimentsEmpty_ = new QLabel(QStringLiteral(
        "Экспериментов в каталоге пока нет. Нажмите «Новый эксперимент» или «Открыть» (experiment.json)."));
    experimentsEmpty_->setProperty("panel", true);
    experimentsEmpty_->setProperty("muted", true);
    experimentsEmpty_->setWordWrap(true);
    experimentsEmpty_->setContentsMargins(ThemeManager::Space16, ThemeManager::Space16, ThemeManager::Space16,
                                          ThemeManager::Space16);
    layout->addWidget(experimentsEmpty_);
    experimentList_ =
        table({QStringLiteral("Название"), QStringLiteral("Обновлён"), QStringLiteral("Описание")});
    experimentList_->setObjectName("experimentList");
    experimentList_->setAccessibleName(QStringLiteral("Список сохранённых экспериментов"));
    experimentList_->setToolTip(
        QStringLiteral("Дважды нажмите или нажмите Enter, чтобы открыть эксперимент"));
    experimentList_->installEventFilter(this);
    layout->addWidget(experimentList_, 1);
    connect(experimentList_, &QTableWidget::cellDoubleClicked, this,
            [this](int row, int) { openExperimentFromTable(experimentList_, row); });
    return page;
}
QWidget *MainWindow::makeResults() {
    auto *page = new QWidget;
    auto *layout = pageLayout(page);
    auto *header = new QHBoxLayout;
    header->addWidget(heading(QStringLiteral("Результаты")), 1);
    clearHistory_ = new QPushButton(IconProvider::icon(IconName::Clear), QStringLiteral("Очистить историю"));
    clearHistory_->setObjectName("clearRunHistoryButton");
    header->addWidget(clearHistory_);
    layout->addLayout(header);
    connect(clearHistory_, &QPushButton::clicked, this, &MainWindow::clearRunHistory);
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
    results_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(results_, &QTableWidget::customContextMenuRequested, this, &MainWindow::showHistoryMenu);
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
    auto *sampleColumns = samplesTable_->horizontalHeader();
    sampleColumns->setStretchLastSection(false);
    sampleColumns->setMinimumSectionSize(44);
    sampleColumns->setSectionResizeMode(QHeaderView::ResizeToContents);
    sampleColumns->setSectionResizeMode(1, QHeaderView::Stretch);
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
        } else if (r.technology == Technology::CudaNative) {
            lines.append(QStringLiteral("Среда выполнения кода CUDA: GPU"));
            lines.append(QStringLiteral("Grid и Block задаются в исходнике."));
        }
        const auto savedVersion = [&](const char *key, const QString &legacy = {}) {
            const auto value = r.snapshot.toolVersions.value(QLatin1String(key)).toString(legacy);
            return value.isEmpty() ? QStringLiteral("Неизвестно") : value;
        };
        lines.append(QStringList{QStringLiteral("Аргументы: ") + r.configuration.arguments.join(" | "),
                                 QStringLiteral("Код завершения: %1").arg(r.exitCode),
                                 QStringLiteral("\nКомпилятор: ") + r.compilerName,
                                 r.technology == Technology::CudaNative
                                     ? QStringLiteral("Версия nvcc: ") + savedVersion("nvcc", r.compilerVersion)
                                     : QStringLiteral("Версия GCC: ") + savedVersion("gcc", r.compilerVersion),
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
        if (r.technology == Technology::CudaNative)
            lines.append(QStringLiteral("Устройство CUDA: ") + savedVersion("cudaDevice"));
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
                                  QStringLiteral("Сохранить и проверить"));
    check->setObjectName("primaryButton");
    header->addWidget(check);
    layout->addLayout(header);
    layout->addWidget(makeToolchainSettings(check));
    environmentCards_ =
        new InspectionPanel({QStringLiteral("GCC"), QStringLiteral("OpenMP"),
                             QStringLiteral("MPI Runtime"), QStringLiteral("CUDA-транслятор / CPU"),
                             QStringLiteral("CUDA Native / GPU")});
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

    auto *interfaceCard = createPanel(ThemeManager::Space16, ThemeManager::Space12);
    interfaceCard->layout()->addWidget(section(QStringLiteral("Интерфейс")));
    auto *themeRow = new QHBoxLayout;
    themeRow->setSpacing(ThemeManager::Space12);
    auto *themeLabel = new QLabel(QStringLiteral("Тема оформления"));
    themeSelector_ = new QComboBox;
    themeSelector_->setObjectName("themeSelector");
    themeSelector_->setAccessibleName(QStringLiteral("Тема оформления"));
    themeSelector_->setToolTip(QStringLiteral("Выбор тёмной или светлой темы интерфейса"));
    themeSelector_->setMinimumWidth(180);
    themeSelector_->addItem(QStringLiteral("Тёмная"), static_cast<int>(ThemeMode::Dark));
    themeSelector_->addItem(QStringLiteral("Светлая"), static_cast<int>(ThemeMode::Light));
    themeLabel->setBuddy(themeSelector_);
    syncThemeSelector();
    connect(themeSelector_, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index < 0)
            return;
        const auto mode = static_cast<ThemeMode>(themeSelector_->itemData(index).toInt());
        settings_.setValue("appearance/theme", ThemeManager::modeKey(mode));
        ThemeManager::apply(mode);
    });
    auto *themeHint = new QLabel(QStringLiteral("Изменение применяется сразу ко всему интерфейсу."));
    themeHint->setProperty("muted", true);
    themeHint->setWordWrap(true);
    themeRow->addWidget(themeLabel);
    themeRow->addWidget(themeSelector_);
    themeRow->addWidget(themeHint, 1);
    static_cast<QVBoxLayout *>(interfaceCard->layout())->addLayout(themeRow);
    layout->addWidget(interfaceCard);

    auto *sandboxBanner = new QFrame;
    sandboxBanner->setProperty("state", "warning");
    auto *bannerLayout = new QHBoxLayout(sandboxBanner);
    bannerLayout->setContentsMargins(ThemeManager::Space12, ThemeManager::Space12, ThemeManager::Space12,
                                     ThemeManager::Space12);
    bannerLayout->setSpacing(ThemeManager::Space12);
    settingsWarningIcon_ = new QLabel;
    settingsWarningIcon_->setPixmap(IconProvider::pixmap(
        IconName::Warning, QSize(ThemeManager::IconSize, ThemeManager::IconSize), ThemeRole::Warning));
    settingsWarningIcon_->setFixedSize(ThemeManager::IconSize, ThemeManager::IconSize);
    bannerLayout->addWidget(settingsWarningIcon_, 0, Qt::AlignTop);
    auto *sandboxText = new QLabel(QStringLiteral(
        "Только доверенный локальный код. Выполнение программ в ParallelLab не изолировано песочницей."));
    sandboxText->setWordWrap(true);
    bannerLayout->addWidget(sandboxText, 1);
    layout->addWidget(sandboxBanner);
    layout->addStretch();
    return page;
}

QWidget *MainWindow::makeToolchainSettings(QPushButton *save) {
    auto *compilerCard = createPanel(ThemeManager::Space16, ThemeManager::Space8);
    auto *columns = new QHBoxLayout;
    columns->setSpacing(ThemeManager::Space16);
    static_cast<QVBoxLayout *>(compilerCard->layout())->addLayout(columns);
    auto *gcc = new QVBoxLayout;
    auto *native = new QVBoxLayout;
    columns->addLayout(gcc, 1);
    columns->addLayout(native, 1);
    gcc->addWidget(section(QStringLiteral("C++ / OpenMP / MPI")));
    auto *row = new QHBoxLayout;
    row->setSpacing(ThemeManager::Space8);
    compilerPath_ = new QLineEdit(settings_.value("compilerPath").toString());
    compilerPath_->setPlaceholderText(QStringLiteral("Автоматически из PATH"));
    compilerPath_->setAccessibleName(QStringLiteral("Путь к компилятору g++"));
    compilerPath_->setToolTip(QStringLiteral("Путь к исполняемому файлу g++"));
    row->addWidget(compilerPath_, 1);
    auto *browse = new QPushButton(IconProvider::icon(IconName::Folder), QStringLiteral("Обзор…"));
    browse->setProperty("secondary", true);
    browse->setAccessibleName(QStringLiteral("Выбрать исполняемый файл g++"));
    browse->setToolTip(QStringLiteral("Открыть системный диалог выбора компилятора g++"));
    connect(browse, &QPushButton::clicked, this, [this] {
        const QString currentPath = compilerPath_->text().trimmed();
        const QString startDir = currentPath.isEmpty() ? QString{} : QFileInfo(currentPath).absolutePath();
        const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("Выбрать g++"), startDir);
        if (!path.isEmpty())
            compilerPath_->setText(path);
    });
    row->addWidget(browse);
    gcc->addLayout(row);
    auto addStandard = [](QVBoxLayout *column, const QString &name, const QString &objectName,
                          CppStandard selected) {
        auto *standardRow = new QHBoxLayout;
        auto *label = new QLabel(name);
        auto *selector = new QComboBox;
        selector->setObjectName(objectName);
        selector->setAccessibleName(name);
        label->setBuddy(selector);
        for (const auto standard : {CppStandard::Cpp17, CppStandard::Cpp20})
            selector->addItem(cppStandardName(standard), static_cast<int>(standard));
        selector->setCurrentIndex(selector->findData(static_cast<int>(selected)));
        standardRow->addWidget(label);
        standardRow->addWidget(selector, 1);
        column->addLayout(standardRow);
        return selector;
    };
    auto *gccStandard = addStandard(gcc, QStringLiteral("Стандарт C++"), QStringLiteral("gccCppStandardSelector"),
                                   gccCppStandardFromValue(settings_.value("gccCppStandard").toInt()));
    gcc->addStretch();
    native->addWidget(section(QStringLiteral("CUDA Native / GPU")));
    auto *toolkitRow = new QHBoxLayout;
    auto *toolkitLabel = new QLabel(QStringLiteral("CUDA Toolkit"));
    auto *cudaToolkit = new QComboBox;
    cudaToolkit->setObjectName("cudaToolkitSelector");
    cudaToolkit->setAccessibleName(toolkitLabel->text());
    toolkitLabel->setBuddy(cudaToolkit);
    cudaToolkit->addItem(QStringLiteral("Выбрать автоматически"), QString{});
    const auto showAutomaticToolkit = [this, cudaToolkit] {
        QString label = QStringLiteral("Выбрать автоматически");
        QString hint = QStringLiteral("ParallelLab проверит найденные установки CUDA Toolkit.");
        if (settings_.value("nvccPath").toString().isEmpty()) {
            const auto &cuda = environment_.toolchain().cudaNative;
            if (environment_.checking()) {
                label = QStringLiteral("Проверка CUDA Toolkit…");
            } else if (cuda.available) {
                label = QStringLiteral("CUDA %1 (автовыбор)").arg(cuda.version);
                hint = QDir::toNativeSeparators(cuda.path);
            } else if (!cuda.diagnostic.isEmpty()) {
                if (cuda.path.isEmpty())
                    label = QStringLiteral("CUDA Toolkit не обнаружен");
                else if (cuda.version.isEmpty())
                    label = QStringLiteral("Ошибка проверки CUDA Toolkit");
                else
                    label = QStringLiteral("CUDA %1 (ошибка проверки)").arg(cuda.version);
                hint = QStringLiteral("См. подробную диагностику ниже.");
            }
        }
        cudaToolkit->setItemText(0, label);
        cudaToolkit->setItemData(0, hint, Qt::ToolTipRole);
    };
    showAutomaticToolkit();
    connect(&environment_, &EnvironmentService::changed, cudaToolkit, showAutomaticToolkit);
    for (const auto &path : installedCudaToolkitCompilers()) {
        QDir toolkitRoot = QFileInfo(path).absoluteDir();
        toolkitRoot.cdUp();
        auto name = toolkitRoot.dirName();
        if (name.startsWith("cuda-"))
            name.remove(0, 5);
        else if (name.startsWith('v') && name.size() > 1 && name.at(1).isDigit())
            name.remove(0, 1);
        const auto label = !name.isEmpty() && name.front().isDigit()
                               ? QStringLiteral("CUDA %1").arg(name)
                               : QStringLiteral("nvcc (%1)").arg(name);
        cudaToolkit->addItem(label, path);
        cudaToolkit->setItemData(cudaToolkit->count() - 1, QDir::toNativeSeparators(path), Qt::ToolTipRole);
    }
    const int customToolkit = cudaToolkit->count();
    cudaToolkit->addItem(QStringLiteral("Указать путь к nvcc…"));
    toolkitRow->addWidget(toolkitLabel);
    toolkitRow->addWidget(cudaToolkit, 1);
    native->addLayout(toolkitRow);
    nvccPath_ = new QLineEdit(settings_.value("nvccPath").toString());
    nvccPath_->setObjectName("nvccPath");
    nvccPath_->setAccessibleName(QStringLiteral("Путь к nvcc"));
    nvccPath_->setPlaceholderText(QStringLiteral("Исполняемый файл nvcc"));
    auto *customPathRow = new QWidget;
    auto *cudaRow = new QHBoxLayout;
    customPathRow->setLayout(cudaRow);
    cudaRow->setContentsMargins(0, 0, 0, 0);
    auto *browseCuda = new QPushButton(IconProvider::icon(IconName::Folder), QStringLiteral("Обзор…"));
    browseCuda->setAccessibleName(QStringLiteral("Выбрать исполняемый файл nvcc"));
    connect(browseCuda, &QPushButton::clicked, this, [this] {
        const auto current = nvccPath_->text().trimmed();
        const auto start = current.isEmpty() ? qEnvironmentVariable("CUDA_PATH")
                                            : QFileInfo(current).absolutePath();
        const auto path = QFileDialog::getOpenFileName(this, QStringLiteral("Выбрать nvcc"), start);
        if (!path.isEmpty())
            nvccPath_->setText(path);
    });
    cudaRow->addWidget(nvccPath_, 1);
    cudaRow->addWidget(browseCuda);
    native->addWidget(customPathRow);
    const auto savedNvcc = nvccPath_->text().trimmed();
    if (!savedNvcc.isEmpty()) {
        const int knownToolkit = cudaToolkit->findData(QFileInfo(savedNvcc).canonicalFilePath());
        cudaToolkit->setCurrentIndex(knownToolkit > 0 ? knownToolkit : customToolkit);
    }
    customPathRow->setVisible(cudaToolkit->currentIndex() == customToolkit);
    connect(cudaToolkit, &QComboBox::currentIndexChanged, customPathRow, [customPathRow, customToolkit](int index) {
        customPathRow->setVisible(index == customToolkit);
    });
    auto *cudaStandard = addStandard(native, QStringLiteral("Стандарт C++ для nvcc"),
                                    QStringLiteral("cudaCppStandardSelector"),
                                    cudaCppStandardFromValue(settings_.value("cudaCppStandard").toInt()));
    cudaStandard->setToolTip(QStringLiteral("Поддержка стандарта проверяется для выбранной версии Toolkit."));
    save->setToolTip(QStringLiteral("Сохранить настройки компиляторов и проверить окружение"));
    connect(save, &QPushButton::clicked, this, [this, cudaToolkit, cudaStandard, gccStandard, customToolkit] {
        const auto nvcc = cudaToolkit->currentIndex() == customToolkit ? nvccPath_->text().trimmed()
                                                                       : cudaToolkit->currentData().toString();
        const auto standard = cudaCppStandardFromValue(cudaStandard->currentData().toInt());
        const auto hostStandard = gccCppStandardFromValue(gccStandard->currentData().toInt());
        settings_.setValue("compilerPath", compilerPath_->text().trimmed());
        settings_.setValue("nvccPath", nvcc);
        settings_.setValue("cudaCppStandard", static_cast<int>(standard));
        settings_.setValue("gccCppStandard", static_cast<int>(hostStandard));
        environment_.check(compilerPath_->text().trimmed(), nvcc, standard, hostStandard);
    });
    const auto updateToolchainSave = [this, save, cudaToolkit, customToolkit] {
        save->setEnabled(!environment_.checking() &&
                         (cudaToolkit->currentIndex() != customToolkit || !nvccPath_->text().trimmed().isEmpty()));
    };
    connect(&environment_, &EnvironmentService::changed, save, updateToolchainSave);
    connect(cudaToolkit, &QComboBox::currentIndexChanged, save, updateToolchainSave);
    connect(nvccPath_, &QLineEdit::textChanged, save, updateToolchainSave);
    updateToolchainSave();
    return compilerCard;
}

void MainWindow::syncThemeSelector() {
    if (!themeSelector_)
        return;
    const int target = themeSelector_->findData(static_cast<int>(ThemeManager::mode()));
    if (target >= 0 && themeSelector_->currentIndex() != target) {
        const QSignalBlocker blocker(themeSelector_);
        themeSelector_->setCurrentIndex(target);
    }
}
void MainWindow::fillExperiments(QTableWidget *t, const QVector<Experiment> &list) {
    t->setRowCount(list.size());
    for (int row = 0; row < list.size(); ++row) {
        const auto &e = list[row];
        cell(t, row, 0, e.name);
        t->item(row, 0)->setData(Qt::UserRole, QDir(e.directory).filePath("experiment.json"));
        t->item(row, 0)->setToolTip(QDir(e.directory).filePath("experiment.json"));
        cell(t, row, 1, e.updatedAt.toLocalTime().toString("dd.MM.yyyy HH:mm"));
        if (t->columnCount() > 2)
            cell(t, row, 2, e.description);
    }
}
void MainWindow::refreshContext() {
    const auto &current = experiments_.current();
    const auto state = workspace_->executionState();
    if (current) {
        const QString saveText = workspace_->hasChanges() ? QStringLiteral("Есть несохранённые изменения")
                                                          : QStringLiteral("Все изменения сохранены");
        context_->setText(QStringLiteral("Текущий эксперимент\n%1\nСтатус: %2\n%3")
                              .arg(current->name, stateName(state), saveText));
        context_->setToolTip(QStringLiteral("%1\n%2").arg(current->name, current->directory));
    } else {
        context_->setText(QStringLiteral("Текущий эксперимент\nНе выбран\nОткройте или создайте проект"));
        context_->setToolTip(QStringLiteral("Откройте существующий эксперимент или создайте новый"));
    }
    openCurrent_->setEnabled(current.has_value());
    workspace_->setExecutionState(state, selectedImplementationAvailable());
}
void MainWindow::refreshExperimentSelector(const QVector<Experiment> &list) {
    selector_->clear();
    selector_->setPlaceholderText(list.isEmpty() ? QStringLiteral("Нет экспериментов")
                                                 : QStringLiteral("Выберите эксперимент"));
    for (const auto &e : list) {
        selector_->addItem(e.name, e.id);
        const QString manifestPath = QDir(e.directory).filePath("experiment.json");
        selector_->setItemData(selector_->count() - 1, manifestPath, experimentPathRole);
        selector_->setItemData(selector_->count() - 1, manifestPath, Qt::ToolTipRole);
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
    updateTableEmptyState(experimentList_, experimentsEmpty_, false);
    fillExperiments(recentExperiments_, list.mid(0, 5));
    updateTableEmptyState(recentExperiments_, recentExperimentsEmpty_, true);
    const int expTotal = list.size();
    const int runTotal = history_.count();
    experimentCount_->setText(QString::number(expTotal));
    experimentCount_->setAccessibleName(QStringLiteral("Экспериментов в каталоге: %1").arg(expTotal));
    runCount_->setText(QString::number(runTotal));
    runCount_->setAccessibleName(QStringLiteral("Сохранённых запусков: %1").arg(runTotal));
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
    setTool(0, c.available, c.compilerPath,
            QStringLiteral("%1 · %2").arg(cppStandardName(c.gccCppStandard), c.compilerVersion));
    setTool(1, c.openMp.available, c.openMp.path, c.openMp.version);
    setTool(2, c.mpi.available && c.hasMpiBuildTools(), c.mpi.path, c.mpi.version,
            c.mpi.available && !c.hasMpiBuildTools());
    setTool(3, c.cudaCpu.available, c.cudaCpu.path, c.cudaCpu.version);
    const auto cudaVersion = c.cudaNative.version.isEmpty()
                                 ? QString{}
                                 : QStringLiteral("%1 · %2").arg(c.cudaNative.version, cudaCppStandardName(c.cudaCppStandard));
    setTool(4, c.cudaNative.available, c.cudaNative.path, cudaVersion);
    if (checking) {
        availability_->setText(QStringLiteral("Проверка окружения…"));
    } else if (c.diagnostic.isEmpty()) {
        availability_->setText(QStringLiteral("Статус окружения: проверка ещё не выполнялась."));
    } else {
        const auto statusWord = [](bool available) {
            return available ? QStringLiteral("доступен") : QStringLiteral("недоступен");
        };
        availability_->setText(
            QStringLiteral("Sequential C++: %1  |  OpenMP: %2  |  MPI: %3  |  CUDA (CPU): %4  |  CUDA (GPU): %5")
                .arg(statusWord(c.available), statusWord(execution_.canExecute(Technology::OpenMP, c)),
                     statusWord(execution_.canExecute(Technology::MPI, c)),
                     statusWord(execution_.canExecute(Technology::CudaTranslator, c)),
                     statusWord(execution_.canExecute(Technology::CudaNative, c))));
    }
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
        diagnostics = QStringLiteral("Проверяются GCC, OpenMP, MPI Runtime и оба режима CUDA…");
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
        const auto gccTitle = QStringLiteral("GCC / %1").arg(cppStandardName(c.gccCppStandard));
        const QStringList tools{toolText(gccTitle, c.available, c.compilerPath,
                                         c.compilerVersion, c.diagnostic),
                                toolText(QStringLiteral("OpenMP"), c.openMp.available, c.openMp.path,
                                         c.openMp.version, c.openMp.diagnostic),
                                toolText(QStringLiteral("MPI Runtime"), c.mpi.available, c.mpi.path,
                                         c.mpi.version, mpiDiagnostics),
                                toolText(QStringLiteral("CUDA-транслятор / CPU"), c.cudaCpu.available,
                                         c.cudaCpu.path, c.cudaCpu.version, c.cudaCpu.diagnostic),
                                toolText(QStringLiteral("CUDA Native / GPU"), c.cudaNative.available,
                                         c.cudaNative.path, cudaVersion,
                                         c.cudaNativeDevice.isEmpty()
                                             ? c.cudaNative.diagnostic
                                             : c.cudaNative.diagnostic + '\n' + c.cudaNativeDevice)};
        diagnostics = tools.join("\n\n");
    }
    environmentInfo_->setText(diagnostics);
    refreshContext();
}
void MainWindow::refreshResults() {
    QString error;
    const auto currentRow = results_->currentRow();
    const auto previousId =
        currentRow >= 0 && currentRow < shownResults_.size() ? shownResults_.at(currentRow).id : QString{};
    const auto &experiment = experiments_.current();
    const auto experimentId = experiment ? experiment->id : QString{};
    shownResults_ = history_.list(experimentId, &error);
    analysis_->setRuns(shownResults_);
    historyScope_->setText(experiment ? QStringLiteral("Эксперимент «%1»").arg(experiment->name)
                                      : QStringLiteral("Все эксперименты"));
    historyError_->setText(error);
    historyError_->setVisible(!error.isEmpty());
    historyEmpty_->setVisible(error.isEmpty() && shownResults_.isEmpty());
    clearHistory_->setEnabled(!shownResults_.isEmpty() || (!error.isEmpty() && history_.count(experimentId) > 0));
    clearHistory_->setToolTip(experiment ? QStringLiteral("Удалить все записи текущего эксперимента")
                                        : QStringLiteral("Удалить все записи всех экспериментов"));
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
        cell(recentRuns_, row, 1, technologyName(r.technology));
        cell(recentRuns_, row, 2, stateName(r.status));
        recentRuns_->item(row, 2)->setData(Qt::UserRole, int(r.status));
        cell(recentRuns_, row, 3, timeText(r));
        cell(recentRuns_, row, 4, r.createdAt.toLocalTime().toString("dd.MM HH:mm"));
    }
    recentRunsEmpty_->setText(
        experiment
            ? QStringLiteral("Для эксперимента «%1» пока нет запусков. Перейдите в «Рабочая область» и "
                             "запустите расчёт.")
                  .arg(experiment->name)
            : QStringLiteral("Сохранённых запусков пока нет. Откройте эксперимент и выполните запуск в "
                             "рабочей области."));
    updateTableEmptyState(recentRuns_, recentRunsEmpty_, true);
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
void MainWindow::showHistoryMenu(const QPoint &position) {
    const int row = results_->rowAt(position.y());
    if (row < 0 || row >= shownResults_.size())
        return;
    const auto &run = shownResults_.at(row);
    const auto id = run.id;
    const auto description = QStringLiteral("Удалить из истории запуск %1 за %2 в эксперименте «%3»?")
                                 .arg(technologyName(run.technology),
                                      run.createdAt.toLocalTime().toString("dd.MM.yyyy HH:mm:ss"),
                                      run.experimentName);
    results_->setCurrentCell(row, 0);
    QMenu menu(this);
    const auto title = QStringLiteral("Удалить запуск");
    auto *remove = menu.addAction(IconProvider::icon(IconName::Clear), title);
    if (menu.exec(results_->viewport()->mapToGlobal(position)) != remove ||
        !confirmHistoryDeletion(this, title, description))
        return;

    QString error;
    if (!history_.removeRun(id, &error)) {
        QMessageBox::warning(this, title, error);
        return;
    }
    refresh();
    statusBar()->showMessage(QStringLiteral("Запуск удалён из истории"), 5000);
}

void MainWindow::clearRunHistory() {
    const auto &experiment = experiments_.current();
    const auto id = experiment ? experiment->id : QString{};
    const auto scope = experiment ? QStringLiteral("эксперимента «%1»").arg(experiment->name)
                                  : QStringLiteral("всех экспериментов");
    const auto title = QStringLiteral("Очистить историю");
    if (!confirmHistoryDeletion(this, title,
                                QStringLiteral("Удалить все записи запусков %1?").arg(scope)))
        return;

    QString error;
    if (!history_.clearHistory(id, &error)) {
        QMessageBox::warning(this, title, error);
        return;
    }
    refresh();
    statusBar()->showMessage(QStringLiteral("История запусков очищена"), 5000);
}

void MainWindow::openExperimentFromTable(const QTableWidget *t, int row) {
    if (!t || row < 0 || row >= t->rowCount())
        return;
    if (const auto *item = t->item(row, 0))
        openExperiment(item->data(Qt::UserRole).toString());
}
void MainWindow::openResultFromDashboard(int row) {
    if (row < 0 || row >= results_->rowCount())
        return;
    setPage(3);
    results_->setCurrentCell(row, 0);
    results_->selectRow(row);
}
bool MainWindow::eventFilter(QObject *watched, QEvent *event) {
    if (event->type() == QEvent::KeyPress) {
        const auto *keyEvent = static_cast<QKeyEvent *>(event);
        if (keyEvent->key() == Qt::Key_Return || keyEvent->key() == Qt::Key_Enter) {
            if (watched == experimentList_) {
                openExperimentFromTable(experimentList_, experimentList_->currentRow());
                return true;
            }
            if (watched == recentExperiments_) {
                openExperimentFromTable(recentExperiments_, recentExperiments_->currentRow());
                return true;
            }
            if (watched == recentRuns_) {
                openResultFromDashboard(recentRuns_->currentRow());
                return true;
            }
        }
    }
    return QMainWindow::eventFilter(watched, event);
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
    if (!experiments_.create(dialog.experimentName(), dialog.description(), dialog.directory(), &error,
                             dialog.includeCudaNative())) {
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
void MainWindow::run(bool compileOnly) {
    if (!selectedImplementationAvailable() || !workspace_->hasValidRunParameters() ||
        !workspace_->saveAll() || !confirmTrustedCode())
        return;
    QString error;
    const auto &experiment = *experiments_.current();
    const auto configuration = workspace_->configuration();
    const auto &tools = environment_.toolchain();
    const auto &implementation = workspace_->selectedImplementation()->id;
    const bool started = compileOnly ? execution_.compile(experiment, configuration, tools, &error,
                                                         implementation)
                                     : execution_.start(experiment, configuration, tools, &error,
                                                        implementation);
    if (!started)
        QMessageBox::warning(this, compileOnly ? QStringLiteral("Компиляция") : QStringLiteral("Запуск"),
                             error);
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
