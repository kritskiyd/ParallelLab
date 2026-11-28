#pragma once
#include "services/ExecutionService.h"
#include <QTimer>

namespace pl {
struct SeriesStep {
    QString implementationId;
    RunConfiguration configuration;
};

enum class SeriesParameter { Fixed, ProblemSize, OpenMpThreads, MpiProcesses };

enum class SeriesState { Ready, Running, Completed, PartialFailure, Failed, Cancelled };
enum class SeriesStepState { Planned, Running, Completed, Failed, Cancelled, Skipped };

struct SeriesStepProgress {
    SeriesStepState state = SeriesStepState::Planned;
    QString diagnostic;
    QVector<RunSample> samples;
    int activeRepetition = 0;
};

class RunSeriesService : public QObject {
    Q_OBJECT
  public:
    static constexpr int maxExecutions = 100;

    explicit RunSeriesService(ExecutionService &execution, QObject *parent = nullptr);
    static QVector<SeriesStep> sweep(const Experiment &experiment, const QVector<SeriesStep> &basePlan,
                                     SeriesParameter parameter, const QList<int> &values, QString &error);
    QString validate(const Experiment &experiment, const QVector<SeriesStep> &plan,
                     const ToolchainConfiguration &toolchain) const;
    bool start(const Experiment &experiment, const QVector<SeriesStep> &plan,
               const ToolchainConfiguration &toolchain, QString *error);
    void cancel();
    SeriesState state() const { return state_; }
    bool busy() const { return state_ == SeriesState::Running; }
    const QVector<SeriesStepProgress> &steps() const { return steps_; }
    int finishedConfigurations() const { return finishedConfigurations_; }
    int finishedRepetitions() const { return finishedRepetitions_; }

  signals:
    void changed();

  private:
    void advance();
    void runFinished(const RunResult &result);
    SeriesState completionState() const;
    void finish(SeriesState state);

    ExecutionService &execution_;
    QTimer next_;
    Experiment experiment_;
    ToolchainConfiguration toolchain_;
    QVector<SeriesStep> plan_;
    QVector<SeriesStepProgress> steps_;
    QString id_, storageError_;
    SeriesState state_ = SeriesState::Ready;
    int current_ = -1;
    int successful_ = 0;
    int finishedConfigurations_ = 0;
    int finishedRepetitions_ = 0;
    bool cancelling_ = false;
};
} // namespace pl
