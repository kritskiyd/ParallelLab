#include "OpenMpBackend.h"

namespace pl {
bool OpenMpBackend::toolchainAvailable(const ToolchainConfiguration &toolchain) const {
    return toolchain.available && toolchain.openMp.available;
}
QStringList OpenMpBackend::compilerFlags(const ToolchainConfiguration &toolchain) const {
    auto flags = SequentialBackend::compilerFlags(toolchain);
    flags.append("-fopenmp");
    return flags;
}
ProcessCommand OpenMpBackend::runCommand(const QString &directory, const RunConfiguration &configuration,
                                         const ToolchainConfiguration &toolchain) const {
    auto command = SequentialBackend::runCommand(directory, configuration, toolchain);
    const auto threads = QString::number(configuration.openMpThreads.value());
    command.environmentOverrides = {
        {"OMP_NUM_THREADS", threads}, {"OMP_THREAD_LIMIT", threads}, {"OMP_DYNAMIC", "FALSE"}};
    return command;
}
} // namespace pl
