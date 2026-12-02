#pragma once
#include "SequentialBackend.h"

namespace pl {
class MpiBackend : public SequentialBackend {
  public:
    Technology technology() const override { return Technology::MPI; }
    bool toolchainAvailable(const ToolchainConfiguration &toolchain) const override;
    QStringList compilerFlags(const ToolchainConfiguration &toolchain) const override;
    ProcessCommand compileCommand(const ToolchainConfiguration &toolchain, const QStringList &sources,
                                  const QString &directory) const override;
    ProcessCommand runCommand(const QString &directory, const RunConfiguration &configuration,
                              const ToolchainConfiguration &toolchain) const override;
};
} // namespace pl
