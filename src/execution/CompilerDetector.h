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
    void check(const QString &configuredPath = {});
    bool busy() const { return phase_ != 0; }
  signals:
    void finished(const pl::ToolchainConfiguration &configuration);

  private:
    void step(const ProcessOutcome &outcome);
    void finish(bool available, const QString &diagnostic);
    ProcessRunner runner_;
    std::unique_ptr<QTemporaryDir> temporary_;
    ToolchainConfiguration configuration_;
    QProcessEnvironment environment_;
    int phase_ = 0;
};
} // namespace pl
