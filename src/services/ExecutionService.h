#pragma once
#include "domain/Models.h"
#include "execution/IExecutionBackend.h"
#include "execution/ProcessRunner.h"
#include "storage/RunRepository.h"
#include <QStringConverter>
#include <QTemporaryDir>
#include <map>
#include <memory>
namespace pl {
class ExecutionService : public QObject {
    Q_OBJECT
  public:
    ExecutionService(RunRepository &repository, QString runDirectory,
                     std::unique_ptr<IExecutionBackend> backend, QObject *parent = nullptr);
    void addBackend(std::unique_ptr<IExecutionBackend> backend);
    bool canExecute(Technology technology, const ToolchainConfiguration &toolchain) const;
    QString validate(const Experiment &experiment, const RunConfiguration &configuration,
                     const ToolchainConfiguration &toolchain, const QString &implementationId) const;
    bool start(const Experiment &experiment, const RunConfiguration &configuration,
               const ToolchainConfiguration &toolchain, QString *error, const QString &implementationId = {},
               const QString &seriesId = {});
    bool compile(const Experiment &experiment, const RunConfiguration &configuration,
                 const ToolchainConfiguration &toolchain, QString *error, const QString &implementationId);
    bool busy() const { return state_ == ExecutionState::Compiling || state_ == ExecutionState::Running; }
    ExecutionState state() const { return state_; }
    void cancel();
  signals:
    void stateChanged(pl::ExecutionState state);
    void output(const QString &text, int channel);
    void repetitionStarted(const QString &seriesId, int repetitionIndex);
    void repetitionFinished(const QString &seriesId, const pl::RunSample &sample);
    void finished(const pl::RunResult &result);
    void compilationFinished(pl::ExecutionState state);
    void storageError(const QString &message);

  private:
    enum class Operation { Run, CompileOnly };
    bool startOperation(const Experiment &experiment, const RunConfiguration &configuration,
                        const ToolchainConfiguration &toolchain, QString *error,
                        const QString &implementationId, const QString &seriesId, Operation operation);
    void processFinished(const ProcessOutcome &outcome);
    void runNext();
    void finish(ExecutionState state);
    void setState(ExecutionState state);
    void launch(const ProcessCommand &command, int timeoutMs);
    RunRepository &repository_;
    QString runDirectory_;
    std::map<Technology, std::unique_ptr<IExecutionBackend>> backends_;
    const IExecutionBackend *activeBackend_ = nullptr;
    ToolchainConfiguration activeToolchain_;
    ProcessRunner runner_;
    QTimer nextRun_;
    QStringDecoder stdoutDecoder_{QStringDecoder::Utf8};
    QStringDecoder stderrDecoder_{QStringDecoder::Utf8};
    ExecutionState state_ = ExecutionState::Idle;
    RunResult result_;
    std::unique_ptr<QTemporaryDir> compilationDirectory_;
    QString workingDirectory_;
    int repetition_ = 0;
};
} // namespace pl
