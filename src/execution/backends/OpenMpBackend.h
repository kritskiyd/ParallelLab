#pragma once
#include "SequentialBackend.h"

namespace pl {
class OpenMpBackend : public SequentialBackend {
  public:
    Technology technology() const override { return Technology::OpenMP; }
    bool toolchainAvailable(const ToolchainConfiguration &toolchain) const override;
    QStringList compilerFlags(const ToolchainConfiguration &toolchain) const override;
    ProcessCommand runCommand(const QString &directory, const RunConfiguration &configuration,
                              const ToolchainConfiguration &toolchain) const override;
};
} // namespace pl
