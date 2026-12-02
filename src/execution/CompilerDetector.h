#pragma once
#include "ProcessRunner.h"
#include "domain/Models.h"
#include <QTemporaryDir>
#include <memory>
namespace pl {
class CompilerDetector : public QObject {
    Q_OBJECT
  public:
    explicit CompilerDetector(QObject *parent = nullptr);
    void check(const QString &configuredPath = {}, CppStandard standard = CppStandard::Cpp20);
    bool busy() const { return phase_ != Phase::Idle; }
  signals:
    void finished(const pl::ToolchainConfiguration &configuration);

  private:
    enum class Phase {
        Idle,
        IdentifyCompiler,
        CompileCpp,
        RunCpp,
        CompileCudaCpu,
        RunCudaCpu,
        CompileOpenMp,
        RunOpenMp,
        IdentifyMpi
    };
    void step(const ProcessOutcome &outcome);
    void compilerFailed(const QString &diagnostic);
    void checkCudaCpu();
    void checkOpenMp();
    void checkMpi();
    void finish();
    ProcessRunner runner_;
    std::unique_ptr<QTemporaryDir> temporary_;
    ToolchainConfiguration configuration_;
    QProcessEnvironment environment_;
    Phase phase_ = Phase::Idle;
};
} // namespace pl
