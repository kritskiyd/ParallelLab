#pragma once
#include "SequentialBackend.h"

namespace pl {
class CudaCpuBackend final : public SequentialBackend {
  public:
    Technology technology() const override { return Technology::CudaTranslator; }
    bool toolchainAvailable(const ToolchainConfiguration &toolchain) const override;
    BuildSources prepareBuild(const QString &directory, const QStringList &paths,
                              const RunConfiguration &configuration) const override;
    QStringList compilerFlags(const ToolchainConfiguration &toolchain) const override;
};
} // namespace pl
