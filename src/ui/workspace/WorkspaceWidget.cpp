#include "WorkspaceWidget.h"
#include "execution/cuda/CudaCpuTranslator.h"
#include "ui/theme/IconProvider.h"
#include "ui/theme/ThemeManager.h"
#include <QCheckBox>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QGridLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMenu>
#include <QProcess>
#include <QPushButton>
#include <QScrollArea>
#include <QSet>
#include <QShortcut>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>
#include <QtConcurrentRun>
#include <algorithm>
#include <memory>
namespace pl {
namespace {
constexpr int folderPathRole = Qt::UserRole + 1;
constexpr int projectIdRole = Qt::UserRole + 2;
constexpr int expansionKeyRole = Qt::UserRole + 3;

QString projectFolder(const Implementation &project) {
    auto directory = QFileInfo(QDir::cleanPath(project.sourceFiles.first())).path();
    const auto belongs = [&directory](const QString &path) {
        return QDir::cleanPath(path).startsWith(directory + '/');
    };
    while (directory != "." &&
           (!std::all_of(project.sourceFiles.begin(), project.sourceFiles.end(), belongs) ||
            !std::all_of(project.sourceDirectories.begin(), project.sourceDirectories.end(),
                         [&](const QString &path) { return path == directory || belongs(path); })))
        directory = QFileInfo(directory).path();
    return directory == "." ? QString{} : directory;
}

QToolButton *explorerButton(IconName icon, const QString &label, const QString &name) {
    auto *button = new QToolButton;
    button->setObjectName(name);
    button->setProperty("explorerAction", true);
    button->setIcon(IconProvider::icon(icon));
    button->setIconSize(QSize(ThemeManager::IconSize, ThemeManager::IconSize));
    button->setToolTip(label);
    button->setAccessibleName(label);
    button->setFocusPolicy(Qt::StrongFocus);
    button->setFixedSize(28, 28);
    return button;
}

QMessageBox::StandardButton confirmDraft(QWidget *parent, const QString &title, const QString &text) {
    QMessageBox dialog(QMessageBox::Question, title, text,
                       QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, parent);
    dialog.button(QMessageBox::Save)->setText(QStringLiteral("Сохранить"));
    dialog.button(QMessageBox::Discard)->setText(QStringLiteral("Не сохранять"));
    dialog.button(QMessageBox::Cancel)->setText(QStringLiteral("Отмена"));
    dialog.setDefaultButton(QMessageBox::Save);
    dialog.setEscapeButton(QMessageBox::Cancel);
    return static_cast<QMessageBox::StandardButton>(dialog.exec());
}
} // namespace

WorkspaceWidget::WorkspaceWidget(ExperimentService &experiments, QWidget *parent)
    : QWidget(parent), experiments_(experiments) {
    setObjectName("workspacePage");
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    content_ = new QStackedWidget;
    root->addWidget(content_);

    emptyPage_ = new QWidget;
    emptyPage_->setObjectName("emptyWorkspace");
    auto *emptyLayout = new QVBoxLayout(emptyPage_);
    emptyLayout->addStretch();
    auto *emptyTitle = new QLabel(QStringLiteral("Решение не открыто"));
    emptyTitle->setObjectName("pageTitle");
    emptyLayout->addWidget(emptyTitle, 0, Qt::AlignHCenter);
    auto *emptyHint =
        new QLabel(QStringLiteral("Создайте решение или откройте сохранённое, чтобы работать с кодом."));
    emptyHint->setObjectName("mutedLabel");
    emptyHint->setWordWrap(true);
    emptyHint->setAlignment(Qt::AlignCenter);
    emptyLayout->addWidget(emptyHint);
    auto *actions = new QHBoxLayout;
    actions->addStretch();
    auto *create = new QPushButton(IconProvider::icon(IconName::Add, ThemeRole::OnAccent),
                                   QStringLiteral("Новое решение"));
    create->setObjectName("primaryButton");
    connect(create, &QPushButton::clicked, this, &WorkspaceWidget::createExperimentRequested);
    actions->addWidget(create);
    auto *open = new QPushButton(IconProvider::icon(IconName::Open), QStringLiteral("Открыть решение"));
    open->setObjectName("openFromEmptyWorkspaceButton");
    connect(open, &QPushButton::clicked, this, &WorkspaceWidget::openExperimentRequested);
    actions->addWidget(open);
    actions->addStretch();
    emptyLayout->addLayout(actions);
    emptyLayout->addStretch();
    content_->addWidget(emptyPage_);

    editorPage_ = new QWidget;
    content_->addWidget(editorPage_);
    auto *layout = new QVBoxLayout(editorPage_);
    layout->setContentsMargins(ThemeManager::Space16, ThemeManager::Space12, ThemeManager::Space16,
                               ThemeManager::Space8);
    layout->setSpacing(ThemeManager::Space8);
    auto *header = new QHBoxLayout;
    header->setSpacing(ThemeManager::Space8);
    title_ = new QLabel;
    title_->setTextFormat(Qt::PlainText);
    title_->setObjectName("pageTitle");
    title_->setMinimumWidth(0);
    title_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    header->addWidget(title_, 1);
    auto *createProject = new QPushButton(IconProvider::icon(IconName::Add), QStringLiteral("Новое решение"));
    createProject->setObjectName("newWorkspaceProject");
    connect(createProject, &QPushButton::clicked, this, &WorkspaceWidget::createExperimentRequested);
    header->addWidget(createProject);
    auto *save = new QPushButton(IconProvider::icon(IconName::Save), QStringLiteral("Сохранить"));
    save->setToolTip(QStringLiteral("Сохранить все исходники (Ctrl+S)"));
    connect(save, &QPushButton::clicked, this, [this] { saveAll(); });
    header->addWidget(save);
    auto *closeExperiment =
        new QPushButton(IconProvider::icon(IconName::Close), QStringLiteral("Закрыть решение"));
    closeExperiment->setObjectName("closeExperimentButton");
    connect(closeExperiment, &QPushButton::clicked, this, &WorkspaceWidget::closeExperimentRequested);
    header->addWidget(closeExperiment);
    layout->addLayout(header);

    auto *toolbar = new QHBoxLayout;
    toolbar->setSpacing(ThemeManager::Space8);
    batch_ = new QPushButton(IconProvider::icon(IconName::Experiments), QStringLiteral("Серия"));
    batch_->setObjectName("runSeriesButton");
    connect(batch_, &QPushButton::clicked, this, &WorkspaceWidget::seriesRequested);
    toolbar->addWidget(batch_);
    cudaPreview_ = new QPushButton(IconProvider::icon(IconName::Code), QStringLiteral("Сгенерировать C++17"));
    cudaPreview_->setObjectName("cudaPreviewButton");
    connect(cudaPreview_, &QPushButton::clicked, this, &WorkspaceWidget::previewCudaTranslation);
    toolbar->addWidget(cudaPreview_);
    toolbar->addStretch();
    stop_ = new QPushButton(IconProvider::icon(IconName::Stop, ThemeRole::Error), QStringLiteral("Остановить"));
    stop_->setObjectName("stopButton");
    stop_->setEnabled(false);
    toolbar->addWidget(stop_);
    connect(stop_, &QPushButton::clicked, this, &WorkspaceWidget::stopRequested);
    compile_ = new QPushButton(IconProvider::icon(IconName::Compile), QStringLiteral("Компилировать"));
    compile_->setObjectName("compileButton");
    compile_->setToolTip(QStringLiteral("Собрать текущую реализацию без выполнения программы"));
    connect(compile_, &QPushButton::clicked, this, &WorkspaceWidget::compileRequested);
    toolbar->addWidget(compile_);
    run_ = new QPushButton(IconProvider::icon(IconName::Play, ThemeRole::OnAccent), QStringLiteral("Запустить"));
    run_->setObjectName("runButton");
    run_->setEnabled(false);
    toolbar->addWidget(run_);
    connect(run_, &QPushButton::clicked, this, &WorkspaceWidget::runRequested);
    layout->addLayout(toolbar);
    auto *vertical = new QSplitter(Qt::Vertical);
    auto *horizontal = new QSplitter(Qt::Horizontal);
    vertical->setChildrenCollapsible(false);
    horizontal->setChildrenCollapsible(false);
    auto *sources = new QWidget;
    sources->setMinimumWidth(192);
    sources->setMaximumWidth(400);
    auto *sourceLayout = new QVBoxLayout(sources);
    sourceLayout->setContentsMargins(0, 0, 0, 0);
    sourceLayout->setSpacing(ThemeManager::Space8);
    auto *explorerHeader = new QHBoxLayout;
    explorerHeader->setContentsMargins(ThemeManager::Space4, 0, ThemeManager::Space4, 0);
    explorerHeader->setSpacing(ThemeManager::Space4);
    auto *explorerTitle = new QLabel(QStringLiteral("Проводник"));
    explorerTitle->setObjectName("sectionTitle");
    explorerHeader->addWidget(explorerTitle, 1);
    newProject_ = explorerButton(IconName::Add, QStringLiteral("Добавить проект в решение"),
                                 QStringLiteral("addSolutionProject"));
    newFile_ = explorerButton(IconName::FilePlus, QStringLiteral("Новый файл"), QStringLiteral("newProjectFile"));
    newFolder_ = explorerButton(IconName::FolderPlus, QStringLiteral("Новая папка"),
                                QStringLiteral("newProjectFolder"));
    explorerHeader->addWidget(newProject_);
    explorerHeader->addWidget(newFile_);
    explorerHeader->addWidget(newFolder_);
    sourceLayout->addLayout(explorerHeader);
    connect(newProject_, &QToolButton::clicked, this, &WorkspaceWidget::addProject);
    connect(newFile_, &QToolButton::clicked, this,
            [this] { createExplorerEntry(ExperimentService::EntryKind::File); });
    connect(newFolder_, &QToolButton::clicked, this,
            [this] { createExplorerEntry(ExperimentService::EntryKind::Directory); });
    technologies_ = new QComboBox;
    technologies_->setObjectName("implementationSelector");
    technologies_->setAccessibleName(QStringLiteral("Активный проект"));
    technologies_->setToolTip(QStringLiteral("Выберите проект для редактирования и запуска"));
    technologies_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    technologies_->setMinimumContentsLength(14);
    sourceLayout->addWidget(technologies_);
    files_ = new QTreeWidget;
    files_->setHeaderLabel(QStringLiteral("Файлы эксперимента"));
    files_->setHeaderHidden(true);
    files_->setAccessibleName(QStringLiteral("Дерево решения, проектов и файлов"));
    files_->setObjectName("fileTree");
    files_->setContextMenuPolicy(Qt::CustomContextMenu);
    files_->setIndentation(ThemeManager::Space16);
    connect(files_, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint &point) {
        auto *item = files_->itemAt(point);
        files_->setCurrentItem(item ? item : files_->topLevelItem(0));
        QMenu menu(this);
        auto *file = menu.addAction(newFile_->icon(), newFile_->accessibleName(), newFile_, &QToolButton::click);
        auto *folder = menu.addAction(newFolder_->icon(), newFolder_->accessibleName(), newFolder_, &QToolButton::click);
        file->setEnabled(newFile_->isEnabled());
        folder->setEnabled(newFolder_->isEnabled());
        menu.addSeparator();
        auto *project = menu.addAction(newProject_->icon(), newProject_->accessibleName(),
                                       newProject_, &QToolButton::click);
        project->setEnabled(newProject_->isEnabled());
        menu.exec(files_->viewport()->mapToGlobal(point));
    });
    sourceLayout->addWidget(files_, 1);
    connect(technologies_, &QComboBox::activated, this, [this](int index) {
        selectImplementation(index);
    });
    editors_ = new QTabWidget;
    editors_->setObjectName("editorTabs");
    editors_->setDocumentMode(true);
    editors_->setTabsClosable(true);
    editors_->setMinimumWidth(260);
    connect(files_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item, int) {
        const auto path = item->data(0, Qt::UserRole).toString();
        const auto id = item->data(0, projectIdRole).toString();
        if (id.isEmpty() || (path.isEmpty() && item->parent() != files_->topLevelItem(0)))
            return;
        selectImplementation(technologies_->findData(id, projectIdRole), path);
    });
    connect(files_, &QTreeWidget::currentItemChanged, this, [this] { updateRunAvailability(); });
    connect(editors_, &QTabWidget::tabCloseRequested, this, [this](int index) {
        auto *editor = qobject_cast<CodeEditor *>(editors_->widget(index));
        if (editor->document()->isModified()) {
            const auto answer = confirmDraft(this, QStringLiteral("Несохранённый файл"),
                                             QStringLiteral("Сохранить изменения перед закрытием?"));
            if (answer == QMessageBox::Cancel)
                return;
            if (answer == QMessageBox::Save && !saveEditor(*editor))
                return;
        }
        editors_->removeTab(index);
        editor->document()->disconnect(this);
        editor->deleteLater();
        emit dirtyChanged();
    });
    auto *settings = new QWidget;
    settings->setObjectName("runSettings");
    auto *right = new QVBoxLayout(settings);
    right->setContentsMargins(ThemeManager::Space12, ThemeManager::Space12, ThemeManager::Space12,
                              ThemeManager::Space12);
    right->setSpacing(ThemeManager::Space8);
    auto *heading = new QLabel(QStringLiteral("Параметры запуска"));
    heading->setObjectName("sectionTitle");
    right->addWidget(heading);
    auto *form = new QFormLayout;
    runForm_ = form;
    form->setVerticalSpacing(ThemeManager::Space4);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setRowWrapPolicy(QFormLayout::WrapAllRows);
    technologyLabel_ = new QLabel;
    technologyLabel_->setObjectName("runTechnology");
    form->addRow(QStringLiteral("Технология"), technologyLabel_);
    size_ = new QLineEdit(RunDraft{}.sizeText);
    size_->setObjectName("problemSize");
    size_->setInputMethodHints(Qt::ImhDigitsOnly);
    form->addRow(QStringLiteral("Размер матрицы N"), size_);
    sizeError_ = new QLabel(QStringLiteral("Введите целое число от 1 до %1.").arg(RunConfiguration::maxSize));
    sizeError_->setObjectName("errorLabel");
    sizeError_->setWordWrap(true);
    sizeError_->hide();
    form->addRow(sizeError_);
    repeats_ = new QLineEdit(RunDraft{}.repetitionsText);
    repeats_->setObjectName("repetitionCount");
    repeats_->setInputMethodHints(Qt::ImhDigitsOnly);
    form->addRow(QStringLiteral("Повторы"), repeats_);
    repetitionsError_ =
        new QLabel(QStringLiteral("Введите целое число от 1 до %1.").arg(RunConfiguration::maxRepetitions));
    repetitionsError_->setObjectName("errorLabel");
    repetitionsError_->setWordWrap(true);
    repetitionsError_->hide();
    form->addRow(repetitionsError_);
    openMpThreads_ = new QLineEdit(RunDraft{}.openMpThreadsText);
    openMpThreads_->setObjectName("openMpThreads");
    openMpThreads_->setInputMethodHints(Qt::ImhDigitsOnly);
    form->addRow(QStringLiteral("Потоки OpenMP"), openMpThreads_);
    openMpThreadsError_ = new QLabel(QStringLiteral("Введите положительное целое число."));
    openMpThreadsError_->setObjectName("errorLabel");
    openMpThreadsError_->setWordWrap(true);
    form->addRow(openMpThreadsError_);
    mpiProcesses_ = new QLineEdit(RunDraft{}.mpiProcessesText);
    mpiProcesses_->setObjectName("mpiProcesses");
    mpiProcesses_->setInputMethodHints(Qt::ImhDigitsOnly);
    form->addRow(QStringLiteral("Процессы MPI"), mpiProcesses_);
    mpiProcessesError_ = new QLabel(QStringLiteral("Введите положительное целое число."));
    mpiProcessesError_->setObjectName("errorLabel");
    mpiProcessesError_->setWordWrap(true);
    form->addRow(mpiProcessesError_);
    cudaDimensions_ = new QWidget;
    auto *cudaLayout = new QGridLayout(cudaDimensions_);
    cudaLayout->setContentsMargins(0, 0, 0, 0);
    overrideCudaLaunch_ = new QCheckBox(QStringLiteral("Задать Grid и Block"));
    overrideCudaLaunch_->setObjectName("overrideCudaLaunch");
    overrideCudaLaunch_->setToolTip(
        QStringLiteral("При выключенном флажке используются размеры в исходнике."));
    cudaLayout->addWidget(overrideCudaLaunch_, 0, 0, 1, 4);
    cudaLayout->addWidget(new QLabel(QStringLiteral("Grid")), 2, 0);
    cudaLayout->addWidget(new QLabel(QStringLiteral("Block")), 3, 0);
    const QStringList axisNames{"X", "Y", "Z"};
    for (int axis = 0; axis < 3; ++axis) {
        cudaLayout->addWidget(new QLabel(axisNames[axis]), 1, axis + 1);
        for (int group = 0; group < 2; ++group) {
            auto *field = new QLineEdit("1");
            const auto name =
                (group == 0 ? QStringLiteral("Grid ") : QStringLiteral("Block ")) + axisNames[axis];
            field->setObjectName((group == 0 ? QStringLiteral("cudaGrid") : QStringLiteral("cudaBlock")) +
                                 axisNames[axis]);
            field->setAccessibleName(name);
            field->setInputMethodHints(Qt::ImhDigitsOnly);
            field->setMaximumWidth(60);
            cudaAxes_[group * 3 + axis] = field;
            cudaLayout->addWidget(field, group + 2, axis + 1);
        }
    }
    cudaDimensionsError_ = new QLabel(QStringLiteral(
        "Проверьте оси 1–65 535, до 1024 элементов блока и до 16 777 216 виртуальных потоков на запуск."));
    cudaDimensionsError_->setObjectName("errorLabel");
    cudaDimensionsError_->setWordWrap(true);
    cudaLayout->addWidget(cudaDimensionsError_, 4, 0, 1, 4);
    form->addRow(cudaDimensions_);
    timeout_ = new QSpinBox;
    timeout_->setRange(1, 300);
    timeout_->setValue(10);
    timeout_->setSuffix(QStringLiteral(" с"));
    form->addRow(QStringLiteral("Тайм-аут процесса"), timeout_);
    arguments_ = new QLineEdit;
    arguments_->setObjectName("runArguments");
    arguments_->setMaxLength(8192);
    arguments_->setToolTip(
        QStringLiteral("Аргументы после N. Для значений с пробелами используйте двойные кавычки."));
    form->addRow(QStringLiteral("Дополнительные аргументы"), arguments_);
    connect(size_, &QLineEdit::textChanged, this, &WorkspaceWidget::updateRunAvailability);
    connect(repeats_, &QLineEdit::textChanged, this, &WorkspaceWidget::updateRunAvailability);
    connect(openMpThreads_, &QLineEdit::textChanged, this, &WorkspaceWidget::updateRunAvailability);
    connect(mpiProcesses_, &QLineEdit::textChanged, this, &WorkspaceWidget::updateRunAvailability);
    connect(overrideCudaLaunch_, &QCheckBox::toggled, this, &WorkspaceWidget::updateRunAvailability);
    for (auto *axis : cudaAxes_)
        connect(axis, &QLineEdit::textChanged, this, &WorkspaceWidget::updateRunAvailability);
    right->addLayout(form);
    auto *measurement = new QLabel(QStringLiteral("Wall-clock process time\nМедиана успешных повторов"));
    measurement->setObjectName("mutedLabel");
    measurement->setWordWrap(true);
    right->addWidget(measurement);
    right->addStretch();
    horizontal->addWidget(sources);
    horizontal->addWidget(editors_);
    auto *settingsScroll = new QScrollArea;
    settingsScroll->setObjectName("runSettingsScroll");
    settingsScroll->setWidgetResizable(true);
    settingsScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    settingsScroll->setMinimumWidth(224);
    settingsScroll->setMaximumWidth(310);
    settingsScroll->setWidget(settings);
    horizontal->addWidget(settingsScroll);
    horizontal->setStretchFactor(1, 1);
    horizontal->setSizes({248, 600, 254});
    auto *consolePanel = new QWidget;
    auto *consoleLayout = new QVBoxLayout(consolePanel);
    consoleLayout->setContentsMargins(0, 0, 0, 0);
    auto *clear = new QPushButton(IconProvider::icon(IconName::Clear), QStringLiteral("Очистить"));
    clear->setToolTip(QStringLiteral("Очистить вывод всех вкладок"));
    consoleTabs_ = new QTabWidget;
    consoleTabs_->setObjectName("consoleTabs");
    consoleTabs_->setCornerWidget(clear, Qt::TopRightCorner);
    for (const QString &name : {QStringLiteral("Консоль"), QStringLiteral("Ошибки"), QStringLiteral("Сборка"),
                                QStringLiteral("Результаты")}) {
        auto *console = new QPlainTextEdit;
        console->setReadOnly(true);
        console->setMaximumBlockCount(2500);
        console->setObjectName(name == QStringLiteral("Ошибки") ? "errorConsole" : "console");
        consoles_.append(console);
        consoleTabs_->addTab(console, name);
    }
    consoleTabs_->setTabToolTip(0, QStringLiteral("Запуск и стандартный вывод программы (stdout)"));
    consoleTabs_->setTabToolTip(1, QStringLiteral("Диагностика запуска и ошибки программы (stderr)"));
    consoleTabs_->setTabToolTip(2, QStringLiteral("Команда, вывод и ошибки компилятора"));
    connect(clear, &QPushButton::clicked, this, &WorkspaceWidget::clearOutput);
    consoleLayout->addWidget(consoleTabs_);
    vertical->addWidget(horizontal);
    vertical->addWidget(consolePanel);
    vertical->setStretchFactor(0, 3);
    vertical->setStretchFactor(1, 1);
    vertical->setSizes({480, 180});
    layout->addWidget(vertical);
    status_ = new QLabel(QStringLiteral("UTF-8"));
    status_->setObjectName("mutedLabel");
    layout->addWidget(status_);
    auto *shortcut = new QShortcut(QKeySequence::Save, this);
    connect(shortcut, &QShortcut::activated, this, [this] { saveAll(); });
    updateRunAvailability();
}
void WorkspaceWidget::openFile(const QString &relative, const std::optional<QString> &preparedText) {
    for (int i = 0; i < editors_->count(); ++i)
        if (editors_->widget(i)->property("relativePath").toString() == relative) {
            editors_->setCurrentIndex(i);
            return;
        }
    QString error;
    const QString text = preparedText ? *preparedText : experiments_.readSource(relative, &error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("Открытие файла"), error);
        return;
    }
    auto *editor = new CodeEditor;
    editor->setObjectName("codeEditor");
    editor->setProperty("relativePath", relative);
    editor->setProperty("savedSourceText", text);
    editor->setPlainText(text);
    editor->document()->setModified(false);
    const int index = editors_->addTab(editor, QFileInfo(relative).fileName());
    editors_->setCurrentIndex(index);
    editors_->setTabToolTip(index, relative);
    connect(editor->document(), &QTextDocument::modificationChanged, this,
            [this, editor, relative](bool modified) {
                const int i = editors_->indexOf(editor);
                if (i >= 0)
                    editors_->setTabText(i, QFileInfo(relative).fileName() + (modified ? " *" : ""));
                emit dirtyChanged();
            });
}
void WorkspaceWidget::refresh(const std::optional<QString> &firstSourceText) {
    const auto &current = experiments_.current();
    switchExperiment(current ? current->id : QString{});
    clearOutput();
    consoleTabs_->setCurrentIndex(0);
    shownState_ = ExecutionState::Idle;
    content_->setCurrentWidget(current ? editorPage_ : emptyPage_);
    implementationId_.clear();
    if (current) {
        title_->setText(current->name);
        title_->setToolTip(current->name);
        technology_ = current->implementations.first().technology;
        implementationId_ = current->implementations.first().id;
    }
    updateProjectSelector();
    showImplementation(firstSourceText);
    updateRunAvailability();
}
const Implementation *WorkspaceWidget::selectedImplementation() const {
    const auto &current = experiments_.current();
    if (current)
        for (const auto &implementation : current->implementations)
            if (implementation.id == implementationId_)
                return &implementation;
    return nullptr;
}
void WorkspaceWidget::updateProjectSelector() {
    technologies_->clear();
    const auto &current = experiments_.current();
    if (!current)
        return;
    for (const auto technology :
         {Technology::Sequential, Technology::OpenMP, Technology::MPI, Technology::CudaTranslator,
          Technology::CudaNative}) {
        bool listed = false;
        for (const auto &project : current->implementations) {
            if (project.technology != technology)
                continue;
            technologies_->addItem(project.displayName(), static_cast<int>(technology));
            const auto index = technologies_->count() - 1;
            technologies_->setItemData(index, project.id, projectIdRole);
            technologies_->setItemData(index, technologyName(technology), Qt::ToolTipRole);
            listed = true;
        }
        if (!listed && technology != Technology::CudaNative) {
            technologies_->addItem(technologyName(technology), static_cast<int>(technology));
            technologies_->setItemData(technologies_->count() - 1, QStringLiteral("Проект этой технологии отсутствует"),
                                       Qt::ToolTipRole);
        }
    }
    const auto active = implementationId_.isEmpty() ? technologies_->findData(static_cast<int>(technology_))
                                                     : technologies_->findData(implementationId_, projectIdRole);
    technologies_->setCurrentIndex(active);
}

