#pragma once
#include "services/EnvironmentService.h"
#include "services/ExecutionService.h"
#include "services/ExperimentService.h"
#include "services/RunHistoryService.h"
#include <QMainWindow>
#include <functional>
class QStackedWidget;
class QTableWidget;
class QLabel;
class QComboBox;
class QListWidget;
class QSettings;
class QPlainTextEdit;
class QLineEdit;
class QPushButton;
class QEvent;
namespace pl {
class RunAnalysisWidget;
class WorkspaceWidget;
class InspectionPanel;
class MainWindow : public QMainWindow {
    Q_OBJECT
  public:
    using ExperimentFilePicker = std::function<QString(QWidget *parent, const QString &directory)>;
    MainWindow(ExperimentService &experiments, EnvironmentService &environment, ExecutionService &execution,
               RunHistoryService &history, SystemInfoService &system, QSettings &settings,
               QWidget *parent = nullptr, ExperimentFilePicker filePicker = {});
    void setPage(int index);

  protected:
    void closeEvent(QCloseEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

  private:
    QWidget *makeDashboard();
    QWidget *makeExperiments();
    QWidget *makeResults();
    QWidget *makeEnvironment();
    QWidget *makeSystem();
    QWidget *makeSettings();
    QWidget *makeToolchainSettings(QPushButton *check);
    bool canSwitchExperiment();
    bool selectedImplementationAvailable() const;
    void createExperiment();
    void closeExperiment();
    void chooseExperimentFile();
    void openExperiment(const QString &path);
    void openExperimentFromTable(const QTableWidget *table, int row);
    void openResultFromDashboard(int row);
    void run(bool compileOnly);
    void runSeries();
    bool confirmTrustedCode();
    void refresh();
    void refreshEnvironment();
    void refreshContext();
    void refreshExperimentSelector(const QVector<Experiment> &experiments);
    void selectCurrentExperiment();
    void refreshResults();
    void showHistoryMenu(const QPoint &position);
    void clearRunHistory();
    void fillExperiments(QTableWidget *table, const QVector<Experiment> &experiments);
    void syncThemeSelector();
    ExperimentService &experiments_;
    EnvironmentService &environment_;
    ExecutionService &execution_;
    RunHistoryService &history_;
    SystemInfoService &system_;
    QSettings &settings_;
    ExperimentFilePicker filePicker_;
    WorkspaceWidget *workspace_;
    RunAnalysisWidget *analysis_;
    QListWidget *navigation_;
    QStackedWidget *pages_;
    QComboBox *selector_;
    QComboBox *themeSelector_ = nullptr;
    QPushButton *openCurrent_;
    QPushButton *clearHistory_;
    QLabel *context_, *experimentCount_, *runCount_, *availability_, *environmentInfo_, *systemInfo_;
    InspectionPanel *systemCards_, *environmentCards_;
    QLabel *recentExperimentsEmpty_ = nullptr, *recentRunsEmpty_ = nullptr, *experimentsEmpty_ = nullptr;
    QLabel *settingsWarningIcon_ = nullptr;
    QLabel *historyError_, *historyScope_, *historyEmpty_;
    QWidget *resultsPane_;
    QTableWidget *recentExperiments_, *experimentList_, *recentRuns_, *results_;
    QTableWidget *samplesTable_;
    QPlainTextEdit *resultDetails_;
    QLineEdit *compilerPath_;
    QLineEdit *nvccPath_;
    QVector<RunResult> shownResults_;
};
} // namespace pl
