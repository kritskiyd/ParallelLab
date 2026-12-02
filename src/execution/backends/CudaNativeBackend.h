#pragma once
#include "SequentialBackend.h"

namespace pl {
class CudaNativeBackend final : public SequentialBackend {
  public:
    Technology technology() const override { return Technology::CudaNative; }
    bool toolchainAvailable(const ToolchainConfiguration &toolchain) const override;
    BuildSources prepareBuild(const QString &directory, const QStringList &paths,
                              const RunConfiguration &configuration) const override;
    QStringList compilerFlags(const ToolchainConfiguration &toolchain) const override;
    ProcessCommand compileCommand(const ToolchainConfiguration &toolchain, const QStringList &sources,
                                  const QString &directory) const override;
    ProcessCommand runCommand(const QString &directory, const RunConfiguration &configuration,
                              const ToolchainConfiguration &toolchain) const override;
};
} // namespace pl