void WorkspaceWidget::selectImplementation(int index, const QString &path) {
    if (index < 0 || !technologies_->isEnabled() || translating_)
        return;
    const auto id = technologies_->itemData(index, projectIdRole).toString();
    const auto technology = static_cast<Technology>(technologies_->itemData(index).toInt());
    if (id == implementationId_ && technology == technology_) {
        if (!path.isEmpty())
            openFile(path);
        return;
    }
    const int previousIndex = implementationId_.isEmpty() ? technologies_->findData(static_cast<int>(technology_))
                                                           : technologies_->findData(implementationId_, projectIdRole);
    technologies_->setCurrentIndex(previousIndex);
    std::optional<QString> firstSourceText;
    QString selectedPath;
    for (const auto &implementation : experiments_.current()->implementations) {
        if (implementation.id != id)
            continue;
        QString error;
        selectedPath = path.isEmpty() ? implementation.sourceFiles.first() : path;
        firstSourceText = experiments_.readSource(selectedPath, &error);
        if (!error.isEmpty()) {
            QMessageBox::warning(this, QStringLiteral("Открытие проекта"), error);
            return;
        }
        break;
    }
    if (!confirmLeave())
        return;
    technology_ = technology;
    implementationId_ = id;
    technologies_->setCurrentIndex(index);
    clearOutput();
    consoleTabs_->setCurrentIndex(0);
    shownState_ = ExecutionState::Idle;
    showImplementation(firstSourceText, selectedPath);
    updateRunAvailability();
    emit dirtyChanged();
}
void WorkspaceWidget::showImplementation(const std::optional<QString> &firstSourceText, const QString &path) {
    while (editors_->count()) {
        auto *editor = qobject_cast<CodeEditor *>(editors_->widget(0));
        editors_->removeTab(0);
        editor->document()->disconnect(this);
        editor->deleteLater();
    }
    const auto *implementation = selectedImplementation();
    const auto source = implementation && path.isEmpty() ? implementation->sourceFiles.first() : path;
    rebuildFileTree(source, true);
    if (!source.isEmpty())
        openFile(source, firstSourceText);
}

