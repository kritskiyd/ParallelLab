#include "CudaNativeBackend.h"

namespace pl {
bool CudaNativeBackend::toolchainAvailable(const ToolchainConfiguration &toolchain) const {
    return toolchain.cudaNative.available;
}

BuildSources CudaNativeBackend::prepareBuild(const QString &directory, const QStringList &paths,
                                             const RunConfiguration &configuration) const {
    auto build = SequentialBackend::prepareBuild(directory, paths, configuration);
    bool hasCuda = false;
    for (const auto &path : paths) {
        if (path.endsWith(".cu", Qt::CaseInsensitive)) {
            build.files.append(path);
            hasCuda = true;
        }
    }
    if (!hasCuda)
        build.error = QStringLiteral("Для CUDA Native нужен хотя бы один файл .cu.");
    return build;
}

QStringList CudaNativeBackend::compilerFlags(const ToolchainConfiguration &toolchain) const {
    QStringList flags{QStringLiteral("-std=") + cudaCppStandardName(toolchain.cudaCppStandard).toLower(),
                      "-O2", "-arch=native", "--relocatable-device-code=true"};
#ifdef Q_OS_WIN
    // The detector already selected and initialized the compatible MSVC toolset.
    flags.append("--use-local-env");
#endif
    return flags;
}

ProcessCommand CudaNativeBackend::compileCommand(const ToolchainConfiguration &toolchain,
                                                const QStringList &sources, const QString &directory) const {
    auto command = SequentialBackend::compileCommand(toolchain, sources, directory);
    command.program = toolchain.cudaNative.path;
    command.environmentOverrides = toolchain.cudaNativeEnvironment;
    return command;
}

ProcessCommand CudaNativeBackend::runCommand(const QString &directory, const RunConfiguration &configuration,
                                             const ToolchainConfiguration &toolchain) const {
    auto command = SequentialBackend::runCommand(directory, configuration, toolchain);
    command.environmentOverrides = toolchain.cudaNativeEnvironment;
    return command;
}
} // namespace pl
