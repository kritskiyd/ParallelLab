#include "CudaCpuBackend.h"
#include "execution/cuda/CudaCpuTranslator.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>

namespace pl {
bool CudaCpuBackend::toolchainAvailable(const ToolchainConfiguration &toolchain) const {
    return toolchain.available && toolchain.cudaCpu.available;
}

QStringList CudaCpuBackend::compilerFlags(const ToolchainConfiguration &toolchain) const {
    auto flags = SequentialBackend::compilerFlags(toolchain);
    flags[0] = cppStandardFlag(CppStandard::Cpp17);
    return flags;
}

BuildSources CudaCpuBackend::prepareBuild(const QString &directory, const QStringList &paths,
                                          const RunConfiguration &configuration) const {
    auto fail = [](const QString &diagnostic) {
        return BuildSources{{}, {}, QStringLiteral("Трансляция CUDA: %1").arg(diagnostic)};
    };
    QStringList cudaFiles;
    for (const auto &path : paths) {
        if (QFileInfo(path).suffix().compare("cu", Qt::CaseInsensitive) == 0)
            cudaFiles.append(path);
    }
    if (cudaFiles.size() != 1)
        return fail(QStringLiteral("Реализация должна содержать один файл .cu."));

    const QDir snapshot(directory);
    QFile input(snapshot.filePath(cudaFiles.first()));
    if (!input.open(QIODevice::ReadOnly))
        return fail(input.errorString());
    const auto bytes = input.readAll();
    if (input.error() != QFileDevice::NoError)
        return fail(input.errorString());
    const auto translated = CudaCpuTranslator{}.translate(QString::fromUtf8(bytes), configuration.cudaLaunch);
    if (!translated.error.isEmpty())
        return fail(translated.error);

    const QString filename = QStringLiteral("parallellab-generated.cpp");
    const QDir output = QFileInfo(input).absoluteDir();
    QString error;
    if (!writeCudaTranslation(output.path(), filename, translated.source, error))
        return fail(error);
    auto build = SequentialBackend::prepareBuild(directory, paths, configuration);
    const auto generated = snapshot.relativeFilePath(output.filePath(filename));
    build.files.prepend(generated);
    build.log =
        QStringLiteral("Трансляция CUDA для выполнения на CPU: %1 → %2\n").arg(cudaFiles.first(), generated);
    return build;
}
} // namespace pl