void WorkspaceWidget::rebuildFileTree(const QString &selectPath, bool preserveExpansion) {
    QSet<QString> collapsed;
    if (preserveExpansion) {
        for (QTreeWidgetItemIterator it(files_); *it; ++it) {
            const auto path = (*it)->data(0, expansionKeyRole);
            if (path.isValid() && (*it)->childCount() > 0 && !(*it)->isExpanded())
                collapsed.insert(path.toString());
        }
    }
    files_->clear();
    if (!experiments_.current())
        return;
    const auto &experiment = *experiments_.current();
    auto *solution = new QTreeWidgetItem(files_, {QStringLiteral("Решение «%1»").arg(experiment.name)});
    solution->setIcon(0, IconProvider::icon(IconName::Workspace));
    solution->setToolTip(0, experiment.directory);
    auto bold = solution->font(0);
    bold.setBold(true);
    solution->setFont(0, bold);
    solution->setExpanded(true);
    QTreeWidgetItem *selected = solution;
    for (const auto &implementation : experiment.implementations) {
        const auto base = projectFolder(implementation);
        const auto key = implementation.id + '/';
        auto *project = new QTreeWidgetItem(solution, {implementation.displayName()});
        project->setIcon(0, IconProvider::icon(IconName::Experiments));
        project->setData(0, projectIdRole, implementation.id);
        project->setData(0, folderPathRole, base);
        project->setData(0, expansionKeyRole, key);
        project->setToolTip(0, technologyName(implementation.technology));
        bold.setBold(implementation.id == implementationId_);
        project->setFont(0, bold);
        if (implementation.id == implementationId_ && selectPath.isEmpty())
            selected = project;
        QHash<QString, QTreeWidgetItem *> directories{{base, project}};
        const auto addDirectory = [&](const QString &path) {
            const auto cleanPath = QDir::cleanPath(path);
            const auto components = base.isEmpty() ? cleanPath : cleanPath.mid(base.size() + 1);
            auto *parent = project;
            auto relative = base;
            for (const auto &component : components.split('/', Qt::SkipEmptyParts)) {
                if (component == ".")
                    continue;
                relative = relative.isEmpty() ? component : relative + '/' + component;
                auto *item = directories.value(relative);
                if (!item) {
                    item = new QTreeWidgetItem(parent, {component});
                    item->setIcon(0, IconProvider::icon(IconName::Folder));
                    item->setData(0, projectIdRole, implementation.id);
                    item->setData(0, folderPathRole, relative);
                    item->setData(0, expansionKeyRole, key + relative);
                    item->setToolTip(0, relative);
                    directories.insert(relative, item);
                }
                parent = item;
            }
            return parent;
        };
        for (const auto &path : implementation.sourceDirectories)
            addDirectory(path);
        if (!selectPath.isEmpty() && directories.contains(selectPath))
            selected = directories.value(selectPath);
        for (const auto &relative : implementation.sourceFiles) {
            auto *item = new QTreeWidgetItem(addDirectory(QFileInfo(relative).path()), {QFileInfo(relative).fileName()});
            item->setIcon(0, IconProvider::icon(IconName::Code));
            item->setData(0, projectIdRole, implementation.id);
            item->setData(0, Qt::UserRole, relative);
            item->setToolTip(0, relative);
            if (relative == selectPath)
                selected = item;
        }
        for (auto *directory : std::as_const(directories))
            directory->setExpanded(!collapsed.contains(directory->data(0, expansionKeyRole).toString()));
    }
    for (auto *parent = selected->parent(); parent; parent = parent->parent())
        parent->setExpanded(true);
    files_->setCurrentItem(selected);
    files_->scrollToItem(selected);
}

