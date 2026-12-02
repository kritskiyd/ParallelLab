#include "app/Application.h"
#include "execution/backends/CudaCpuBackend.h"
#include "execution/backends/MpiBackend.h"
#include "execution/backends/OpenMpBackend.h"
#include "execution/backends/SequentialBackend.h"
#include "execution/cuda/CudaCpuTranslator.h"
#include "services/EnvironmentService.h"
#include "services/ExecutionService.h"
#include "services/ExperimentService.h"
#include "services/RunComparison.h"
#include "services/RunHistoryService.h"
#include "services/RunSeriesService.h"
#include "storage/DatabaseManager.h"
#include "ui/MainWindow.h"
#include "ui/analysis/RunAnalysisWidget.h"
#include "ui/analysis/RunChartWidget.h"
#include "ui/experiments/ExperimentDialog.h"
#include "ui/theme/IconProvider.h"
#include "ui/theme/ThemeManager.h"
#include "ui/workspace/RunSeriesDialog.h"
#include "ui/workspace/WorkspaceWidget.h"
#include <QCheckBox>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QCryptographicHash>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFontInfo>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QScopeGuard>
#include <QSettings>
#include <QSignalSpy>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTabBar>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTextEdit>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QtTest>
#include <algorithm>
#include <functional>
using namespace pl;

struct Fixture {
    QTemporaryDir temp;
    DatabaseManager db;
    ExperimentRepository experiments{db.database()};
    RunRepository runs{db.database()};
    std::unique_ptr<ExperimentService> service;
    QString error;
    bool initialize() {
        if (!db.open(temp.filePath("catalog.sqlite"), &error))
            return false;
        experiments = ExperimentRepository(db.database());
        runs = RunRepository(db.database());
        service = std::make_unique<ExperimentService>(experiments);
        return true;
    }
    bool create() { return service->create(QStringLiteral("Матрицы"), "", temp.path(), &error); }
    bool code(const QString &source) {
        return service->saveSource("src/sequential/main.cpp", source, &error);
    }
};

namespace {
bool writeBytes(const QString &path, const QByteArray &bytes) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(bytes) == bytes.size();
}

QTreeWidgetItem *explorerItem(QTreeWidget *tree, const QString &path, int role = Qt::UserRole) {
    for (QTreeWidgetItemIterator it(tree); *it; ++it)
        if ((*it)->data(0, role).isValid() && (*it)->data(0, role).toString() == path)
            return *it;
    return nullptr;
}

QJsonObject candidateManifest(const QString &implementationId = newId()) {
    return {{"formatVersion", 1},
            {"id", newId()},
            {"name", QStringLiteral("Другая задача")},
            {"description", QStringLiteral("Описание эксперимента")},
            {"task", "matrix_multiplication"},
            {"createdAt", "2026-11-22T13:00:00.000Z"},
            {"updatedAt", "2026-11-22T13:30:00.000Z"},
            {"implementations",
             QJsonArray{QJsonObject{
                 {"id", implementationId}, {"technology", 0}, {"sourceFiles", QJsonArray{"main.cpp"}}}}}};
}

struct ExperimentWindow {
    EnvironmentService environment;
    ExecutionService execution;
    RunHistoryService history;
    SystemInfoService system;
    QSettings settings;
    MainWindow window;

    explicit ExperimentWindow(Fixture &fixture, MainWindow::ExperimentFilePicker filePicker = {})
        : execution(fixture.runs, fixture.temp.filePath("runs"), std::make_unique<SequentialBackend>()),
          history(fixture.runs), settings(fixture.temp.filePath("settings.ini"), QSettings::IniFormat),
          window(*fixture.service, environment, execution, history, system, settings, nullptr,
                 std::move(filePicker)) {}
};

struct DialogObservation {
    bool fileDialogSeen = false;
    bool selectExistingFile = false;
    bool timedOut = false;
    QStringList messages;
};

DialogObservation exerciseFileDialog(QWidget *button, const std::function<void(QFileDialog &)> &dismiss,
                                     QMessageBox::StandardButton answer = QMessageBox::Cancel) {
    // Только в тесте используем Qt Widgets, чтобы ввод был одинаковым на Windows и offscreen Linux.
    const bool disabledNative = QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    const auto restore = qScopeGuard(
        [disabledNative] { QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, disabledNative); });
    DialogObservation observation;
    QTimer driver;
    QObject::connect(&driver, &QTimer::timeout, &driver, [&] {
        auto *modal = QApplication::activeModalWidget();
        if (auto *chooser = qobject_cast<QFileDialog *>(modal)) {
            if (chooser->objectName() == "experimentFileDialog" && !observation.fileDialogSeen) {
                observation.fileDialogSeen = true;
                observation.selectExistingFile = chooser->fileMode() == QFileDialog::ExistingFile &&
                                                 chooser->acceptMode() == QFileDialog::AcceptOpen;
                if (dismiss)
                    dismiss(*chooser);
                else
                    chooser->reject();
            }
        } else if (auto *message = qobject_cast<QMessageBox *>(modal)) {
            observation.messages.append(message->text());
            if (auto *reply = message->button(answer))
                reply->click();
            else if (auto *ok = message->button(QMessageBox::Ok))
                ok->click();
            else
                message->reject();
        }
    });
    QTimer watchdog;
    QObject::connect(&watchdog, &QTimer::timeout, &watchdog, [&] {
        observation.timedOut = true;
        if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
            dialog->reject();
    });
    watchdog.start(5000);
    driver.start(5);
    QTest::mouseClick(button, Qt::LeftButton);
    return observation;
}

qint64 catalogChanges(const Fixture &fixture) {
    QSqlQuery query(fixture.db.database());
    return query.exec("SELECT total_changes()") && query.next() ? query.value(0).toLongLong() : -1;
}

RunResult comparisonRecord(Technology technology, double milliseconds) {
    RunResult run;
    run.id = newId();
    run.experimentId = "comparison-experiment";
    run.experimentName = QStringLiteral("Расчёт матриц");
    run.technology = technology;
    run.createdAt = QDateTime::currentDateTimeUtc();
    run.configuration.size = 128;
    run.compilerVersion = "GCC fixture";
    run.snapshot.cpuModel = "CPU fixture";
    run.snapshot.osName = "OS fixture";
    run.snapshot.osVersion = "fixture version";
    run.snapshot.architecture = "fixture architecture";
    run.snapshot.logicalCores = 4;
    run.exitCode = 0;
    run.status = ExecutionState::Completed;
    run.representativeTimeMs = milliseconds;
    run.samples.append({1, milliseconds, milliseconds, ExecutionState::Completed, 0});
    run.standardOutput = QStringLiteral("\n[Повтор 1]\nverification=OK\n");
    if (technology == Technology::OpenMP)
        run.configuration.openMpThreads = 2;
    if (technology == Technology::MPI)
        run.configuration.mpiProcesses = 2;
    return run;
}

RunResult historyRecord(const Experiment &experiment, const QDateTime &createdAt, const QString &output) {
    auto run = comparisonRecord(Technology::Sequential, 10.0);
    run.experimentId = experiment.id;
    run.implementationId = experiment.implementations.first().id;
    run.createdAt = createdAt;
    run.snapshot.id = newId();
    run.snapshot.capturedAt = createdAt;
    run.sourceHash = QStringLiteral("hash");
    run.sourceDirectory = experiment.directory;
    run.standardOutput = output;
    return run;
}
} // namespace

class ParallelLabTests : public QObject {
    Q_OBJECT
  private:
    ToolchainConfiguration compiler_;
    std::unique_ptr<Fixture> fixture_;
    std::optional<RunResult> execute(const RunConfiguration &configuration = {}, bool cancel = false) {
        ExecutionService execution(fixture_->runs, fixture_->temp.filePath("runs"),
                                   std::make_unique<SequentialBackend>());
        QSignalSpy done(&execution, &ExecutionService::finished);
        if (cancel)
            connect(&execution, &ExecutionService::stateChanged, &execution, [&](ExecutionState state) {
                if (state == ExecutionState::Running)
                    QTimer::singleShot(50, &execution, &ExecutionService::cancel);
            });
        if (!execution.start(*fixture_->service->current(), configuration, compiler_, &fixture_->error))
            return {};
        if (done.isEmpty() && !done.wait(60000))
            return {};
        if (done.size() != 1)
            return {};
        return qvariant_cast<RunResult>(done.first()[0]);
    }
  private slots:
    void initTestCase() {
        ThemeManager::apply(ThemeMode::Dark);
        QVERIFY(!qApp->styleSheet().isEmpty());
        QStandardPaths::setTestModeEnabled(true);
        qRegisterMetaType<RunResult>();
        qRegisterMetaType<ProcessOutcome>();
        CompilerDetector detector;
        bool finished = false;
        connect(&detector, &CompilerDetector::finished, this, [&](const ToolchainConfiguration &c) {
            compiler_ = c;
            finished = true;
        });
        detector.check(qEnvironmentVariable("PARALLELLAB_TEST_COMPILER"));
        QTRY_VERIFY_WITH_TIMEOUT(finished, 30000);
        if (!compiler_.available)
            qWarning().noquote() << "GCC integration tests will be skipped:" << compiler_.diagnostic;
    }
    void init() {
        fixture_ = std::make_unique<Fixture>();
        QVERIFY2(fixture_->initialize(), qPrintable(fixture_->error));
    }
    void cleanup() { fixture_.reset(); }
    void themeResolvesStylesAndRetintsSvgIcons() {
        const auto previous = ThemeManager::mode();
        const auto restore = qScopeGuard([&] { ThemeManager::apply(previous); });
        ThemeManager::apply(ThemeMode::Dark);
        QCOMPARE(ThemeManager::color(ThemeRole::Background), QColor("#101010"));
        QCOMPARE(ThemeManager::color(ThemeRole::Accent), QColor("#76B900"));
        QCOMPARE(ThemeManager::color(ThemeRole::OnAccent), QColor(Qt::black));
        QVERIFY(!qApp->styleSheet().contains("{{"));
        const auto icon = IconProvider::icon(IconName::Workspace);
        const auto dark = icon.pixmap(QSize(18, 18), 2.0);
        QVERIFY(!dark.isNull());
        QCOMPARE(dark.size(), QSize(36, 36));
        QCOMPARE(dark.devicePixelRatio(), 2.0);

        ThemeManager::apply(ThemeMode::Light);
        QCOMPARE(ThemeManager::mode(), ThemeMode::Light);
        QVERIFY(!qApp->styleSheet().isEmpty());
        QVERIFY(!qApp->styleSheet().contains("{{"));
        const auto light = icon.pixmap(QSize(18, 18), 2.0);
        QCOMPARE(light.size(), dark.size());
        QVERIFY(light.toImage() != dark.toImage());
    }
    void themeSelectionPersistsAcrossApplicationRestart() {
        const auto previous = ThemeManager::mode();
        const auto restore = qScopeGuard([&] { ThemeManager::apply(previous); });
        ThemeManager::apply(ThemeMode::Dark);
        {
            ExperimentWindow ui(*fixture_);
            ui.window.show();
            ui.window.setPage(7);
            auto *selection = ui.window.findChild<QComboBox *>("themeSelector");
            QVERIFY(selection && selection->isVisible());
            QCOMPARE(selection->currentText(), QStringLiteral("Тёмная"));
            const auto light = selection->findText(QStringLiteral("Светлая"));
            QVERIFY(light >= 0);
            selection->setFocus();
            QTest::keyClick(selection, light > selection->currentIndex() ? Qt::Key_Down : Qt::Key_Up);
            QCOMPARE(selection->currentText(), QStringLiteral("Светлая"));
            QCOMPARE(ThemeManager::mode(), ThemeMode::Light);
            ui.settings.sync();
            QCOMPARE(ui.settings.value("appearance/theme").toString(), QString("light"));
        }
        ThemeManager::apply(ThemeMode::Dark);
        Application reopened;
        QVERIFY2(reopened.initialize(fixture_->temp.path(), {}, &fixture_->error),
                 qPrintable(fixture_->error));
        QCOMPARE(ThemeManager::mode(), ThemeMode::Light);
    }
    void createExperiment() {
        QVERIFY2(fixture_->create(), qPrintable(fixture_->error));
        const auto &e = *fixture_->service->current();
        QVERIFY(QFileInfo::exists(QDir(e.directory).filePath("experiment.json")));
        QCOMPARE(e.implementations.size(), 1);
        QCOMPARE(fixture_->experiments.list().size(), 1);
    }
    void cudaNativeExperimentPersistsItsImplementation() {
        QVERIFY2(fixture_->service->create("GPU", "", fixture_->temp.path(), &fixture_->error, true),
                 qPrintable(fixture_->error));
        const auto experiment = *fixture_->service->current();
        QCOMPARE(experiment.formatVersion, 2);
        QCOMPARE(experiment.implementations.size(), 2);
        QCOMPARE(experiment.implementations.last().technology, Technology::CudaNative);
        const auto &implementation = experiment.implementations.last();
        const auto source = fixture_->service->readSource(implementation.sourceFiles.first(), &fixture_->error);
        QVERIFY(source.contains("multiply<<<grid, block>>>"));
        QVERIFY(source.contains("verification=OK"));
        const auto edited = source + QStringLiteral("\n// CUDA experiment\n");
        QVERIFY2(fixture_->service->saveSource(implementation.sourceFiles.first(), edited, &fixture_->error),
                 qPrintable(fixture_->error));
        const auto path = QDir(experiment.directory).filePath("experiment.json");
        ExperimentService reopened(fixture_->experiments);
        QVERIFY2(reopened.open(path, &fixture_->error), qPrintable(fixture_->error));
        QCOMPARE(reopened.current()->implementations.last().id, implementation.id);
        QCOMPARE(reopened.current()->implementations.last().technology, Technology::CudaNative);
        QCOMPARE(reopened.readSource(implementation.sourceFiles.first(), &fixture_->error), edited);
        QCOMPARE(fixture_->experiments.list().size(), 1);
    }
    void missingNvccIsIndependentOfGcc() {
        EnvironmentService environment;
        const auto missing = fixture_->temp.filePath("missing-nvcc");
        environment.check(compiler_.compilerPath, missing);
        QTRY_VERIFY_WITH_TIMEOUT(!environment.checking(), 60000);
        const auto &toolchain = environment.toolchain();
        QCOMPARE(toolchain.available, compiler_.available);
        QVERIFY(!toolchain.cudaNative.available);
        QCOMPARE(toolchain.cudaNative.path, missing);
        QVERIFY(toolchain.cudaNative.diagnostic.contains(missing));
    }
    void listsCudaToolkitsAndRestoresSavedStandard() {
#ifdef Q_OS_WIN
        const auto nvcc = QStringLiteral("bin/nvcc.exe");
#else
        const auto nvcc = QStringLiteral("bin/nvcc");
#endif
        const QDir root(fixture_->temp.path());
        const auto first = root.filePath("v98.1");
        const auto second = root.filePath("v99.2");
        for (const auto &path : {first, second}) {
            QVERIFY(QDir(path).mkpath("bin"));
            const auto compiler = QDir(path).filePath(nvcc);
            QVERIFY(writeBytes(compiler, "test fixture"));
#ifndef Q_OS_WIN
            QVERIFY(QFile::setPermissions(compiler, QFile::permissions(compiler) | QFileDevice::ExeOwner));
#endif
        }
        const auto oldCudaPath = qgetenv("CUDA_PATH");
        const auto oldSecondPath = qgetenv("CUDA_PATH_V99_2");
        const auto restorePaths = qScopeGuard([&] {
            if (oldCudaPath.isNull())
                qunsetenv("CUDA_PATH");
            else
                qputenv("CUDA_PATH", oldCudaPath);
            if (oldSecondPath.isNull())
                qunsetenv("CUDA_PATH_V99_2");
            else
                qputenv("CUDA_PATH_V99_2", oldSecondPath);
        });
        qputenv("CUDA_PATH", QFile::encodeName(first));
        qputenv("CUDA_PATH_V99_2", QFile::encodeName(second));
        const auto firstCompiler = QFileInfo(QDir(first).filePath(nvcc)).canonicalFilePath();
        const auto secondCompiler = QFileInfo(QDir(second).filePath(nvcc)).canonicalFilePath();
        {
            ExperimentWindow ui(*fixture_);
            ui.window.show();
            ui.window.setPage(6);
            auto *toolkits = ui.window.findChild<QComboBox *>("cudaToolkitSelector");
            auto *standards = ui.window.findChild<QComboBox *>("cudaCppStandardSelector");
            auto *gccStandard = ui.window.findChild<QComboBox *>("gccCppStandardSelector");
            auto *custom = ui.window.findChild<QLineEdit *>("nvccPath");
            auto *diagnostics = ui.window.findChild<QLabel *>("environmentDiagnostics");
            auto *save = diagnostics->parentWidget()->findChild<QPushButton *>("primaryButton");
            QVERIFY(toolkits && toolkits->isVisible() && standards && gccStandard && custom && save);
            QCOMPARE(toolkits->currentIndex(), 0);
            QVERIFY(toolkits->findData(firstCompiler) > 0);
            const int selected = toolkits->findData(secondCompiler);
            QVERIFY(selected > 0);
            QCOMPARE(toolkits->itemText(selected), QStringLiteral("CUDA 99.2"));
            toolkits->setCurrentIndex(toolkits->count() - 1);
            QVERIFY(custom->isVisible());
            QVERIFY(!save->isEnabled());
            toolkits->setCurrentIndex(selected);
            QVERIFY(!custom->isVisible());
            QCOMPARE(standards->currentData().toInt(), 17);
            QCOMPARE(gccStandard->currentData().toInt(), 20);
            gccStandard->setCurrentIndex(gccStandard->findData(17));
            standards->setCurrentIndex(standards->findData(20));
            QTest::mouseClick(save, Qt::LeftButton);
            QCOMPARE(ui.settings.value("nvccPath").toString(), secondCompiler);
            QCOMPARE(ui.settings.value("cudaCppStandard").toInt(), 20);
            QCOMPARE(ui.settings.value("gccCppStandard").toInt(), 17);
            ui.settings.sync();
            QTRY_VERIFY_WITH_TIMEOUT(!ui.environment.checking(), 15000);
            QCOMPARE(ui.environment.toolchain().cudaNative.path, secondCompiler);
            QCOMPARE(ui.environment.toolchain().cudaCppStandard, CudaCppStandard::Cpp20);
            QCOMPARE(ui.environment.toolchain().gccCppStandard, CppStandard::Cpp17);
            QVERIFY(diagnostics->text().contains(QStringLiteral("GCC / C++17")));
        }
        ExperimentWindow reopened(*fixture_);
        QCOMPARE(reopened.window.findChild<QComboBox *>("cudaToolkitSelector")->currentData().toString(),
                 secondCompiler);
        QCOMPARE(reopened.window.findChild<QComboBox *>("cudaCppStandardSelector")->currentData().toInt(), 20);
        QCOMPARE(reopened.window.findChild<QComboBox *>("gccCppStandardSelector")->currentData().toInt(), 17);
    }
    void cudaNativeWorkspaceUsesInstalledToolkit() {
        const auto requiredCompiler = qEnvironmentVariable("PARALLELLAB_TEST_NVCC");
        const auto compiledStandard = cudaCppStandardFromValue(qEnvironmentVariableIntValue("PARALLELLAB_TEST_CUDA_CPP"));
        const auto cppName = cudaCppStandardName(compiledStandard);
        const auto standardFlag = QStringLiteral("-std=") + cppName.toLower();
        const QDir data(fixture_->temp.path());
        const auto missingGcc = data.filePath("missing-g++");
        {
            QSettings settings(data.filePath("settings.ini"), QSettings::IniFormat);
            settings.setValue("trustedCodeAccepted", true);
            settings.setValue("nvccPath", requiredCompiler);
            settings.setValue("cudaCppStandard", static_cast<int>(compiledStandard));
            settings.sync();
        }
        Application application;
        QVERIFY2(application.initialize(data.path(), missingGcc, &fixture_->error),
                 qPrintable(fixture_->error));
        QVERIFY2(application.experiments()->create("CUDA Native", "", data.path(), &fixture_->error, true),
                 qPrintable(fixture_->error));
        auto *window = application.window();
        window->show();
        window->setPage(2);
        auto *toolkits = window->findChild<QComboBox *>("cudaToolkitSelector");
        auto *technologies = window->findChild<QComboBox *>("implementationSelector");
        auto *diagnostics = window->findChild<QLabel *>("environmentDiagnostics");
        auto *run = window->findChild<QPushButton *>("runButton");
        auto *compile = window->findChild<QPushButton *>("compileButton");
        auto *console = window->findChild<QTabWidget *>("consoleTabs");
        QVERIFY(toolkits && technologies && diagnostics && run && compile && console);
        QTest::keyClick(technologies, Qt::Key_End);
        QCOMPARE(technologies->currentData().toInt(), static_cast<int>(Technology::CudaNative));
        QVERIFY(!run->isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(diagnostics->text().contains(QStringLiteral("CUDA Native / GPU")), 120000);
        if (requiredCompiler.isEmpty() && !run->isEnabled()) {
            QVERIFY(diagnostics->text().contains(QStringLiteral("CUDA Native / GPU — недоступно")));
            QCOMPARE(toolkits->currentIndex(), 0);
            if (installedCudaToolkitCompilers().isEmpty())
                QCOMPARE(toolkits->currentText(), QStringLiteral("CUDA Toolkit не обнаружен"));
            else
                QVERIFY(toolkits->currentText().contains(QStringLiteral("Ошибка проверки"), Qt::CaseInsensitive));
            QVERIFY(!compile->isEnabled());
            return;
        }
        QVERIFY2(run->isEnabled(), qPrintable(diagnostics->text()));
        QVERIFY(compile->isEnabled());
        QVERIFY(diagnostics->text().contains(QStringLiteral("Пробное ядро CUDA выполнено на GPU.")));
        QVERIFY(diagnostics->text().contains(cppName));
        QTest::mouseClick(compile, Qt::LeftButton);
        const auto *build = qobject_cast<QPlainTextEdit *>(console->widget(2));
        QVERIFY(build);
        QTRY_VERIFY_WITH_TIMEOUT(compile->isEnabled(), 45000);
        QVERIFY2(build->toPlainText().contains(QStringLiteral("Компиляция: Успешно.")),
                 qPrintable(build->toPlainText()));
        QVERIFY(build->toPlainText().contains(standardFlag));
        QTest::mouseClick(run, Qt::LeftButton);
        const auto *output = qobject_cast<QPlainTextEdit *>(console->widget(0));
        QVERIFY(output);
        QTRY_VERIFY_WITH_TIMEOUT(run->isEnabled(), 45000);
        QVERIFY2(output->toPlainText().contains("verification=OK"), qPrintable(output->toPlainText()));
        window->setPage(3);
        const auto *details = window->findChild<QPlainTextEdit *>("resultDetails");
        QVERIFY(details);
        QTRY_VERIFY_WITH_TIMEOUT(details->toPlainText().contains(QStringLiteral("Версия nvcc:")), 10000);
        QVERIFY(details->toPlainText().contains(QStringLiteral("Среда выполнения кода CUDA: GPU")));
        QVERIFY(details->toPlainText().contains(QStringLiteral("Устройство CUDA:")));
        QVERIFY(details->toPlainText().contains(standardFlag));
        if (!requiredCompiler.isEmpty())
            QVERIFY(QDir::fromNativeSeparators(details->toPlainText())
                        .contains(QDir::fromNativeSeparators(requiredCompiler), Qt::CaseInsensitive));
        else {
            const auto version = details->toPlainText().section(QStringLiteral("Версия nvcc: "), 1)
                                     .section('\n', 0, 0);
            QCOMPARE(toolkits->currentText(), QStringLiteral("CUDA %1 (автовыбор)").arg(version));
            QVERIFY(toolkits->currentData().toString().isEmpty());
        }
    }
    void compileOnlyDoesNotPopulateRunHistory_data() {
        QTest::addColumn<QString>("source");
        QTest::addColumn<bool>("success");
        QTest::newRow("success") << QString("int main() { return 7; }\n") << true;
        QTest::newRow("compiler-error") << QString("#error invalid code\n") << false;
    }
    void compileOnlyDoesNotPopulateRunHistory() {
        QFETCH(QString, source);
        QFETCH(bool, success);
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        QVERIFY(fixture_->create());
        QVERIFY2(fixture_->code(source), qPrintable(fixture_->error));
        const auto experiment = *fixture_->service->current();
        const QString runRoot = fixture_->temp.filePath("runs");
        ExecutionService execution(fixture_->runs, runRoot, std::make_unique<SequentialBackend>());
        QSignalSpy compiled(&execution, &ExecutionService::compilationFinished);
        QSignalSpy states(&execution, &ExecutionService::stateChanged);
        QSignalSpy finished(&execution, &ExecutionService::finished);
        const RunConfiguration configuration;
        QVERIFY2(execution.compile(experiment, configuration, compiler_, &fixture_->error,
                                   experiment.implementations.first().id),
                 qPrintable(fixture_->error));
        QTRY_COMPARE_WITH_TIMEOUT(compiled.size(), 1, 35000);
        QCOMPARE(execution.state(), success ? ExecutionState::Completed : ExecutionState::Failed);
        QCOMPARE(states.size(), 2);
        QCOMPARE(states.first().first().value<ExecutionState>(), ExecutionState::Compiling);
        QVERIFY(finished.isEmpty());
        QVERIFY(fixture_->runs.list(experiment.id).isEmpty());
        QVERIFY(QDir(runRoot).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty());
    }
    void workspaceCompileButtonShowsBuildOutputOnly() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        QVERIFY(fixture_->create());
        QVERIFY2(fixture_->code("int main() { return 7; }\n"), qPrintable(fixture_->error));
        ExperimentWindow ui(*fixture_);
        ui.settings.setValue("trustedCodeAccepted", true);
        ui.window.show();
        ui.window.setPage(2);
        auto *compile = ui.window.findChild<QPushButton *>("compileButton");
        auto *console = ui.window.findChild<QTabWidget *>("consoleTabs");
        QVERIFY(compile && compile->isVisible() && console);
        ui.environment.check(compiler_.compilerPath);
        QTRY_VERIFY_WITH_TIMEOUT(compile->isEnabled(), 30000);
        QSignalSpy completed(&ui.execution, &ExecutionService::compilationFinished);
        QTest::mouseClick(compile, Qt::LeftButton);
        QTRY_COMPARE_WITH_TIMEOUT(completed.size(), 1, 35000);
        QCOMPARE(ui.execution.state(), ExecutionState::Completed);
        QCOMPARE(console->currentIndex(), 2);
        const auto *build = qobject_cast<QPlainTextEdit *>(console->currentWidget());
        QVERIFY(build && build->toPlainText().contains(QStringLiteral("Код завершения компиляции: 0")));
        QCOMPARE(ui.history.count(), 0);
    }
    void rejectEmptyName() {
        QVERIFY(!fixture_->service->create("  ", "", fixture_->temp.path(), &fixture_->error));
        QVERIFY(!fixture_->service->current());
        QVERIFY(fixture_->experiments.list().isEmpty());
    }
    void rejectInvalidDirectory() {
        QVERIFY(!fixture_->service->create("test", "", fixture_->temp.filePath("missing"), &fixture_->error));
        QVERIFY(!fixture_->service->current());
    }
    void saveAndReopen() {
        QVERIFY(fixture_->create());
        const QString path = QDir(fixture_->service->current()->directory).filePath("experiment.json");
        QVERIFY(fixture_->code("int main(){return 7;}\n"));
        ExperimentService reopened(fixture_->experiments);
        QVERIFY2(reopened.open(path, &fixture_->error), qPrintable(fixture_->error));
        QCOMPARE(reopened.readSource("src/sequential/main.cpp", &fixture_->error),
                 QString("int main(){return 7;}\n"));
    }
    void rejectMalformedMetadataPreservesCurrent() {
        QVERIFY(fixture_->create());
        const QString id = fixture_->service->current()->id;
        QFile invalid(fixture_->temp.filePath("invalid.json"));
        QVERIFY(invalid.open(QIODevice::WriteOnly));
        invalid.write("{broken");
        invalid.close();
        QVERIFY(!fixture_->service->open(invalid.fileName(), &fixture_->error));
        QCOMPARE(fixture_->service->current()->id, id);
    }
    void rejectUnsupportedFormatPreservesCurrent() {
        QVERIFY(fixture_->create());
        const auto &experiment = *fixture_->service->current();
        const QString id = experiment.id;
        QFile manifest(QDir(experiment.directory).filePath("experiment.json"));
        QVERIFY(manifest.open(QIODevice::ReadOnly));
        auto metadata = QJsonDocument::fromJson(manifest.readAll()).object();
        manifest.close();
        metadata["formatVersion"] = 3;
        QVERIFY(manifest.open(QIODevice::WriteOnly | QIODevice::Truncate));
        const auto bytes = QJsonDocument(metadata).toJson();
        QCOMPARE(manifest.write(bytes), bytes.size());
        manifest.close();
        QVERIFY(!fixture_->service->open(manifest.fileName(), &fixture_->error));
        QCOMPARE(fixture_->service->current()->id, id);
        QCOMPARE(fixture_->experiments.list().size(), 1);
    }
    void rejectRenamedManifestPreservesCurrentAndCatalog() {
        QVERIFY(fixture_->create());
        const auto original = *fixture_->service->current();
        const QDir directory(original.directory);
        const auto alternate = directory.filePath("experiment-copy.json");
        QVERIFY(QFile::copy(directory.filePath("experiment.json"), alternate));
        const auto changes = catalogChanges(*fixture_);
        QSignalSpy changed(fixture_->service.get(), &ExperimentService::changed);
        QVERIFY(!fixture_->service->open(alternate, &fixture_->error));
        QVERIFY(fixture_->error.contains("experiment.json"));
        QCOMPARE(fixture_->service->current()->id, original.id);
        QCOMPARE(catalogChanges(*fixture_), changes);
        QVERIFY(changed.isEmpty());
    }
    void rejectTraversal() {
        QVERIFY(fixture_->create());
        QVERIFY(
            ExperimentService::checkedSourcePath(*fixture_->service->current(), "../outside.cpp").isEmpty());
        QFile f(QDir(fixture_->service->current()->directory).filePath("experiment.json"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        auto json = QJsonDocument::fromJson(f.readAll()).object();
        f.close();
        auto array = json["implementations"].toArray();
        auto item = array[0].toObject();
        item["sourceFiles"] = QJsonArray{"../outside.cpp"};
        array[0] = item;
        json["implementations"] = array;
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(QJsonDocument(json).toJson());
        f.close();
        QVERIFY(!fixture_->service->open(f.fileName(), &fixture_->error));
    }
    void openManifestRestoresFieldsAndAcceptsLegacyDescription() {
        const QString path = fixture_->temp.filePath("experiment.json");
        QVERIFY(writeBytes(fixture_->temp.filePath("main.cpp"), "int main() { return 0; }\n"));
        auto manifest = candidateManifest();
        const auto implementation = manifest.value("implementations").toArray().first().toObject();
        QVERIFY(writeBytes(path, QJsonDocument(manifest).toJson()));
        QSignalSpy changed(fixture_->service.get(), &ExperimentService::changed);
        QVERIFY2(fixture_->service->open(path, &fixture_->error), qPrintable(fixture_->error));
        const auto &opened = *fixture_->service->current();
        QCOMPARE(opened.id, manifest.value("id").toString());
        QCOMPARE(opened.name, manifest.value("name").toString());
        QCOMPARE(opened.description, manifest.value("description").toString());
        QCOMPARE(opened.implementations.first().id, implementation.value("id").toString());
        QCOMPARE(opened.implementations.first().sourceFiles, QStringList{"main.cpp"});
        QCOMPARE(opened.formatVersion, 1);
        QCOMPARE(changed.size(), 1);
        QCOMPARE(changed.first().first().toString(), QString("int main() { return 0; }\n"));
        manifest.remove("description");
        QVERIFY(writeBytes(path, QJsonDocument(manifest).toJson()));
        QVERIFY2(fixture_->service->open(path, &fixture_->error), qPrintable(fixture_->error));
        QCOMPARE(fixture_->service->current()->description, QString{});
        QCOMPARE(fixture_->experiments.list().size(), 1);
    }
    void rejectInvalidManifestFields_data() {
        QTest::addColumn<QString>("field");
        QTest::addColumn<QJsonValue>("value");
        QTest::addColumn<QString>("diagnostic");
        const auto add = [](const char *row, const char *key, const QJsonValue &value,
                            const char *diagnostic) {
            QTest::newRow(row) << QString::fromLatin1(key) << value << QString::fromUtf8(diagnostic);
        };
        const QJsonValue missing(QJsonValue::Undefined);
        add("version-missing", "formatVersion", missing, "formatVersion");
        add("version-string", "formatVersion", "1", "formatVersion");
        add("version-fraction", "formatVersion", 1.5, "formatVersion");
        add("version-unsupported", "formatVersion", 3, "Версия формата 3");
        add("id-missing", "id", missing, "id");
        add("id-invalid-uuid", "id", "invalid", "id");
        add("name-missing", "name", missing, "name");
        add("name-number", "name", 42, "name");
        add("name-blank", "name", "   ", "name");
        add("description-null", "description", QJsonValue(QJsonValue::Null), "description");
        add("description-object", "description", QJsonObject{}, "description");
        add("task-wrong-type", "task", true, "task");
        add("created-at-invalid-date", "createdAt", "2026-02-30", "createdAt");
        add("updated-at-missing", "updatedAt", missing, "updatedAt");
        add("implementations-object", "implementations", QJsonObject{}, "implementations");
        add("implementation-not-object", "implementations", QJsonArray{false}, "implementations");
        add("implementation-id-missing", "impl.id", missing, "implementations[0].id");
        add("technology-string", "impl.technology", "0", "implementations[0].technology");
        add("technology-fraction", "impl.technology", 0.5, "implementations[0].technology");
        add("technology-unsupported", "impl.technology", 1, "implementations[0].technology");
        add("source-path-not-string", "impl.sourceFiles", QJsonArray{42}, "implementations[0].sourceFiles");
        add("sources-empty", "impl.sourceFiles", QJsonArray{}, "implementations[0].sourceFiles");
        add("source-missing-after-valid", "impl.sourceFiles", QJsonArray{"main.cpp", "missing.cpp"},
            "missing.cpp");
        add("source-duplicate-alias", "impl.sourceFiles", QJsonArray{"main.cpp", "./main.cpp"}, "дважды");
    }
    void rejectInvalidManifestFields() {
        QFETCH(QString, field);
        QFETCH(QJsonValue, value);
        QFETCH(QString, diagnostic);
        QVERIFY(fixture_->create());
        const QString id = fixture_->service->current()->id;
        const QString path = fixture_->temp.filePath("experiment.json");
        QVERIFY(writeBytes(fixture_->temp.filePath("main.cpp"), "int main() {}\n"));
        auto manifest = candidateManifest();
        if (field.startsWith("impl.")) {
            auto item = manifest.value("implementations").toArray().first().toObject();
            item.insert(field.mid(5), value);
            manifest["implementations"] = QJsonArray{item};
        } else {
            manifest.insert(field, value);
        }
        QVERIFY(writeBytes(path, QJsonDocument(manifest).toJson()));
        QSignalSpy changed(fixture_->service.get(), &ExperimentService::changed);
        bool prompted = false;
        QVERIFY(!fixture_->service->open(path, &fixture_->error, [&] {
            prompted = true;
            return true;
        }));
        QVERIFY2(fixture_->error.contains(diagnostic), qPrintable(fixture_->error));
        QVERIFY(!prompted);
        QCOMPARE(changed.size(), 0);
        QCOMPARE(fixture_->service->current()->id, id);
        QCOMPARE(fixture_->experiments.list().size(), 1);
    }
    void inaccessiblePathsLeaveCurrentIntact() {
        QVERIFY(fixture_->create());
        const QString id = fixture_->service->current()->id;
        const QString path = fixture_->temp.filePath("experiment.json");
        const QString source = fixture_->temp.filePath("main.cpp");
        QSignalSpy changed(fixture_->service.get(), &ExperimentService::changed);
        for (const auto &missingOrDirectory : {path, fixture_->temp.path()}) {
            QVERIFY(!fixture_->service->open(missingOrDirectory, &fixture_->error));
            QVERIFY(fixture_->error.contains(QStringLiteral("не найден")));
        }
        QVERIFY(writeBytes(path, "[]"));
        QVERIFY(!fixture_->service->open(path, &fixture_->error));
        QVERIFY(fixture_->error.contains(QStringLiteral("объект JSON")));
        QVERIFY(writeBytes(path, QJsonDocument(candidateManifest()).toJson()));
        QVERIFY(writeBytes(source, QByteArray(4 * 1024 * 1024 + 1, ' ')));
        QVERIFY(!fixture_->service->open(path, &fixture_->error));
        QVERIFY(fixture_->error.contains(QStringLiteral("4 МиБ")));
        QCOMPARE(fixture_->service->current()->id, id);
        QCOMPARE(changed.size(), 0);
        QCOMPARE(fixture_->experiments.list().size(), 1);
    }
    void openingRevalidatesFilesAfterConfirmation() {
        QVERIFY(fixture_->create());
        const QString id = fixture_->service->current()->id;
        const QString path = fixture_->temp.filePath("experiment.json");
        const QString source = fixture_->temp.filePath("main.cpp");
        QVERIFY(writeBytes(path, QJsonDocument(candidateManifest()).toJson()));
        QVERIFY(writeBytes(source, "int main() {}\n"));
        QSignalSpy changed(fixture_->service.get(), &ExperimentService::changed);
        QVERIFY(!fixture_->service->open(path, &fixture_->error, [&] { return QFile::remove(source); }));
        QVERIFY(fixture_->error.contains("main.cpp"));
        QCOMPARE(fixture_->service->current()->id, id);
        QCOMPARE(changed.size(), 0);
        QCOMPARE(fixture_->experiments.list().size(), 1);
    }
    void catalogConflictRollsBackCandidate() {
        QVERIFY(fixture_->create());
        const Experiment before = *fixture_->service->current();
        const QString path = fixture_->temp.filePath("experiment.json");
        const auto manifest = candidateManifest(before.implementations.first().id);
        QVERIFY(writeBytes(path, QJsonDocument(manifest).toJson()));
        QVERIFY(writeBytes(fixture_->temp.filePath("main.cpp"), "int main() {}\n"));
        QSignalSpy changed(fixture_->service.get(), &ExperimentService::changed);
        QVERIFY(!fixture_->service->open(path, &fixture_->error));
        QVERIFY(fixture_->error.contains(QStringLiteral("другому эксперименту")));
        QCOMPARE(fixture_->service->current()->id, before.id);
        QCOMPARE(changed.size(), 0);
        const auto catalog = fixture_->experiments.list();
        QCOMPARE(catalog.size(), 1);
        QCOMPARE(catalog.first().id, before.id);
        QSqlQuery rows(fixture_->db.database());
        QVERIFY(rows.exec("SELECT experiment_id,source_path FROM implementations"));
        QVERIFY(rows.next());
        QCOMPARE(rows.value(0).toString(), before.id);
        QCOMPARE(rows.value(1).toString(), QString("src/sequential/main.cpp"));
        QVERIFY(!rows.next());
    }
    void failedSavePreservesFile() {
        QVERIFY(fixture_->create());
        const auto original = fixture_->service->readSource("src/sequential/main.cpp", &fixture_->error);
        QVERIFY(!fixture_->service->saveSource("../main.cpp", "bad", &fixture_->error));
        QCOMPARE(fixture_->service->readSource("src/sequential/main.cpp", &fixture_->error), original);
    }
    void corruptedMetadataDoesNotOverwriteSource() {
        QVERIFY(fixture_->create());
        const auto original = fixture_->service->readSource("src/sequential/main.cpp", &fixture_->error);
        QFile metadata(QDir(fixture_->service->current()->directory).filePath("experiment.json"));
        QVERIFY(metadata.open(QIODevice::WriteOnly | QIODevice::Truncate));
        metadata.write("{broken");
        metadata.close();
        QVERIFY(!fixture_->code("int main(){return 0;}"));
        QCOMPARE(fixture_->service->readSource("src/sequential/main.cpp", &fixture_->error), original);
    }
    void invalidConfigurationStartsNoProcess() {
        QVERIFY(fixture_->create());
        ToolchainConfiguration checkedCompiler;
        checkedCompiler.available = true;
        ExecutionService execution(fixture_->runs, fixture_->temp.filePath("runs"),
                                   std::make_unique<SequentialBackend>());
        QSignalSpy done(&execution, &ExecutionService::finished);
        RunConfiguration configuration;
        configuration.repetitions = 0;
        QVERIFY(!execution.start(*fixture_->service->current(), configuration, checkedCompiler,
                                 &fixture_->error));
        QVERIFY(!execution.busy());
        QCOMPARE(done.size(), 0);
        QCOMPARE(fixture_->runs.count(), 0);
    }
    void compilationCommand() {
        SequentialBackend backend;
        ToolchainConfiguration toolchain;
        toolchain.compilerPath = "compiler with spaces";
        const auto c = backend.compileCommand(toolchain, {"src/main.cpp"}, "working directory");
        QCOMPARE(c.program, QString("compiler with spaces"));
        QVERIFY(c.arguments.contains("-std=c++20"));
        QVERIFY(c.arguments.contains("src/main.cpp"));
        QCOMPARE(c.workingDirectory, QString("working directory"));
    }
    void executionEnvironmentIsSeparateFromTechnology() {
        RunConfiguration native;
        RunConfiguration container = native;
        container.environment = ExecutionEnvironment::Docker;
        QCOMPARE(native.toJson()["executionEnvironment"].toString(), QString("native"));
        QCOMPARE(container.toJson()["executionEnvironment"].toString(), QString("docker"));
        SequentialBackend backend;
        QCOMPARE(backend.technology(), Technology::Sequential);
        QCOMPARE(executionEnvironmentName(ExecutionEnvironment::Docker), QString("Docker"));
    }
    void unsupportedDockerRunDoesNotFallBackToNative() {
        QVERIFY(fixture_->create());
        ExecutionService execution(fixture_->runs, fixture_->temp.filePath("runs"),
                                   std::make_unique<SequentialBackend>());
        ToolchainConfiguration toolchain;
        toolchain.available = true;
        RunConfiguration configuration;
        configuration.environment = ExecutionEnvironment::Docker;
        QSignalSpy done(&execution, &ExecutionService::finished);
        QVERIFY(!execution.start(*fixture_->service->current(), configuration, toolchain, &fixture_->error));
        QVERIFY(fixture_->error.contains("Docker"));
        QVERIFY(!execution.busy());
        QCOMPARE(done.size(), 0);
        QCOMPARE(fixture_->runs.count(), 0);
        QVERIFY(!QFileInfo::exists(fixture_->temp.filePath("runs")));
    }
    void failedProcessStart() {
        ProcessRunner runner;
        QSignalSpy spy(&runner, &ProcessRunner::finished);
        QVERIFY(runner.start(fixture_->temp.filePath("missing-tool"), {}, fixture_->temp.path(), 1000));
        QTRY_COMPARE_WITH_TIMEOUT(spy.size(), 1, 5000);
        const auto result = qvariant_cast<ProcessOutcome>(spy[0][0]);
        QVERIFY(!result.started);
        QVERIFY(!result.error.isEmpty());
        QVERIFY(!runner.busy());
    }
    void actualMatrixAndRepetitions() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        QVERIFY(fixture_->create());
        RunConfiguration c;
        c.size = 12;
        c.repetitions = 3;
        c.openMpThreads = 2;
        c.mpiProcesses = 3;
        c.cudaLaunch = CudaLaunchDimensions{};
        const auto r = execute(c);
        QVERIFY2(r.has_value(), qPrintable(fixture_->error));
        QCOMPARE(r->status, ExecutionState::Completed);
        QVERIFY(r->standardOutput.contains("verification=OK"));
        QCOMPARE(r->samples.size(), 3);
        QVERIFY(r->representativeTimeMs.has_value());
        QCOMPARE(r->sourceHash.size(), 64);
        QVERIFY(!r->configuration.openMpThreads);
        QVERIFY(!r->configuration.mpiProcesses);
        QCOMPARE(fixture_->runs.count(), 1);
        QSqlQuery record(fixture_->db.database());
        QVERIFY(record.exec("SELECT configuration_json FROM runs"));
        QVERIFY(record.next());
        const auto configuration = QJsonDocument::fromJson(record.value(0).toByteArray()).object();
        QVERIFY(!configuration.contains("openMpThreads"));
        QVERIFY(!configuration.contains("mpiProcesses"));
        QVERIFY(!configuration.contains("cudaLaunch"));
    }
    void explicitCompilerWithEmptyPath() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        const QByteArray savedPath = qgetenv("PATH");
        const auto restore = qScopeGuard([savedPath] { qputenv("PATH", savedPath); });
        qputenv("PATH", "");
        CompilerDetector detector;
        QSignalSpy checked(&detector, &CompilerDetector::finished);
        detector.check(compiler_.compilerPath);
        QTRY_COMPARE_WITH_TIMEOUT(checked.size(), 1, 30000);
        const auto toolchain = qvariant_cast<ToolchainConfiguration>(checked[0][0]);
        QVERIFY2(toolchain.available, qPrintable(toolchain.diagnostic));
        QVERIFY(fixture_->create());
        const auto result = execute();
        QVERIFY(result);
        QCOMPARE(result->status, ExecutionState::Completed);
        QVERIFY(result->standardOutput.contains("verification=OK"));
    }
    void environmentProbesReportPathsAndVersions() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        ExperimentWindow ui(*fixture_);
        ui.window.setPage(6);
        auto *diagnostics = ui.window.findChild<QLabel *>("environmentDiagnostics");
        QVERIFY(diagnostics);
        QVERIFY(diagnostics->text().contains(QStringLiteral("ещё не выполнялась")));
        ui.environment.check(compiler_.compilerPath);
        auto *toolkits = ui.window.findChild<QComboBox *>("cudaToolkitSelector");
        QVERIFY(toolkits);
        QCOMPARE(toolkits->currentText(), QStringLiteral("Проверка CUDA Toolkit…"));
        QTRY_VERIFY_WITH_TIMEOUT(!ui.environment.checking(), 60000);
        const auto checked = ui.environment.toolchain();
        QVERIFY2(checked.available, qPrintable(checked.diagnostic));
        QVERIFY2(checked.openMp.available, qPrintable(checked.openMp.diagnostic));
        QCOMPARE(checked.openMp.path, checked.compilerPath);
        QVERIFY(checked.openMp.version.startsWith("_OPENMP "));
        QVERIFY(diagnostics->text().contains(checked.compilerPath));
        QVERIFY(diagnostics->text().contains(checked.compilerVersion));
        QVERIFY(diagnostics->text().contains(checked.openMp.version));
        QVERIFY(diagnostics->text().contains(checked.mpi.diagnostic));
#if defined(Q_OS_LINUX)
        if (!QStandardPaths::findExecutable("mpiexec.openmpi").isEmpty())
            QVERIFY2(checked.mpi.available, qPrintable(checked.mpi.diagnostic));
#endif
        if (checked.mpi.available) {
            QVERIFY(QFileInfo(checked.mpi.path).isExecutable());
            QVERIFY(!checked.mpi.version.isEmpty());
            QVERIFY(diagnostics->text().contains(checked.mpi.path));
            QVERIFY(diagnostics->text().contains(checked.mpi.version));
        }

