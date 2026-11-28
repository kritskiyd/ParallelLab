#pragma once
#include "services/RunSeriesService.h"
#include <QDialog>
#include <functional>

class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QProgressBar;
class QTableWidget;

namespace pl {
class RunSeriesDialog : public QDialog {
  public:
    RunSeriesDialog(ExecutionService &execution, const Experiment &experiment,
                    const QString &selectedImplementationId, const RunConfiguration &configuration,
                    const ToolchainConfiguration &toolchain, std::function<bool()> prepareSources,
                    QWidget *parent);
    void reject() override;

  private:
    void rebuildPlan();
    void start();
    void refreshProgress();
    void showStepDetails();

    RunSeriesService series_;
    Experiment experiment_;
    RunConfiguration configuration_;
    ToolchainConfiguration toolchain_;
    std::function<bool()> prepareSources_;
    QVector<SeriesStep> plan_;
    QListWidget *implementations_;
    QComboBox *parameter_;
    QLineEdit *values_;
    QTableWidget *table_, *repeatTable_;
    QLabel *total_, *summary_, *diagnostic_;
    QProgressBar *progress_;
    QPushButton *start_, *cancel_, *close_;
    int plannedExecutions_ = 0;
};
} // namespace pl