void WorkspaceWidget::createExplorerEntry(ExperimentService::EntryKind kind) {
    if (!newFile_->isEnabled())
        return;
    const auto *selected = files_->currentItem();
    if (selected && !selected->data(0, folderPathRole).isValid())
        selected = selected->parent();
    const auto *active = selectedImplementation();
    const auto implementationId = selected ? selected->data(0, projectIdRole).toString() : implementationId_;
    const auto parent = selected ? selected->data(0, folderPathRole).toString()
                                 : (active ? projectFolder(*active) : QString{});
    const bool folder = kind == ExperimentService::EntryKind::Directory;
    const auto title = folder ? QStringLiteral("Новая папка") : QStringLiteral("Новый файл");
    const auto label = folder ? QStringLiteral("Имя папки") : QStringLiteral("Имя файла");
    bool accepted = false;
    const auto name = QInputDialog::getText(this, title, label, QLineEdit::Normal, {}, &accepted);
    if (!accepted)
        return;
    QString error;
    const auto path = experiments_.createEntry(implementationId, parent, name, kind, &error);
    if (path.isEmpty()) {
        QMessageBox::warning(this, title, error);
        return;
    }
    rebuildFileTree(path, true);
    if (!folder && implementationId == implementationId_)
        openFile(path);
}

