#pragma once
#include "domain/Models.h"
#include "execution/IExecutionBackend.h"
#include "execution/ProcessRunner.h"
#include "storage/RunRepository.h"
#include <QStringConverter>
#include <memory>
namespace pl {
class ExecutionService : public QObject {
    Q_OBJECT
  public:
    ExecutionService(RunRepository &repository, QString runDirectory,
                     std::unique_ptr<IExecutionBackend> backend, QObject *parent = nullptr);
    bool start(const Experiment &experiment, const RunConfiguration &configuration,
               const ToolchainConfiguration &toolchain, QString *error, const QString &implementationId = {});
    bool busy() const { return state_ == ExecutionState::Compiling || state_ == ExecutionState::Running; }
    ExecutionState state() const { return state_; }
    void cancel();
  signals:
    void stateChanged(pl::ExecutionState state);
    void output(const QString &text, int channel);
    void finished(const pl::RunResult &result);
    void storageError(const QString &message);

  private:
    void processFinished(const ProcessOutcome &outcome);
    void runNext();
    void finish(ExecutionState state);
    void setState(ExecutionState state);
    void launch(const ProcessCommand &command, int timeoutMs);
    RunRepository &repository_;
    QString runDirectory_;
    std::unique_ptr<IExecutionBackend> backend_;
    ProcessRunner runner_;
    QTimer nextRun_;
    QStringDecoder stdoutDecoder_{QStringDecoder::Utf8};
    QStringDecoder stderrDecoder_{QStringDecoder::Utf8};
    ExecutionState state_ = ExecutionState::Idle;
    RunResult result_;
    QString workingDirectory_;
    int repetition_ = 0;
};
} // namespace pl
