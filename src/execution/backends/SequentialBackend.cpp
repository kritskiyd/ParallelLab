#include "SequentialBackend.h"
#include <QDir>
namespace pl {
QString SequentialBackend::executableName() {
#ifdef Q_OS_WIN
    return QStringLiteral("program.exe");
#else
    return QStringLiteral("program");
#endif
}
QStringList SequentialBackend::compilerFlags(const ToolchainConfiguration &toolchain) const {
    return {cppStandardFlag(toolchain.gccCppStandard), "-O2", "-Wall", "-Wextra"};
}
ProcessCommand SequentialBackend::compileCommand(const ToolchainConfiguration &toolchain,
                                                 const QStringList &sources, const QString &directory) const {
    QStringList args = compilerFlags(toolchain);
    args.append(sources);
    args << "-o" << executableName();
    return {toolchain.compilerPath, args, directory};
}
ProcessCommand SequentialBackend::runCommand(const QString &directory, const RunConfiguration &configuration,
                                             const ToolchainConfiguration &) const {
    QStringList args{QString::number(configuration.size)};
    args.append(configuration.arguments);
    return {QDir(directory).filePath(executableName()), args, directory};
}
} // namespace pl