void WorkspaceWidget::addProject() {
    if (!newProject_->isEnabled())
        return;
    QDialog dialog(this);
    dialog.setObjectName("addProjectDialog");
    dialog.setWindowTitle(QStringLiteral("Новый проект"));
    dialog.setMinimumWidth(360);
    auto *form = new QFormLayout(&dialog);
    auto *name = new QLineEdit;
    name->setObjectName("projectName");
    name->setMaxLength(100);
    auto *technology = new QComboBox;
    technology->setObjectName("projectTechnology");
    for (const auto type : {Technology::Sequential, Technology::OpenMP, Technology::MPI,
                            Technology::CudaNative, Technology::CudaTranslator})
        technology->addItem(technologyName(type), static_cast<int>(type));
    name->setPlaceholderText(technology->currentText());
    connect(technology, &QComboBox::currentTextChanged, name, &QLineEdit::setPlaceholderText);
    form->addRow(QStringLiteral("Название"), name);
    form->addRow(QStringLiteral("Технология"), technology);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Save)->setText(QStringLiteral("Создать"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("Отмена"));
    form->addRow(buttons);
    QString createdId;
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        QString error;
        const auto title = name->text().trimmed();
        createdId = experiments_.addProject(title.isEmpty() ? technology->currentText() : title,
                                            static_cast<Technology>(technology->currentData().toInt()), &error);
        if (createdId.isEmpty()) {
            QMessageBox::warning(&dialog, QStringLiteral("Новый проект"), error);
            return;
        }
        dialog.accept();
    });
    if (dialog.exec() != QDialog::Accepted)
        return;
    updateProjectSelector();
    if (!hasChanges()) {
        selectImplementation(technologies_->findData(createdId, projectIdRole));
    } else {
        const auto *editor = editors_->currentWidget();
        rebuildFileTree(editor ? editor->property("relativePath").toString() : QString{}, true);
    }
}
void WorkspaceWidget::switchExperiment(const QString &id) {
    if (experimentId_ == id)
        return;
    if (!experimentId_.isEmpty()) {
        RunDraft draft{size_->text(),          repeats_->text(),      arguments_->text(),
                       openMpThreads_->text(), mpiProcesses_->text(), timeout_->value()};
        draft.overrideCudaLaunch = overrideCudaLaunch_->isChecked();
        for (std::size_t index = 0; index < cudaAxes_.size(); ++index)
            draft.cudaAxes[index] = cudaAxes_[index]->text();
        runDrafts_.insert(experimentId_, draft);
    }
    experimentId_ = id;
    const auto draft = runDrafts_.value(id);
    size_->setText(draft.sizeText);
    repeats_->setText(draft.repetitionsText);
    timeout_->setValue(draft.timeoutSeconds);
    arguments_->setText(draft.argumentText);
    openMpThreads_->setText(draft.openMpThreadsText);
    mpiProcesses_->setText(draft.mpiProcessesText);
    overrideCudaLaunch_->setChecked(draft.overrideCudaLaunch);
    for (std::size_t index = 0; index < cudaAxes_.size(); ++index)
        cudaAxes_[index]->setText(draft.cudaAxes[index]);
}
void WorkspaceWidget::clearOutput() {
    for (auto *console : consoles_)
        console->clear();
    outputCharacters_ = 0;
    outputTruncated_ = false;
}
bool WorkspaceWidget::hasChanges() const {
    for (int i = 0; i < editors_->count(); ++i)
        if (qobject_cast<CodeEditor *>(editors_->widget(i))->document()->isModified())
            return true;
    return false;
}
bool WorkspaceWidget::saveAll() {
    for (int i = 0; i < editors_->count(); ++i) {
        auto *editor = qobject_cast<CodeEditor *>(editors_->widget(i));
        if (editor->document()->isModified() && !saveEditor(*editor))
            return false;
    }
    return true;
}
bool WorkspaceWidget::saveEditor(CodeEditor &editor) {
    const auto relative = editor.property("relativePath").toString();
    const auto text = editor.toPlainText();
    QString error;
    const auto diskText = experiments_.readSource(relative, &error);
    if (error.isEmpty() && diskText != editor.property("savedSourceText").toString() && diskText != text)
        error = QStringLiteral("Файл изменён на диске. Скопируйте правки и откройте актуальный файл.");
    bool sourceWritten = false;
    const bool saved = error.isEmpty() && experiments_.saveSource(relative, text, &error, &sourceWritten);
    if (sourceWritten)
        editor.setProperty("savedSourceText", text);
    if (!saved) {
        QMessageBox::warning(this, QStringLiteral("Сохранение"),
                             QStringLiteral("%1\n%2").arg(relative, error));
        return false;
    }
    editor.document()->setModified(false);
    return true;
}
void WorkspaceWidget::previewCudaTranslation() {
    const auto *implementation = selectedImplementation();
    if (!implementation || implementation->technology != Technology::CudaTranslator || translating_)
        return;
    const auto showError = [this](const QString &text) {
        auto *message = new QMessageBox(QMessageBox::Warning, QStringLiteral("Трансляция CUDA"), text,
                                        QMessageBox::Ok, this);
        message->setTextFormat(Qt::PlainText);
        message->setAttribute(Qt::WA_DeleteOnClose);
        message->open();
    };
    auto *editor = qobject_cast<CodeEditor *>(editors_->currentWidget());
    QString relative = editor ? editor->property("relativePath").toString() : QString{};
    if (!relative.endsWith(".cu", Qt::CaseInsensitive)) {
        relative.clear();
        for (const auto &file : implementation->sourceFiles)
            if (file.endsWith(".cu", Qt::CaseInsensitive)) {
                relative = file;
                break;
            }
    }
    if (relative.isEmpty()) {
        showError(QStringLiteral("В реализации нет исходного файла .cu."));
        return;
    }
    QString error;
    const bool fromEditor =
        editor && editor->property("relativePath").toString() == relative && editor->document()->isModified();
    const auto source = fromEditor ? editor->toPlainText() : experiments_.readSource(relative, &error);
    if (!error.isEmpty()) {
        showError(error);
        return;
    }
    const auto revision = QCryptographicHash::hash(source.toUtf8(), QCryptographicHash::Sha256).toHex();
    const auto experimentId = experimentId_;
    const auto implementationId = implementation->id;
    auto *watcher = new QFutureWatcher<CudaTranslation>(this);
    translating_ = true;
    updateRunAvailability();
    connect(watcher, &QFutureWatcher<CudaTranslation>::finished, this,
            [this, watcher, showError, relative, revision, experimentId, implementationId, fromEditor] {
                const auto result = watcher->result();
                watcher->deleteLater();
                translating_ = false;
                updateRunAvailability();
                const auto *active = selectedImplementation();
                if (experimentId_ != experimentId || !active || active->id != implementationId)
                    return;
                if (!result.error.isEmpty()) {
                    showError(result.error);
                    return;
                }
                const auto directory = std::make_shared<QTemporaryDir>();
                if (!directory->isValid()) {
                    showError(QStringLiteral("Не удалось создать каталог просмотра C++17."));
                    return;
                }
                const auto path = directory->filePath("generated.cpp");
                QString error;
                if (!writeCudaTranslation(directory->path(), "generated.cpp", result.source, error)) {
                    showError(error);
                    return;
                }
                auto *dialog = new QDialog(this);
                dialog->setObjectName("cudaTranslationDialog");
                dialog->setProperty("generatedFile", path);
                dialog->setWindowTitle(QStringLiteral("C++17 для CUDA-транслятора / CPU"));
                dialog->resize(820, 570);
                dialog->setAttribute(Qt::WA_DeleteOnClose);
                connect(dialog, &QObject::destroyed, this, [directory] {});
                auto *layout = new QVBoxLayout(dialog);
                auto *origin = new QLabel(
                    QStringLiteral("Исходник: %1%2\nSHA-256: %3\nФайл C++17: %4")
                        .arg(relative, fromEditor ? QStringLiteral(" (буфер редактора)") : QString{},
                             QString::fromLatin1(revision), path));
                origin->setObjectName("cudaTranslationOrigin");
                origin->setTextFormat(Qt::PlainText);
                origin->setTextInteractionFlags(Qt::TextSelectableByMouse);
                origin->setWordWrap(true);
                layout->addWidget(origin);
                auto *generatedEditor = new CodeEditor;
                generatedEditor->setObjectName("translatedCode");
                generatedEditor->setPlainText(result.source);
                generatedEditor->setReadOnly(true);
                layout->addWidget(generatedEditor, 1);
                auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
                connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
                layout->addWidget(buttons);
                dialog->open();
            });
    const auto launch = configuration().cudaLaunch;
    watcher->setFuture(
        QtConcurrent::run([source, launch] { return CudaCpuTranslator{}.translate(source, launch); }));
}
bool WorkspaceWidget::confirmLeave() {
    if (!hasChanges())
        return true;
    const auto answer = confirmDraft(this, QStringLiteral("Несохранённые изменения"),
                                     QStringLiteral("Сохранить исходные файлы?"));
    return answer == QMessageBox::Save ? saveAll() : answer == QMessageBox::Discard;
}
RunConfiguration WorkspaceWidget::configuration() const {
    RunConfiguration c;
    c.size = size_->text().toInt();
    c.repetitions = repeats_->text().toInt();
    c.timeoutMs = timeout_->value() * 1000;
    c.arguments = QProcess::splitCommand(arguments_->text());
    if (technology_ == Technology::OpenMP)
        c.openMpThreads = openMpThreads_->text().toInt();
    if (technology_ == Technology::MPI)
        c.mpiProcesses = mpiProcesses_->text().toInt();
    if (technology_ == Technology::CudaTranslator && overrideCudaLaunch_->isChecked()) {
        CudaLaunchDimensions launch;
        for (int axis = 0; axis < 3; ++axis) {
            launch.grid[axis] = cudaAxes_[axis]->text().toInt();
            launch.block[axis] = cudaAxes_[axis + 3]->text().toInt();
        }
        c.cudaLaunch = launch;
    }
    return c;
}
bool WorkspaceWidget::hasValidRunParameters() const {
    const auto parameters = configuration();
    return parameters.hasValidSize() && parameters.hasValidRepetitions() &&
           parameters.hasValidParallelism(technology_);
}
void WorkspaceWidget::updateRunAvailability() {
    const auto parameters = configuration();
    sizeError_->setVisible(!parameters.hasValidSize());
    repetitionsError_->setVisible(!parameters.hasValidRepetitions());
    const bool openMpSelected = technology_ == Technology::OpenMP && selectedImplementation();
    const bool mpiSelected = technology_ == Technology::MPI && selectedImplementation();
    const bool validParallelism = parameters.hasValidParallelism(technology_);
    runForm_->setRowVisible(openMpThreads_, openMpSelected);
    runForm_->setRowVisible(openMpThreadsError_, openMpSelected && !validParallelism);
    runForm_->setRowVisible(mpiProcesses_, mpiSelected);
    runForm_->setRowVisible(mpiProcessesError_, mpiSelected && !validParallelism);
    const bool busy = shownState_ == ExecutionState::Compiling || shownState_ == ExecutionState::Running;
    const auto *selected = files_->currentItem();
    const bool canEdit = !busy && !translating_;
    const bool hasProject = selectedImplementation() || (selected && selected->data(0, projectIdRole).isValid());
    newProject_->setEnabled(canEdit && experiments_.current().has_value());
    newFile_->setEnabled(canEdit && hasProject);
    newFolder_->setEnabled(canEdit && hasProject);
    technologies_->setEnabled(canEdit);
    const bool cudaSelected = technology_ == Technology::CudaTranslator && selectedImplementation();
    cudaPreview_->setVisible(cudaSelected);
    cudaPreview_->setEnabled(cudaSelected && !busy && !translating_ && validParallelism);
    runForm_->setRowVisible(cudaDimensions_, cudaSelected);
    overrideCudaLaunch_->setEnabled(!busy);
    for (auto *field : cudaAxes_)
        field->setEnabled(!busy && overrideCudaLaunch_->isChecked());
    cudaDimensionsError_->setVisible(cudaSelected && !validParallelism);
    run_->setEnabled(!busy && backendAvailable_ && selectedImplementation() && parameters.hasValidSize() &&
                     parameters.hasValidRepetitions() && validParallelism);
    compile_->setEnabled(run_->isEnabled() && !translating_);
    batch_->setEnabled(!busy && !translating_ && experiments_.current().has_value());
}
void WorkspaceWidget::appendOutput(const QString &text, int channel) {
    constexpr int visibleLimit = 256 * 1024;
    const QString accepted = text.left(visibleLimit - outputCharacters_);
    outputCharacters_ += accepted.size();
    auto *console = consoles_[qBound(0, channel, 2)];
    QTextCursor cursor = console->textCursor();
    cursor.movePosition(QTextCursor::End);
    cursor.insertText(accepted);
    if (accepted.size() < text.size() && !outputTruncated_) {
        cursor.insertText(QStringLiteral("\nВывод интерфейса усечён: лимит 262 144 символа.\n"));
        outputTruncated_ = true;
    }
    console->setTextCursor(cursor);
}
void WorkspaceWidget::setExecutionState(ExecutionState state, bool available) {
    const bool busy = state == ExecutionState::Compiling || state == ExecutionState::Running;
    backendAvailable_ = available;
    stop_->setEnabled(busy);
    size_->setEnabled(!busy);
    repeats_->setEnabled(!busy);
    timeout_->setEnabled(!busy);
    arguments_->setEnabled(!busy);
    openMpThreads_->setEnabled(!busy);
    mpiProcesses_->setEnabled(!busy);
    const QString implementation = technologyName(technology_);
    technologyLabel_->setText(implementation);
    const auto *project = selectedImplementation();
    status_->setText(stateName(state) + QStringLiteral("  |  UTF-8  |  ") +
                     (project ? project->displayName() : implementation));
    run_->setToolTip(!selectedImplementation() ? QStringLiteral("Реализация отсутствует")
                     : !backendAvailable_      ? QStringLiteral("Запуск этой технологии пока недоступен")
                                               : QString{});
    const auto previousState = shownState_;
    shownState_ = state;
    updateRunAvailability();
    if (previousState == state)
        return;
    if (state == ExecutionState::Compiling) {
        clearOutput();
        consoleTabs_->setCurrentIndex(2);
    }
    if (state == ExecutionState::Running)
        consoleTabs_->setCurrentIndex(0);
    if (state == ExecutionState::Failed || state == ExecutionState::TimedOut)
        consoleTabs_->setCurrentIndex(1);
}
void WorkspaceWidget::showBuildLog() { consoleTabs_->setCurrentIndex(2); }
void WorkspaceWidget::showResult(const RunResult &result) {
    if (result.samples.isEmpty() && result.status != ExecutionState::Completed)
        consoleTabs_->setCurrentIndex(2);
    QString text = stateName(result.status) + QStringLiteral("\nКод завершения: %1\n").arg(result.exitCode);
    text += result.savedInHistory ? QStringLiteral("Запись добавлена в историю.\n")
                                  : QStringLiteral("Результат не записан в историю.\n");
    if (result.technology == Technology::CudaTranslator)
        text += QStringLiteral("Среда выполнения: CPU через CUDA-транслятор.\n");
    if (result.technology == Technology::CudaNative)
        text += QStringLiteral("Среда выполнения: CUDA Native на GPU.\n");
    if (result.representativeTimeMs)
        text += QStringLiteral("Wall-clock process time (медиана): %1 мс\n")
                    .arg(*result.representativeTimeMs, 0, 'f', 3);
    else if (!result.samples.isEmpty() && result.samples.last().processElapsedMs)
        text += QStringLiteral("Время до завершения процесса: %1 мс\n")
                    .arg(*result.samples.last().processElapsedMs, 0, 'f', 3);
    text += QStringLiteral("Размер матрицы N: %1\nПовторы: %2\nТайм-аут: %3 мс\n")
                .arg(result.configuration.size)
                .arg(result.configuration.repetitions)
                .arg(result.configuration.timeoutMs);
    text += QStringLiteral("SHA-256: ") + result.sourceHash;
    consoles_[3]->setPlainText(text);
}
} // namespace pl
