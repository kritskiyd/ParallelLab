#pragma once
#include "domain/Models.h"
#include <QFileInfo>
#include <QHash>
namespace pl {
struct ProcessCommand {
    QString program;
    QStringList arguments;
    QString workingDirectory;
    QHash<QString, QString> environmentOverrides{};
};
struct BuildSources {
    QStringList files;
    QString log;
    QString error;
};
class IExecutionBackend {
  public:
    virtual ~IExecutionBackend() = default;
    virtual Technology technology() const = 0;
    virtual bool toolchainAvailable(const ToolchainConfiguration &toolchain) const {
        return toolchain.available;
    }
    virtual BuildSources prepareBuild(const QString &, const QStringList &paths,
                                      const RunConfiguration &) const {
        BuildSources input;
        for (const auto &relative : paths) {
            const auto suffix = QFileInfo(relative).suffix().toLower();
            if (suffix == "cpp" || suffix == "cc" || suffix == "cxx")
                input.files.append(relative);
        }
        return input;
    }
    virtual QStringList compilerFlags(const ToolchainConfiguration &toolchain) const = 0;
    virtual ProcessCommand compileCommand(const ToolchainConfiguration &toolchain, const QStringList &sources,
                                          const QString &directory) const = 0;
    virtual ProcessCommand runCommand(const QString &directory, const RunConfiguration &configuration,
                                      const ToolchainConfiguration &toolchain) const = 0;
};
} // namespace pl
