#include "MpiBackend.h"

namespace pl {
bool MpiBackend::toolchainAvailable(const ToolchainConfiguration &toolchain) const {
    return toolchain.available && toolchain.mpi.available && toolchain.hasMpiBuildTools();
}
QStringList MpiBackend::compilerFlags(const ToolchainConfiguration &toolchain) const {
    auto flags = SequentialBackend::compilerFlags(toolchain);
#ifndef Q_OS_WIN
    flags.append("-DOMPI_SKIP_MPICXX=1");
#endif
    return flags;
}
ProcessCommand MpiBackend::compileCommand(const ToolchainConfiguration &toolchain, const QStringList &sources,
                                          const QString &directory) const {
    auto command = SequentialBackend::compileCommand(toolchain, sources, directory);
#ifdef Q_OS_WIN
    command.arguments.prepend(toolchain.mpiIncludeDirectory);
    command.arguments.prepend("-I");
    command.arguments.append(toolchain.mpiLibraryFile);
#else
    command.program = toolchain.mpiCompilerWrapper;
    command.environmentOverrides.insert("OMPI_CXX", toolchain.compilerPath);
#endif
    return command;
}
ProcessCommand MpiBackend::runCommand(const QString &directory, const RunConfiguration &configuration,
                                      const ToolchainConfiguration &toolchain) const {
    const auto program = SequentialBackend::runCommand(directory, configuration, toolchain);
    QStringList arguments{"-n", QString::number(configuration.mpiProcesses.value()), program.program};
    arguments.append(program.arguments);
    return {toolchain.mpi.path, arguments, directory};
}
} // namespace pl
