#pragma once
#include "domain/Models.h"
#include <QHash>
namespace pl {
struct ProcessCommand {
    QString program;
    QStringList arguments;
    QString workingDirectory;
    QHash<QString, QString> environmentOverrides{};
};
class IExecutionBackend {
  public:
    virtual ~IExecutionBackend() = default;
    virtual Technology technology() const = 0;
    virtual bool toolchainAvailable(const ToolchainConfiguration &toolchain) const {
        return toolchain.available;
    }
    virtual QStringList compilerFlags() const = 0;
    virtual ProcessCommand compileCommand(const ToolchainConfiguration &toolchain, const QStringList &sources,
                                          const QString &directory) const = 0;
    virtual ProcessCommand runCommand(const QString &directory, const RunConfiguration &configuration,
                                      const ToolchainConfiguration &toolchain) const = 0;
};
} // namespace pl