        ui.environment.check(fixture_->temp.filePath("missing-g++"));
        QTRY_VERIFY_WITH_TIMEOUT(!ui.environment.checking(), 60000);
        const auto failed = ui.environment.toolchain();
        QVERIFY(!failed.available);
        QVERIFY(!failed.openMp.available);
        QVERIFY(failed.compilerVersion.isEmpty());
        QVERIFY(!failed.openMp.diagnostic.isEmpty());
        QCOMPARE(failed.mpi.available, checked.mpi.available);
        QCOMPARE(failed.mpi.path, checked.mpi.path);
        QCOMPARE(failed.mpi.version, checked.mpi.version);
    }
    void systemPageShowsInventoryWithoutAssumingNvidia() {
        ExperimentWindow ui(*fixture_);
        ui.window.setPage(5);
        auto *label = ui.window.findChild<QLabel *>("systemInfo");
        QVERIFY(label);
        const auto snapshot = ui.system.capture();
        const auto text = label->text();
        QVERIFY(snapshot.logicalCores > 0);
        QVERIFY(snapshot.ramBytes.value_or(0) > 0);
        QVERIFY(!snapshot.osName.isEmpty());
        QVERIFY(text.contains(QStringLiteral("Логических ядер: %1").arg(snapshot.logicalCores)));
        QVERIFY(text.contains(QStringLiteral("Оперативная память: ")));
        QVERIFY(text.contains(QStringLiteral("ОС: ") + snapshot.osName));
        const auto unknown = QStringLiteral("Неизвестно");
        QVERIFY(text.contains(QStringLiteral("Процессор: ") +
                              (snapshot.cpuModel.isEmpty() ? unknown : snapshot.cpuModel)));
        const auto physical = snapshot.physicalCores ? QString::number(*snapshot.physicalCores) : unknown;
        QVERIFY(text.contains(QStringLiteral("Физических ядер: ") + physical));
        QVERIFY(text.contains(QStringLiteral("GPU: ") +
                              (snapshot.gpuModel.isEmpty() ? unknown : snapshot.gpuModel)));
        const auto nvidia = !snapshot.nvidiaGpuDetected   ? unknown
                            : *snapshot.nvidiaGpuDetected ? QStringLiteral("Обнаружен")
                                                          : QStringLiteral("Не обнаружен");
        QVERIFY(text.contains(QStringLiteral("NVIDIA GPU: ") + nvidia));
        QCOMPARE(ui.execution.canExecute(Technology::Sequential, compiler_), compiler_.available);

        SystemSnapshot undiscovered;
        QVERIFY(!undiscovered.toJson().contains("nvidiaGpuDetected"));
        undiscovered.nvidiaGpuDetected = false;
        const auto explicitlyAbsent = undiscovered.toJson().value("nvidiaGpuDetected");
        QVERIFY(explicitlyAbsent.isBool());
        QVERIFY(!explicitlyAbsent.toBool());
    }
    void cudaCpuEnvironmentUpdatesAfterFailedCheck() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        const auto originalDevices = qgetenv("CUDA_VISIBLE_DEVICES");
        const auto restore = qScopeGuard([&] {
            if (originalDevices.isNull())
                qunsetenv("CUDA_VISIBLE_DEVICES");
            else
                qputenv("CUDA_VISIBLE_DEVICES", originalDevices);
        });
        qputenv("CUDA_VISIBLE_DEVICES", "-1");
        ExperimentWindow ui(*fixture_);
        ui.window.setPage(6);
        auto *diagnostics = ui.window.findChild<QLabel *>("environmentDiagnostics");
        QVERIFY(diagnostics);
        ui.environment.check(compiler_.compilerPath);
        QTRY_VERIFY_WITH_TIMEOUT(!ui.environment.checking(), 70000);
        const auto checked = ui.environment.toolchain().cudaCpu;
        QVERIFY2(checked.available, qPrintable(checked.diagnostic));
        QCOMPARE(checked.path, compiler_.compilerPath);
        QCOMPARE(checked.version, CudaCpuTranslator{}.version());
        QVERIFY(checked.diagnostic.contains("C++17"));
        QVERIFY(diagnostics->text().contains(QStringLiteral("CUDA-транслятор / CPU — доступно")));
        ui.environment.check(fixture_->temp.filePath("missing-cxx17"));
        QTRY_VERIFY_WITH_TIMEOUT(!ui.environment.checking(), 70000);
        const auto failed = ui.environment.toolchain().cudaCpu;
        QVERIFY(!failed.available);
        QVERIFY(failed.path.isEmpty());
        QVERIFY(failed.diagnostic.contains(QStringLiteral("Укажите рабочий GCC")));
        QVERIFY(diagnostics->text().contains(QStringLiteral("CUDA-транслятор / CPU — недоступно")));
    }
    void missingMpiKeepsGccAndOpenMpAvailable() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        const QByteArray originalPath = qgetenv("PATH");
        const QByteArray originalMpiBin = qgetenv("MSMPI_BIN");
        const auto restore = qScopeGuard([&] {
            qputenv("PATH", originalPath);
            if (originalMpiBin.isNull())
                qunsetenv("MSMPI_BIN");
            else
                qputenv("MSMPI_BIN", originalMpiBin);
        });
        qputenv("PATH", QFile::encodeName(fixture_->temp.path()));
        qunsetenv("MSMPI_BIN");
        CompilerDetector detector;
        QSignalSpy finished(&detector, &CompilerDetector::finished);
        detector.check(compiler_.compilerPath);
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 60000);
        const auto checked = qvariant_cast<ToolchainConfiguration>(finished.first().first());
        QVERIFY2(checked.available, qPrintable(checked.diagnostic));
        QVERIFY2(checked.openMp.available, qPrintable(checked.openMp.diagnostic));
        QVERIFY(!checked.mpi.available);
        QVERIFY(checked.mpi.path.isEmpty());
        QVERIFY(!checked.mpi.diagnostic.isEmpty());
    }
    void compilationError() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        QVERIFY(fixture_->create());
        QVERIFY(fixture_->code("int main( { broken"));
        const auto r = execute();
        QVERIFY(r);
        QCOMPARE(r->status, ExecutionState::Failed);
        QVERIFY(!r->buildOutput.isEmpty());
        QVERIFY(r->buildOutput.contains(QStringLiteral("Код завершения компиляции: %1\n").arg(r->exitCode)));
        QVERIFY(r->exitCode != 0);
        QVERIFY(!r->representativeTimeMs);
        QVERIFY(r->samples.isEmpty());
    }
    void cudaCpuTranslatesAndBuildsAuthorsExample() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        QFile input(":/test-fixtures/cuda_vector_add.cu");
        QVERIFY(input.open(QIODevice::ReadOnly));
        const auto original = QString::fromUtf8(input.readAll());
        const CudaCpuTranslator translator;
        QCOMPARE(translator.version(), QString("1.0"));
        const auto generated = translator.translate(original);
        QVERIFY2(generated.error.isEmpty(), qPrintable(generated.error));
        QVERIFY(generated.source.contains("launchKernel(add, dim3(1), dim3(3), d_a, d_b, d_c)"));
        QVERIFY(!generated.source.contains("__global__"));
        QVERIFY(!generated.source.contains("<<<"));
        QFile runtime(":/cuda-cpu/parallellab_cuda_cpu.h");
        QVERIFY(runtime.open(QIODevice::ReadOnly));
        const QDir path(fixture_->temp.path());
        QVERIFY(writeBytes(path.filePath("parallellab_cuda_cpu.h"), runtime.readAll()));
        QVERIFY(writeBytes(path.filePath("generated.cpp"), generated.source.toUtf8()));
        ProcessRunner runner;
        QSignalSpy done(&runner, &ProcessRunner::finished);
        const auto binary = SequentialBackend::executableName();
        const auto environment = toolchainEnvironment(compiler_.compilerPath);
        QVERIFY(runner.start(compiler_.compilerPath, {"-std=c++17", "generated.cpp", "-o", binary},
                             path.path(), 30000, environment));
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 38000);
        const auto built = qvariant_cast<ProcessOutcome>(done.takeFirst().first());
        QVERIFY2(built.exitCode == 0, built.standardError.constData());
        QVERIFY(runner.start(path.filePath(binary), {}, path.path(), 10000, environment));
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 12000);
        const auto executed = qvariant_cast<ProcessOutcome>(done.first().first());
        QCOMPARE(executed.exitCode, 0);
        QVERIFY(executed.standardOutput.contains("5 7 9"));
    }
    void cudaCpuPreservesCommentsAndLiterals() {
        const CudaCpuTranslator translator;
        const QString comment = "// __syncthreads <<< fake(data)>>>\n";
        const QString literal = "const char *text = \"__shared__ <<< fake >>>\";\n";
        const auto result = translator.translate(
            comment + literal + "__global__ void k() {}\nint main() { k<<<dim3(2, 1), dim3(1, 3)>>>(); }");
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QVERIFY(result.source.contains(comment));
        QVERIFY(result.source.contains(literal));
        QVERIFY(result.source.contains("launchKernel(k, dim3(dim3(2, 1)), dim3(dim3(1, 3)))"));
    }
    void cudaCpuRejectsUnsupportedCode_data() {
        QTest::addColumn<QString>("code");
        QTest::addColumn<QString>("diagnostic");
        QTest::newRow("barrier") << QString("__global__ void k() { __syncthreads(); }")
                                 << QString("__syncthreads");
        QTest::newRow("shared") << QString("__global__ void k() { __shared__ int buffer[4]; }")
                                << QString("__shared__");
        QTest::newRow("event") << QString("int main(){ cudaEvent_t event; }") << QString("cudaEvent_t");
        QTest::newRow("third-parameter")
            << QString("__global__ void k() {}\nint main(){ k<<<1, 2, 3>>>(); }") << QString("Grid");
        QTest::newRow("unfinished-launch")
            << QString("__global__ void k() {}\nint main(){ k<<<1, 2(); }") << QString(">>>");
        QTest::newRow("dynamic-launch")
            << QString("__global__ void k() { k<<<1, 2>>>(); }") << QStringLiteral("из другого ядра");
        QTest::newRow("cuda-header") << QString("#include <cuda_runtime_api.h>\n")
                                     << QString("cuda_runtime_api.h");
        QTest::newRow("atomic") << QString("__global__ void k(int *x) { atomicAdd(x, 1); }")
                                << QString("atomicAdd");
    }
    void cudaCpuRejectsUnsupportedCode() {
        QFETCH(QString, code);
        QFETCH(QString, diagnostic);
        const auto result = CudaCpuTranslator{}.translate(code);
        QVERIFY(result.source.isEmpty());
        QVERIFY2(result.error.contains(diagnostic), qPrintable(result.error));
    }
    void cudaPreviewBindsToSourceRevisionAndDropsFailures() {
        const QDir root(fixture_->temp.path());
        QFile sample(":/test-fixtures/cuda_vector_add.cu");
        QVERIFY(sample.open(QIODevice::ReadOnly));
        const auto original = sample.readAll();
        QVERIFY(writeBytes(root.filePath("kernel.cu"), original));
        auto manifest = candidateManifest();
        manifest["formatVersion"] = 2;
        auto implementation = manifest["implementations"].toArray().first().toObject();
        implementation["technology"] = 3;
        implementation["sourceFiles"] = QJsonArray{"kernel.cu"};
        manifest["implementations"] = QJsonArray{implementation};
        const auto path = root.filePath("experiment.json");
        QVERIFY(writeBytes(path, QJsonDocument(manifest).toJson()));
        QVERIFY2(fixture_->service->open(path, &fixture_->error), qPrintable(fixture_->error));

        ExperimentWindow ui(*fixture_);
        ui.window.show();
        ui.window.setPage(2);
        auto *preview = ui.window.findChild<QPushButton *>("cudaPreviewButton");
        QVERIFY(preview && preview->isVisible() && preview->isEnabled());
        QTest::mouseClick(preview, Qt::LeftButton);
        const auto dialog = [&] { return ui.window.findChild<QDialog *>("cudaTranslationDialog"); };
        QTRY_VERIFY_WITH_TIMEOUT(dialog() != nullptr, 8000);
        auto *text = dialog()->findChild<CodeEditor *>("translatedCode");
        QVERIFY(text && text->isReadOnly());
        QVERIFY(text->toPlainText().contains("launchKernel(add, dim3(1), dim3(3)"));
        auto *origin = dialog()->findChild<QLabel *>("cudaTranslationOrigin");
        const auto hash = QCryptographicHash::hash(original, QCryptographicHash::Sha256).toHex();
        QVERIFY(origin && origin->text().contains(QString::fromLatin1(hash)));
        QVERIFY(origin->text().contains("kernel.cu"));
        QFile generated(dialog()->property("generatedFile").toString());
        QVERIFY(generated.open(QIODevice::ReadOnly));
        const auto saved = QString::fromUtf8(generated.readAll());
        QVERIFY(saved.contains("launchKernel(add"));
        generated.close();
        dialog()->close();
        QTRY_VERIFY(dialog() == nullptr);

        auto *editor = ui.window.findChild<CodeEditor *>("codeEditor");
        QVERIFY(editor);
        editor->appendPlainText("__shared__ int unsupported[2];");
        const auto draft = editor->toPlainText();
        QCOMPARE(editor->document()->isModified(), true);
        QTest::mouseClick(preview, Qt::LeftButton);
        const auto warning = [&] { return ui.window.findChild<QMessageBox *>(); };
        QTRY_VERIFY_WITH_TIMEOUT(warning() != nullptr, 8000);
        QVERIFY(warning()->text().contains("__shared__"));
        QVERIFY(dialog() == nullptr);
        QCOMPARE(editor->toPlainText(), draft);
        QFile originalFile(root.filePath("kernel.cu"));
        QVERIFY(originalFile.open(QIODevice::ReadOnly));
        QCOMPARE(originalFile.readAll(), original);
        warning()->accept();
    }
    void cudaRunFromWorkspaceMatchesSequentialResult() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        QVERIFY2(compiler_.cudaCpu.available, qPrintable(compiler_.cudaCpu.diagnostic));
        const QDir root(fixture_->temp.path());
        const QString kernelPath = "kernels/add.cu";
        QFile sample(":/test-fixtures/cuda_vector_add.cu");
        QVERIFY(sample.open(QIODevice::ReadOnly));
        const auto original = sample.readAll();
        QVERIFY(root.mkdir("kernels"));
        QVERIFY(writeBytes(root.filePath(kernelPath), original));
        QVERIFY(writeBytes(root.filePath("main.cpp"),
                           "#include <cstdio>\n"
                           "int main() {\n"
                           "    const int a[] = {1, 2, 3}, b[] = {4, 5, 6};\n"
                           "    for (int i = 0; i < 3; ++i) std::printf(\"%d \", a[i] + b[i]);\n"
                           "}\n"));
        auto manifest = candidateManifest();
        manifest["formatVersion"] = 2;
        auto implementations = manifest["implementations"].toArray();
        const auto cudaId = newId();
        implementations.append(
            QJsonObject{{"id", cudaId}, {"technology", 3}, {"sourceFiles", QJsonArray{kernelPath}}});
        manifest["implementations"] = implementations;
        const auto path = root.filePath("experiment.json");
        QVERIFY(writeBytes(path, QJsonDocument(manifest).toJson()));
        QVERIFY2(fixture_->service->open(path, &fixture_->error), qPrintable(fixture_->error));

        ExperimentWindow ui(*fixture_);
        ui.execution.addBackend(std::make_unique<CudaCpuBackend>());
        ui.settings.setValue("trustedCodeAccepted", true);
        ui.environment.check(compiler_.compilerPath);
        QTRY_VERIFY_WITH_TIMEOUT(!ui.environment.checking(), 60000);
        QVERIFY(ui.execution.canExecute(Technology::CudaTranslator, ui.environment.toolchain()));
        ui.window.show();
        ui.window.setPage(2);
        auto *run = ui.window.findChild<QPushButton *>("runButton");
        QVERIFY(run && run->isEnabled());
        QSignalSpy done(&ui.execution, &ExecutionService::finished);
        QTest::mouseClick(run, Qt::LeftButton);
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 60000);
        const auto sequential = qvariant_cast<RunResult>(done.takeFirst().first());
        QCOMPARE(sequential.status, ExecutionState::Completed);

        auto *selector = ui.window.findChild<QComboBox *>("implementationSelector");
        QVERIFY(selector);
        QTest::keyClick(selector, Qt::Key_End);
        QCOMPARE(selector->currentData().toInt(), static_cast<int>(Technology::CudaTranslator));
        auto *toggle = ui.window.findChild<QCheckBox *>("overrideCudaLaunch");
        QVERIFY(toggle && toggle->isVisible());
        toggle->setChecked(true);
        auto *block = ui.window.findChild<QLineEdit *>("cudaBlockX");
        QVERIFY(block && block->isEnabled());
        block->setText("3");
        QVERIFY(run->isEnabled());
        QTest::mouseClick(run, Qt::LeftButton);
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 60000);
        const auto result = qvariant_cast<RunResult>(done.takeFirst().first());
        QVERIFY2(result.status == ExecutionState::Completed, qPrintable(result.buildOutput));
        QCOMPARE(result.technology, Technology::CudaTranslator);
        QCOMPARE(result.implementationId, cudaId);
        QCOMPARE(result.standardOutput, sequential.standardOutput);
        QVERIFY(result.standardOutput.contains("5 7 9"));
        QVERIFY(result.representativeTimeMs);
        QVERIFY(result.configuration.cudaLaunch);
        QCOMPARE(result.configuration.cudaLaunch->block[0], 3);
        QVERIFY(result.buildOutput.contains(QStringLiteral("Трансляция CUDA для выполнения на CPU")));
        QVERIFY(result.compilerFlags.contains("-std=c++17"));
        QVERIFY(!result.compilerFlags.contains("-std=c++20"));

        const QDir snapshot(result.sourceDirectory);
        QFile generated(snapshot.filePath("kernels/parallellab-generated.cpp"));
        QVERIFY(generated.open(QIODevice::ReadOnly));
        QVERIFY(generated.readAll().contains("launchKernel(add, dim3(1, 1, 1), dim3(3, 1, 1)"));
        QVERIFY(snapshot.exists("kernels/parallellab_cuda_cpu.h"));
        QVERIFY(!root.exists("kernels/parallellab-generated.cpp"));
        QFile input(root.filePath(kernelPath));
        QVERIFY(input.open(QIODevice::ReadOnly));
        QCOMPARE(input.readAll(), original);
        const auto history = ui.history.list(result.experimentId);
        QCOMPARE(history.size(), 2);
        QCOMPARE(history.first().id, result.id);
        QCOMPARE(history.first().technology, Technology::CudaTranslator);
        QCOMPARE(history.first().snapshot.toolVersions.value("cudaCpu").toString(),
                 compiler_.cudaCpu.version);
        QVERIFY(history.first().configuration.cudaLaunch);
        QCOMPARE(history.first().configuration.cudaLaunch->block[0], 3);

        ui.window.setPage(3);
        auto *table = ui.window.findChild<QTableWidget *>("resultsTable");
        QVERIFY(table && table->rowCount() == 2);
        table->selectRow(0);
        const auto *details = ui.window.findChild<QPlainTextEdit *>("resultDetails");
        QVERIFY(details);
        const auto text = details->toPlainText();
        QVERIFY(text.contains(QStringLiteral("Технология: CUDA-транслятор / CPU")));
        QVERIFY(text.contains(QStringLiteral("Среда выполнения кода CUDA: CPU")));
        QVERIFY(text.contains(QStringLiteral("Виртуальный Grid: 1 × 1 × 1")));
        QVERIFY(text.contains(QStringLiteral("Виртуальный Block: 3 × 1 × 1")));
        QVERIFY(text.contains("wall-clock process time"));
        QVERIFY(!text.contains(QStringLiteral("производительность GPU"), Qt::CaseInsensitive));
    }
    void cudaPipelineStopsAtFailedStage_data() {
        QTest::addColumn<QString>("code");
        QTest::addColumn<int>("stage");
        QTest::newRow("translation") << QString("__global__ void k() { __syncthreads(); }\n") << 0;
        QTest::newRow("compilation") << QString("__global__ void k() { missing_symbol(); }\n"
                                                "int main() { k<<<1, 1>>>(); }\n")
                                     << 1;
        QTest::newRow("execution") << QString("__global__ void k() {}\n"
                                              "int main() { k<<<1, 1>>>(); return 7; }\n")
                                   << 2;
    }
    void cudaPipelineStopsAtFailedStage() {
        QFETCH(QString, code);
        QFETCH(int, stage);
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        QVERIFY2(compiler_.cudaCpu.available, qPrintable(compiler_.cudaCpu.diagnostic));
        const QDir root(fixture_->temp.path());
        QVERIFY(writeBytes(root.filePath("kernel.cu"), code.toUtf8()));
        auto manifest = candidateManifest();
        manifest["formatVersion"] = 2;
        manifest["implementations"] = QJsonArray{
            QJsonObject{{"id", newId()}, {"technology", 3}, {"sourceFiles", QJsonArray{"kernel.cu"}}}};
        const auto path = root.filePath("experiment.json");
        QVERIFY(writeBytes(path, QJsonDocument(manifest).toJson()));
        QVERIFY2(fixture_->service->open(path, &fixture_->error), qPrintable(fixture_->error));

        const auto runs = root.filePath("runs");
        ExecutionService execution(fixture_->runs, runs, std::make_unique<CudaCpuBackend>());
        RunHistoryService history(fixture_->runs);
        QSignalSpy states(&execution, &ExecutionService::stateChanged);
        QSignalSpy done(&execution, &ExecutionService::finished);
        RunConfiguration configuration;
        configuration.repetitions = 2;
        const bool started =
            execution.start(*fixture_->service->current(), configuration, compiler_, &fixture_->error);
        if (stage == 0) {
            QVERIFY(!started);
            QVERIFY(fixture_->error.contains("__syncthreads"));
            QVERIFY(states.isEmpty());
            QVERIFY(done.isEmpty());
            QCOMPARE(history.count(), 0);
            QVERIFY(QDir(runs).entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty());
            return;
        }
        QVERIFY2(started, qPrintable(fixture_->error));
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 60000);
        const auto result = qvariant_cast<RunResult>(done.first().first());
        QCOMPARE(result.status, ExecutionState::Failed);
        QCOMPARE(result.technology, Technology::CudaTranslator);
        QVERIFY(!result.representativeTimeMs);
        QCOMPARE(history.count(), 1);
        QCOMPARE(qvariant_cast<ExecutionState>(states.first().first()), ExecutionState::Compiling);
        QCOMPARE(qvariant_cast<ExecutionState>(states.last().first()), ExecutionState::Failed);
        if (stage == 1) {
            QCOMPARE(states.size(), 2);
            QVERIFY(result.buildOutput.contains("missing_symbol"));
            QVERIFY(result.samples.isEmpty());
            QVERIFY(!QDir(result.sourceDirectory).exists(SequentialBackend::executableName()));
        } else {
            QCOMPARE(states.size(), 3);
            QCOMPARE(qvariant_cast<ExecutionState>(states.at(1).first()), ExecutionState::Running);
            QCOMPARE(result.exitCode, 7);
            QCOMPARE(result.samples.size(), 1);
            QCOMPARE(result.samples.first().status, ExecutionState::Failed);
            QVERIFY(!result.samples.first().executionTimeMs);
            QVERIFY(result.samples.first().processElapsedMs);
        }
    }
    void seriesKeepsReviewedPlanAndContinuesAfterExecutionError() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        QVERIFY2(fixture_->create(), qPrintable(fixture_->error));
        QVERIFY(fixture_->code("#include <cstring>\n"
                               "int main(int argc, char **argv) {\n"
                               "    return argc > 1 && std::strcmp(argv[1], \"2\") == 0 ? 7 : 0;\n"
                               "}\n"));
        const auto &experiment = *fixture_->service->current();
        const auto id = experiment.implementations.first().id;
        ExecutionService execution(fixture_->runs, fixture_->temp.filePath("runs"),
                                   std::make_unique<SequentialBackend>());
        RunSeriesService series(execution);
        QSignalSpy results(&execution, &ExecutionService::finished);
        RunConfiguration configuration;
        configuration.repetitions = RunConfiguration::maxRepetitions;
        QVERIFY(
            !series.validate(experiment, QVector<SeriesStep>(4, {id, configuration}), compiler_).isEmpty());
        QVERIFY(!series.validate(experiment, {}, compiler_).isEmpty());
        QVERIFY(!series.validate(experiment, {{newId(), configuration}}, compiler_).isEmpty());
        QCOMPARE(results.size(), 0);

        QVector<SeriesStep> plan;
        configuration.repetitions = 1;
        for (int size : {1, 2, 3}) {
            configuration.size = size;
            plan.append({id, configuration});
        }
        QVERIFY(series.validate(experiment, plan, compiler_).isEmpty());
        QVERIFY2(series.start(experiment, plan, compiler_, &fixture_->error), qPrintable(fixture_->error));
        plan.first().configuration.size = 99;
        QTRY_VERIFY_WITH_TIMEOUT(!series.busy(), 60000);
        QCOMPARE(series.state(), SeriesState::PartialFailure);
        QCOMPARE(series.finishedConfigurations(), 3);
        QCOMPARE(series.steps().at(0).state, SeriesStepState::Completed);
        QCOMPARE(series.steps().at(1).state, SeriesStepState::Failed);
        QCOMPARE(series.steps().at(2).state, SeriesStepState::Completed);
        QCOMPARE(results.size(), 3);
        QString seriesId;
        for (int i = 0; i < results.size(); ++i) {
            const auto run = qvariant_cast<RunResult>(results.at(i).first());
            QCOMPARE(run.configuration.size, i + 1);
            if (i == 0)
                seriesId = run.seriesId;
            QVERIFY(!seriesId.isEmpty());
            QCOMPARE(run.seriesId, seriesId);
        }
        const auto history = fixture_->runs.list(experiment.id);
        QCOMPARE(history.size(), 3);
        for (const auto &run : history)
            QCOMPARE(run.seriesId, seriesId);
    }
    void seriesCancellationSkipsPendingConfigurations() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        QVERIFY2(fixture_->create(), qPrintable(fixture_->error));
        QVERIFY(fixture_->code("#include <chrono>\n#include <thread>\n"
                               "int main() { std::this_thread::sleep_for(std::chrono::seconds(25)); }\n"));
        const auto &experiment = *fixture_->service->current();
        const auto id = experiment.implementations.first().id;
        ExecutionService execution(fixture_->runs, fixture_->temp.filePath("runs"),
                                   std::make_unique<SequentialBackend>());
        RunSeriesService series(execution);
        RunConfiguration configuration;
        configuration.repetitions = 3;
        const QVector<SeriesStep> plan{{id, configuration}, {id, configuration}};
        QVERIFY2(series.start(experiment, plan, compiler_, &fixture_->error), qPrintable(fixture_->error));
        series.cancel();
        QCOMPARE(series.state(), SeriesState::Cancelled);
        QCOMPARE(series.finishedConfigurations(), 0);
        QCOMPARE(series.steps().at(0).state, SeriesStepState::Skipped);
        QCOMPARE(fixture_->runs.count(), 0);

        QVERIFY2(series.start(experiment, plan, compiler_, &fixture_->error), qPrintable(fixture_->error));
        QTRY_COMPARE_WITH_TIMEOUT(execution.state(), ExecutionState::Running, 15000);
        series.cancel();
        QTRY_VERIFY_WITH_TIMEOUT(!series.busy(), 15000);
        QCOMPARE(series.state(), SeriesState::Cancelled);
        QCOMPARE(series.finishedConfigurations(), 1);
        QCOMPARE(series.steps().at(0).state, SeriesStepState::Cancelled);
        QCOMPARE(series.steps().at(1).state, SeriesStepState::Skipped);
        QCOMPARE(series.finishedRepetitions(), 1);
        QCOMPARE(series.steps().at(0).samples.size(), 1);
        QCOMPARE(series.steps().at(0).samples.first().status, ExecutionState::Cancelled);
        QVERIFY(!series.steps().at(0).samples.first().executionTimeMs);
        QVERIFY(series.steps().at(1).samples.isEmpty());
        const auto history = fixture_->runs.list(experiment.id);
        QCOMPARE(history.size(), 1);
        QCOMPARE(history.first().status, ExecutionState::Cancelled);
        QVERIFY(!history.first().representativeTimeMs);
    }
    void seriesShowsIndividualRepetitionsAfterPartialFailure() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        QVERIFY2(fixture_->create(), qPrintable(fixture_->error));
        QVERIFY(fixture_->code("#include <cstdio>\n"
                               "int main(int argc, char **argv) {\n"
                               "    if (argc != 2 || argv[1][0] != '1') return 0;\n"
                               "    if (auto *marker = std::fopen(\"repeat.flag\", \"rb\")) {\n"
                               "        std::fclose(marker);\n"
                               "        return 7;\n"
                               "    }\n"
                               "    auto *marker = std::fopen(\"repeat.flag\", \"wb\");\n"
                               "    if (!marker) return 8;\n"
                               "    return std::fclose(marker);\n"
                               "}\n"));
        const auto &experiment = *fixture_->service->current();
        const auto id = experiment.implementations.first().id;
        ExperimentWindow ui(*fixture_);
        RunConfiguration configuration;
        configuration.repetitions = 3;
        RunSeriesDialog dialog(
            ui.execution, experiment, id, configuration, compiler_, [] { return true; }, &ui.window);
        dialog.show();
        auto *parameter = dialog.findChild<QComboBox *>("seriesParameter");
        auto *values = dialog.findChild<QLineEdit *>("seriesValues");
        auto *start = dialog.findChild<QPushButton *>("startSeriesButton");
        auto *samples = dialog.findChild<QTableWidget *>("seriesSamples");
        auto *summary = dialog.findChild<QLabel *>("seriesSummary");
        auto *progress = dialog.findChild<QProgressBar *>("seriesProgress");
        QVERIFY(parameter && values && start && samples && summary && progress);
        parameter->setCurrentIndex(parameter->findData(int(SeriesParameter::ProblemSize)));
        values->setText("1, 2");
        QVERIFY(start->isEnabled());
        QCOMPARE(samples->rowCount(), 3);
        QCOMPARE(samples->item(0, 1)->text(), QStringLiteral("Запланировано"));
        QTest::mouseClick(start, Qt::LeftButton);
        QTRY_COMPARE_WITH_TIMEOUT(summary->text(), QStringLiteral("Серия завершена с ошибками"), 60000);
        QCOMPARE(progress->maximum(), 6);
        QCOMPARE(progress->value(), 5);
        QCOMPARE(samples->item(0, 1)->text(), stateName(ExecutionState::Completed));
        QCOMPARE(samples->item(1, 1)->text(), stateName(ExecutionState::Failed));
        QCOMPARE(samples->item(1, 2)->text(), QString("7"));
        QCOMPARE(samples->item(1, 3)->text(), QStringLiteral("Нет измерения"));
        QCOMPARE(samples->item(2, 1)->text(), QStringLiteral("Не выполнено"));
        QCOMPARE(samples->item(2, 3)->text(), QStringLiteral("—"));

        const auto history = fixture_->runs.list(experiment.id);
        QCOMPARE(history.size(), 2);
        const auto &failed = history.last();
        QCOMPARE(failed.configuration.size, 1);
        QCOMPARE(failed.samples.size(), 2);
        QCOMPARE(failed.samples.first().repetitionIndex, 1);
        QVERIFY(failed.samples.first().executionTimeMs);
        QCOMPARE(failed.samples.last().repetitionIndex, 2);
        QVERIFY(!failed.samples.last().executionTimeMs);
        QVERIFY(!failed.representativeTimeMs);
        QCOMPARE(history.first().samples.size(), 3);
        QVERIFY(history.first().representativeTimeMs);
        dialog.close();

        ui.window.show();
        ui.window.setPage(3);
        auto *results = ui.window.findChild<QTableWidget *>("resultsTable");
        auto *savedSamples = ui.window.findChild<QTableWidget *>("samplesTable");
        QVERIFY(results && savedSamples);
        QCOMPARE(results->rowCount(), 2);
        results->selectRow(1);
        QCOMPARE(savedSamples->rowCount(), 3);
        QCOMPARE(savedSamples->item(2, 1)->text(), QStringLiteral("Не выполнено"));
        QCOMPARE(savedSamples->item(2, 3)->text(), QStringLiteral("—"));
    }
    void seriesStopsOnStorageErrorAndKeepsCompletedRuns() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        QVERIFY2(fixture_->create(), qPrintable(fixture_->error));
        QVERIFY(fixture_->code("int main() { return 0; }\n"));
        QSqlQuery query(fixture_->db.database());
        QVERIFY(query.exec("CREATE TRIGGER refuse_second_series_sample BEFORE INSERT ON run_samples "
                           "WHEN (SELECT COUNT(*) FROM runs) > 1 "
                           "BEGIN SELECT RAISE(ABORT, 'series sample write denied'); END"));
        const auto &experiment = *fixture_->service->current();
        const auto id = experiment.implementations.first().id;
        ExecutionService execution(fixture_->runs, fixture_->temp.filePath("runs"),
                                   std::make_unique<SequentialBackend>());
        RunSeriesService series(execution);
        QSignalSpy finished(&execution, &ExecutionService::finished);
        QSignalSpy storageErrors(&execution, &ExecutionService::storageError);
        const QVector<SeriesStep> plan{{id, {}}, {id, {}}, {id, {}}};
        QVERIFY2(series.start(experiment, plan, compiler_, &fixture_->error), qPrintable(fixture_->error));
        QTRY_VERIFY_WITH_TIMEOUT(!series.busy(), 60000);
        QCOMPARE(series.state(), SeriesState::PartialFailure);
        QCOMPARE(series.finishedConfigurations(), 2);
        QCOMPARE(series.finishedRepetitions(), 2);
        QCOMPARE(series.steps().at(0).state, SeriesStepState::Completed);
        QCOMPARE(series.steps().at(1).state, SeriesStepState::Failed);
        QVERIFY(series.steps().at(1).diagnostic.contains("series sample write denied"));
        QCOMPARE(series.steps().at(2).state, SeriesStepState::Skipped);
        QVERIFY(series.steps().at(2).samples.isEmpty());
        QCOMPARE(storageErrors.size(), 1);
        QCOMPARE(finished.size(), 2);
        const auto first = qvariant_cast<RunResult>(finished.first().first());
        const auto second = qvariant_cast<RunResult>(finished.last().first());
        QVERIFY(first.savedInHistory);
        QVERIFY(!second.savedInHistory);
        const auto history = fixture_->runs.list(experiment.id);
        QCOMPARE(history.size(), 1);
        QCOMPARE(history.first().id, first.id);
        QCOMPARE(history.first().seriesId, second.seriesId);
        QVERIFY(query.exec("SELECT COUNT(*) FROM system_snapshots"));
        QVERIFY(query.next());
        QCOMPARE(query.value(0).toInt(), 1);
    }
    void seriesSweepAppliesOnlySupportedParametersAndPreservesOrder() {
        Experiment experiment;
        const Implementation sequential{newId(), Technology::Sequential, {"main.cpp"}};
        const Implementation openMp{newId(), Technology::OpenMP, {"openmp.cpp"}};
        const Implementation mpi{newId(), Technology::MPI, {"mpi.cpp"}};
        experiment.implementations = {sequential, openMp, mpi};
        RunConfiguration common;
        common.size = 256;
        common.repetitions = 2;
        common.arguments = QStringList{"fixed"};
        auto openMpConfiguration = common;
        openMpConfiguration.openMpThreads = 1;
        auto mpiConfiguration = common;
        mpiConfiguration.mpiProcesses = 1;
        const QVector<SeriesStep> all{
            {sequential.id, common}, {openMp.id, openMpConfiguration}, {mpi.id, mpiConfiguration}};
        QString error;
        auto plan = RunSeriesService::sweep(experiment, all, SeriesParameter::ProblemSize, {512, 128}, error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(plan.size(), 6);
        for (int i = 0; i < plan.size(); ++i) {
            QCOMPARE(plan.at(i).implementationId, all.at(i / 2).implementationId);
            QCOMPARE(plan.at(i).configuration.size, (i % 2 == 0 ? 512 : 128));
            QCOMPARE(plan.at(i).configuration.repetitions, 2);
            QCOMPARE(plan.at(i).configuration.arguments, common.arguments);
        }
        plan =
            RunSeriesService::sweep(experiment, {all.at(1)}, SeriesParameter::OpenMpThreads, {4, 2}, error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(plan.size(), 2);
        QCOMPARE(plan.at(0).configuration.openMpThreads.value_or(0), 4);
        QCOMPARE(plan.at(1).configuration.openMpThreads.value_or(0), 2);
        QCOMPARE(plan.at(0).configuration.size, common.size);
        plan = RunSeriesService::sweep(experiment, {all.at(2)}, SeriesParameter::MpiProcesses, {2, 3}, error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(plan.size(), 2);
        QCOMPARE(plan.at(0).configuration.mpiProcesses.value_or(0), 2);
        QCOMPARE(plan.at(1).configuration.mpiProcesses.value_or(0), 3);
        QCOMPARE(all.at(0).configuration.size, 256);
        QCOMPARE(all.at(1).configuration.openMpThreads.value_or(0), 1);
        QCOMPARE(all.at(2).configuration.mpiProcesses.value_or(0), 1);

        QVERIFY(
            RunSeriesService::sweep(experiment, all, SeriesParameter::ProblemSize, {2, 2}, error).isEmpty());
        QVERIFY(error.contains(QStringLiteral("несколько раз")));
        QVERIFY(RunSeriesService::sweep(experiment, all, SeriesParameter::ProblemSize, {0}, error).isEmpty());
        QVERIFY(RunSeriesService::sweep(experiment, all, SeriesParameter::ProblemSize,
                                        {RunConfiguration::maxSize + 1}, error)
                    .isEmpty());
        QVERIFY(RunSeriesService::sweep(experiment, all, SeriesParameter::ProblemSize, {}, error).isEmpty());
        QVERIFY(RunSeriesService::sweep(experiment, {all.at(2)}, SeriesParameter::OpenMpThreads, {2}, error)
                    .isEmpty());
        QVERIFY(error.contains("OpenMP"));
        QVERIFY(RunSeriesService::sweep(experiment, {all.at(1)}, SeriesParameter::MpiProcesses, {2}, error)
                    .isEmpty());
        QVERIFY(error.contains("MPI"));
        QList<int> sizes;
        for (int size = 1; size <= 17; ++size)
            sizes.append(size);
        QVERIFY(
            RunSeriesService::sweep(experiment, all, SeriesParameter::ProblemSize, sizes, error).isEmpty());
        QVERIFY(error.contains(QString::number(RunSeriesService::maxExecutions)));
    }
    void seriesDialogShowsReadOnlyPlanBeforeStarting() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        QVERIFY2(fixture_->create(), qPrintable(fixture_->error));
        QVERIFY(fixture_->code("int main() { return 0; }\n"));
        const auto &experiment = *fixture_->service->current();
        const auto id = experiment.implementations.first().id;
        ExecutionService execution(fixture_->runs, fixture_->temp.filePath("runs"),
                                   std::make_unique<SequentialBackend>());
        RunConfiguration configuration;
        configuration.size = 9;
        configuration.repetitions = 2;
        int starts = 0;
        RunSeriesDialog dialog(
            execution, experiment, id, configuration, compiler_,
            [&] {
                ++starts;
                return true;
            },
            nullptr);
        dialog.show();
        auto *table = dialog.findChild<QTableWidget *>("seriesPlan");
        QVERIFY(table);
        QCOMPARE(table->editTriggers(), QAbstractItemView::NoEditTriggers);
        QCOMPARE(table->rowCount(), 1);
        QCOMPARE(table->item(0, 1)->text(), QString("9"));
        QCOMPARE(table->item(0, 3)->text(), QString("2"));
        QCOMPARE(table->item(0, 4)->text(), QStringLiteral("Запланировано"));
        auto *total = dialog.findChild<QLabel *>("seriesTotal");
        QVERIFY(total && total->text().contains(QStringLiteral("выполнений: 2")));
        QCOMPARE(starts, 0);
        QVERIFY(!execution.busy());
        auto *start = dialog.findChild<QPushButton *>("startSeriesButton");
        QVERIFY(start && start->isEnabled());
        auto *parameter = dialog.findChild<QComboBox *>("seriesParameter");
        auto *values = dialog.findChild<QLineEdit *>("seriesValues");
        QVERIFY(parameter && values && !values->isEnabled());
        parameter->setCurrentIndex(parameter->findData(int(SeriesParameter::OpenMpThreads)));
        values->setText("1, 4");
        QVERIFY(!start->isEnabled());
        parameter->setCurrentIndex(parameter->findData(int(SeriesParameter::ProblemSize)));
        values->setText("12, 4, 12");
        QVERIFY(!start->isEnabled());
        values->setText("12, ");
        QVERIFY(!start->isEnabled());
        values->setText("12, 4");
        QVERIFY(start->isEnabled());
        QCOMPARE(table->rowCount(), 2);
        QCOMPARE(table->item(0, 1)->text(), QString("12"));
        QCOMPARE(table->item(1, 1)->text(), QString("4"));
        QVERIFY(total->text().contains(QStringLiteral("выполнений: 4")));
        QTest::mouseClick(start, Qt::LeftButton);
        QCOMPARE(starts, 1);
        QVERIFY(!parameter->isEnabled() && !values->isEnabled());
        QTRY_COMPARE_WITH_TIMEOUT(table->item(1, 4)->text(), QStringLiteral("Выполнено"), 60000);
        QCOMPARE(table->item(0, 4)->text(), QStringLiteral("Выполнено"));
        const auto history = fixture_->runs.list(experiment.id);
        QCOMPARE(history.size(), 2);
        QCOMPARE(history.at(0).configuration.size, 4);
        QCOMPARE(history.at(1).configuration.size, 12);
    }
    void cudaLaunchDimensionsValidateAndReachTranslator() {
        const QDir root(fixture_->temp.path());
        const QString code = "__global__ void k() {}\nint main() { k<<<1, 3>>>(); }\n";
        QVERIFY(writeBytes(root.filePath("kernel.cu"), code.toUtf8()));
        auto manifest = candidateManifest();
        manifest["formatVersion"] = 2;
        auto implementation = manifest["implementations"].toArray().first().toObject();
        implementation["technology"] = 3;
        implementation["sourceFiles"] = QJsonArray{"kernel.cu"};
        manifest["implementations"] = QJsonArray{implementation};
        const auto path = root.filePath("experiment.json");
        QVERIFY(writeBytes(path, QJsonDocument(manifest).toJson()));
        QVERIFY2(fixture_->service->open(path, &fixture_->error), qPrintable(fixture_->error));

        ExperimentWindow ui(*fixture_);
        ui.window.show();
        ui.window.setPage(2);
        auto *workspace = ui.window.findChild<WorkspaceWidget *>();
        auto *toggle = workspace->findChild<QCheckBox *>("overrideCudaLaunch");
        auto *preview = workspace->findChild<QPushButton *>("cudaPreviewButton");
        auto *grid = workspace->findChild<QLineEdit *>("cudaGridZ");
        auto *block = workspace->findChild<QLineEdit *>("cudaBlockY");
        QVERIFY(toggle->isVisible());
        QVERIFY(!workspace->configuration().cudaLaunch);
        QVERIFY(!block->isEnabled());
        toggle->setChecked(true);
        grid->setText("3");
        block->setText("2");
        QVERIFY(workspace->hasValidRunParameters());
        const auto cfg = workspace->configuration();
        QVERIFY(cfg.cudaLaunch);
        const auto restored = CudaLaunchDimensions::fromJson(cfg.toJson()["cudaLaunch"].toObject());
        QVERIFY(restored);
        QCOMPARE(restored->grid[2], 3);
        QCOMPARE(restored->block[1], 2);
        const auto translated = CudaCpuTranslator{}.translate(code, cfg.cudaLaunch);
        QVERIFY2(translated.error.isEmpty(), qPrintable(translated.error));
        QVERIFY(translated.source.contains("launchKernel(k, dim3(1, 1, 3), dim3(1, 2, 1))"));

        for (const auto &invalid : {QString("0"), QString("1.5"), QString("1025")}) {
            block->setText(invalid);
            QVERIFY(!workspace->hasValidRunParameters());
            QVERIFY(!preview->isEnabled());
            QVERIFY(
                CudaCpuTranslator{}.translate(code, workspace->configuration().cudaLaunch).source.isEmpty());
        }
        grid->setText("65536");
        block->setText("1");
        QVERIFY(!workspace->hasValidRunParameters());
        toggle->setChecked(false);
        QVERIFY(!workspace->configuration().cudaLaunch);
        QVERIFY(workspace->hasValidRunParameters());
        QVERIFY(preview->isEnabled());
        const CudaLaunchDimensions tooMany{{65535, 65535, 1}, {2, 1, 1}};
        QVERIFY(!tooMany.isValid());
    }
    void consoleShowsOutputBeforeProcessFinishes() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        QVERIFY(fixture_->create());
        QVERIFY(fixture_->code(R"CPP(#include <chrono>
#include <fstream>
#include <iostream>
#include <thread>
int main() {
    std::cout << "iss27 stdout" << std::endl;
    std::cerr << "iss27 stderr" << std::endl;
    while (!std::ifstream("continue.flag").good())
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
}
)CPP"));
        ExperimentWindow ui(*fixture_);
        ui.window.show();
        ui.window.setPage(2);
        auto *tabs = ui.window.findChild<QTabWidget *>("consoleTabs");
        auto *standardOutput = qobject_cast<QPlainTextEdit *>(tabs->widget(0));
        auto *errors = qobject_cast<QPlainTextEdit *>(tabs->widget(1));
        auto *build = qobject_cast<QPlainTextEdit *>(tabs->widget(2));
        QSignalSpy finished(&ui.execution, &ExecutionService::finished);
        QVERIFY(ui.execution.start(*fixture_->service->current(), {}, compiler_, &fixture_->error));
        QTRY_VERIFY_WITH_TIMEOUT(standardOutput->toPlainText().contains("iss27 stdout"), 12000);
        QTRY_VERIFY_WITH_TIMEOUT(errors->toPlainText().contains("iss27 stderr"), 4000);
        QVERIFY(standardOutput->toPlainText().contains(QStringLiteral("Запуск программы")));
        QVERIFY(build->toPlainText().contains(QStringLiteral("Компилятор")));
        QVERIFY(!build->toPlainText().contains("iss27 stdout"));
        QCOMPARE(ui.execution.state(), ExecutionState::Running);
        QVERIFY(finished.isEmpty());
        const QDir runs(fixture_->temp.filePath("runs"));
        const auto directories = runs.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        QCOMPARE(directories.size(), 1);
        QVERIFY(writeBytes(runs.filePath(directories.first() + "/source/continue.flag"), "continue"));
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
        const auto result = qvariant_cast<RunResult>(finished.first().first());
        QCOMPARE(result.status, ExecutionState::Completed);
        QVERIFY(result.standardOutput.contains("iss27 stdout"));
        QVERIFY(result.standardError.contains("iss27 stderr"));
    }
    void consoleIdentifiesCompilerStartFailure() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        QVERIFY(fixture_->create());
        ExperimentWindow ui(*fixture_);
        auto invalid = compiler_;
        invalid.compilerPath = fixture_->temp.filePath("removed-g++");
        auto *tabs = ui.window.findChild<QTabWidget *>("consoleTabs");
        QSignalSpy finished(&ui.execution, &ExecutionService::finished);
        QVERIFY(ui.execution.start(*fixture_->service->current(), {}, invalid, &fixture_->error));
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
        const auto result = qvariant_cast<RunResult>(finished.first().first());
        QCOMPARE(result.status, ExecutionState::Failed);
        const auto message = QStringLiteral("Не удалось запустить компилятор.");
        QVERIFY(result.buildOutput.contains(message));
        QVERIFY(qobject_cast<QPlainTextEdit *>(tabs->widget(2))->toPlainText().contains(message));
        QCOMPARE(tabs->currentIndex(), 2);
        QVERIFY(result.samples.isEmpty());
    }
    void runReportsProgramStartFailureAfterSuccessfulBuild() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        class MissingProgramBackend : public SequentialBackend {
          public:
            ProcessCommand runCommand(const QString &directory, const RunConfiguration &,
                                      const ToolchainConfiguration &) const override {
                return {QDir(directory).filePath("missing-program"), {}, directory};
            }
        };
        QVERIFY(fixture_->create());
        ExecutionService execution(fixture_->runs, fixture_->temp.filePath("runs"),
                                   std::make_unique<MissingProgramBackend>());
        QSignalSpy finished(&execution, &ExecutionService::finished);
        QVERIFY(execution.start(*fixture_->service->current(), {}, compiler_, &fixture_->error));
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 20000);
        const auto result = qvariant_cast<RunResult>(finished.first().first());
        QCOMPARE(result.status, ExecutionState::Failed);
        QVERIFY(result.buildOutput.contains(QStringLiteral("Код завершения компиляции: 0\n")));
        QVERIFY(result.standardError.contains(QStringLiteral("Не удалось запустить программу.")));
        QCOMPARE(result.samples.size(), 1);
        QCOMPARE(result.samples.first().exitCode, -1);
    }
    void consoleMarksTruncationOnFirstOverflow() {
        QVERIFY(fixture_->create());
        ExperimentWindow ui(*fixture_);
        auto *workspace = ui.window.findChild<WorkspaceWidget *>();
        auto *tabs = workspace->findChild<QTabWidget *>("consoleTabs");
        auto *standardOutput = qobject_cast<QPlainTextEdit *>(tabs->widget(0));
        workspace->appendOutput(QString(256 * 1024 + 1, 'x'), 0);
        const auto marker = QStringLiteral("Вывод интерфейса усечён");
        QVERIFY(standardOutput->toPlainText().contains(marker));
        workspace->appendOutput("further output", 0);
        QCOMPARE(standardOutput->toPlainText().count(marker), 1);
        QVERIFY(!standardOutput->toPlainText().contains("further output"));
    }
    void compilationTracePreservesArguments() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        const QDir root(fixture_->temp.path());
        const QString relative = "source with spaces.cpp";
        QVERIFY(writeBytes(root.filePath(relative), "int main() { return 0; }\n"));
        auto manifest = candidateManifest();
        auto implementation = manifest["implementations"].toArray().first().toObject();
        implementation["sourceFiles"] = QJsonArray{relative};
        manifest["implementations"] = QJsonArray{implementation};
        const auto path = root.filePath("experiment.json");
        QVERIFY(writeBytes(path, QJsonDocument(manifest).toJson()));
        QVERIFY2(fixture_->service->open(path, &fixture_->error), qPrintable(fixture_->error));

        ExecutionService execution(fixture_->runs, root.filePath("runs with spaces"),
                                   std::make_unique<SequentialBackend>());
        QSignalSpy done(&execution, &ExecutionService::finished);
        QVERIFY2(execution.start(*fixture_->service->current(), {}, compiler_, &fixture_->error),
                 qPrintable(fixture_->error));
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 60000);
        const auto result = qvariant_cast<RunResult>(done.first().first());
        QCOMPARE(result.status, ExecutionState::Completed);
        const auto saved = fixture_->runs.list(result.experimentId);
        QCOMPARE(saved.size(), 1);
        QCOMPARE(saved.first().buildOutput, result.buildOutput);
        const auto args = QJsonDocument::fromJson(result.buildOutput.section('\n', 1, 1).toUtf8()).array();
        QCOMPARE(args.first().toString(), compiler_.compilerPath);
        QVERIFY(args.contains(relative));
        QVERIFY(args.contains(QString("-std=c++20")));
        QVERIFY(result.buildOutput.contains(QStringLiteral("Код завершения компиляции: 0\n")));
        QVERIFY(QFileInfo::exists(QDir(result.sourceDirectory).filePath(relative)));
    }
    void failedSnapshotDoesNotLeaveRunDirectory() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        QVERIFY(fixture_->create());
        const auto &experiment = *fixture_->service->current();
        QVERIFY(QFile::remove(QDir(experiment.directory).filePath("src/sequential/main.cpp")));
        const auto runsPath = fixture_->temp.filePath("runs");
        ExecutionService execution(fixture_->runs, runsPath, std::make_unique<SequentialBackend>());
        QVERIFY(!execution.start(experiment, {}, compiler_, &fixture_->error));
        QVERIFY(fixture_->error.contains("src/sequential/main.cpp"));
        QCOMPARE(execution.state(), ExecutionState::Idle);
        QVERIFY(QDir(runsPath).entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty());
        QCOMPARE(fixture_->runs.count(), 0);
    }
    void sourceSnapshotSurvivesEditing() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        QVERIFY(fixture_->create());
        const QString original = "#include <iostream>\nint main(){std::cout<<\"original snapshot\";}";
        QVERIFY(fixture_->code(original));
        ExecutionService execution(fixture_->runs, fixture_->temp.filePath("runs"),
                                   std::make_unique<SequentialBackend>());
        QSignalSpy done(&execution, &ExecutionService::finished);
        QVERIFY(execution.start(*fixture_->service->current(), {}, compiler_, &fixture_->error));
        QVERIFY(fixture_->code("invalid edited source"));
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 60000);
        const auto result = qvariant_cast<RunResult>(done[0][0]);
        QCOMPARE(result.status, ExecutionState::Completed);
        QVERIFY(result.standardOutput.contains("original snapshot"));
        QFile snapshot(QDir(result.sourceDirectory).filePath("src/sequential/main.cpp"));
        QVERIFY(snapshot.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(snapshot.readAll()), original);
    }
    void nonZeroExit() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        QVERIFY(fixture_->create());
        QVERIFY(fixture_->code("#include <iostream>\nint main(){std::cerr<<\"diagnostic\";return 17;}"));
        const auto r = execute();
        QVERIFY(r);
        QCOMPARE(r->status, ExecutionState::Failed);
        QCOMPARE(r->exitCode, 17);
        QVERIFY(r->standardError.contains("diagnostic"));
        QVERIFY(r->standardError.contains(QStringLiteral("Программа завершилась с кодом 17.")));
        QVERIFY(!r->representativeTimeMs);
        QVERIFY(!r->samples[0].executionTimeMs);
    }
    void processCancellation() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        QVERIFY(fixture_->create());
        QVERIFY(fixture_->code("#include <thread>\n#include <chrono>\nint "
                               "main(){for(;;)std::this_thread::sleep_for(std::chrono::milliseconds(10));}"));
        const auto r = execute({}, true);
        QVERIFY(r);
        QCOMPARE(r->status, ExecutionState::Cancelled);
        QVERIFY(!r->representativeTimeMs);
    }
    void stopButtonTerminatesDescendant() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        QVERIFY(fixture_->create());
        QFile source(":/test-fixtures/process_tree.cpp");
        QVERIFY(source.open(QIODevice::ReadOnly));
        QVERIFY(fixture_->code(QString::fromUtf8(source.readAll())));
        ExperimentWindow ui(*fixture_);
        ui.window.show();
        ui.window.setPage(2);
        auto *stop = ui.window.findChild<QPushButton *>("stopButton");
        QVERIFY(stop);
        QVERIFY(!stop->isEnabled());
        QSignalSpy finished(&ui.execution, &ExecutionService::finished);
        QSignalSpy output(&ui.execution, &ExecutionService::output);
        RunConfiguration configuration;
        configuration.timeoutMs = 20000;
        QVERIFY(
            ui.execution.start(*fixture_->service->current(), configuration, compiler_, &fixture_->error));
        const auto parentReady = [&] {
            for (const auto &event : output)
                if (event[0].toString().contains("ready to spawn child"))
                    return true;
            return false;
        };
        QTRY_VERIFY_WITH_TIMEOUT(parentReady(), 15000);
        QCOMPARE(ui.execution.state(), ExecutionState::Running);
        const QDir runs(fixture_->temp.filePath("runs"));
        const auto folders = runs.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        QCOMPARE(folders.size(), 1);
        const QDir snapshot(runs.filePath(folders.first() + "/source"));
        const auto checkChild = snapshot.filePath("check-child.flag");
        const auto releaseChild = qScopeGuard([&] { writeBytes(checkChild, "exit"); });
        QVERIFY(writeBytes(snapshot.filePath("spawn-child.flag"), "spawn"));
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(snapshot.filePath("child.ready")), 7000);
        QVERIFY(stop->isEnabled());
        QTest::mouseClick(stop, Qt::LeftButton);
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);

        const auto result = qvariant_cast<RunResult>(finished.first().first());
        QCOMPARE(result.status, ExecutionState::Cancelled);
        QVERIFY(!stop->isEnabled());
        QCOMPARE(result.samples.size(), 1);
        QVERIFY(result.samples.first().processElapsedMs.value_or(0) > 0);
        QVERIFY(!result.samples.first().executionTimeMs);
        QVERIFY(!result.representativeTimeMs);
        const auto saved = ui.history.list(result.experimentId).first();
        QCOMPARE(saved.status, ExecutionState::Cancelled);
        QCOMPARE(saved.exitCode, result.exitCode);
        QCOMPARE(saved.samples.first().processElapsedMs, result.samples.first().processElapsedMs);
        QVERIFY(writeBytes(checkChild, "exit"));
        QTest::qWait(500);
        QVERIFY(!QFileInfo::exists(snapshot.filePath("child.survived")));
    }
    void processTimeout() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        QVERIFY(fixture_->create());
        QVERIFY(fixture_->code("int main(){for(;;){}}"));
        RunConfiguration c;
        c.timeoutMs = 100;
        const auto r = execute(c);
        QVERIFY(r);
        QCOMPARE(r->status, ExecutionState::TimedOut);
        QVERIFY(!r->representativeTimeMs);
    }
    void literalArgumentsNoShell() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        QVERIFY(fixture_->create());
        QVERIFY(fixture_->code(
            "#include <iostream>\nint main(int argc,char**argv){if(argc!=3)return 2;std::cout<<argv[2];}"));
        RunConfiguration c;
        c.arguments = {"literal ; && spaces"};
        const auto r = execute(c);
        QVERIFY(r);
        QCOMPARE(r->status, ExecutionState::Completed);
        QVERIFY(r->standardOutput.contains("literal ; && spaces"));
    }
    void outputLimit() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        QVERIFY(fixture_->create());
        QVERIFY(fixture_->code("#include <iostream>\nint main(){for(int i=0;i<400000;++i)std::cout<<'x';}"));
        const auto r = execute();
        QVERIFY(r);
        QCOMPARE(r->status, ExecutionState::Completed);
        QVERIFY(r->standardOutput.size() <= 256 * 1024);
        QVERIFY(r->standardError.contains(QStringLiteral("усечён")));
    }
    void recoveryAfterCompilationFailure() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        QVERIFY(fixture_->create());
        QVERIFY(fixture_->code("not a program"));
        const auto bad = execute();
        QVERIFY(bad);
        QCOMPARE(bad->status, ExecutionState::Failed);
        QVERIFY(fixture_->code("int main(){return 0;}"));
        const auto good = execute();
        QVERIFY(good);
        QCOMPARE(good->status, ExecutionState::Completed);
        QCOMPARE(fixture_->runs.count(), 2);
    }
    void changedSourceCannotRunPreviousBinary() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        QVERIFY(fixture_->create());
        QVERIFY(fixture_->code("#include <cstdio>\nint main() { std::puts(\"first binary\"); }\n"));
        const auto first = execute();
        QVERIFY(first);
        QCOMPARE(first->status, ExecutionState::Completed);
        QVERIFY(first->standardOutput.contains("first binary"));
        const auto oldBinary = QDir(first->sourceDirectory).filePath(SequentialBackend::executableName());
        QVERIFY(QFileInfo::exists(oldBinary));

        QVERIFY(fixture_->code("#error current-source-is-invalid\n"));
        const auto failed = execute();
        QVERIFY(failed);
        QCOMPARE(failed->status, ExecutionState::Failed);
        QVERIFY(failed->buildOutput.contains("current-source-is-invalid"));
        QVERIFY(failed->standardOutput.isEmpty());
        QVERIFY(failed->samples.isEmpty());
        QVERIFY(!failed->representativeTimeMs);
        QVERIFY(failed->sourceHash != first->sourceHash);
        QVERIFY(failed->sourceDirectory != first->sourceDirectory);
        QVERIFY(QFileInfo::exists(oldBinary));
        QVERIFY(
            !QFileInfo::exists(QDir(failed->sourceDirectory).filePath(SequentialBackend::executableName())));

        const auto history = fixture_->runs.list(first->experimentId);
        QCOMPARE(history.size(), 2);
        QCOMPARE(history[0].id, failed->id);
        QCOMPARE(history[0].status, ExecutionState::Failed);
        QCOMPARE(history[1].id, first->id);
        QCOMPARE(history[1].sourceHash, first->sourceHash);
        QCOMPARE(history[1].standardOutput, first->standardOutput);
    }
    void missingCompilerPreventsRun() {
        QVERIFY(fixture_->create());
        ExperimentWindow ui(*fixture_);
        ui.window.show();
        ui.window.setPage(2);
        auto *workspace = ui.window.findChild<WorkspaceWidget *>();
        auto *runButton = workspace->findChild<QPushButton *>("runButton");
        ui.environment.check(fixture_->temp.filePath("missing-compiler"));
        QTRY_VERIFY_WITH_TIMEOUT(!ui.environment.checking(), 60000);
        QVERIFY(workspace->hasValidRunParameters());
        QVERIFY(!runButton->isEnabled());
        QVERIFY(ui.environment.toolchain().diagnostic.contains(QStringLiteral("GCC не найден")));
        QSignalSpy requested(workspace, &WorkspaceWidget::runRequested);
        QTest::mouseClick(runButton, Qt::LeftButton);
        QCOMPARE(requested.size(), 0);
        QVERIFY(!ui.execution.start(*fixture_->service->current(), workspace->configuration(),
                                    ui.environment.toolchain(), &fixture_->error));
        QVERIFY(fixture_->error.contains(QStringLiteral("компилятор")));
        QVERIFY(!QFileInfo::exists(fixture_->temp.filePath("runs")));
        QCOMPARE(ui.history.count(), 0);
    }
    void failedResultWritePreservesPreviousRun() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        QVERIFY(fixture_->create());
        const QString originalCode = "int main() { return 0; }\n";
        QVERIFY(fixture_->code(originalCode));
        const auto previous = execute();
        QVERIFY(previous);
        QCOMPARE(previous->status, ExecutionState::Completed);
        QVERIFY(previous->savedInHistory);

        QSqlQuery database(fixture_->db.database());
        QVERIFY(database.exec("CREATE TRIGGER refuse_sample_save BEFORE INSERT ON run_samples "
                              "BEGIN SELECT RAISE(ABORT, 'test sample write refused'); END"));
        QVERIFY(fixture_->code("// new revision\nint main() { return 0; }\n"));
        ExecutionService execution(fixture_->runs, fixture_->temp.filePath("runs"),
                                   std::make_unique<SequentialBackend>());
        QSignalSpy finished(&execution, &ExecutionService::finished);
        QSignalSpy storageError(&execution, &ExecutionService::storageError);
        QVERIFY(execution.start(*fixture_->service->current(), {}, compiler_, &fixture_->error));
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 60000);
        QCOMPARE(storageError.size(), 1);
        QVERIFY(storageError.first().first().toString().contains("test sample write refused"));
        const auto failedWrite = qvariant_cast<RunResult>(finished.first().first());
        QCOMPARE(failedWrite.status, ExecutionState::Completed);
        QVERIFY(!failedWrite.savedInHistory);
        QVERIFY(failedWrite.sourceHash != previous->sourceHash);
        ExperimentWindow ui(*fixture_);
        auto *workspace = ui.window.findChild<WorkspaceWidget *>();
        auto *tabs = workspace->findChild<QTabWidget *>("consoleTabs");
        auto *summary = qobject_cast<QPlainTextEdit *>(tabs->widget(3));
        workspace->showResult(failedWrite);
        QVERIFY(summary->toPlainText().contains(QStringLiteral("Результат не записан в историю.")));
        workspace->showResult(*previous);
        QVERIFY(summary->toPlainText().contains(QStringLiteral("Запись добавлена в историю.")));

        const auto stored = fixture_->runs.list(previous->experimentId);
        QCOMPARE(stored.size(), 1);
        QCOMPARE(stored.first().id, previous->id);
        QCOMPARE(stored.first().sourceHash, previous->sourceHash);
        QCOMPARE(stored.first().snapshot.toJson(), previous->snapshot.toJson());
        QCOMPARE(stored.first().samples.size(), 1);
        QVERIFY(database.exec("SELECT COUNT(*) FROM system_snapshots"));
        QVERIFY(database.next());
        QCOMPARE(database.value(0).toInt(), 1);
        QFile original(QDir(stored.first().sourceDirectory).filePath("src/sequential/main.cpp"));
        QVERIFY(original.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(original.readAll()), originalCode);
    }
    void comparisonUsesSavedConditionsAndWarnsAboutUnsupportedMeasurements() {
        const auto sequential = comparisonRecord(Technology::Sequential, 12.0);
        auto openMp = comparisonRecord(Technology::OpenMP, 6.0);
        auto mpi = comparisonRecord(Technology::MPI, 8.0);
        mpi.configuration.size = 256;
        auto cuda = comparisonRecord(Technology::CudaTranslator, 15.0);
        cuda.standardOutput = QStringLiteral("\n[Повтор 1]\nрезультат программы\n");
        auto failed = comparisonRecord(Technology::OpenMP, 1.0);
        failed.status = ExecutionState::Failed;
        failed.exitCode = 7;
        failed.representativeTimeMs.reset();
        QVERIFY(measurementIssue(sequential).isEmpty());
        QVERIFY(measurementIssue(mpi).isEmpty());
        QVERIFY(comparisonIssue(sequential, openMp).isEmpty());
        QVERIFY(comparisonIssue(sequential, mpi).contains("N"));
        QVERIFY(!measurementIssue(cuda).isEmpty());
        QVERIFY(!measurementIssue(failed).isEmpty());
        auto inconsistent = openMp;
        inconsistent.configuration.size = sequential.configuration.size;
        inconsistent.snapshot.cpuModel = "another CPU";
        QVERIFY(!comparisonIssue(sequential, inconsistent).isEmpty());
        inconsistent = openMp;
        inconsistent.configuration.arguments = QStringList{"other input"};
        QVERIFY(!comparisonIssue(sequential, inconsistent).isEmpty());
        inconsistent = openMp;
        inconsistent.configuration.repetitions = 2;
        inconsistent.samples.append({2, 6.0, 6.0, ExecutionState::Completed, 0});
        QVERIFY(!measurementIssue(inconsistent).isEmpty());
        inconsistent.standardOutput += QStringLiteral("\n[Повтор 2]\nverification=OK\n");
        QVERIFY(measurementIssue(inconsistent).isEmpty());

        RunAnalysisWidget widget;
        widget.setRuns({sequential, openMp, mpi, cuda, failed});
        widget.show();
        auto *available = widget.findChild<QTableWidget *>("analysisAvailableRuns");
        auto *comparison = widget.findChild<QTableWidget *>("analysisComparison");
        auto *conditions = widget.findChild<QLabel *>("analysisConditions");
        QVERIFY(available && comparison && conditions);
        QCOMPARE(available->rowCount(), 5);
        QCOMPARE(comparison->rowCount(), 0);
        for (int row = 0; row < available->rowCount(); ++row)
            available->item(row, 0)->setCheckState(Qt::Checked);
        QCOMPARE(comparison->rowCount(), 5);
        QCOMPARE(comparison->item(1, 3)->text(), QString("6.000"));
        QCOMPARE(comparison->item(1, 4)->text(), QStringLiteral("Сопоставимы"));
        QVERIFY(comparison->item(2, 4)->text().contains("N"));
        QCOMPARE(comparison->item(3, 0)->text(), technologyName(Technology::CudaTranslator));
        QCOMPARE(comparison->item(3, 1)->text(), QString("CPU"));
        QVERIFY(comparison->item(3, 4)->text().contains(QStringLiteral("подтверждения")));
        QCOMPARE(comparison->item(4, 3)->text(), QStringLiteral("—"));
        comparison->selectRow(3);
        QVERIFY(conditions->text().contains(QStringLiteral("виртуальные"), Qt::CaseInsensitive));
        QVERIFY(conditions->text().contains("N = 128"));
    }
    void speedupSupportsExplicitBaselineWhenSeveralMatch() {
        const auto sequential = comparisonRecord(Technology::Sequential, 12.0);
        const auto anotherBase = comparisonRecord(Technology::Sequential, 18.0);
        const auto openMp = comparisonRecord(Technology::OpenMP, 6.0);
        const auto cuda = comparisonRecord(Technology::CudaTranslator, 24.0);
        QCOMPARE(computeSpeedup(sequential, openMp).value_or(-1), 2.0);
        QCOMPARE(computeSpeedup(sequential, cuda).value_or(-1), 0.5);
        QVERIFY(!computeSpeedup(openMp, cuda));
        QVERIFY(!computeSpeedup(sequential, anotherBase));
        const auto zero = comparisonRecord(Technology::Sequential, 0.0);
        QVERIFY(!computeSpeedup(zero, openMp));
        QVERIFY(!computeSpeedup(sequential, comparisonRecord(Technology::MPI, 0.0)));
        auto failed = openMp;
        failed.status = ExecutionState::Failed;
        QVERIFY(!computeSpeedup(sequential, failed));
        auto incomparable = openMp;
        incomparable.configuration.size *= 2;
        QVERIFY(!computeSpeedup(sequential, incomparable));

        RunAnalysisWidget widget;
        widget.setRuns({sequential, anotherBase, openMp, cuda, zero});
        auto *available = widget.findChild<QTableWidget *>("analysisAvailableRuns");
        auto *comparison = widget.findChild<QTableWidget *>("analysisComparison");
        auto *baseline = widget.findChild<QComboBox *>("analysisBaseline");
        QVERIFY(available && comparison && baseline);
        for (int row = 0; row < available->rowCount(); ++row)
            available->item(row, 0)->setCheckState(Qt::Checked);
        QCOMPARE(baseline->count(), 3);
        QCOMPARE(baseline->currentIndex(), 0);
        QCOMPARE(comparison->item(2, 5)->text(), QStringLiteral("—"));
        baseline->setCurrentIndex(baseline->findData(sequential.id));
        QCOMPARE(comparison->item(0, 4)->text(), QStringLiteral("Базовый Sequential C++"));
        QCOMPARE(comparison->item(2, 5)->text(), QString("2.000"));
        QCOMPARE(comparison->item(3, 5)->text(), QString("0.500"));
        QCOMPARE(comparison->item(3, 1)->text(), QString("CPU"));
        baseline->setCurrentIndex(baseline->findData(anotherBase.id));
        QCOMPARE(comparison->item(2, 5)->text(), QString("3.000"));
        available->item(1, 0)->setCheckState(Qt::Unchecked);
        QCOMPARE(baseline->currentIndex(), 0);
        QCOMPARE(comparison->item(1, 5)->text(), QStringLiteral("2.000"));
        available->item(0, 0)->setCheckState(Qt::Unchecked);
        QCOMPARE(comparison->item(0, 5)->text(), QStringLiteral("—"));
    }
    void efficiencyUsesRecordedWorkersOnlyForOpenMpAndMpi() {
        const auto base = comparisonRecord(Technology::Sequential, 12.0);
        auto openMp = comparisonRecord(Technology::OpenMP, 6.0);
        openMp.configuration.openMpThreads = 4;
        auto mpi = comparisonRecord(Technology::MPI, 4.0);
        auto cuda = comparisonRecord(Technology::CudaTranslator, 12.0);
        cuda.configuration.cudaLaunch = CudaLaunchDimensions{{1, 1, 1}, {64, 1, 1}};
        QVERIFY(!parallelWorkers(cuda));
        QVERIFY(!computeEfficiencyPercent(cuda, computeSpeedup(base, cuda)));
        QCOMPARE(computeEfficiencyPercent(openMp, computeSpeedup(base, openMp)).value_or(-1), 50.0);
        QCOMPARE(computeEfficiencyPercent(mpi, computeSpeedup(base, mpi)).value_or(-1), 150.0);
        QVERIFY(!computeEfficiencyPercent(openMp, std::nullopt));
        auto missingWorkers = mpi;
        missingWorkers.configuration.mpiProcesses.reset();
        QVERIFY(!computeEfficiencyPercent(missingWorkers, 2.0));
        missingWorkers.configuration.mpiProcesses = 0;
        QVERIFY(!computeEfficiencyPercent(missingWorkers, 2.0));

        RunAnalysisWidget widget;
        widget.setRuns({base, openMp, mpi, cuda});
        auto *available = widget.findChild<QTableWidget *>("analysisAvailableRuns");
        auto *comparison = widget.findChild<QTableWidget *>("analysisComparison");
        auto *baseline = widget.findChild<QComboBox *>("analysisBaseline");
        QVERIFY(available && comparison && baseline);
        for (int row = 0; row < available->rowCount(); ++row)
            available->item(row, 0)->setCheckState(Qt::Checked);
        QCOMPARE(comparison->item(1, 6)->text(), QStringLiteral("50.000"));
        baseline->setCurrentIndex(baseline->findData(base.id));
        QVERIFY(comparison->item(1, 2)->text().contains(QStringLiteral("p = 4 (потоки)")));
        QVERIFY(comparison->item(2, 2)->text().contains(QStringLiteral("p = 2 (процессы)")));
        QCOMPARE(comparison->item(1, 6)->text(), QString("50.000"));
        QCOMPARE(comparison->item(2, 6)->text(), QString("150.000"));
        QCOMPARE(comparison->item(3, 5)->text(), QString("1.000"));
        QCOMPARE(comparison->item(3, 6)->text(), QStringLiteral("—"));
        QVERIFY(comparison->horizontalHeaderItem(6)->text().contains('%'));
    }
    void chartUsesSelectedRecordsAndApplicableAxes() {
        const auto base = comparisonRecord(Technology::Sequential, 12.0);
        const auto openMp = comparisonRecord(Technology::OpenMP, 6.0);
        auto mpi = comparisonRecord(Technology::MPI, 4.0);
        mpi.configuration.size = 256;
        const auto cuda = comparisonRecord(Technology::CudaTranslator, 24.0);
        auto invalid = comparisonRecord(Technology::OpenMP, 3.0);
        invalid.snapshot.cpuModel = "different CPU";
        RunAnalysisWidget widget;
        widget.setRuns({base, openMp, mpi, cuda, invalid});
        widget.resize(1000, 680);
        widget.show();
        auto *available = widget.findChild<QTableWidget *>("analysisAvailableRuns");
        auto *chart = widget.findChild<RunChartWidget *>("analysisChart");
        auto *tabs = widget.findChild<QTabWidget *>("analysisTabs");
        auto *xAxis = widget.findChild<QComboBox *>("analysisHorizontalAxis");
        auto *yAxis = widget.findChild<QComboBox *>("analysisVerticalAxis");
        auto *baseline = widget.findChild<QComboBox *>("analysisBaseline");
        auto *pointCount = widget.findChild<QLabel *>("analysisPointCount");
        QVERIFY(available && chart && tabs && xAxis && yAxis && baseline && pointCount);
        QVERIFY(chart->points().isEmpty());
        tabs->setCurrentIndex(1);
        for (int row = 0; row < available->rowCount(); ++row)
            available->item(row, 0)->setCheckState(Qt::Checked);
        QCOMPARE(chart->points().size(), 4);
        QCOMPARE(chart->points().at(0).value, QPointF(128, 12));
        QCOMPARE(chart->points().at(1).value, QPointF(128, 6));
        QCOMPARE(chart->points().at(2).value, QPointF(256, 4));
        QCOMPARE(chart->points().at(3).value, QPointF(128, 24));
        QVERIFY(chart->legend().contains(technologyName(Technology::CudaTranslator)));
        QVERIFY(pointCount->text().contains(QStringLiteral("4 из 5")));
        QVERIFY(chart->accessibleDescription().contains(QStringLiteral("мс")));
        QVERIFY(!chart->grab().isNull());

        xAxis->setCurrentIndex(1);
        QCOMPARE(chart->points().size(), 1);
        QCOMPARE(chart->points().first().value, QPointF(2, 6));
        yAxis->setCurrentIndex(1);
        QCOMPARE(chart->points().size(), 1);
        baseline->setCurrentIndex(baseline->findData(base.id));
        QCOMPARE(chart->points().size(), 1);
        QCOMPARE(chart->points().first().value, QPointF(2, 2));
        xAxis->setCurrentIndex(0);
        QCOMPARE(chart->points().size(), 2);
        QCOMPARE(chart->points().at(1).technology, Technology::CudaTranslator);
        QCOMPARE(chart->points().at(1).value, QPointF(128, 0.5));
        yAxis->setCurrentIndex(2);
        QCOMPARE(chart->points().size(), 1);
        QCOMPARE(chart->points().first().value, QPointF(128, 100));
        QVERIFY(chart->accessibleDescription().contains('%'));
        available->item(0, 0)->setCheckState(Qt::Unchecked);
        QVERIFY(chart->points().isEmpty());
    }
    void chartAndTableAgreeForKnownAnalysisValues() {
        const auto base = comparisonRecord(Technology::Sequential, 120.0);
        auto openMp = comparisonRecord(Technology::OpenMP, 30.0);
        openMp.configuration.openMpThreads = 4;
        auto mpi = comparisonRecord(Technology::MPI, 40.0);
        mpi.configuration.mpiProcesses = 6;
        const auto cuda = comparisonRecord(Technology::CudaTranslator, 60.0);
        const auto zero = comparisonRecord(Technology::MPI, 0.0);
        RunAnalysisWidget widget;
        widget.setRuns({base, openMp, mpi, cuda, zero});
        auto *available = widget.findChild<QTableWidget *>("analysisAvailableRuns");
        auto *table = widget.findChild<QTableWidget *>("analysisComparison");
        auto *chart = widget.findChild<RunChartWidget *>("analysisChart");
        auto *xAxis = widget.findChild<QComboBox *>("analysisHorizontalAxis");
        auto *yAxis = widget.findChild<QComboBox *>("analysisVerticalAxis");
        auto *baseline = widget.findChild<QComboBox *>("analysisBaseline");
        QVERIFY(available && table && chart && xAxis && yAxis && baseline);
        for (int row = 0; row < available->rowCount(); ++row)
            available->item(row, 0)->setCheckState(Qt::Checked);
        yAxis->setCurrentIndex(1);
        QCOMPARE(chart->points().size(), 3);
        QCOMPARE(table->item(1, 5)->text(), QStringLiteral("4.000"));
        baseline->setCurrentIndex(baseline->findData(base.id));
        const std::array speeds{4.0, 3.0, 2.0};
        QCOMPARE(chart->points().size(), 3);
        for (int point = 0; point < int(speeds.size()); ++point) {
            QCOMPARE(chart->points().at(point).value.y(), speeds[point]);
            QCOMPARE(chart->points().at(point).value.y(), table->item(point + 1, 5)->text().toDouble());
        }
        QCOMPARE(table->item(4, 5)->text(), QStringLiteral("—"));
        yAxis->setCurrentIndex(2);
        xAxis->setCurrentIndex(1);
        QCOMPARE(chart->points().size(), 2);
        QCOMPARE(chart->points().at(0).value, QPointF(4, 100));
        QCOMPARE(chart->points().at(1).value, QPointF(6, 50));
        for (int point = 0; point < chart->points().size(); ++point)
            QCOMPARE(chart->points().at(point).value.y(), table->item(point + 1, 6)->text().toDouble());
        QCOMPARE(table->item(3, 6)->text(), QStringLiteral("—"));
        QCOMPARE(table->item(4, 6)->text(), QStringLiteral("—"));
        QVERIFY(!chart->legend().contains("CUDA"));
        baseline->setCurrentIndex(0);
        QCOMPARE(chart->points().size(), 2);
        QCOMPARE(table->item(2, 6)->text(), QStringLiteral("50.000"));
    }

    void chartMatchesEachCudaRunToItsOwnSize() {
        auto sequential100 = comparisonRecord(Technology::Sequential, 60.0);
        sequential100.configuration.size = 100;
        sequential100.implementationId = "sequential";
        auto sequential500 = sequential100;
        sequential500.id = newId();
        sequential500.configuration.size = 500;
        sequential500.representativeTimeMs = 300.0;
        sequential500.samples.front().executionTimeMs = 300.0;
        sequential500.seriesId = "paired-series";
        auto cuda500 = comparisonRecord(Technology::CudaNative, 150.0);
        cuda500.configuration.size = 500;
        cuda500.implementationId = "cuda";
        cuda500.seriesId = sequential500.seriesId;
        cuda500.compilerVersion = "nvcc fixture";
        cuda500.snapshot.toolVersions["cudaDevice"] = "GPU fixture";
        auto cuda100 = cuda500;
        cuda100.id = newId();
        cuda100.configuration.size = 100;
        cuda100.representativeTimeMs = 75.0;
        cuda100.samples.front().executionTimeMs = 75.0;
        auto secondBase500 = sequential500;
        secondBase500.id = newId();
        secondBase500.seriesId = "other-series";
        auto secondCuda = cuda100;
        secondCuda.id = newId();
        secondCuda.implementationId = "other-cuda-project";

        RunAnalysisWidget widget;
        widget.setRuns({sequential100, cuda500, sequential500, cuda100, secondBase500, secondCuda});
        auto *available = widget.findChild<QTableWidget *>("analysisAvailableRuns");
        auto *comparison = widget.findChild<QTableWidget *>("analysisComparison");
        auto *chart = widget.findChild<RunChartWidget *>("analysisChart");
        auto *metric = widget.findChild<QComboBox *>("analysisVerticalAxis");
        auto *baseline = widget.findChild<QComboBox *>("analysisBaseline");
        auto *summary = widget.findChild<QLabel *>("analysisPointCount");
        QVERIFY(available && comparison && chart && metric && baseline && summary);
        const auto choose = [&](int row) { available->item(row, 0)->setCheckState(Qt::Checked); };
        choose(0);
        choose(1);
        QCOMPARE(chart->points().size(), 2);
        QCOMPARE(chart->points().at(0).value, QPointF(100, 60));
        QCOMPARE(chart->points().at(1).value, QPointF(500, 150));
        QVERIFY(summary->text().contains(QStringLiteral("одинаковом N")));
        metric->setCurrentIndex(1);
        QVERIFY(chart->points().isEmpty());
        QVERIFY(chart->accessibleDescription().contains(QStringLiteral("с N = 500")));
        QCOMPARE(comparison->item(1, 5)->text(), QStringLiteral("—"));

        choose(2);
        choose(3);
        choose(4);
        choose(5);
        QCOMPARE(chart->points().size(), 3);
        QCOMPARE(chart->points().at(0).value, QPointF(500, 2));
        QCOMPARE(chart->points().at(1).value, QPointF(100, 0.8));
        QCOMPARE(chart->points().at(2).value, QPointF(100, 0.8));
        QCOMPARE(chart->points().at(1).curveKey, chart->points().at(0).curveKey);
        QVERIFY(chart->points().at(2).curveKey != chart->points().at(1).curveKey);
        QCOMPARE(comparison->item(1, 5)->text(), QStringLiteral("2.000"));
        QVERIFY(comparison->item(1, 5)->toolTip().contains(QStringLiteral("N = 500")));

        baseline->setCurrentIndex(baseline->findData(sequential100.id));
        QCOMPARE(chart->points().size(), 2);
        QCOMPARE(comparison->item(1, 5)->text(), QStringLiteral("—"));
        baseline->setCurrentIndex(0);
        metric->setCurrentIndex(2);
        QVERIFY(chart->points().isEmpty());
        QVERIFY(chart->accessibleDescription().contains(QStringLiteral("OpenMP или MPI")));
    }
    void mvpAcceptsMatrixWorkflowAcrossAllBackends() {
        if (!compiler_.available || !compiler_.mpi.available || !compiler_.hasMpiBuildTools())
            QSKIP("GCC or MPI runtime/build tools unavailable");
        QVERIFY2(compiler_.openMp.available, qPrintable(compiler_.openMp.diagnostic));
        QVERIFY2(compiler_.cudaCpu.available, qPrintable(compiler_.cudaCpu.diagnostic));

        const QDir root(fixture_->temp.path());
        const QDir project(root.filePath("acceptance-experiment"));
        const auto copyResource = [&](const QString &resource, const QString &relative) {
            QFile source(resource);
            return project.mkpath(QFileInfo(relative).path()) && source.open(QIODevice::ReadOnly) &&
                   writeBytes(project.filePath(relative), source.readAll());
        };
        auto manifest = candidateManifest();
        manifest["formatVersion"] = 2;
        manifest["name"] = QStringLiteral("Проверка умножения матриц");
        constexpr auto sequentialResource = ":/examples/matrix_multiplication/sequential.cpp";
        QVERIFY(copyResource(sequentialResource, "main.cpp"));
        struct Variant {
            Technology technology;
            const char *directory;
            const char *source;
        };
        const std::array variants{Variant{Technology::OpenMP, "openmp", "openmp.cpp"},
                                  Variant{Technology::MPI, "mpi", "mpi.cpp"},
                                  Variant{Technology::CudaTranslator, "cuda", "cuda_cpu.cu"}};
        auto implementations = manifest["implementations"].toArray();
        for (const auto &variant : variants) {
            const QString source = QString::fromLatin1(variant.source);
            const auto relative = QString::fromLatin1(variant.directory) + '/' + source;
            const auto header = QString::fromLatin1(variant.directory) + "/parallel_matrix.h";
            QVERIFY(copyResource(":/examples/matrix_multiplication/" + source, relative));
            QVERIFY(copyResource(":/examples/matrix_multiplication/parallel_matrix.h", header));
            implementations.append(QJsonObject{{"id", newId()},
                                               {"technology", int(variant.technology)},
                                               {"sourceFiles", QJsonArray{relative, header}}});
        }
        manifest["implementations"] = implementations;
        const auto manifestPath = project.filePath("experiment.json");
        QVERIFY(writeBytes(manifestPath, QJsonDocument(manifest).toJson()));
        const auto experimentId = manifest["id"].toString();
        const auto dataPath = root.filePath("acceptance-data");
        QVERIFY(QDir().mkpath(dataPath));
        {
            QSettings settings(QDir(dataPath).filePath("settings.ini"), QSettings::IniFormat);
            settings.setValue("trustedCodeAccepted", true);
            settings.sync();
            QCOMPARE(settings.status(), QSettings::NoError);
        }
        const auto comment = QStringLiteral("// Правка для проверки сохранения исходника");
        {
            Application application;
            QVERIFY2(application.initialize(dataPath, compiler_.compilerPath, &fixture_->error),
                     qPrintable(fixture_->error));
            auto *window = application.window();
            window->show();
            window->setPage(2);
            auto *open = window->findChild<QPushButton *>("openFromEmptyWorkspaceButton");
            QVERIFY(open && open->isVisible());
            const auto observation = exerciseFileDialog(open, [&](QFileDialog &chooser) {
                chooser.selectFile(manifestPath);
                static_cast<QDialog &>(chooser).accept();
            });
            QVERIFY(observation.fileDialogSeen && observation.selectExistingFile && !observation.timedOut);
            QVERIFY2(observation.messages.isEmpty(), qPrintable(observation.messages.join('\n')));
            QVERIFY(application.experiments()->current());
            QCOMPARE(application.experiments()->current()->id, experimentId);

            auto *workspace = window->findChild<WorkspaceWidget *>();
            QVERIFY(workspace);
            auto *editor = workspace->findChild<CodeEditor *>("codeEditor");
            auto *selector = workspace->findChild<QComboBox *>("implementationSelector");
            auto *run = workspace->findChild<QPushButton *>("runButton");
            auto *series = workspace->findChild<QPushButton *>("runSeriesButton");
            auto *size = workspace->findChild<QLineEdit *>("problemSize");
            auto *repeats = workspace->findChild<QLineEdit *>("repetitionCount");
            auto *ranks = workspace->findChild<QLineEdit *>("mpiProcesses");
            QVERIFY(editor && selector && run && series && size && repeats && ranks);
            editor->appendPlainText(comment);
            QVERIFY(workspace->hasChanges());
            QVERIFY(workspace->saveAll());
            QVERIFY(!workspace->hasChanges());
            QVERIFY2(application.experiments()->readSource("main.cpp", &fixture_->error).contains(comment),
                     qPrintable(fixture_->error));

            QTRY_VERIFY_WITH_TIMEOUT(run->isEnabled(), 60000);
            QTest::keyClick(selector, Qt::Key_End);
            QTest::keyClick(selector, Qt::Key_Up);
            QCOMPARE(selector->currentData().toInt(), int(Technology::MPI));
            QVERIFY(run->isEnabled());
            size->setText("8");
            repeats->setText("2");
            ranks->setText("2");
            QVERIFY(series->isEnabled());

            window->setPage(6);
            auto *diagnostics = window->findChild<QLabel *>("environmentDiagnostics");
            QVERIFY(diagnostics && diagnostics->isVisible());
            auto *checkEnvironment = diagnostics->parentWidget()->findChild<QPushButton *>("primaryButton");
            QVERIFY(checkEnvironment && checkEnvironment->isVisible() && checkEnvironment->isEnabled());
            auto *gccStandard = window->findChild<QComboBox *>("gccCppStandardSelector");
            QVERIFY(gccStandard && gccStandard->isVisible());
            gccStandard->setCurrentIndex(gccStandard->findData(17));
            QTest::mouseClick(checkEnvironment, Qt::LeftButton);
            QVERIFY(diagnostics->text().startsWith(QStringLiteral("Проверяются")));
            QVERIFY(!run->isEnabled());
            QTRY_VERIFY_WITH_TIMEOUT(!diagnostics->text().startsWith(QStringLiteral("Проверяются")), 60000);

            const QString report = diagnostics->text();
            const auto sections = report.split(QStringLiteral("\n\n"));
            for (const QString &tool :
                 {QStringLiteral("GCC / C++17"), QStringLiteral("OpenMP"), QStringLiteral("MPI Runtime"),
                  QStringLiteral("CUDA-транслятор / CPU")}) {
                const auto headline = tool + QStringLiteral(" — доступно\n");
                const auto section =
                    std::find_if(sections.cbegin(), sections.cend(),
                                 [&](const QString &text) { return text.startsWith(headline); });
                QVERIFY2(section != sections.cend(), qPrintable(report));
                QVERIFY2(section->contains(QStringLiteral("\nПуть: ")) &&
                             section->contains(QStringLiteral("\nВерсия: ")),
                         qPrintable(*section));
            }

            window->setPage(2);
            QVERIFY(workspace->isVisible());
            QVERIFY(application.experiments()->current());
            QCOMPARE(application.experiments()->current()->id, experimentId);
            QCOMPARE(selector->currentData().toInt(), int(Technology::MPI));
            const auto preservedConfiguration = workspace->configuration();
            QCOMPARE(preservedConfiguration.size, 8);
            QCOMPARE(preservedConfiguration.repetitions, 2);
            QCOMPARE(preservedConfiguration.mpiProcesses.value_or(0), 2);
            QVERIFY(run->isEnabled());
            QVERIFY(series->isEnabled());

            QString finalStatus, dialogError;
            bool started = false;
            int plannedRows = 0;
            QElapsedTimer deadline;
            deadline.start();
            QTimer driver;
            connect(&driver, &QTimer::timeout, &driver, [&] {
                if (auto *warning = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                    dialogError = warning->text();
                    warning->accept();
                    return;
                }
                auto *dialog = window->findChild<QDialog *>("runSeriesDialog");
                if (!dialog)
                    return;
                if (deadline.elapsed() > 75000) {
                    dialogError = QStringLiteral("Превышено время ожидания серии.");
                    dialog->reject();
                    return;
                }
                if (!started) {
                    auto *choices = dialog->findChild<QListWidget *>("seriesImplementations");
                    auto *plan = dialog->findChild<QTableWidget *>("seriesPlan");
                    auto *start = dialog->findChild<QPushButton *>("startSeriesButton");
                    if (!choices || !plan || !start || choices->count() != 4) {
                        dialogError = QStringLiteral("Окно серии не показало четыре реализации.");
                        dialog->reject();
                        return;
                    }
                    for (int row = 0; row < choices->count(); ++row) {
                        auto *item = choices->item(row);
                        if (!item->flags().testFlag(Qt::ItemIsEnabled)) {
                            dialogError = item->text();
                            dialog->reject();
                            return;
                        }
                        item->setCheckState(Qt::Checked);
                    }
                    plannedRows = plan->rowCount();
                    if (!start->isEnabled() || plannedRows != 4) {
                        dialogError = QStringLiteral("План серии не прошёл проверку.");
                        dialog->reject();
                        return;
                    }
                    started = true;
                    start->click();
                    return;
                }
                const auto *summary = dialog->findChild<QLabel *>("seriesSummary");
                if (summary && summary->text() != QStringLiteral("Серия выполняется")) {
                    finalStatus = summary->text();
                    dialog->reject();
                }
            });
            driver.start(25);
            QTest::mouseClick(series, Qt::LeftButton);
            driver.stop();
            QVERIFY2(dialogError.isEmpty(), qPrintable(dialogError));
            QVERIFY(started);
            QCOMPARE(plannedRows, 4);
            QCOMPARE(finalStatus, QStringLiteral("Серия выполнена"));
            window->setPage(3);
            const auto *results = window->findChild<QTableWidget *>("resultsTable");
            QVERIFY(results);
            QCOMPARE(results->rowCount(), 4);
            QVERIFY(window->close());
        }

        DatabaseManager restored;
        QVERIFY2(restored.open(QDir(dataPath).filePath("parallellab.sqlite"), &fixture_->error),
                 qPrintable(fixture_->error));
        RunRepository history(restored.database());
        const auto runs = history.list(experimentId, &fixture_->error);
        QVERIFY2(fixture_->error.isEmpty(), qPrintable(fixture_->error));
        QCOMPARE(runs.size(), 4);
        const auto seriesId = runs.first().seriesId;
        QVERIFY(!seriesId.isEmpty());
        QSet<Technology> technologies;
        QString baselineId;
        for (const auto &run : runs) {
            technologies.insert(run.technology);
            QCOMPARE(run.seriesId, seriesId);
            QCOMPARE(run.configuration.size, 8);
            QCOMPARE(run.samples.size(), 2);
            QVERIFY(run.compilerFlags.contains("-std=c++17"));
            QCOMPARE(run.standardOutput.count("checksum=4872"), 2);
            QVERIFY2(measurementIssue(run).isEmpty(), qPrintable(measurementIssue(run)));
            QVERIFY(QDir(run.sourceDirectory).exists());
            if (run.technology == Technology::Sequential)
                baselineId = run.id;
            if (run.technology == Technology::MPI) {
                QCOMPARE(run.configuration.mpiProcesses.value_or(0), 2);
                QCOMPARE(run.standardOutput.count("ranks=2"), 2);
            }
        }
        QCOMPARE(technologies.size(), 4);
        QVERIFY(!baselineId.isEmpty());

        Application reopened;
        QVERIFY2(reopened.initialize(dataPath, compiler_.compilerPath, &fixture_->error),
                 qPrintable(fixture_->error));
        QVERIFY2(reopened.experiments()->open(manifestPath, &fixture_->error), qPrintable(fixture_->error));
        QVERIFY2(reopened.experiments()->readSource("main.cpp", &fixture_->error).contains(comment),
                 qPrintable(fixture_->error));
        auto *window = reopened.window();
        window->show();
        window->setPage(4);
        auto *available = window->findChild<QTableWidget *>("analysisAvailableRuns");
        auto *comparison = window->findChild<QTableWidget *>("analysisComparison");
        auto *baseline = window->findChild<QComboBox *>("analysisBaseline");
        auto *axis = window->findChild<QComboBox *>("analysisVerticalAxis");
        auto *chart = window->findChild<RunChartWidget *>("analysisChart");
        QVERIFY(available && comparison && baseline && axis && chart);
        QCOMPARE(available->rowCount(), 4);
        for (int row = 0; row < available->rowCount(); ++row)
            available->item(row, 0)->setCheckState(Qt::Checked);
        QCOMPARE(comparison->rowCount(), 4);
        const auto chosenBaseline = baseline->findData(baselineId);
        QVERIFY(chosenBaseline > 0);
        baseline->setCurrentIndex(chosenBaseline);
        axis->setCurrentIndex(1);
        QCOMPARE(chart->points().size(), 3);
        QVERIFY(chart->legend().contains(technologyName(Technology::CudaTranslator)));
        axis->setCurrentIndex(2);
        QCOMPARE(chart->points().size(), 2);
        QVERIFY(!chart->legend().contains("CUDA"));
    }
    void historyFollowsExperimentAndShowsSeriesModeAndMissingTime() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        QVERIFY2(fixture_->create(), qPrintable(fixture_->error));
        QVERIFY(fixture_->code("int main() { return 7; }\n"));
        const auto first = *fixture_->service->current();
        ExperimentWindow ui(*fixture_);
        ui.window.show();
        ui.window.setPage(3);
        auto *table = ui.window.findChild<QTableWidget *>("resultsTable");
        auto *scope = ui.window.findChild<QLabel *>("historyScope");
        auto *empty = ui.window.findChild<QLabel *>("historyEmpty");
        auto *details = ui.window.findChild<QPlainTextEdit *>("resultDetails");
        QVERIFY(table && scope && empty && details);
        QCOMPARE(table->rowCount(), 0);
        QVERIFY(empty->isVisible());
        QVERIFY(scope->text().contains(first.name));

        RunSeriesService series(ui.execution);
        const QVector<SeriesStep> plan{{first.implementations.first().id, {}}};
        QVERIFY2(series.start(first, plan, compiler_, &fixture_->error), qPrintable(fixture_->error));
        QTRY_VERIFY_WITH_TIMEOUT(!series.busy(), 15000);
        QCOMPARE(series.state(), SeriesState::Failed);
        QCOMPARE(table->rowCount(), 1);
        QVERIFY(!empty->isVisible());
        const auto failed = ui.history.list(first.id).first();
        QVERIFY(!failed.seriesId.isEmpty());
        QCOMPARE(table->item(0, 2)->text(), technologyName(Technology::Sequential));
        QCOMPARE(table->item(0, 3)->text(), stateName(ExecutionState::Failed));
        QCOMPARE(table->item(0, 4)->text(), QStringLiteral("Нет измерения"));
        QCOMPARE(table->item(0, 7)->text(), QString("CPU"));
        QCOMPARE(table->item(0, 8)->toolTip(), failed.seriesId);
        QVERIFY(details->toPlainText().contains(failed.seriesId));

        QVERIFY2(fixture_->service->create(QStringLiteral("Новый опыт"), "", fixture_->temp.path(),
                                           &fixture_->error),
                 qPrintable(fixture_->error));
        QCOMPARE(table->rowCount(), 0);
        QVERIFY(empty->isVisible());
        QVERIFY(scope->text().contains(QStringLiteral("Новый опыт")));
        QVERIFY(fixture_->code("int main() { return 0; }\n"));
        QVERIFY2(ui.execution.start(*fixture_->service->current(), {}, compiler_, &fixture_->error),
                 qPrintable(fixture_->error));
        QTRY_VERIFY_WITH_TIMEOUT(!ui.execution.busy(), 15000);
        QCOMPARE(table->rowCount(), 1);
        QCOMPARE(table->item(0, 3)->text(), stateName(ExecutionState::Completed));
        QCOMPARE(table->item(0, 8)->text(), QStringLiteral("—"));
        QVERIFY(!details->toPlainText().contains(failed.seriesId));

        fixture_->service->closeCurrent();
        QCOMPARE(table->rowCount(), 2);
        QVERIFY2(fixture_->service->open(QDir(first.directory).filePath("experiment.json"), &fixture_->error),
                 qPrintable(fixture_->error));
        QCOMPARE(table->rowCount(), 1);
        QCOMPARE(table->item(0, 8)->toolTip(), failed.seriesId);
        QVERIFY(details->toPlainText().contains(failed.seriesId));
        QCOMPARE(ui.history.count(), 2);
    }
    void historyMenuRemovesClickedRunAndClearsCurrentScope() {
        QVERIFY(fixture_->create());
        const auto first = *fixture_->service->current();
        QVERIFY(fixture_->service->create("Second experiment", {}, fixture_->temp.path(), &fixture_->error));
        const auto second = *fixture_->service->current();
        const auto now = QDateTime::currentDateTimeUtc();
        const auto older = historyRecord(first, now.addSecs(-60), QStringLiteral("Older result"));
        const auto newer = historyRecord(first, now, QStringLiteral("Newer result"));
        const auto other = historyRecord(second, now, QStringLiteral("Another experiment result"));
        for (const auto &run : {older, newer, other})
            QVERIFY2(fixture_->runs.save(run, &fixture_->error), qPrintable(fixture_->error));
        const auto manifest = QDir(first.directory).filePath("experiment.json");
        QVERIFY(fixture_->service->open(manifest, &fixture_->error));

        ExperimentWindow ui(*fixture_);
        ui.window.show();
        ui.window.setPage(3);
        auto *table = ui.window.findChild<QTableWidget *>("resultsTable");
        auto *details = ui.window.findChild<QPlainTextEdit *>("resultDetails");
        auto *samples = ui.window.findChild<QTableWidget *>("samplesTable");
        auto *analysis = ui.window.findChild<QTableWidget *>("analysisAvailableRuns");
        auto *clear = ui.window.findChild<QPushButton *>("clearRunHistoryButton");
        QVERIFY(table && details && samples && analysis && clear);
        QCOMPARE(table->rowCount(), 2);
        QCOMPARE(analysis->rowCount(), 2);
        QVERIFY(clear->isEnabled());
        QCOMPARE(table->currentRow(), 0);

        const auto answer = [&](bool contextMenu, QMessageBox::StandardButton reply) {
            QString question;
            QTimer driver;
            connect(&driver, &QTimer::timeout, &driver, [&] {
                if (auto *popup = qobject_cast<QMenu *>(QApplication::activePopupWidget())) {
                    if (popup->actions().size() == 1) {
                        popup->setActiveAction(popup->actions().first());
                        QTest::keyClick(popup, Qt::Key_Return);
                    } else {
                        popup->close();
                    }
                } else if (auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                    question = dialog->text();
                    if (auto *button = dialog->button(reply))
                        button->click();
                    else
                        dialog->reject();
                }
            });
            driver.start(5);
            if (contextMenu) {
                auto *viewport = table->viewport();
                const auto point = table->visualItemRect(table->item(1, 0)).center();
                QContextMenuEvent event(QContextMenuEvent::Mouse, point, viewport->mapToGlobal(point));
                QApplication::sendEvent(viewport, &event);
            } else {
                QTest::mouseClick(clear, Qt::LeftButton);
            }
            return question;
        };
        const auto olderDate = older.createdAt.toLocalTime().toString("dd.MM.yyyy HH:mm:ss");
        QVERIFY(answer(true, QMessageBox::Cancel).contains(olderDate));
        QCOMPARE(fixture_->runs.count(), 3);
        QVERIFY(answer(true, QMessageBox::Yes).contains(olderDate));
        QCOMPARE(fixture_->runs.count(), 2);
        QCOMPARE(fixture_->runs.list(first.id).first().id, newer.id);
        QCOMPARE(table->rowCount(), 1);
        QCOMPARE(analysis->rowCount(), 1);
        QCOMPARE(samples->rowCount(), 1);
        QVERIFY(details->toPlainText().contains(newer.standardOutput));

        QVERIFY(answer(false, QMessageBox::Cancel).contains(first.name));
        QCOMPARE(table->rowCount(), 1);
        QVERIFY(answer(false, QMessageBox::Yes).contains(first.name));
        QCOMPARE(table->rowCount(), 0);
        QCOMPARE(analysis->rowCount(), 0);
        QCOMPARE(samples->rowCount(), 0);
        QVERIFY(details->toPlainText().isEmpty());
        QVERIFY(!clear->isEnabled());
        QCOMPARE(fixture_->runs.list().first().id, other.id);
        QVERIFY(QFileInfo::exists(manifest));

        fixture_->service->closeCurrent();
        QVERIFY(clear->isEnabled());
        QCOMPARE(table->rowCount(), 1);
        QVERIFY(answer(false, QMessageBox::Yes).contains(QStringLiteral("всех экспериментов")));
        QCOMPARE(table->rowCount(), 0);
        DatabaseManager reopened;
        QVERIFY2(reopened.open(fixture_->temp.filePath("catalog.sqlite"), &fixture_->error),
                 qPrintable(fixture_->error));
        QCOMPARE(RunRepository(reopened.database()).count(), 0);
        QCOMPARE(ExperimentRepository(reopened.database()).list().size(), 2);
    }

    void failedHistoryRemovalRollsBackRunsAndMeasurements() {
        QVERIFY(fixture_->create());
        const auto experiment = *fixture_->service->current();
        const auto run = historyRecord(experiment, QDateTime::currentDateTimeUtc(), QStringLiteral("Keep result"));
        QVERIFY2(fixture_->runs.save(run, &fixture_->error), qPrintable(fixture_->error));
        QSqlQuery query(fixture_->db.database());
        QVERIFY(query.exec("CREATE TRIGGER reject_snapshot_delete BEFORE DELETE ON system_snapshots "
                           "BEGIN SELECT RAISE(ABORT, 'snapshot delete rejected'); END"));
        QVERIFY(!fixture_->runs.clearHistory(experiment.id, &fixture_->error));
        QVERIFY(fixture_->error.contains("snapshot delete rejected"));
        const auto retained = fixture_->runs.list(experiment.id);
        QCOMPARE(retained.size(), 1);
        QCOMPARE(retained.first().samples.size(), 1);
        QCOMPARE(retained.first().snapshot.id, run.snapshot.id);

        QVERIFY(query.exec("DROP TRIGGER reject_snapshot_delete"));
        QVERIFY2(fixture_->runs.removeRun(run.id, &fixture_->error), qPrintable(fixture_->error));
        QVERIFY(query.exec("SELECT (SELECT count(*) FROM runs), (SELECT count(*) FROM run_samples), "
                           "(SELECT count(*) FROM system_snapshots)"));
        QVERIFY(query.next());
        for (int column = 0; column < 3; ++column)
            QCOMPARE(query.value(column).toInt(), 0);
    }

    void resultDetailsUseStoredMeasurementsAndReportDamage() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        QVERIFY(fixture_->create());
        RunConfiguration original;
        original.size = 7;
        original.repetitions = 2;
        const auto first = execute(original);
        QVERIFY(first && first->savedInHistory);
        QCOMPARE(first->samples.size(), 2);
        QVERIFY(fixture_->code("int main() { return 0; }\n"));
        const auto second = execute();
        QVERIFY(second && second->savedInHistory);
        QVERIFY(first->sourceHash != second->sourceHash);

        ExperimentWindow ui(*fixture_);
        ui.window.setPage(3);
        auto *results = ui.window.findChild<QTableWidget *>("resultsTable");
        auto *samples = ui.window.findChild<QTableWidget *>("samplesTable");
        auto *details = ui.window.findChild<QPlainTextEdit *>("resultDetails");
        QCOMPARE(results->rowCount(), 2);
        QCOMPARE(samples->rowCount(), 1);
        results->selectRow(1);
        QCOMPARE(samples->rowCount(), 2);
        QVERIFY(details->toPlainText().contains(first->sourceHash));
        QVERIFY(details->toPlainText().contains(first->sourceDirectory));
        QVERIFY(details->toPlainText().contains(QStringLiteral("Размер матрицы N: 7")));
        QVERIFY(details->toPlainText().contains(QStringLiteral("Проверка результата: OK")));
        for (int index = 0; index < first->samples.size(); ++index) {
            const auto &sample = first->samples.at(index);
            QVERIFY(sample.executionTimeMs);
            QCOMPARE(samples->item(index, 0)->text(), QString::number(sample.repetitionIndex));
            QCOMPARE(samples->item(index, 3)->text(), QString::number(*sample.executionTimeMs, 'f', 3));
        }

        QSqlQuery corrupt(fixture_->db.database());
        corrupt.prepare("UPDATE runs SET configuration_json=? WHERE id=?");
        corrupt.addBindValue(QStringLiteral("{"));
        corrupt.addBindValue(second->id);
        QVERIFY(corrupt.exec());
        QVERIFY(QDir().rename(first->sourceDirectory, first->sourceDirectory + "-moved"));
        ExperimentWindow damaged(*fixture_);
        damaged.window.setPage(3);
        QCOMPARE(damaged.window.findChild<QTableWidget *>("resultsTable")->rowCount(), 1);
        QCOMPARE(damaged.window.findChild<QTableWidget *>("samplesTable")->rowCount(), 2);
        const auto remaining = damaged.window.findChild<QPlainTextEdit *>("resultDetails")->toPlainText();
        QVERIFY(remaining.contains(first->sourceHash));
        QVERIFY(remaining.contains(QStringLiteral("Папка копии исходников недоступна")));
        const auto messages = damaged.window.findChildren<QLabel *>("errorLabel");
        QVERIFY(std::any_of(messages.cbegin(), messages.cend(),
                            [&](const QLabel *label) { return label->text().contains(second->id); }));
    }
    void persistentResultsAfterDatabaseReopen_data() {
        QTest::addColumn<bool>("legacySchema");
        QTest::newRow("current-schema") << false;
        QTest::newRow("migrate-v1") << true;
    }
    void runsKeepIndependentSystemSnapshots() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        QVERIFY(fixture_->create());
        const auto first = execute();
        QVERIFY(first);
        QCOMPARE(first->status, ExecutionState::Completed);
        QVERIFY(!first->snapshot.id.isEmpty());
        QVERIFY(first->snapshot.capturedAt.isValid());
        QCOMPARE(first->snapshot.toolVersions.value("gcc").toString(), compiler_.compilerVersion);
        const auto repeated = execute();
        QVERIFY(repeated);
        QCOMPARE(repeated->status, ExecutionState::Completed);
        QVERIFY(first->snapshot.id != repeated->snapshot.id);

        auto duplicate = *first;
        duplicate.id = newId();
        duplicate.snapshot.cpuModel = "different CPU name";
        QVERIFY(!fixture_->runs.save(duplicate, &fixture_->error));
        const auto saved = fixture_->runs.list(first->experimentId);
        QCOMPARE(saved.size(), 2);
        QCOMPARE(saved.last().snapshot.id, first->snapshot.id);
        QCOMPARE(saved.last().snapshot.toJson(), first->snapshot.toJson());

        auto legacy = *repeated;
        legacy.id = newId();
        legacy.createdAt = repeated->createdAt.addSecs(1);
        legacy.snapshot = {};
        legacy.snapshot.id = newId();
        legacy.snapshot.capturedAt = legacy.createdAt;
        legacy.compilerVersion.clear();
        QVERIFY2(fixture_->runs.save(legacy, &fixture_->error), qPrintable(fixture_->error));
        ExperimentWindow ui(*fixture_);
        ui.window.setPage(3);
        const auto details = ui.window.findChild<QPlainTextEdit *>("resultDetails")->toPlainText();
        QVERIFY(details.contains(QStringLiteral("Версия GCC: Неизвестно")));
        QVERIFY(details.contains(QStringLiteral("GPU: Неизвестно")));
        QVERIFY(details.contains(QStringLiteral("NVIDIA GPU: Неизвестно")));
        QVERIFY(details.contains(QStringLiteral("Оперативная память: Неизвестно")));
    }
    void persistentResultsAfterDatabaseReopen() {
        QFETCH(bool, legacySchema);
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        QVERIFY(fixture_->create());
        const auto r = execute();
        QVERIFY(r);
        if (legacySchema) {
            QSqlQuery legacy(fixture_->db.database());
            QVERIFY(legacy.exec("ALTER TABLE run_samples DROP COLUMN process_elapsed_ms"));
            QVERIFY(legacy.exec("PRAGMA user_version=1"));
        }
        DatabaseManager other;
        QVERIFY(other.open(fixture_->temp.filePath("catalog.sqlite"), &fixture_->error));
        RunRepository repository(other.database());
        const auto list = repository.list();
        QCOMPARE(list.size(), 1);
        QCOMPARE(list[0].id, r->id);
        QCOMPARE(list[0].sourceHash, r->sourceHash);
        QCOMPARE(list[0].samples.size(), 1);
        QCOMPARE(list[0].samples.first().executionTimeMs, r->samples.first().executionTimeMs);
        QCOMPARE(list[0].samples.first().processElapsedMs.has_value(), !legacySchema);
        QCOMPARE(list[0].standardOutput, r->standardOutput);
        QCOMPARE(list[0].configuration.environment, ExecutionEnvironment::Native);
        auto legacyConfiguration = r->configuration.toJson();
        legacyConfiguration.remove("executionEnvironment");
        QSqlQuery update(fixture_->db.database());
        update.prepare("UPDATE runs SET configuration_json=? WHERE id=?");
        update.addBindValue(QString::fromUtf8(QJsonDocument(legacyConfiguration).toJson()));
        update.addBindValue(r->id);
        QVERIFY(update.exec());
        const auto legacyResults = repository.list();
        QCOMPARE(legacyResults.size(), 1);
        QCOMPARE(legacyResults[0].configuration.environment, ExecutionEnvironment::Native);
    }
    void reopensExperimentAndHistoricalCodeAfterRestart() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        const QDir root(fixture_->temp.path());
        const auto databasePath = root.filePath("restart-history.sqlite");
        const QString relative = "src/sequential/main.cpp";
        const QString original =
            "#include <iostream>\nint main() { std::cout << \"restart verification\\n\"; }\n";
        const QString revised = "// edited after execution\nint main() { return 0; }\n";
        QString manifest;
        RunResult recorded;
        {
            DatabaseManager database;
            QVERIFY2(database.open(databasePath, &fixture_->error), qPrintable(fixture_->error));
            ExperimentRepository experiments(database.database());
            RunRepository runs(database.database());
            ExperimentService service(experiments);
            QVERIFY(
                service.create(QStringLiteral("Проверка восстановления"), {}, root.path(), &fixture_->error));
            QVERIFY(service.saveSource(relative, original, &fixture_->error));
            manifest = QDir(service.current()->directory).filePath("experiment.json");
            ExecutionService execution(runs, root.filePath("restart-runs"),
                                       std::make_unique<SequentialBackend>());
            RunConfiguration configuration;
            configuration.size = 17;
            configuration.repetitions = 2;
            QSignalSpy done(&execution, &ExecutionService::finished);
            QVERIFY(execution.start(*service.current(), configuration, compiler_, &fixture_->error));
            QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 60000);
            recorded = qvariant_cast<RunResult>(done.first().first());
            QCOMPARE(recorded.status, ExecutionState::Completed);
            QVERIFY(recorded.savedInHistory);
            QVERIFY(service.saveSource(relative, revised, &fixture_->error));
            service.closeCurrent();
        }
        DatabaseManager database;
        QVERIFY2(database.open(databasePath, &fixture_->error), qPrintable(fixture_->error));
        ExperimentRepository experiments(database.database());
        RunRepository runs(database.database());
        ExperimentService service(experiments);
        QVERIFY2(service.open(manifest, &fixture_->error), qPrintable(fixture_->error));
        QCOMPARE(service.current()->id, recorded.experimentId);
        QCOMPARE(service.readSource(relative, &fixture_->error), revised);
        const auto history = runs.list(recorded.experimentId, &fixture_->error);
        QCOMPARE(history.size(), 1);
        const auto &restored = history.first();
        QCOMPARE(restored.id, recorded.id);
        QCOMPARE(restored.implementationId, recorded.implementationId);
        QCOMPARE(restored.sourceHash, recorded.sourceHash);
        QCOMPARE(restored.snapshot.id, recorded.snapshot.id);
        QCOMPARE(restored.snapshot.toJson(), recorded.snapshot.toJson());
        QCOMPARE(restored.configuration.toJson(), recorded.configuration.toJson());
        QCOMPARE(restored.standardOutput, recorded.standardOutput);
        QCOMPARE(restored.samples.size(), 2);
        QFile copy(QDir(restored.sourceDirectory).filePath(relative));
        QVERIFY(copy.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(copy.readAll()), original);

        EnvironmentService environment;
        ExecutionService execution(runs, root.filePath("restart-runs"),
                                   std::make_unique<SequentialBackend>());
        RunHistoryService historyService(runs);
        SystemInfoService system;
        QSettings settings(root.filePath("restart-settings.ini"), QSettings::IniFormat);
        MainWindow window(service, environment, execution, historyService, system, settings);
        window.setPage(3);
        const auto details = window.findChild<QPlainTextEdit *>("resultDetails")->toPlainText();
        QVERIFY(details.contains(QStringLiteral("Размер матрицы N: 17")));
        QVERIFY(details.contains(restored.sourceHash));
        QVERIFY(details.contains(restored.sourceDirectory));
        QVERIFY(details.contains("restart verification"));
        QCOMPARE(window.findChild<QTableWidget *>("samplesTable")->rowCount(), 2);
    }
    void unicodeAndSpaces() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        const QString root = fixture_->temp.filePath(QStringLiteral("путь с пробелами"));
        QVERIFY(QDir().mkpath(root));
        QVERIFY(fixture_->service->create(QStringLiteral("Проверка"), "", root, &fixture_->error));
        ExecutionService execution(fixture_->runs, QDir(root).filePath("runs"),
                                   std::make_unique<SequentialBackend>());
        QSignalSpy done(&execution, &ExecutionService::finished);
        QVERIFY(execution.start(*fixture_->service->current(), {}, compiler_, &fixture_->error));
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 60000);
        const auto r = qvariant_cast<RunResult>(done[0][0]);
        QCOMPARE(r.status, ExecutionState::Completed);
    }
    void widgetEditorSaveAndNavigation() {
        QVERIFY(fixture_->create());
        EnvironmentService environment;
        ExecutionService execution(fixture_->runs, fixture_->temp.filePath("runs"),
                                   std::make_unique<SequentialBackend>());
        RunHistoryService history(fixture_->runs);
        SystemInfoService system;
        QSettings settings(fixture_->temp.filePath("settings.ini"), QSettings::IniFormat);
        MainWindow window(*fixture_->service, environment, execution, history, system, settings);
        window.show();
        auto *workspace = window.findChild<WorkspaceWidget *>();
        window.setPage(2);
        auto *editor = window.findChild<CodeEditor *>();
        QVERIFY(editor);
        QCoreApplication::processEvents();
        QVERIFY(QFontInfo(editor->font()).fixedPitch());
        editor->moveCursor(QTextCursor::End);
        editor->insertPlainText("\n// editor test\n");
        QVERIFY(workspace->hasChanges());
        QVERIFY(workspace->saveAll());
        QVERIFY(!workspace->hasChanges());
        QVERIFY(fixture_->service->readSource("src/sequential/main.cpp", &fixture_->error)
                    .endsWith("// editor test\n"));
        auto *nav = window.findChild<QListWidget *>("navigation");
        QCOMPARE(nav->count(), 8);
        for (int i = 0; i < 8; ++i) {
            window.setPage(i);
            QCOMPARE(nav->currentRow(), i);
            QCoreApplication::processEvents();
        }
        if (qEnvironmentVariableIsSet("PARALLELLAB_QA_DIR")) {
            const QString root = qEnvironmentVariable("PARALLELLAB_QA_DIR");
            QDir().mkpath(root);
            for (int i = 0; i < 8; ++i) {
                window.setPage(i);
                QTest::qWait(30);
                QVERIFY(window.grab().save(QDir(root).filePath(QString("page-%1.png").arg(i))));
            }
        }
    }
    void explorerCreatesEntriesAndSwitchesToNewProject() {
        QVERIFY(fixture_->create());
        const auto project = *fixture_->service->current();
        const QDir projectDirectory(project.directory);
        ExperimentWindow ui(*fixture_);
        ui.settings.setValue("experimentsDirectory", fixture_->temp.path());
        ui.window.show();
        ui.window.setPage(2);
        auto *tree = ui.window.findChild<QTreeWidget *>("fileTree");
        auto *tabs = ui.window.findChild<QTabWidget *>("editorTabs");
        auto *newFolder = ui.window.findChild<QToolButton *>("newProjectFolder");
        auto *newFile = ui.window.findChild<QToolButton *>("newProjectFile");
        auto *newProject = ui.window.findChild<QPushButton *>("newWorkspaceProject");
        QVERIFY(tree && tabs && newFolder && newFile && newProject);
        auto *main = qobject_cast<CodeEditor *>(tabs->currentWidget());
        QVERIFY(main);
        main->appendPlainText("// Draft before creating files");
        const auto draft = main->toPlainText();

        const auto enterName = [&](QToolButton *button, const QString &name, bool accept = true) {
            bool seen = false;
            QTimer modal;
            connect(&modal, &QTimer::timeout, &modal, [&] {
                if (auto *dialog = qobject_cast<QInputDialog *>(QApplication::activeModalWidget())) {
                    seen = true;
                    dialog->setTextValue(name);
                    accept ? dialog->accept() : dialog->reject();
                } else if (auto *warning = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                    warning->reject();
                }
            });
            modal.start(5);
            QTest::mouseClick(button, Qt::LeftButton);
            modal.stop();
            return seen;
        };
        QVERIFY(enterName(newFolder, "include"));
        QVERIFY(QFileInfo(projectDirectory.filePath("src/sequential/include")).isDir());
        QCOMPARE(tree->currentItem()->text(0), QString("include"));
        QVERIFY(enterName(newFile, "cancelled.hpp", false));
        QVERIFY(!QFileInfo::exists(projectDirectory.filePath("src/sequential/include/cancelled.hpp")));
        QVERIFY(enterName(newFile, "helper.hpp"));
        const QString headerPath = "src/sequential/include/helper.hpp";
        QVERIFY(QFileInfo(projectDirectory.filePath(headerPath)).isFile());
        QCOMPARE(tree->currentItem(), explorerItem(tree, headerPath));
        QCOMPARE(tree->currentItem()->parent()->text(0), QString("include"));
        QCOMPARE(tabs->count(), 2);
        QCOMPARE(main->toPlainText(), draft);
        QVERIFY(main->document()->isModified());
        auto *header = qobject_cast<CodeEditor *>(tabs->currentWidget());
        QVERIFY(header && header != main);
        header->insertPlainText("#pragma once\n");
        QVERIFY(ui.window.findChild<WorkspaceWidget *>()->saveAll());

        tree->setCurrentItem(tree->topLevelItem(0));
        QVERIFY(enterName(newFolder, "empty"));
        const QString manifest = projectDirectory.filePath("experiment.json");
        fixture_->service->closeCurrent();
        QVERIFY2(fixture_->service->open(manifest, &fixture_->error), qPrintable(fixture_->error));
        QVERIFY(explorerItem(tree, "src/sequential/empty", Qt::UserRole + 1));
        QVERIFY(explorerItem(tree, headerPath));
        QCOMPARE(fixture_->service->readSource(headerPath, &fixture_->error), QString("#pragma once\n"));

        bool hasTaskPicker = true;
        bool hasLabelSpacing = false;
        QTimer createDialog;
        connect(&createDialog, &QTimer::timeout, &createDialog, [&] {
            auto *dialog = qobject_cast<ExperimentDialog *>(QApplication::activeModalWidget());
            if (!dialog) {
                if (auto *warning = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
                    warning->reject();
                return;
            }
            hasTaskPicker = !dialog->findChildren<QComboBox *>().isEmpty();
            const auto *base = dialog->findChild<QLabel *>("baseImplementationLabel");
            const auto *cuda = dialog->findChild<QCheckBox *>("createCudaNative");
            hasLabelSpacing = base && cuda &&
                              cuda->mapTo(dialog, QPoint{}).y() - base->mapTo(dialog, QPoint(0, base->height())).y() >= 8;
            dialog->findChild<QLineEdit *>("experimentName")->setText(QStringLiteral("Другой проект"));
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
            if (dialog->isVisible())
                dialog->reject();
        });
        createDialog.start(5);
        QTest::mouseClick(newProject, Qt::LeftButton);
        createDialog.stop();
        QVERIFY(!hasTaskPicker && hasLabelSpacing);
        QVERIFY(fixture_->service->current());
        QVERIFY(fixture_->service->current()->id != project.id);
        QCOMPARE(tree->topLevelItem(0)->text(0), QStringLiteral("Решение «Другой проект»"));
    }

    void explorerRejectsUnsafeNamesAndRollsBackFailedEntries() {
        QVERIFY(fixture_->create());
        const auto project = *fixture_->service->current();
        const auto implementation = project.implementations.first().id;
        const QDir root(project.directory);
        const auto file = ExperimentService::EntryKind::File;
        const auto directory = ExperimentService::EntryKind::Directory;
        const auto original = fixture_->service->readSource("src/sequential/main.cpp", &fixture_->error);
        for (const auto &name : {"../bad.cpp", "bad/name.txt", "CON.hpp", "main.cpp"}) {
            QVERIFY(fixture_->service->createEntry(implementation, "src/sequential", name, file,
                                                    &fixture_->error).isEmpty());
            QVERIFY(!fixture_->error.isEmpty());
        }
        QVERIFY(fixture_->service->createEntry(implementation, "..", "outside.txt", file, &fixture_->error).isEmpty());
        QVERIFY(!QFileInfo::exists(root.filePath("../outside.txt")));
        QCOMPARE(fixture_->service->readSource("src/sequential/main.cpp", &fixture_->error), original);
        QSqlQuery trigger(fixture_->db.database());
        QVERIFY(trigger.exec("CREATE TRIGGER fail_explorer BEFORE UPDATE ON experiments "
                             "BEGIN SELECT RAISE(ABORT, 'test explorer failure'); END"));
        QVERIFY(fixture_->service->createEntry(implementation, {}, "partial.txt", file, &fixture_->error).isEmpty());
        QVERIFY(!QFileInfo::exists(root.filePath("partial.txt")));
        QVERIFY(fixture_->service->createEntry(implementation, {}, "partial", directory, &fixture_->error).isEmpty());
        QVERIFY(!QFileInfo::exists(root.filePath("partial")));
        QVERIFY(fixture_->service->addProject("Partial MPI", Technology::MPI, &fixture_->error).isEmpty());
        QVERIFY(root.entryList({"project-*"}, QDir::Dirs).isEmpty());
        QCOMPARE(fixture_->service->current()->formatVersion, 1);
        QCOMPARE(fixture_->service->current()->implementations.first().sourceFiles,
                 project.implementations.first().sourceFiles);
        QVERIFY(trigger.exec("DROP TRIGGER fail_explorer"));
        QVERIFY2(fixture_->service->open(root.filePath("experiment.json"), &fixture_->error),
                 qPrintable(fixture_->error));
        QCOMPARE(fixture_->service->current()->implementations.first().sourceFiles,
                 project.implementations.first().sourceFiles);
        QVERIFY(fixture_->service->current()->implementations.first().sourceDirectories.isEmpty());
    }

    void explorerAddsProjectsAndSwitchesById() {
        QVERIFY(fixture_->create());
        const auto initial = *fixture_->service->current();
        ExperimentWindow ui(*fixture_);
        ui.window.show();
        ui.window.setPage(2);
        auto *workspace = ui.window.findChild<WorkspaceWidget *>();
        auto *add = workspace->findChild<QToolButton *>("addSolutionProject");
        auto *tree = workspace->findChild<QTreeWidget *>("fileTree");
        auto *tabs = workspace->findChild<QTabWidget *>("editorTabs");
        auto *draft = qobject_cast<CodeEditor *>(tabs->currentWidget());
        draft->appendPlainText("// unsaved source");
        const auto draftText = draft->toPlainText();
        QTimer driver;
        connect(&driver, &QTimer::timeout, &driver, [&] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog || dialog->objectName() != "addProjectDialog")
                return;
            driver.stop();
            auto *technology = dialog->findChild<QComboBox *>("projectTechnology");
            technology->setCurrentIndex(technology->findData(int(Technology::MPI)));
            dialog->findChild<QLineEdit *>("projectName")->setText(QStringLiteral("MPI по строкам"));
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
        });
        driver.start(5);
        QTest::mouseClick(add, Qt::LeftButton);
        QCOMPARE(fixture_->service->current()->id, initial.id);
        QCOMPARE(fixture_->service->current()->formatVersion, 2);
        QCOMPARE(fixture_->service->current()->implementations.size(), 2);
        QCOMPARE(fixture_->service->current()->implementations.first(), initial.implementations.first());
        const auto mpi = fixture_->service->current()->implementations.last();
        QCOMPARE(mpi.name, QStringLiteral("MPI по строкам"));
        QCOMPARE(mpi.technology, Technology::MPI);
        QCOMPARE(mpi.sourceFiles.size(), 2);
        QCOMPARE(tree->topLevelItem(0)->childCount(), 2);
        QCOMPARE(draft->toPlainText(), draftText);
        QVERIFY(draft->document()->isModified());
        auto *mpiFile = explorerItem(tree, mpi.sourceFiles.first());
        QVERIFY(mpiFile);

        QTimer::singleShot(0, this, [] {
            if (auto *message = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
                message->button(QMessageBox::Cancel)->click();
        });
        tree->itemActivated(mpiFile, 0);
        QCOMPARE(workspace->selectedImplementation()->id, initial.implementations.first().id);
        QCOMPARE(tabs->currentWidget(), draft);
        QVERIFY(workspace->saveAll());
        tree->itemActivated(mpiFile, 0);
        QCOMPARE(workspace->selectedImplementation()->id, mpi.id);
        QCOMPARE(tabs->currentWidget()->property("relativePath").toString(), mpi.sourceFiles.first());

        const auto alternate = fixture_->service->addProject("MPI alternative", Technology::MPI, &fixture_->error);
        QVERIFY2(!alternate.isEmpty(), qPrintable(fixture_->error));
        QVERIFY(alternate != mpi.id);
        QVERIFY(fixture_->service->addProject("  MPI alternative  ", Technology::MPI, &fixture_->error).isEmpty());
        const auto cuda = fixture_->service->addProject("GPU", Technology::CudaNative, &fixture_->error);
        QVERIFY2(!cuda.isEmpty(), qPrintable(fixture_->error));
        QVERIFY(fixture_->service->current()->implementations.last().sourceFiles.first().endsWith(".cu"));
        const auto expected = fixture_->service->current()->implementations;
        const QDir root(initial.directory);
        fixture_->service->closeCurrent();
        QVERIFY2(fixture_->service->open(root.filePath("experiment.json"), &fixture_->error),
                 qPrintable(fixture_->error));
        QCOMPARE(fixture_->service->current()->implementations, expected);
        QCOMPARE(tree->topLevelItem(0)->childCount(), 4);
        tree->itemActivated(tree->topLevelItem(0)->child(2), 0);
        QCOMPARE(workspace->selectedImplementation()->id, alternate);
        QCOMPARE(fixture_->service->readSource(initial.implementations.first().sourceFiles.first(), &fixture_->error),
                 draftText);
    }

    void workspaceSavesSeveralFiles() {
        const QString firstPath = "cpu/main.cpp";
        const QString secondPath = "helpers/main.cpp";
        const QDir root(fixture_->temp.path());
        QVERIFY(root.mkpath("cpu"));
        QVERIFY(root.mkpath("helpers"));
        QVERIFY(writeBytes(root.filePath(firstPath), "// first file\n"));
        QVERIFY(writeBytes(root.filePath(secondPath), "// second file\n"));
        auto manifest = candidateManifest();
        auto implementation = manifest["implementations"].toArray().first().toObject();
        implementation["sourceFiles"] = QJsonArray{firstPath, secondPath};
        manifest["implementations"] = QJsonArray{implementation};
        const auto path = root.filePath("experiment.json");
        QVERIFY(writeBytes(path, QJsonDocument(manifest).toJson()));
        QVERIFY2(fixture_->service->open(path, &fixture_->error), qPrintable(fixture_->error));

        ExperimentWindow ui(*fixture_);
        ui.window.show();
        ui.window.setPage(2);
        auto *tabs = ui.window.findChild<QTabWidget *>("editorTabs");
        auto *tree = ui.window.findChild<QTreeWidget *>("fileTree");
        QCOMPARE(tabs->count(), 1);
        QCOMPARE(tree->topLevelItem(0)->childCount(), 1);
        QCOMPARE(tree->topLevelItem(0)->child(0)->childCount(), 2);
        auto *first = qobject_cast<CodeEditor *>(tabs->currentWidget());
        QVERIFY(first);
        QCOMPARE(first->toPlainText(), QString("// first file\n"));
        auto *secondItem = explorerItem(tree, secondPath);
        QVERIFY(secondItem);
        QCOMPARE(secondItem->parent()->text(0), QString("helpers"));
        tree->setCurrentItem(secondItem);
        QTest::keyClick(tree, Qt::Key_Return);
        QCOMPARE(tabs->count(), 2);
        auto *second = qobject_cast<CodeEditor *>(tabs->currentWidget());
        QVERIFY(second && first != second);
        QCOMPARE(second->toPlainText(), QString("// second file\n"));
        QCOMPARE(tabs->tabToolTip(0), firstPath);
        QCOMPARE(tabs->tabToolTip(1), secondPath);
        first->appendPlainText(QStringLiteral("// Правка первого файла"));
        QVERIFY(!second->document()->isModified());
        second->appendPlainText(QStringLiteral("// Правка второго файла"));
        QVERIFY(tabs->tabText(0).endsWith(" *"));
        QVERIFY(tabs->tabText(1).endsWith(" *"));
        auto *firstItem = explorerItem(tree, firstPath);
        QVERIFY(firstItem);
        QCOMPARE(firstItem->parent()->text(0), QString("cpu"));
        tree->setCurrentItem(firstItem);
        QTest::keyClick(tree, Qt::Key_Return);
        QCOMPARE(tabs->currentWidget(), first);
        QCOMPARE(tabs->count(), 2);

        QApplication::setActiveWindow(&ui.window);
        first->setFocus();
        QCoreApplication::processEvents();
        QTest::keyClick(first, Qt::Key_S, Qt::ControlModifier);
        QTRY_VERIFY(!first->document()->isModified());
        QVERIFY(!second->document()->isModified());
        QCOMPARE(tabs->tabText(0), QString("main.cpp"));
        QCOMPARE(tabs->tabText(1), QString("main.cpp"));
        const auto firstText = first->toPlainText();
        const auto secondText = second->toPlainText();
        fixture_->service->closeCurrent();
        QVERIFY2(fixture_->service->open(path, &fixture_->error), qPrintable(fixture_->error));
        QCOMPARE(fixture_->service->readSource(firstPath, &fixture_->error), firstText);
        QCOMPARE(fixture_->service->readSource(secondPath, &fixture_->error), secondText);
    }
    void workspaceClosesEditedTab_data() {
        QTest::addColumn<QString>("mode");
        QTest::newRow("cancel") << QString("cancel");
        QTest::newRow("save") << QString("save");
        QTest::newRow("discard") << QString("discard");
        QTest::newRow("read-only") << QString("read-only");
        QTest::newRow("external-edit") << QString("external-edit");
        QTest::newRow("invalid-utf8") << QString("invalid-utf8");
    }
    void workspaceClosesEditedTab() {
        QFETCH(QString, mode);
        QVERIFY(fixture_->create());
        const QString relative = "src/sequential/main.cpp";
        const auto path = QDir(fixture_->service->current()->directory).filePath(relative);
        const auto original = fixture_->service->readSource(relative, &fixture_->error).toUtf8();
        ExperimentWindow ui(*fixture_);
        ui.window.show();
        ui.window.setPage(2);
        auto *tabs = ui.window.findChild<QTabWidget *>("editorTabs");
        auto *editor = qobject_cast<CodeEditor *>(tabs->currentWidget());
        QVERIFY(editor);
        editor->appendPlainText("// still in the editor");
        const auto draft = editor->toPlainText();
        const auto originalPermissions = QFile::permissions(path);
        const auto restore = qScopeGuard([&] { QFile::setPermissions(path, originalPermissions); });
        if (mode == "read-only")
            QVERIFY(QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::ReadUser));
        const auto beforeClose = mode == "external-edit"  ? QByteArray("// external change\n")
                                 : mode == "invalid-utf8" ? QByteArray("// \xff\n")
                                                          : original;
        if (beforeClose != original)
            QVERIFY(writeBytes(path, beforeClose));

        auto *close = tabs->tabBar()->tabButton(0, QTabBar::RightSide);
        if (!close)
            close = tabs->tabBar()->tabButton(0, QTabBar::LeftSide);
        QVERIFY(close && close->isVisible());
        const auto answer = mode == "cancel"    ? QMessageBox::Cancel
                            : mode == "discard" ? QMessageBox::Discard
                                                : QMessageBox::Save;
        const auto observed = exerciseFileDialog(close, {}, answer);
        QVERIFY(!observed.timedOut);
        const bool expectError = mode == "read-only" || mode == "external-edit" || mode == "invalid-utf8";
        QCOMPARE(observed.messages.size(), expectError ? 2 : 1);
        if (expectError)
            QVERIFY(observed.messages.last().contains(relative));
        if (mode == "cancel" || expectError) {
            QCOMPARE(tabs->currentWidget(), editor);
            QCOMPARE(editor->toPlainText(), draft);
            QVERIFY(editor->document()->isModified());
            QVERIFY(tabs->tabText(0).endsWith(" *"));
        } else {
            QCOMPARE(tabs->count(), 0);
            QVERIFY(!ui.window.findChild<WorkspaceWidget *>()->hasChanges());
        }
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), mode == "save" ? draft.toUtf8() : beforeClose);
    }
    void workspaceSwitchesImplementations() {
        const QDir root(fixture_->temp.path());
        QJsonArray implementations;
        const QStringList directories{"sequential", "openmp", "mpi", "cuda"};
        for (int technology = 0; technology < directories.size(); ++technology) {
            const auto directory = directories[technology];
            const auto relative = directory + (technology == 3 ? "/main.cu" : "/main.cpp");
            QVERIFY(root.mkpath(directory));
            QVERIFY(writeBytes(root.filePath(relative), QString("// %1\n").arg(directory).toUtf8()));
            implementations.append(QJsonObject{
                {"id", newId()}, {"technology", technology}, {"sourceFiles", QJsonArray{relative}}});
        }
        auto manifest = candidateManifest();
        manifest["formatVersion"] = 2;
        manifest["implementations"] = implementations;
        const auto path = root.filePath("experiment.json");
        QVERIFY(writeBytes(path, QJsonDocument(manifest).toJson()));
        QVERIFY2(fixture_->service->open(path, &fixture_->error), qPrintable(fixture_->error));
        QCOMPARE(fixture_->service->list().first().formatVersion, 2);

        ExperimentWindow ui(*fixture_, [path](QWidget *, const QString &) { return path; });
        ui.window.show();
        ui.window.setPage(2);
        auto *tabs = ui.window.findChild<QTabWidget *>("editorTabs");
        auto *tree = ui.window.findChild<QTreeWidget *>("fileTree");
        auto *selector = ui.window.findChild<QComboBox *>("implementationSelector");
        QCOMPARE(selector->currentIndex(), 0);
        const auto editor = [&] { return qobject_cast<CodeEditor *>(tabs->currentWidget()); };
        QVERIFY(editor());
        editor()->appendPlainText("// sequential draft");
        const auto sequentialDraft = editor()->toPlainText();
        QMessageBox::StandardButton reply = QMessageBox::Cancel;
        int prompts = 0;
        QTimer answer;
        connect(&answer, &QTimer::timeout, &answer, [&] {
            if (auto *message = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                ++prompts;
                if (auto *button = message->button(reply))
                    button->click();
                else
                    message->reject();
            }
        });
        answer.start(5);
        QTest::keyClick(selector, Qt::Key_Down);
        QCOMPARE(prompts, 1);
        QCOMPARE(selector->currentIndex(), 0);
        QCOMPARE(editor()->toPlainText(), sequentialDraft);
        QVERIFY(editor()->document()->isModified());

        reply = QMessageBox::Save;
        QString openmpDraft;
        for (int index = 1; index < directories.size(); ++index) {
            QTest::keyClick(selector, Qt::Key_Down);
            QCOMPARE(selector->currentIndex(), index);
            QCOMPARE(tree->topLevelItemCount(), 1);
            QCOMPARE(tree->topLevelItem(0)->childCount(), directories.size());
            QCOMPARE(tabs->count(), 1);
            QVERIFY(editor());
            QCOMPARE(editor()->toPlainText(), QString("// %1\n").arg(directories[index]));
            if (index == 1) {
                editor()->appendPlainText("// OpenMP draft");
                openmpDraft = editor()->toPlainText();
            }
        }
        QCOMPARE(prompts, 3);
        QTest::keyClick(selector, Qt::Key_Home);
        QCOMPARE(editor()->toPlainText(), sequentialDraft);
        QCOMPARE(fixture_->service->readSource("openmp/main.cpp", &fixture_->error), openmpDraft);
        QCOMPARE(fixture_->service->readSource("mpi/main.cpp", &fixture_->error), QString("// mpi\n"));
        QCOMPARE(fixture_->service->readSource("cuda/main.cu", &fixture_->error), QString("// cuda\n"));

        QTest::keyClick(selector, Qt::Key_Down);
        QCOMPARE(selector->currentIndex(), 1);
        auto *workspace = ui.window.findChild<WorkspaceWidget *>();
        auto *size = workspace->findChild<QLineEdit *>("problemSize");
        auto *consoles = workspace->findChild<QTabWidget *>("consoleTabs");
        QVERIFY(size && consoles);
        size->setText("128");
        workspace->setExecutionState(ExecutionState::Completed, true);
        workspace->appendOutput("previous OpenMP output", 0);
        ui.window.setPage(1);
        auto *open = ui.window.findChild<QPushButton *>("browseExperimentButton");
        QVERIFY(open && open->isVisible());
        QTest::mouseClick(open, Qt::LeftButton);
        QCOMPARE(selector->currentIndex(), 0);
        QCOMPARE(workspace->executionState(), ExecutionState::Idle);
        QCOMPARE(size->text(), QString("128"));
        auto *standardOutput = qobject_cast<QPlainTextEdit *>(consoles->widget(0));
        QVERIFY(standardOutput && standardOutput->toPlainText().isEmpty());

        fixture_->service->closeCurrent();
        QVERIFY2(fixture_->service->open(path, &fixture_->error), qPrintable(fixture_->error));
        QCOMPARE(fixture_->service->current()->implementations.size(), 4);
        QCOMPARE(fixture_->service->current()->implementations.at(1).id,
                 implementations.at(1).toObject().value("id").toString());
        QSqlQuery query(fixture_->db.database());
        QVERIFY(query.exec("SELECT COUNT(*) FROM implementations"));
        QVERIFY(query.next());
        QCOMPARE(query.value(0).toInt(), 4);
    }
    void workspaceShowsMissingImplementationInV1() {
        QVERIFY(fixture_->create());
        ExperimentWindow ui(*fixture_);
        ui.window.show();
        ui.window.setPage(2);
        auto *selector = ui.window.findChild<QComboBox *>("implementationSelector");
        auto *tabs = ui.window.findChild<QTabWidget *>("editorTabs");
        auto *tree = ui.window.findChild<QTreeWidget *>("fileTree");
        QTest::keyClick(selector, Qt::Key_Down);
        QCOMPARE(selector->currentIndex(), int(Technology::OpenMP));
        QCOMPARE(tabs->count(), 0);
        QCOMPARE(tree->topLevelItem(0)->child(0)->text(0), technologyName(Technology::Sequential));
        QVERIFY(!ui.window.findChild<QPushButton *>("runButton")->isEnabled());
        QTest::keyClick(selector, Qt::Key_Home);
        QCOMPARE(tabs->count(), 1);
        QCOMPARE(fixture_->service->current()->formatVersion, 1);
    }
    void workspaceKeepsParallelismSeparate() {
        const QDir root(fixture_->temp.path());
        QJsonArray implementations;
        for (int technology : {0, 1, 2}) {
            const auto relative = QString("tech-%1.cpp").arg(technology);
            QVERIFY(writeBytes(root.filePath(relative), "// source\n"));
            implementations.append(QJsonObject{
                {"id", newId()}, {"technology", technology}, {"sourceFiles", QJsonArray{relative}}});
        }
        auto manifest = candidateManifest();
        manifest["formatVersion"] = 2;
        manifest["implementations"] = implementations;
        const auto path = root.filePath("experiment.json");
        QVERIFY(writeBytes(path, QJsonDocument(manifest).toJson()));
        QVERIFY2(fixture_->service->open(path, &fixture_->error), qPrintable(fixture_->error));

        ExperimentWindow ui(*fixture_);
        ui.window.show();
        ui.window.setPage(2);
        auto *workspace = ui.window.findChild<WorkspaceWidget *>();
        auto *selector = workspace->findChild<QComboBox *>("implementationSelector");
        auto *threads = workspace->findChild<QLineEdit *>("openMpThreads");
        auto *processes = workspace->findChild<QLineEdit *>("mpiProcesses");
        QCOMPARE(selector->currentIndex(), 0);
        QVERIFY(threads->isHidden() && processes->isHidden());
        QVERIFY(workspace->hasValidRunParameters());

        QTest::keyClick(selector, Qt::Key_Down);
        QCOMPARE(selector->currentIndex(), 1);
        QVERIFY(threads->isVisible() && processes->isHidden());
        threads->setText("0");
        QVERIFY(!workspace->hasValidRunParameters());
        threads->setText("8");
        QVERIFY(workspace->hasValidRunParameters());
        QCOMPARE(workspace->configuration().openMpThreads.value_or(0), 8);
        QVERIFY(!workspace->configuration().mpiProcesses);
        const auto openMp = workspace->configuration().toJson();
        QCOMPARE(openMp["openMpThreads"].toInt(), 8);
        QVERIFY(!openMp.contains("mpiProcesses"));

        QTest::keyClick(selector, Qt::Key_Down);
        QCOMPARE(selector->currentIndex(), 2);
        QVERIFY(threads->isHidden() && processes->isVisible());
        processes->setText("2.5");
        QVERIFY(!workspace->hasValidRunParameters());
        processes->setText("3");
        QVERIFY(workspace->hasValidRunParameters());
        QCOMPARE(workspace->configuration().mpiProcesses.value_or(0), 3);
        QVERIFY(!workspace->configuration().openMpThreads);
        const auto mpi = workspace->configuration().toJson();
        QCOMPARE(mpi["mpiProcesses"].toInt(), 3);
        QVERIFY(!mpi.contains("openMpThreads"));
        QTest::keyClick(selector, Qt::Key_Up);
        QCOMPARE(threads->text(), QString("8"));
        QTest::keyClick(selector, Qt::Key_Down);
        QCOMPARE(processes->text(), QString("3"));

        fixture_->service->closeCurrent();
        QVERIFY2(fixture_->service->open(path, &fixture_->error), qPrintable(fixture_->error));
        QCOMPARE(selector->currentIndex(), 0);
        QVERIFY(threads->isHidden() && processes->isHidden());
        QTest::keyClick(selector, Qt::Key_Down);
        QCOMPARE(threads->text(), QString("8"));
        QTest::keyClick(selector, Qt::Key_Down);
        QCOMPARE(processes->text(), QString("3"));
    }
    void sequentialBaseline_data() {
        QTest::addColumn<bool>("hasBaseline");
        QTest::newRow("sequential-is-not-first") << true;
        QTest::newRow("sequential-is-missing") << false;
    }
    void openMpRunsSelectedMatrixWithConfiguredThreads() {
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        QVERIFY2(compiler_.openMp.available, qPrintable(compiler_.openMp.diagnostic));
        const QDir root(fixture_->temp.path());
        QFile example(":/test-fixtures/openmp_matrix.cpp");
        QVERIFY(example.open(QIODevice::ReadOnly));
        QVERIFY(writeBytes(root.filePath("openmp.cpp"), example.readAll()));
        QVERIFY(writeBytes(root.filePath("main.cpp"), "#error wrong source in OpenMP build\n"));
        auto manifest = candidateManifest();
        manifest["formatVersion"] = 2;
        auto implementations = manifest["implementations"].toArray();
        const auto openMpId = newId();
        implementations.append(
            QJsonObject{{"id", openMpId}, {"technology", 1}, {"sourceFiles", QJsonArray{"openmp.cpp"}}});
        manifest["implementations"] = implementations;
        const auto path = root.filePath("experiment.json");
        QVERIFY(writeBytes(path, QJsonDocument(manifest).toJson()));
        QVERIFY2(fixture_->service->open(path, &fixture_->error), qPrintable(fixture_->error));

        ExperimentWindow ui(*fixture_);
        ui.execution.addBackend(std::make_unique<OpenMpBackend>());
        ui.settings.setValue("trustedCodeAccepted", true);
        ui.environment.check(compiler_.compilerPath);
        QTRY_VERIFY_WITH_TIMEOUT(!ui.environment.checking(), 60000);
        QVERIFY(ui.execution.canExecute(Technology::OpenMP, ui.environment.toolchain()));
        ui.window.show();
        ui.window.setPage(2);
        auto *selector = ui.window.findChild<QComboBox *>("implementationSelector");
        QTest::keyClick(selector, Qt::Key_Down);
        auto *run = ui.window.findChild<QPushButton *>("runButton");
        ui.window.findChild<QLineEdit *>("problemSize")->setText("3");
        ui.window.findChild<QLineEdit *>("openMpThreads")->setText("3");
        QVERIFY(run->isEnabled());
        QSignalSpy done(&ui.execution, &ExecutionService::finished);
        QTest::mouseClick(run, Qt::LeftButton);
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 60000);
        const auto result = qvariant_cast<RunResult>(done.first().first());
        QCOMPARE(result.status, ExecutionState::Completed);
        QCOMPARE(result.technology, Technology::OpenMP);
        QCOMPARE(result.implementationId, openMpId);
        QCOMPARE(result.configuration.openMpThreads.value_or(0), 3);
        QVERIFY(result.compilerFlags.contains("-fopenmp"));
        auto output = result.standardOutput;
        output.replace("\r\n", "\n");
        QVERIFY2(output.contains("threads=3\n"), qPrintable(result.standardOutput));
        QVERIFY(result.standardOutput.contains("verification=OK"));
        const auto history = ui.history.list(result.experimentId);
        QCOMPARE(history.size(), 1);
        QCOMPARE(history.first().technology, Technology::OpenMP);
        QCOMPARE(history.first().configuration.openMpThreads.value_or(0), 3);
        QCOMPARE(history.first().snapshot.toolVersions.value("openMp").toString(), compiler_.openMp.version);
        QVERIFY(!history.first().configuration.mpiProcesses);

        auto withoutOpenMp = ui.environment.toolchain();
        withoutOpenMp.openMp.available = false;
        QVERIFY(ui.execution.canExecute(Technology::Sequential, withoutOpenMp));
        QVERIFY(!ui.execution.canExecute(Technology::OpenMP, withoutOpenMp));
        QVERIFY(!ui.execution.start(*fixture_->service->current(), result.configuration, withoutOpenMp,
                                    &fixture_->error, openMpId));
        QVERIFY(fixture_->error.contains("OpenMP"));
        QCOMPARE(ui.history.count(), 1);
    }
    void openMpFailureAndStop_data() {
        QTest::addColumn<bool>("cancel");
        QTest::newRow("nonzero-exit") << false;
        QTest::newRow("controlled-stop") << true;
    }
    void openMpFailureAndStop() {
        QFETCH(bool, cancel);
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        QVERIFY2(compiler_.openMp.available, qPrintable(compiler_.openMp.diagnostic));
        const QDir root(fixture_->temp.path());
        QFile example(":/test-fixtures/openmp_matrix.cpp");
        QVERIFY(example.open(QIODevice::ReadOnly));
        QVERIFY(writeBytes(root.filePath("main.cpp"), example.readAll()));
        auto manifest = candidateManifest();
        manifest["formatVersion"] = 2;
        auto implementation = manifest["implementations"].toArray().first().toObject();
        implementation["technology"] = 1;
        manifest["implementations"] = QJsonArray{implementation};
        const auto path = root.filePath("experiment.json");
        QVERIFY(writeBytes(path, QJsonDocument(manifest).toJson()));
        QVERIFY2(fixture_->service->open(path, &fixture_->error), qPrintable(fixture_->error));

        ExperimentWindow ui(*fixture_);
        ui.execution.addBackend(std::make_unique<OpenMpBackend>());
        ui.window.show();
        ui.window.setPage(2);
        auto *stop = ui.window.findChild<QPushButton *>("stopButton");
        QString liveOutput;
        bool cancellationPosted = false;
        connect(&ui.execution, &ExecutionService::output, &ui.window, [&](const QString &text, int channel) {
            if (channel != 0)
                return;
            liveOutput += text;
            if (cancel && !cancellationPosted && liveOutput.contains("verification=OK")) {
                cancellationPosted = true;
                QTimer::singleShot(0, stop, &QPushButton::click);
            }
        });
        RunConfiguration configuration;
        configuration.openMpThreads = 2;
        configuration.arguments.append(cancel ? "wait" : "fail");
        QSignalSpy done(&ui.execution, &ExecutionService::finished);
        QVERIFY(
            ui.execution.start(*fixture_->service->current(), configuration, compiler_, &fixture_->error));
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 40000);
        const auto result = qvariant_cast<RunResult>(done.first().first());
        QCOMPARE(result.technology, Technology::OpenMP);
        QCOMPARE(result.status, cancel ? ExecutionState::Cancelled : ExecutionState::Failed);
        QVERIFY(liveOutput.contains("threads=2"));
        QVERIFY(result.standardOutput.contains("verification=OK"));
        QCOMPARE(result.samples.size(), 1);
        QVERIFY(!result.samples.first().executionTimeMs);
        QVERIFY(result.samples.first().processElapsedMs.value_or(0) > 0);
        if (cancel) {
            QVERIFY(cancellationPosted);
            QVERIFY(!stop->isEnabled());
        } else {
            QCOMPARE(result.exitCode, 17);
            QVERIFY(result.standardError.contains("Controlled OpenMP failure"));
        }
        const auto records = ui.history.list(result.experimentId);
        QCOMPARE(records.size(), 1);
        QCOMPARE(records.first().status, result.status);
        QCOMPARE(records.first().configuration.openMpThreads.value_or(0), 2);
        QVERIFY(!records.first().representativeTimeMs);
    }
    void mpiExecutesSelectedImplementation_data() {
        QTest::addColumn<bool>("missingLauncher");
        QTest::newRow("two-ranks") << false;
        QTest::newRow("launcher-disappeared") << true;
    }
    void mpiExecutesSelectedImplementation() {
        QFETCH(bool, missingLauncher);
        if (!compiler_.available || !compiler_.mpi.available || !compiler_.hasMpiBuildTools())
            QSKIP("MPI runtime or build tools unavailable");
        const QDir root(fixture_->temp.path());
        QFile example(":/test-fixtures/mpi_matrix.cpp");
        QVERIFY(example.open(QIODevice::ReadOnly));
        QVERIFY(writeBytes(root.filePath("mpi.cpp"), example.readAll()));
        QVERIFY(writeBytes(root.filePath("main.cpp"), "#error wrong source in MPI build\n"));
        auto manifest = candidateManifest();
        manifest["formatVersion"] = 2;
        auto implementations = manifest["implementations"].toArray();
        const auto mpiId = newId();
        implementations.append(
            QJsonObject{{"id", mpiId}, {"technology", 2}, {"sourceFiles", QJsonArray{"mpi.cpp"}}});
        manifest["implementations"] = implementations;
        const auto path = root.filePath("experiment.json");
        QVERIFY(writeBytes(path, QJsonDocument(manifest).toJson()));
        QVERIFY2(fixture_->service->open(path, &fixture_->error), qPrintable(fixture_->error));

        ExperimentWindow ui(*fixture_);
        ui.execution.addBackend(std::make_unique<MpiBackend>());
        ui.settings.setValue("trustedCodeAccepted", true);
        ui.environment.check(compiler_.compilerPath);
        QTRY_VERIFY_WITH_TIMEOUT(!ui.environment.checking(), 60000);
        const auto toolchain = ui.environment.toolchain();
        QVERIFY(ui.execution.canExecute(Technology::MPI, toolchain));
        ui.window.show();
        ui.window.setPage(2);
        auto *selector = ui.window.findChild<QComboBox *>("implementationSelector");
        QTest::keyClick(selector, Qt::Key_Down);
        QTest::keyClick(selector, Qt::Key_Down);
        QCOMPARE(selector->currentIndex(), int(Technology::MPI));
        ui.window.findChild<QLineEdit *>("mpiProcesses")->setText("2");
        auto *run = ui.window.findChild<QPushButton *>("runButton");
        auto *tabs = ui.window.findChild<QTabWidget *>("consoleTabs");
        QVERIFY(run->isEnabled());
        QSignalSpy done(&ui.execution, &ExecutionService::finished);
        if (missingLauncher) {
            auto invalid = toolchain;
            invalid.mpi.path = root.filePath("missing-mpiexec");
            auto *workspace = ui.window.findChild<WorkspaceWidget *>();
            QVERIFY(ui.execution.start(*fixture_->service->current(), workspace->configuration(), invalid,
                                       &fixture_->error, mpiId));
        } else {
            QTest::mouseClick(run, Qt::LeftButton);
        }
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 60000);
        const auto result = qvariant_cast<RunResult>(done.first().first());
        QCOMPARE(result.technology, Technology::MPI);
        QCOMPARE(result.implementationId, mpiId);
        QCOMPARE(result.configuration.mpiProcesses.value_or(0), 2);
        QVERIFY(result.buildOutput.contains(QStringLiteral("Код завершения компиляции: 0\n")));
        if (missingLauncher) {
            QCOMPARE(result.status, ExecutionState::Failed);
            QCOMPARE(result.exitCode, -1);
            QVERIFY(result.standardError.contains(QStringLiteral("Не удалось запустить MPI Runtime.")));
            QCOMPARE(tabs->currentIndex(), 1);
        } else {
            QVERIFY2(result.status == ExecutionState::Completed, qPrintable(result.standardError));
            auto output = result.standardOutput;
            output.replace("\r\n", "\n");
            QVERIFY2(output.contains("ranks=2\n"), qPrintable(output));
            QVERIFY(output.contains("verification=OK"));
            QCOMPARE(result.exitCode, 0);
            const auto console = qobject_cast<QPlainTextEdit *>(tabs->widget(0))->toPlainText();
            QVERIFY(console.contains(QStringLiteral("Средство запуска MPI")));
            QVERIFY(console.contains(toolchain.mpi.path));
        }
        const auto history = ui.history.list(result.experimentId);
        QCOMPARE(history.size(), 1);
        QCOMPARE(history.first().technology, Technology::MPI);
        QCOMPARE(history.first().configuration.mpiProcesses.value_or(0), 2);
        QCOMPARE(history.first().snapshot.toolVersions.value("mpiRuntime").toString(), toolchain.mpi.version);
        QVERIFY(!history.first().configuration.openMpThreads);
    }
    void stopEndsBothMpiRanks() {
        if (!compiler_.available || !compiler_.mpi.available || !compiler_.hasMpiBuildTools())
            QSKIP("MPI runtime or build tools unavailable");
        const QDir root(fixture_->temp.path());
        QFile example(":/test-fixtures/mpi_matrix.cpp");
        QVERIFY(example.open(QIODevice::ReadOnly));
        QVERIFY(writeBytes(root.filePath("main.cpp"), example.readAll()));
        auto manifest = candidateManifest();
        manifest["formatVersion"] = 2;
        auto implementation = manifest["implementations"].toArray().first().toObject();
        implementation["technology"] = 2;
        manifest["implementations"] = QJsonArray{implementation};
        const auto path = root.filePath("experiment.json");
        QVERIFY(writeBytes(path, QJsonDocument(manifest).toJson()));
        QVERIFY2(fixture_->service->open(path, &fixture_->error), qPrintable(fixture_->error));

        ExperimentWindow ui(*fixture_);
        ui.execution.addBackend(std::make_unique<MpiBackend>());
        ui.window.show();
        ui.window.setPage(2);
        auto *stop = ui.window.findChild<QPushButton *>("stopButton");
        RunConfiguration configuration;
        configuration.mpiProcesses = 2;
        configuration.timeoutMs = 20000;
        configuration.arguments.append("verify-stop");
        QSignalSpy done(&ui.execution, &ExecutionService::finished);
        QVERIFY(
            ui.execution.start(*fixture_->service->current(), configuration, compiler_, &fixture_->error));
        const QDir runs(root.filePath("runs"));
        const auto folders = runs.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        QCOMPARE(folders.size(), 1);
        const QDir snapshot(runs.filePath(folders.first() + "/source"));
        const auto checkRanks = snapshot.filePath("check-ranks.flag");
        const auto releaseRanks = qScopeGuard([&] { writeBytes(checkRanks, "exit"); });
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(snapshot.filePath("rank-0-ready")), 14000);
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(snapshot.filePath("rank-1-ready")), 5000);
        QVERIFY(stop->isEnabled());
        QTest::mouseClick(stop, Qt::LeftButton);
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 15000);
        const auto result = qvariant_cast<RunResult>(done.first().first());
        QCOMPARE(result.status, ExecutionState::Cancelled);
        QCOMPARE(result.samples.size(), 1);
        QVERIFY(result.samples.first().processElapsedMs.value_or(0) > 0);
        QVERIFY(!result.representativeTimeMs);
        const auto records = ui.history.list(result.experimentId);
        QCOMPARE(records.size(), 1);
        QCOMPARE(records.first().snapshot.id, result.snapshot.id);
        QCOMPARE(records.first().snapshot.toolVersions.value("mpiRuntime").toString(), compiler_.mpi.version);
        QCOMPARE(records.first().configuration.mpiProcesses.value_or(0), 2);
        QCOMPARE(records.first().status, ExecutionState::Cancelled);
        QVERIFY(writeBytes(checkRanks, "exit"));
        QTest::qWait(500);
        QVERIFY(!QFileInfo::exists(snapshot.filePath("rank-0-survived")));
        QVERIFY(!QFileInfo::exists(snapshot.filePath("rank-1-survived")));
    }
    void sequentialBaseline() {
        QFETCH(bool, hasBaseline);
        if (!compiler_.available)
            QSKIP("GCC unavailable");
        const QDir root(fixture_->temp.path());
        QVERIFY(writeBytes(root.filePath("omp.cpp"), "#error OpenMP source must not be compiled\n"));
        auto manifest = candidateManifest();
        manifest["formatVersion"] = 2;
        const auto baselineId = newId();
        QJsonArray implementations{
            QJsonObject{{"id", newId()}, {"technology", 1}, {"sourceFiles", QJsonArray{"omp.cpp"}}}};
        if (hasBaseline) {
            QFile example(":/examples/matrix_multiplication/sequential.cpp");
            QVERIFY(example.open(QIODevice::ReadOnly));
            QVERIFY(writeBytes(root.filePath("main.cpp"), example.readAll()));
            implementations.append(
                QJsonObject{{"id", baselineId}, {"technology", 0}, {"sourceFiles", QJsonArray{"main.cpp"}}});
        }
        manifest["implementations"] = implementations;
        const auto path = root.filePath("experiment.json");
        QVERIFY(writeBytes(path, QJsonDocument(manifest).toJson()));
        QVERIFY2(fixture_->service->open(path, &fixture_->error), qPrintable(fixture_->error));

        ExperimentWindow ui(*fixture_);
        ui.settings.setValue("trustedCodeAccepted", true);
        ui.environment.check(compiler_.compilerPath);
        QTRY_VERIFY_WITH_TIMEOUT(!ui.environment.checking(), 30000);
        QVERIFY(ui.environment.toolchain().available);
        ui.window.show();
        ui.window.setPage(2);
        auto *selector = ui.window.findChild<QComboBox *>("implementationSelector");
        auto *run = ui.window.findChild<QPushButton *>("runButton");
        auto *profile = ui.window.findChild<QLabel *>("runTechnology");
        QCOMPARE(selector->currentIndex(), int(Technology::OpenMP));
        QCOMPARE(profile->text(), technologyName(Technology::OpenMP));
        QVERIFY(!run->isEnabled());
        QTest::keyClick(selector, Qt::Key_Home);
        QCOMPARE(selector->currentIndex(), int(Technology::Sequential));
        QCOMPARE(profile->text(), technologyName(Technology::Sequential));
        QCOMPARE(run->isEnabled(), hasBaseline);
        if (!hasBaseline) {
            auto *tree = ui.window.findChild<QTreeWidget *>("fileTree");
            QCOMPARE(tree->topLevelItem(0)->child(0)->text(0), technologyName(Technology::OpenMP));
            QCOMPARE(ui.window.findChild<QTabWidget *>("editorTabs")->count(), 0);
            QCOMPARE(ui.history.count(), 0);
            return;
        }
        QSignalSpy done(&ui.execution, &ExecutionService::finished);
        QTest::mouseClick(run, Qt::LeftButton);
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 60000);
        const auto result = qvariant_cast<RunResult>(done.first().first());
        QCOMPARE(result.status, ExecutionState::Completed);
        QCOMPARE(result.technology, Technology::Sequential);
        QCOMPARE(result.implementationId, baselineId);
        QVERIFY(result.standardOutput.contains("verification=OK"));
        QVERIFY(QFileInfo::exists(QDir(result.sourceDirectory).filePath("main.cpp")));
        QVERIFY(!QFileInfo::exists(QDir(result.sourceDirectory).filePath("omp.cpp")));
        const auto saved = ui.history.list(result.experimentId);
        QCOMPARE(saved.size(), 1);
        QCOMPARE(saved.first().technology, Technology::Sequential);
        QCOMPARE(saved.first().implementationId, baselineId);
        QCOMPARE(saved.first().compilerFlags, QStringList({"-std=c++20", "-O2", "-Wall", "-Wextra"}));
    }
    void invalidWorkspaceRunParameters_data() {
        QTest::addColumn<bool>("isSize");
        QTest::addColumn<QString>("invalidText");
        QTest::newRow("empty-size") << true << QString("");
        QTest::newRow("fractional-size") << true << QString("1.5");
        QTest::newRow("size-over-limit") << true << QString::number(RunConfiguration::maxSize + 1);
        QTest::newRow("negative-repeats") << false << QString("-3");
        QTest::newRow("zero-repeats") << false << QString("0");
        QTest::newRow("repeats-over-limit") << false << QString::number(RunConfiguration::maxRepetitions + 1);
    }
    void invalidWorkspaceRunParameters() {
        QFETCH(bool, isSize);
        QFETCH(QString, invalidText);
        QVERIFY(fixture_->create());
        ExperimentWindow ui(*fixture_);
        ui.window.show();
        ui.window.setPage(2);
        auto *workspace = ui.window.findChild<WorkspaceWidget *>();
        workspace->setExecutionState(ExecutionState::Idle, true);
        auto *input = workspace->findChild<QLineEdit *>(isSize ? "problemSize" : "repetitionCount");
        auto *run = workspace->findChild<QPushButton *>("runButton");
        auto *selector = workspace->findChild<QComboBox *>("implementationSelector");
        const auto errors = workspace->findChildren<QLabel *>("errorLabel");
        QCOMPARE(errors.size(), 5);
        auto *error = errors.at(isSize ? 0 : 1);
        QVERIFY(run->isEnabled());
        QVERIFY(error->isHidden());

        input->setText(invalidText);
        QVERIFY(error->isVisible());
        QVERIFY(!run->isEnabled());
        QVERIFY(!workspace->hasValidRunParameters());
        QSignalSpy started(workspace, &WorkspaceWidget::runRequested);
        QTest::mouseClick(run, Qt::LeftButton);
        QCOMPARE(started.size(), 0);
        QCOMPARE(input->text(), invalidText);
        QTest::keyClick(selector, Qt::Key_Down);
        QTest::keyClick(selector, Qt::Key_Home);
        workspace->setExecutionState(ExecutionState::Idle, true);
        QCOMPARE(input->text(), invalidText);
        QVERIFY(!run->isEnabled());

        input->setText(
            QString::number(isSize ? RunConfiguration::maxSize : RunConfiguration::maxRepetitions));
        QVERIFY(run->isEnabled());
        QVERIFY(error->isHidden());
        input->setText("1");
        QVERIFY(run->isEnabled());
        QVERIFY(workspace->hasValidRunParameters());
    }
    void rejectInvalidV2Implementation_data() {
        QTest::addColumn<QString>("problem");
        for (const auto *problem :
             {"name", "id", "duplicate-path", "missing-file", "native-cuda-without-cu", "unknown-technology"})
            QTest::newRow(problem) << QString::fromLatin1(problem);
    }
    void rejectInvalidV2Implementation() {
        QFETCH(QString, problem);
        QVERIFY(fixture_->create());
        const auto original = fixture_->service->current()->id;
        const auto before = catalogChanges(*fixture_);
        const QDir root(fixture_->temp.path());
        QVERIFY(writeBytes(root.filePath("main.cpp"), "// first\n"));
        QVERIFY(writeBytes(root.filePath("omp.cpp"), "// second\n"));
        auto manifest = candidateManifest();
        manifest["formatVersion"] = 2;
        auto implementations = manifest["implementations"].toArray();
        const auto first = implementations.first().toObject();
        QJsonObject second{{"id", newId()}, {"technology", 1}, {"sourceFiles", QJsonArray{"omp.cpp"}}};
        if (problem == "name")
            second["name"] = 0;
        else if (problem == "id")
            second["id"] = first.value("id").toString().toUpper();
        else if (problem == "duplicate-path")
            second["sourceFiles"] = QJsonArray{"./main.cpp"};
        else if (problem == "missing-file")
            second["sourceFiles"] = QJsonArray{"missing.cpp"};
        else if (problem == "native-cuda-without-cu")
            second["technology"] = static_cast<int>(Technology::CudaNative);
        else
            second["technology"] = static_cast<int>(Technology::CudaNative) + 1;
        implementations.append(second);
        manifest["implementations"] = implementations;
        const auto path = root.filePath("experiment.json");
        QVERIFY(writeBytes(path, QJsonDocument(manifest).toJson()));
        QVERIFY(!fixture_->service->open(path, &fixture_->error));
        QVERIFY(!fixture_->error.isEmpty());
        QCOMPARE(fixture_->service->current()->id, original);
        QCOMPARE(catalogChanges(*fixture_), before);
    }
    void workspaceNavigationKeepsExperiment() {
        const QString sameName = QStringLiteral("Матрицы");
        QVERIFY(fixture_->create());
        QVERIFY(fixture_->code("int main() { return 9; }\n"));
        const Experiment existing = *fixture_->service->current();
        const QString existingPath = QDir(existing.directory).filePath("experiment.json");
        ExperimentService session(fixture_->experiments);
        EnvironmentService environment;
        ExecutionService execution(fixture_->runs, fixture_->temp.filePath("runs"),
                                   std::make_unique<SequentialBackend>());
        RunHistoryService history(fixture_->runs);
        SystemInfoService system;
        QSettings settings(fixture_->temp.filePath("settings.ini"), QSettings::IniFormat);
        settings.setValue("experimentsDirectory", fixture_->temp.path());
        MainWindow window(session, environment, execution, history, system, settings);
        window.show();
        auto *nav = window.findChild<QListWidget *>("navigation");
        auto *workspace = window.findChild<WorkspaceWidget *>();
        auto *empty = workspace->findChild<QWidget *>("emptyWorkspace");
        auto *editors = workspace->findChild<QTabWidget *>("editorTabs");
        auto *files = workspace->findChild<QTreeWidget *>("fileTree");
        auto *selector = window.findChild<QComboBox *>("experimentSelector");
        auto goTo = [&](int index) {
            QTest::mouseClick(nav->viewport(), Qt::LeftButton, Qt::NoModifier,
                              nav->visualItemRect(nav->item(index)).center());
        };
        goTo(2);
        QVERIFY(empty->isVisible());
        QCOMPARE(selector->currentIndex(), -1);
        QCOMPARE(selector->count(), 1);
        QCOMPARE(editors->count(), 0);
        QVERIFY(!workspace->findChild<QPushButton *>("runButton")->isEnabled());
        auto *create = empty->findChild<QPushButton *>("primaryButton");
        QVERIFY(create && create->isVisible());

        QTimer modal;
        modal.setInterval(5);
        connect(&modal, &QTimer::timeout, &window, [&] {
            auto *dialog = qobject_cast<ExperimentDialog *>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            modal.stop();
            dialog->findChild<QLineEdit *>("experimentName")->setText(sameName);
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
        });
        modal.start();
        QTest::mouseClick(create, Qt::LeftButton);
        modal.stop();
        QVERIFY(session.current());
        const QString createdId = session.current()->id;
        QVERIFY(createdId != existing.id);
        QCOMPARE(selector->currentData().toString(), createdId);
        QCOMPARE(nav->currentRow(), 2);
        QVERIFY(!empty->isVisible());
        QCOMPARE(files->topLevelItemCount(), 1);
        QVERIFY(explorerItem(files, "src/sequential/main.cpp"));
        auto *editor = qobject_cast<CodeEditor *>(editors->currentWidget());
        QVERIFY(editor);
        editor->appendPlainText("// temporary draft");
        auto *size = workspace->findChild<QLineEdit *>("problemSize");
        auto *arguments = workspace->findChild<QLineEdit *>("runArguments");
        size->setText("17");
        arguments->setText("\"two words\"");
        goTo(1);
        goTo(2);
        QCOMPARE(session.current()->id, createdId);
        QCOMPARE(editors->currentWidget(), editor);
        QVERIFY(workspace->hasChanges());

        QTimer answer;
        answer.setInterval(5);
        auto choice = QMessageBox::Cancel;
        connect(&answer, &QTimer::timeout, &window, [&] {
            auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            answer.stop();
            dialog->button(choice)->click();
        });
        auto *list = window.findChild<QTableWidget *>("experimentList");
        const auto openExisting = [&] {
            goTo(1);
            for (int row = 0; row < list->rowCount(); ++row) {
                auto *item = list->item(row, 0);
                if (item->data(Qt::UserRole).toString() == existingPath) {
                    const QPoint position = list->visualItemRect(item).center();
                    QTest::mouseClick(list->viewport(), Qt::LeftButton, Qt::NoModifier, position);
                    QTest::mouseDClick(list->viewport(), Qt::LeftButton, Qt::NoModifier, position);
                    return;
                }
            }
        };
        answer.start();
        openExisting();
        QVERIFY(!answer.isActive());
        QCOMPARE(session.current()->id, createdId);
        QCOMPARE(selector->currentData().toString(), createdId);
        QVERIFY(workspace->hasChanges());

        choice = QMessageBox::Save;
        answer.start();
        openExisting();
        QVERIFY(!answer.isActive());
        QCOMPARE(session.current()->id, existing.id);
        QCOMPARE(selector->currentData().toString(), existing.id);
        QCOMPARE(nav->currentRow(), 2);
        QCOMPARE(size->text(), QString::number(RunConfiguration{}.size));
        QVERIFY(arguments->text().isEmpty());
        QCOMPARE(qobject_cast<CodeEditor *>(editors->currentWidget())->toPlainText(),
                 QString("int main() { return 9; }\n"));

        const int index = selector->findData(createdId);
        QVERIFY(index >= 0);
        QTest::keyClick(selector, index < selector->currentIndex() ? Qt::Key_Up : Qt::Key_Down);
        QCOMPARE(session.current()->id, createdId);
        QCOMPARE(size->text(), QString("17"));
        QCOMPARE(arguments->text(), QString("\"two words\""));
        QVERIFY(qobject_cast<CodeEditor *>(editors->currentWidget())
                    ->toPlainText()
                    .endsWith("// temporary draft"));
    }
    void completeUiFlow() {
        if (!compiler_.available) {
            QSKIP("GCC unavailable");
        }
        EnvironmentService environment;
        environment.check(compiler_.compilerPath);
        QTRY_VERIFY_WITH_TIMEOUT(!environment.checking(), 30000);
        QVERIFY(environment.toolchain().available);
        ExecutionService execution(fixture_->runs, fixture_->temp.filePath("runs"),
                                   std::make_unique<SequentialBackend>());
        RunHistoryService history(fixture_->runs);
        SystemInfoService system;
        QSettings settings(fixture_->temp.filePath("settings.ini"), QSettings::IniFormat);
        settings.setValue("trustedCodeAccepted", true);
        MainWindow window(*fixture_->service, environment, execution, history, system, settings);
        window.show();
        QVERIFY(fixture_->create());
        window.setPage(2);
        window.findChild<QLineEdit *>("problemSize")->setText("7");
        window.findChild<QLineEdit *>("repetitionCount")->setText("3");
        auto *runButton = window.findChild<QPushButton *>("runButton");
        QVERIFY(runButton);
        QVERIFY(runButton->isEnabled());
        QSignalSpy done(&execution, &ExecutionService::finished);
        QTest::mouseClick(runButton, Qt::LeftButton);
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 60000);
        const auto result = qvariant_cast<RunResult>(done[0][0]);
        QCOMPARE(result.status, ExecutionState::Completed);
        QVERIFY(result.standardOutput.contains("verification=OK"));
        QCOMPARE(result.configuration.size, 7);
        QCOMPARE(result.configuration.repetitions, 3);
        QCOMPARE(result.samples.size(), 3);
        QCOMPARE(history.count(), 1);
        const auto record = history.list().first();
        QCOMPARE(record.configuration.size, 7);
        QCOMPARE(record.configuration.repetitions, 3);
        if (qEnvironmentVariableIsSet("PARALLELLAB_QA_DIR")) {
            const QString root = qEnvironmentVariable("PARALLELLAB_QA_DIR");
            QTest::qWait(100);
            QVERIFY(window.grab().save(QDir(root).filePath("workspace-run.png")));
            window.setPage(3);
            QTest::qWait(100);
            auto *details = window.findChild<QPlainTextEdit *>("resultDetails");
            QVERIFY(details);
            QVERIFY(details->toPlainText().contains("verification=OK"));
            QVERIFY(window.grab().save(QDir(root).filePath("results-run.png")));
            window.resize(1120, 720);
            window.setPage(2);
            QTest::qWait(100);
            QVERIFY(window.grab().save(QDir(root).filePath("workspace-small.png")));
        }
        auto *workspace = window.findChild<WorkspaceWidget *>();
        auto *console = workspace->findChild<QTabWidget *>("consoleTabs");
        QVERIFY(
            qobject_cast<QPlainTextEdit *>(console->widget(0))->toPlainText().contains("verification=OK"));
        QVERIFY(fixture_->service->create(QStringLiteral("Второй эксперимент"), "", fixture_->temp.path(),
                                          &fixture_->error));
        QCOMPARE(workspace->executionState(), ExecutionState::Idle);
        for (int i = 0; i < console->count(); ++i)
            QVERIFY(qobject_cast<QPlainTextEdit *>(console->widget(i))->toPlainText().isEmpty());
        QCOMPARE(history.count(), 1);
        QCOMPARE(history.list().first().experimentId, result.experimentId);
    }
    void dismissExperimentFileDialog_data() {
        QTest::addColumn<QString>("dismissal");
        QTest::addColumn<bool>("hasExperiment");
        QTest::newRow("cancel-button") << QString("button") << true;
        QTest::newRow("window-close") << QString("close") << true;
        QTest::newRow("escape") << QString("escape") << true;
        QTest::newRow("empty-workspace") << QString("button") << false;
    }
    void dismissExperimentFileDialog() {
        QFETCH(QString, dismissal);
        QFETCH(bool, hasExperiment);
        if (hasExperiment)
            QVERIFY(fixture_->create());
        const QString id = hasExperiment ? fixture_->service->current()->id : QString{};
        ExperimentWindow ui(*fixture_);
        auto &window = ui.window;
        window.show();
        const int page = hasExperiment ? 1 : 2;
        window.setPage(page);
        auto *workspace = window.findChild<WorkspaceWidget *>();
        auto *tabs = workspace->findChild<QTabWidget *>("editorTabs");
        auto *editor = qobject_cast<CodeEditor *>(tabs->currentWidget());
        QCOMPARE(editor != nullptr, hasExperiment);
        if (editor)
            editor->appendPlainText("// unsaved changes");
        const QString draft = editor ? editor->toPlainText() : QString{};
        auto *size = workspace->findChild<QLineEdit *>("problemSize");
        auto *arguments = workspace->findChild<QLineEdit *>("runArguments");
        size->setText("57");
        arguments->setText("argument");
        workspace->appendOutput("Current console\n", 0);
        auto *console =
            qobject_cast<QPlainTextEdit *>(workspace->findChild<QTabWidget *>("consoleTabs")->widget(0));
        const auto beforeChanges = catalogChanges(*fixture_);
        QVERIFY(beforeChanges >= 0);
        QSignalSpy changed(fixture_->service.get(), &ExperimentService::changed);
        auto *open = window.findChild<QPushButton *>(hasExperiment ? "browseExperimentButton"
                                                                   : "openFromEmptyWorkspaceButton");
        QVERIFY(open && open->isVisible());
        const auto observed = exerciseFileDialog(open, [&](QFileDialog &chooser) {
            if (dismissal == "close") {
                chooser.close();
            } else if (dismissal == "escape") {
                QTest::keyClick(&chooser, Qt::Key_Escape);
            } else {
                chooser.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Cancel)->click();
            }
        });
        QVERIFY(observed.fileDialogSeen && observed.selectExistingFile && !observed.timedOut);
        QVERIFY(observed.messages.isEmpty());
        QCOMPARE(changed.size(), 0);
        QCOMPARE(fixture_->service->current().has_value(), hasExperiment);
        QCOMPARE(window.findChild<QListWidget *>("navigation")->currentRow(), page);
        QCOMPARE(window.findChild<QComboBox *>("experimentSelector")->currentData().toString(), id);
        QCOMPARE(tabs->currentWidget(), editor);
        if (editor) {
            QCOMPARE(fixture_->service->current()->id, id);
            QCOMPARE(editor->toPlainText(), draft);
            QVERIFY(workspace->hasChanges());
            QVERIFY(!fixture_->service->readSource("src/sequential/main.cpp", &fixture_->error)
                         .contains("// unsaved changes"));
        } else {
            QVERIFY(workspace->findChild<QWidget *>("emptyWorkspace")->isVisible());
        }
        QCOMPARE(size->text(), QString("57"));
        QCOMPARE(arguments->text(), QString("argument"));
        QCOMPARE(console->toPlainText(), QString("Current console\n"));
        QCOMPARE(catalogChanges(*fixture_), beforeChanges);
    }
    void selectExperimentFile_data() {
        QTest::addColumn<QString>("scenario");
        QTest::newRow("open-empty-workspace") << QString("empty");
        QTest::newRow("switch-open-experiment") << QString("switch");
        QTest::newRow("save-before-switch") << QString("save");
        QTest::newRow("cancel-dirty-switch") << QString("cancel");
        QTest::newRow("damaged-json") << QString("broken");
        QTest::newRow("unsupported-version") << QString("version");
        QTest::newRow("manifest-disappears-after-selection") << QString("removed");
        QTest::newRow("unreadable-source") << QString("source");
    }
    void selectExperimentFile() {
        QFETCH(QString, scenario);
        const bool hasExperiment = scenario != "empty";
        const bool shouldOpen = !hasExperiment || scenario == "switch" || scenario == "save";
        const bool dirty = hasExperiment && scenario != "switch";
        if (hasExperiment)
            QVERIFY(fixture_->create());
        const Experiment previous = fixture_->service->current().value_or(Experiment{});

        const QString directory = fixture_->temp.filePath(QStringLiteral("папка эксперимента"));
        QVERIFY(QDir().mkpath(directory));
        const QString path = QDir(directory).filePath("experiment.json");
        const QByteArray source = "int main() { return 17; }\n";
        if (scenario != "source")
            QVERIFY(writeBytes(QDir(directory).filePath("main.cpp"), source));
        auto manifest = candidateManifest();
        if (scenario == "version")
            manifest["formatVersion"] = 3;
        QVERIFY(writeBytes(path,
                           scenario == "broken" ? QByteArray("{broken") : QJsonDocument(manifest).toJson()));

        int pickCount = 0;
        bool removed = false;
        ExperimentWindow ui(*fixture_, [&](QWidget *, const QString &) {
            ++pickCount;
            if (scenario == "removed")
                removed = QFile::remove(path);
            return path;
        });
        auto &window = ui.window;
        window.show();
        window.setPage(hasExperiment ? 1 : 2);
        auto *workspace = window.findChild<WorkspaceWidget *>();
        auto *tabs = workspace->findChild<QTabWidget *>("editorTabs");
        auto *editor = qobject_cast<CodeEditor *>(tabs->currentWidget());
        QCOMPARE(editor != nullptr, hasExperiment);
        const QString original = editor ? editor->toPlainText() : QString{};
        if (dirty)
            editor->appendPlainText("// keep my draft");
        const QString draft = editor ? editor->toPlainText() : QString{};
        auto *size = workspace->findChild<QLineEdit *>("problemSize");
        size->setText("51");
        workspace->appendOutput("Current console\n", 0);
        auto *console =
            qobject_cast<QPlainTextEdit *>(workspace->findChild<QTabWidget *>("consoleTabs")->widget(0));
        const auto beforeChanges = catalogChanges(*fixture_);
        QVERIFY(beforeChanges >= 0);
        QSignalSpy changed(fixture_->service.get(), &ExperimentService::changed);
        auto *open = window.findChild<QPushButton *>(hasExperiment ? "browseExperimentButton"
                                                                   : "openFromEmptyWorkspaceButton");
        QVERIFY(open && open->isVisible());
        const auto observed =
            exerciseFileDialog(open, {}, scenario == "save" ? QMessageBox::Save : QMessageBox::Cancel);
        QCOMPARE(pickCount, 1);
        QVERIFY(!observed.fileDialogSeen && !observed.timedOut);
        if (scenario == "removed")
            QVERIFY(removed);
        QCOMPARE(observed.messages.size(), scenario == "empty" || scenario == "switch" ? 0 : 1);
        const QString message = observed.messages.value(0);
        if (scenario == "broken")
            QVERIFY(message.contains(QStringLiteral("Некорректный JSON")));
        if (scenario == "version")
            QVERIFY(message.contains(QStringLiteral("Версия формата 3")));
        if (scenario == "removed")
            QVERIFY(message.contains(QStringLiteral("не найден")));
        if (scenario == "source")
            QVERIFY(message.contains("main.cpp"));
        if (scenario == "cancel" || scenario == "save")
            QVERIFY(message.contains(QStringLiteral("Сохранить исходные файлы")));

        QVERIFY(fixture_->service->current());
        auto *selector = window.findChild<QComboBox *>("experimentSelector");
        auto *navigation = window.findChild<QListWidget *>("navigation");
        if (shouldOpen) {
            const auto id = manifest.value("id").toString();
            QCOMPARE(changed.size(), 1);
            QCOMPARE(fixture_->service->current()->id, id);
            QCOMPARE(selector->currentData().toString(), id);
            QCOMPARE(navigation->currentRow(), 2);
            QVERIFY(!workspace->findChild<QWidget *>("emptyWorkspace")->isVisible());
            auto *openedEditor = qobject_cast<CodeEditor *>(tabs->currentWidget());
            QVERIFY(openedEditor);
            QCOMPARE(openedEditor->toPlainText(), QString::fromUtf8(source));
            QVERIFY(!workspace->hasChanges());
            QCOMPARE(catalogChanges(*fixture_) > beforeChanges, true);
            if (scenario == "save") {
                QFile saved(QDir(previous.directory).filePath("src/sequential/main.cpp"));
                QVERIFY(saved.open(QIODevice::ReadOnly));
                QCOMPARE(QString::fromUtf8(saved.readAll()), draft);
            }
        } else {
            QCOMPARE(changed.size(), 0);
            QCOMPARE(fixture_->service->current()->id, previous.id);
            QCOMPARE(selector->currentData().toString(), previous.id);
            QCOMPARE(navigation->currentRow(), 1);
            QCOMPARE(tabs->currentWidget(), editor);
            QCOMPARE(editor->toPlainText(), draft);
            QVERIFY(workspace->hasChanges());
            QCOMPARE(size->text(), QString("51"));
            QCOMPARE(console->toPlainText(), QString("Current console\n"));
            QCOMPARE(catalogChanges(*fixture_), beforeChanges);
            QCOMPARE(fixture_->service->readSource("src/sequential/main.cpp", &fixture_->error), original);
        }
    }
    void createCloseReopenExperiment_data() {
        QTest::addColumn<QString>("variant");
        QTest::newRow("valid-manifest") << QString("valid");
        QTest::newRow("recover-from-malformed-json") << QString("malformed");
        QTest::newRow("recover-from-unsupported-version") << QString("version");
    }
    void createCloseReopenExperiment() {
        QFETCH(QString, variant);
        const QString name = QStringLiteral("Повторное открытие");
        const QString description = QStringLiteral("Проверка жизненного цикла");
        QString path;
        int picks = 0;
        ExperimentWindow ui(*fixture_, [&](QWidget *, const QString &) {
            ++picks;
            return path;
        });
        ui.settings.setValue("experimentsDirectory", fixture_->temp.path());
        auto &window = ui.window;
        window.show();
        window.setPage(2);

        auto *workspace = window.findChild<WorkspaceWidget *>();
        auto *empty = workspace->findChild<QWidget *>("emptyWorkspace");
        auto *tabs = workspace->findChild<QTabWidget *>("editorTabs");
        auto *files = workspace->findChild<QTreeWidget *>("fileTree");
        auto *selector = window.findChild<QComboBox *>("experimentSelector");
        auto *list = window.findChild<QTableWidget *>("experimentList");
        QVERIFY(empty->isVisible());
        auto *create = empty->findChild<QPushButton *>("primaryButton");
        QVERIFY(create && create->isVisible());
        QTimer createDialog;
        connect(&createDialog, &QTimer::timeout, &window, [&] {
            auto *dialog = qobject_cast<ExperimentDialog *>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            createDialog.stop();
            dialog->findChild<QLineEdit *>("experimentName")->setText(name);
            dialog->findChild<QTextEdit *>()->setPlainText(description);
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
            if (dialog->isVisible())
                dialog->reject();
        });
        createDialog.start(5);
        QTest::mouseClick(create, Qt::LeftButton);
        createDialog.stop();
        QVERIFY(fixture_->service->current());
        const Experiment created = *fixture_->service->current();
        QCOMPARE(created.name, name);
        QCOMPARE(created.description, description);
        QCOMPARE(created.implementations.size(), 1);
        const auto &implementation = created.implementations.first();
        QCOMPARE(implementation.technology, Technology::Sequential);
        const QString relative = QStringLiteral("src/sequential/main.cpp");
        QCOMPARE(implementation.sourceFiles, QStringList{relative});
        path = QDir(created.directory).filePath("experiment.json");
        QVERIFY(QFileInfo(QDir(created.directory).filePath(relative)).isFile());

        auto *editor = qobject_cast<CodeEditor *>(tabs->currentWidget());
        QVERIFY(editor && !editor->toPlainText().isEmpty());
        const QString code = QStringLiteral("// Контрольный исходник\nint main() { return 0; }\n");
        editor->selectAll();
        editor->insertPlainText(code);
        QVERIFY(workspace->saveAll());
        QCOMPARE(fixture_->service->readSource(relative, &fixture_->error), code);
        QFile metadata(path);
        QVERIFY(metadata.open(QIODevice::ReadOnly));
        const QByteArray manifestBytes = metadata.readAll();
        metadata.close();
        const auto manifest = QJsonDocument::fromJson(manifestBytes).object();
        QCOMPARE(manifest.value("formatVersion").toInt(), 1);
        QCOMPARE(manifest.value("id").toString(), created.id);

        auto *size = workspace->findChild<QLineEdit *>("problemSize");
        auto *arguments = workspace->findChild<QLineEdit *>("runArguments");
        size->setText("31");
        arguments->setText("\"two words\"");
        const auto changesBeforeClose = catalogChanges(*fixture_);
        QSignalSpy changed(fixture_->service.get(), &ExperimentService::changed);
        const auto closed =
            exerciseFileDialog(workspace->findChild<QPushButton *>("closeExperimentButton"), {});
        QVERIFY(!closed.timedOut && closed.messages.isEmpty());
        QCOMPARE(changed.size(), 1);
        QVERIFY(!fixture_->service->current());
        QVERIFY(window.isVisible() && empty->isVisible());
        QCOMPARE(tabs->count(), 0);
        QCOMPARE(files->topLevelItemCount(), 0);
        QCOMPARE(selector->currentIndex(), -1);
        QCOMPARE(list->rowCount(), 1);
        QCOMPARE(catalogChanges(*fixture_), changesBeforeClose);

        auto *open = empty->findChild<QPushButton *>("openFromEmptyWorkspaceButton");
        if (variant != "valid") {
            auto incompatible = manifest;
            incompatible["formatVersion"] = 3;
            QVERIFY(writeBytes(path, variant == "malformed" ? QByteArray("{broken")
                                                            : QJsonDocument(incompatible).toJson()));
            const auto rejected = exerciseFileDialog(open, {});
            QVERIFY(!rejected.timedOut);
            QCOMPARE(rejected.messages.size(), 1);
            QVERIFY(rejected.messages.first().contains(variant == "malformed"
                                                           ? QStringLiteral("Некорректный JSON")
                                                           : QStringLiteral("Версия формата 3")));
            QVERIFY(!fixture_->service->current() && empty->isVisible());
            QCOMPARE(changed.size(), 1);
            QCOMPARE(list->rowCount(), 1);
            QCOMPARE(catalogChanges(*fixture_), changesBeforeClose);
            QVERIFY(writeBytes(path, manifestBytes));
        }
        const auto opened = exerciseFileDialog(open, {});
        QVERIFY(!opened.timedOut && opened.messages.isEmpty());
        QCOMPARE(picks, variant == "valid" ? 1 : 2);
        QCOMPARE(changed.size(), 2);
        QVERIFY(fixture_->service->current());
        const auto &restored = *fixture_->service->current();
        QCOMPARE(restored.id, created.id);
        QCOMPARE(restored.name, name);
        QCOMPARE(restored.description, description);
        QCOMPARE(restored.implementations.first().id, implementation.id);
        QCOMPARE(selector->currentData().toString(), created.id);
        QCOMPARE(selector->count(), 1);
        QCOMPARE(list->rowCount(), 1);
        QCOMPARE(list->item(0, 0)->text(), name);
        QVERIFY(explorerItem(files, implementation.sourceFiles.first()));
        auto *reopenedEditor = qobject_cast<CodeEditor *>(tabs->currentWidget());
        QVERIFY(reopenedEditor);
        QCOMPARE(reopenedEditor->toPlainText(), code);
        QCOMPARE(size->text(), QString("31"));
        QCOMPARE(arguments->text(), QString("\"two words\""));
    }
    void closeExperimentWithDraft_data() {
        QTest::addColumn<QString>("mode");
        QTest::newRow("clean") << QString("clean");
        QTest::newRow("save") << QString("save");
        QTest::newRow("discard") << QString("discard");
        QTest::newRow("cancel") << QString("cancel");
        QTest::newRow("write-failure") << QString("file-error");
        QTest::newRow("catalog-failure") << QString("catalog-error");
    }
    void closeExperimentWithDraft() {
        QFETCH(QString, mode);
        QVERIFY(fixture_->create());
        const Experiment original = *fixture_->service->current();
        const QString relative = QStringLiteral("src/sequential/main.cpp");
        const QString path = QDir(original.directory).filePath(relative);
        const QString savedText = fixture_->service->readSource(relative, &fixture_->error);
        ExperimentWindow ui(*fixture_);
        auto &window = ui.window;
        window.show();
        window.setPage(2);
        auto *workspace = window.findChild<WorkspaceWidget *>();
        auto *tabs = workspace->findChild<QTabWidget *>("editorTabs");
        auto *editor = qobject_cast<CodeEditor *>(tabs->currentWidget());
        QVERIFY(editor);
        if (mode != "clean")
            editor->appendPlainText("// unsaved draft");
        const QString draft = editor->toPlainText();
        const auto permissions = QFile::permissions(path);
        auto restorePermissions = qScopeGuard([&] {
            if (mode == "file-error")
                QFile::setPermissions(path, permissions);
        });
        if (mode == "file-error")
            QVERIFY(QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::ReadUser));
        if (mode == "catalog-error") {
            QSqlQuery trigger(fixture_->db.database());
            QVERIFY(trigger.exec("CREATE TRIGGER refuse_experiment_save BEFORE UPDATE ON experiments "
                                 "BEGIN SELECT RAISE(ABORT, 'test database write refused'); END"));
        }
        const bool staysOpen = mode == "cancel" || mode.endsWith("-error");
        const auto answer = mode == "discard"  ? QMessageBox::Discard
                            : mode == "cancel" ? QMessageBox::Cancel
                                               : QMessageBox::Save;
        const auto beforeChanges = catalogChanges(*fixture_);
        QSignalSpy changed(fixture_->service.get(), &ExperimentService::changed);
        auto *close = workspace->findChild<QPushButton *>("closeExperimentButton");
        QVERIFY(close && close->isVisible());
        const auto observed = exerciseFileDialog(close, {}, answer);
        QVERIFY(!observed.timedOut);
        QCOMPARE(observed.messages.size(), mode == "clean" ? 0 : mode.endsWith("-error") ? 2 : 1);
        if (mode == "file-error")
            QVERIFY(observed.messages.last().contains(QStringLiteral("Не удалось сохранить файл")));
        if (mode == "catalog-error")
            QVERIFY(observed.messages.last().contains("test database write refused"));
        QVERIFY(window.isVisible());
        QCOMPARE(fixture_->service->current().has_value(), staysOpen);
        QCOMPARE(changed.size(), staysOpen ? 0 : 1);
        QCOMPARE(workspace->findChild<QWidget *>("emptyWorkspace")->isVisible(), !staysOpen);
        if (staysOpen) {
            QCOMPARE(fixture_->service->current()->id, original.id);
            QCOMPARE(tabs->currentWidget(), editor);
            QCOMPARE(editor->toPlainText(), draft);
            QVERIFY(workspace->hasChanges());
        }
        if (mode != "save")
            QCOMPARE(catalogChanges(*fixture_), beforeChanges);
        const auto catalog = fixture_->experiments.list();
        QCOMPARE(catalog.size(), 1);
        QCOMPARE(catalog.first().id, original.id);
        if (mode == "catalog-error")
            QCOMPARE(catalog.first().updatedAt, original.updatedAt);
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QString expected = mode == "save" || mode == "catalog-error" ? draft : savedText;
        QCOMPARE(QString::fromUtf8(file.readAll()), expected);
        file.close();
        if (mode == "catalog-error") {
            QSqlQuery trigger(fixture_->db.database());
            QVERIFY(trigger.exec("DROP TRIGGER refuse_experiment_save"));
            editor->appendPlainText("// draft after the SQLite error");
            const auto updatedDraft = editor->toPlainText();
            const auto retry = exerciseFileDialog(close, {}, QMessageBox::Save);
            QVERIFY(!retry.timedOut);
            QCOMPARE(retry.messages.size(), 1);
            QVERIFY(!fixture_->service->current());
            QVERIFY(file.open(QIODevice::ReadOnly));
            QCOMPARE(QString::fromUtf8(file.readAll()), updatedDraft);
        }
    }
    void reopenAfterRecreatingServicesKeepsCatalogIdentity() {
        const QString databasePath = fixture_->temp.filePath("restart.sqlite");
        const QString relative = QStringLiteral("src/sequential/main.cpp");
        const QString code = QStringLiteral("// Сохранённый файл\nint main() { return 0; }\n");
        Experiment created;
        {
            DatabaseManager database;
            QVERIFY(database.open(databasePath, &fixture_->error));
            ExperimentRepository repository(database.database());
            ExperimentService service(repository);
            QVERIFY(service.create(QStringLiteral("Эксперимент после перезапуска"),
                                   QStringLiteral("Описание"), fixture_->temp.path(), &fixture_->error));
            QVERIFY(service.saveSource(relative, code, &fixture_->error));
            created = *service.current();
            service.closeCurrent();
            QVERIFY(!service.current());
        }
        DatabaseManager reopenedDatabase;
        QVERIFY(reopenedDatabase.open(databasePath, &fixture_->error));
        ExperimentRepository repository(reopenedDatabase.database());
        ExperimentService reopened(repository);
        QVERIFY(!reopened.current());
        QCOMPARE(reopened.list().size(), 1);
        QCOMPARE(reopened.list().first().id, created.id);
        for (int attempt = 0; attempt < 2; ++attempt) {
            QVERIFY2(reopened.open(QDir(created.directory).filePath("experiment.json"), &fixture_->error),
                     qPrintable(fixture_->error));
            QCOMPARE(reopened.current()->id, created.id);
            QCOMPARE(reopened.current()->name, created.name);
            QCOMPARE(reopened.current()->description, created.description);
            QCOMPARE(reopened.current()->implementations.first().id, created.implementations.first().id);
            QCOMPARE(reopened.readSource(relative, &fixture_->error), code);
            reopened.closeCurrent();
        }
        QCOMPARE(reopened.list().size(), 1);
        QSqlQuery implementation(reopenedDatabase.database());
        QVERIFY(implementation.exec("SELECT id, experiment_id FROM implementations"));
        QVERIFY(implementation.next());
        QCOMPARE(implementation.value(0).toString(), created.implementations.first().id);
        QCOMPARE(implementation.value(1).toString(), created.id);
        QVERIFY(!implementation.next());
    }
    void failedOpenKeepsUnsavedEditorAndWorkspace() {
        QVERIFY(fixture_->create());
        const Experiment invalid = *fixture_->service->current();
        QVERIFY(fixture_->create());
        const auto currentId = fixture_->service->current()->id;
        EnvironmentService environment;
        ExecutionService execution(fixture_->runs, fixture_->temp.filePath("runs"),
                                   std::make_unique<SequentialBackend>());
        RunHistoryService history(fixture_->runs);
        SystemInfoService system;
        QSettings settings(fixture_->temp.filePath("settings.ini"), QSettings::IniFormat);
        MainWindow window(*fixture_->service, environment, execution, history, system, settings);
        window.show();
        window.setPage(2);

        auto *workspace = window.findChild<WorkspaceWidget *>();
        auto *tabs = workspace->findChild<QTabWidget *>("editorTabs");
        auto *editor = qobject_cast<CodeEditor *>(tabs->currentWidget());
        QVERIFY(editor);
        const auto originalText = editor->toPlainText();
        editor->appendPlainText("// unsaved work");
        const QString draft = editor->toPlainText();
        auto *size = workspace->findChild<QLineEdit *>("problemSize");
        size->setText("57");
        workspace->appendOutput("Console content\n", 0);
        auto *selector = window.findChild<QComboBox *>("experimentSelector");
        QCOMPARE(selector->currentData().toString(), currentId);
        const int target = selector->findData(invalid.id);
        QVERIFY(target >= 0);
        QVERIFY(writeBytes(QDir(invalid.directory).filePath("experiment.json"), "{broken"));

        QStringList messages;
        bool selectionWasStable = false;
        QTimer dialogAnswer;
        dialogAnswer.setInterval(5);
        connect(&dialogAnswer, &QTimer::timeout, &window, [&] {
            auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            messages.append(dialog->text());
            selectionWasStable = selector->currentData().toString() == currentId;
            if (auto *ok = dialog->button(QMessageBox::Ok))
                ok->click();
            else
                dialog->reject();
        });
        QSignalSpy changed(fixture_->service.get(), &ExperimentService::changed);
        dialogAnswer.start();
        QTest::keyClick(selector, target < selector->currentIndex() ? Qt::Key_Up : Qt::Key_Down);
        dialogAnswer.stop();
        QCOMPARE(messages.size(), 1);
        QVERIFY(messages.first().contains(QStringLiteral("Некорректный JSON")));
        QVERIFY(selectionWasStable);
        QCOMPARE(changed.size(), 0);
        QCOMPARE(fixture_->service->current()->id, currentId);
        QCOMPARE(fixture_->experiments.list().size(), 2);
        QCOMPARE(selector->currentData().toString(), currentId);
        QCOMPARE(tabs->currentWidget(), editor);
        QCOMPARE(editor->toPlainText(), draft);
        QVERIFY(workspace->hasChanges());
        QCOMPARE(size->text(), QString("57"));
        auto *console = workspace->findChild<QTabWidget *>("consoleTabs");
        QCOMPARE(qobject_cast<QPlainTextEdit *>(console->widget(0))->toPlainText(),
                 QString("Console content\n"));
        QCOMPARE(fixture_->service->readSource("src/sequential/main.cpp", &fixture_->error), originalText);
    }
};
QTEST_MAIN(ParallelLabTests)
#include "tst_ParallelLab.moc"
