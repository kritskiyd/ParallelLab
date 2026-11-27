#pragma once
#include "execution/IExecutionBackend.h"
namespace pl {
class SequentialBackend : public IExecutionBackend {
  public:
    Technology technology() const override { return Technology::Sequential; }
    QStringList compilerFlags() const override;
    ProcessCommand compileCommand(const ToolchainConfiguration &toolchain, const QStringList &sources,
                                  const QString &directory) const override;
    ProcessCommand runCommand(const QString &directory, const RunConfiguration &configuration,
                              const ToolchainConfiguration &toolchain) const override;
    static QString executableName();
};
} // namespace pl
