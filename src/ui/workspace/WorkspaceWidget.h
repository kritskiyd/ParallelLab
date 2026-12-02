#pragma once
#include "services/ExperimentService.h"
#include "ui/editor/CodeEditor.h"
#include <QHash>
#include <QWidget>
class QTabWidget;
class QComboBox;
class QCheckBox;
class QFormLayout;
class QTreeWidget;
class QToolButton;
class QSpinBox;
class QLineEdit;
class QLabel;
class QPushButton;
class QStackedWidget;
namespace pl {
class WorkspaceWidget : public QWidget {
    Q_OBJECT
  public:
    explicit WorkspaceWidget(ExperimentService &experiments, QWidget *parent = nullptr);
    bool saveAll();
    bool confirmLeave();
    bool hasChanges() const;
    ExecutionState executionState() const { return shownState_; }
    RunConfiguration configuration() const;
    const Implementation *selectedImplementation() const;
    bool hasValidRunParameters() const;
    void appendOutput(const QString &text, int channel);
    void setExecutionState(ExecutionState state, bool available);
    void showResult(const RunResult &result);
    void showBuildLog();
    void refresh(const std::optional<QString> &firstSourceText = std::nullopt);
  signals:
    void createExperimentRequested();
    void openExperimentRequested();
    void closeExperimentRequested();
    void runRequested();
    void compileRequested();
    void seriesRequested();
    void stopRequested();
    void dirtyChanged();

  private:
    struct RunDraft {
        QString sizeText = QString::number(RunConfiguration{}.size);
        QString repetitionsText = QString::number(RunConfiguration{}.repetitions);
        QString argumentText;
        QString openMpThreadsText = QStringLiteral("1");
        QString mpiProcessesText = QStringLiteral("1");
        int timeoutSeconds = RunConfiguration{}.timeoutMs / 1000;
        bool overrideCudaLaunch = false;
        std::array<QString, 6> cudaAxes{"1", "1", "1", "1", "1", "1"};
    };

    void openFile(const QString &relative, const std::optional<QString> &preparedText = std::nullopt);
    void updateProjectSelector();
    void selectImplementation(int index, const QString &path = {});
    void showImplementation(const std::optional<QString> &firstSourceText, const QString &path = {});
    void rebuildFileTree(const QString &selectPath = {}, bool preserveExpansion = false);
    void createExplorerEntry(ExperimentService::EntryKind kind);
    void addProject();
    bool saveEditor(CodeEditor &editor);
    void previewCudaTranslation();
    void clearOutput();
    void updateRunAvailability();
    void switchExperiment(const QString &id);
    ExperimentService &experiments_;
    QString experimentId_;
    QString implementationId_;
    Technology technology_ = Technology::Sequential;
    QHash<QString, RunDraft> runDrafts_;
    QStackedWidget *content_;
    QWidget *emptyPage_, *editorPage_;
    QTabWidget *editors_;
    QComboBox *technologies_;
    QTreeWidget *files_;
    QToolButton *newProject_, *newFile_, *newFolder_;
    QTabWidget *consoleTabs_;
    QFormLayout *runForm_;
    QVector<QPlainTextEdit *> consoles_;
    QSpinBox *timeout_;
    QLineEdit *size_, *repeats_, *arguments_, *openMpThreads_, *mpiProcesses_;
    QCheckBox *overrideCudaLaunch_;
    QWidget *cudaDimensions_;
    std::array<QLineEdit *, 6> cudaAxes_;
    QLabel *title_, *status_, *technologyLabel_, *sizeError_, *repetitionsError_;
    QLabel *openMpThreadsError_, *mpiProcessesError_;
    QLabel *cudaDimensionsError_;
    QPushButton *run_, *compile_, *stop_, *batch_, *cudaPreview_;
    bool outputTruncated_ = false;
    bool backendAvailable_ = false;
    bool translating_ = false;
    int outputCharacters_ = 0;
    ExecutionState shownState_ = ExecutionState::Idle;
};
} // namespace pl
