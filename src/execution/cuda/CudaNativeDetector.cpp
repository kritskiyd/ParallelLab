#include "CudaNativeDetector.h"
#include "execution/ProcessRunner.h"
#include "execution/backends/CudaNativeBackend.h"
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QStringDecoder>
#include <QTemporaryDir>
#include <QVersionNumber>
#include <algorithm>

namespace pl {
QStringList installedCudaToolkitCompilers() {
    QStringList paths;
    const auto appendExecutable = [&paths](const QString &path) {
        const QFileInfo info(path);
        if (info.isFile() && info.isExecutable())
            paths.append(info.canonicalFilePath());
    };
    const auto appendToolkit = [&appendExecutable](const QString &root) {
        if (root.isEmpty())
            return;
#ifdef Q_OS_WIN
        appendExecutable(QDir(root).filePath("bin/nvcc.exe"));
#else
        appendExecutable(QDir(root).filePath("bin/nvcc"));
#endif
    };
    const auto environment = QProcessEnvironment::systemEnvironment();
    appendToolkit(environment.value("CUDA_PATH"));
    appendExecutable(QStandardPaths::findExecutable("nvcc"));
    auto keys = environment.keys().filter(QRegularExpression("^CUDA_PATH_V[0-9]+_[0-9]+$"));
    std::sort(keys.begin(), keys.end(), [](const QString &left, const QString &right) {
        return QVersionNumber::fromString(left.mid(11).replace('_', '.')) >
               QVersionNumber::fromString(right.mid(11).replace('_', '.'));
    });
    for (const auto &key : keys)
        appendToolkit(environment.value(key));
#ifdef Q_OS_WIN
    const auto programFiles = environment.value("ProgramFiles");
    if (!programFiles.isEmpty()) {
        const QDir installed(QDir(programFiles).filePath("NVIDIA GPU Computing Toolkit/CUDA"));
        auto versions = installed.entryList({"v*"}, QDir::Dirs | QDir::NoDotAndDotDot);
        std::sort(versions.begin(), versions.end(), [](const QString &left, const QString &right) {
            return QVersionNumber::fromString(left.mid(1)) > QVersionNumber::fromString(right.mid(1));
        });
        for (const auto &version : versions)
            appendToolkit(installed.filePath(version));
    }
#else
    appendToolkit("/usr/local/cuda");
    const QDir local("/usr/local");
    auto versions = local.entryList({"cuda-*"}, QDir::Dirs | QDir::NoDotAndDotDot);
    std::sort(versions.begin(), versions.end(), [](const QString &left, const QString &right) {
        return QVersionNumber::fromString(left.mid(5)) > QVersionNumber::fromString(right.mid(5));
    });
    for (const auto &version : versions)
        appendToolkit(local.filePath(version));
#endif
    paths.removeDuplicates();
    return paths;
}

namespace {
using DetectionPromise = QPromise<CudaNativeDetection>;

ProcessOutcome waitForProbe(QProcess &process, int timeout, const DetectionPromise &promise) {
    ProcessOutcome outcome;
    if (promise.isCanceled()) {
        outcome.cancelled = true;
        return outcome;
    }
    configureChildProcess(process);
    QElapsedTimer elapsed;
    elapsed.start();
    process.start();
    if (!process.waitForStarted(1000)) {
        outcome.error = process.errorString();
        return outcome;
    }
    outcome.started = true;
    ProcessTree tree;
    const auto pid = process.processId();
    if (process.state() != QProcess::NotRunning && !tree.attach(pid) &&
        process.state() != QProcess::NotRunning) {
        outcome.error = QStringLiteral("Не удалось включить контроль дочерних процессов.");
        process.kill();
    }
    // Bounded waits work independently of the GUI event loop during application shutdown.
    while (process.state() != QProcess::NotRunning) {
        outcome.cancelled = promise.isCanceled();
        outcome.timedOut = elapsed.elapsed() >= timeout;
        if (outcome.cancelled || outcome.timedOut) {
            tree.terminate(pid);
            process.kill();
            process.waitForFinished(1000);
            break;
        }
        process.waitForFinished(100);
    }
    outcome.exitCode = process.exitCode();
    outcome.crashed = process.exitStatus() == QProcess::CrashExit;
    outcome.standardOutput = process.readAllStandardOutput();
    outcome.standardError = process.readAllStandardError();
    return outcome;
}

ProcessOutcome probe(const QString &program, const QStringList &arguments, const QString &directory,
                     int timeout, const QProcessEnvironment &environment, const DetectionPromise &promise) {
    QProcess process;
    process.setProgram(program);
    process.setArguments(arguments);
    process.setWorkingDirectory(directory);
    process.setProcessEnvironment(environment);
    return waitForProbe(process, timeout, promise);
}

QString failureText(const ProcessOutcome &outcome) {
    if (outcome.cancelled)
        return QStringLiteral("Проверка остановлена.");
    if (outcome.timedOut)
        return QStringLiteral("Превышено время проверки.");
    if (outcome.started && !outcome.crashed && outcome.exitCode == 0 && outcome.error.isEmpty())
        return {};
    const auto detail = (outcome.error + ' ' + QString::fromLocal8Bit(outcome.standardError) + ' ' +
                         QString::fromLocal8Bit(outcome.standardOutput)).trimmed();
    return detail.isEmpty() ? QStringLiteral("Код завершения: %1.").arg(outcome.exitCode) : detail.left(3000);
}

struct HostSetup {
    QString script, version;
    QProcessEnvironment environment;
    bool initialized = false;
};

QVector<HostSetup> hostCandidates(const DetectionPromise &promise) {
    const auto system = QProcessEnvironment::systemEnvironment();
#ifdef Q_OS_WIN
    QVector<HostSetup> setups;
    if (!system.value("INCLUDE").isEmpty() && !system.value("LIB").isEmpty() &&
        !QStandardPaths::findExecutable("cl").isEmpty())
        setups.append({{}, {}, system, true});

    const auto installer = system.value("ProgramFiles(x86)");
    const QString vswhere = QDir(installer).filePath("Microsoft Visual Studio/Installer/vswhere.exe");
    if (installer.isEmpty() || !QFileInfo(vswhere).isFile())
        return setups;
    const auto found = probe(vswhere,
                             {"-all", "-prerelease", "-products", "*", "-requires",
                              "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                              "-utf8", "-property", "installationPath"},
                             QFileInfo(vswhere).absolutePath(), 5000, system, promise);
    if (!failureText(found).isEmpty())
        return setups;
    for (const auto &line : QString::fromUtf8(found.standardOutput).split('\n', Qt::SkipEmptyParts)) {
        const QDir root(line.trimmed());
        const auto script = root.filePath("VC/Auxiliary/Build/vcvars64.bat");
        if (!QFileInfo(script).isFile())
            continue;
        setups.append({script, {}, {}, false});
        auto versions = QDir(root.filePath("VC/Tools/MSVC")).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        versions = versions.filter(QRegularExpression("^14\\.[0-9]+\\.[0-9]+$"));
        for (auto &version : versions)
            version = version.section('.', 0, 1);
        versions.removeDuplicates();
        std::sort(versions.begin(), versions.end(), [](const QString &left, const QString &right) {
            return QVersionNumber::fromString(left) < QVersionNumber::fromString(right);
        });
        for (const auto &version : versions)
            setups.append({script, version, {}, false});
    }
    return setups;
#else
    Q_UNUSED(promise);
    return {{{}, {}, system, true}};
#endif
}

const QProcessEnvironment &hostEnvironment(HostSetup &setup, const DetectionPromise &promise) {
#ifdef Q_OS_WIN
    if (setup.initialized)
        return setup.environment;
    setup.initialized = true;
    auto launch = QProcessEnvironment::systemEnvironment();
    launch.insert("PARALLELLAB_VCVARS", QDir::toNativeSeparators(setup.script));
    const auto toolset = setup.version.isEmpty() ? QString{} : QStringLiteral(" -vcvars_ver=") + setup.version;
    QProcess command;
    command.setProgram(QDir(launch.value("SystemRoot")).filePath("System32/cmd.exe"));
    command.setNativeArguments(QStringLiteral("/d /u /c call \"%PARALLELLAB_VCVARS%\"") + toolset +
                               QStringLiteral(" >nul && set"));
    command.setProcessEnvironment(launch);
    command.setWorkingDirectory(QFileInfo(setup.script).absolutePath());
    const auto outputData = waitForProbe(command, 15000, promise);
    if (!failureText(outputData).isEmpty())
        return setup.environment;
    QStringDecoder decode(QStringDecoder::Utf16LE);
    const QString output = decode(outputData.standardOutput);
    QProcessEnvironment environment;
    for (const auto &line : output.split('\n', Qt::SkipEmptyParts)) {
        const auto separator = line.indexOf('=');
        if (separator < 1)
            continue;
        const auto key = line.left(separator);
        if (key.compare("PARALLELLAB_VCVARS", Qt::CaseInsensitive) == 0)
            continue;
        auto value = line.mid(separator + 1);
        if (value.endsWith('\r'))
            value.chop(1);
        environment.insert(key, value);
    }
    if (!environment.value("INCLUDE").isEmpty() && !environment.value("LIB").isEmpty())
        setup.environment = std::move(environment);
#else
    Q_UNUSED(promise);
#endif
    return setup.environment;
}

constexpr auto gpuProbe = R"CUDA(#include <cuda_runtime.h>
#include <cstdio>
int main() {
    if (parallellabCudaMatrixProbe(0, nullptr) != 0) return 2;
    int device = 0, driver = 0;
    cudaDeviceProp properties{};
    cudaError_t status = cudaGetDevice(&device);
    if (status == cudaSuccess) status = cudaGetDeviceProperties(&properties, device);
    if (status == cudaSuccess) status = cudaDriverGetVersion(&driver);
    if (status != cudaSuccess) {
        std::fprintf(stderr, "%s\n", cudaGetErrorString(status));
        return 1;
    }
    std::printf("%s (SM %d.%d, CUDA driver API %d.%d)\n", properties.name,
                properties.major, properties.minor, driver / 1000, driver % 1000 / 10);
    return 0;
}
)CUDA";

QProcessEnvironment toolkitEnvironment(QProcessEnvironment environment, const QFileInfo &nvcc) {
    environment.insert("PATH", nvcc.absolutePath() + QDir::listSeparator() + environment.value("PATH"));
    environment.insert("CUDA_PATH", QDir(nvcc.absolutePath()).absoluteFilePath(".."));
    return environment;
}
CudaNativeDetection checkToolkit(const QString &configuredPath, CudaCppStandard standard,
                                 const DetectionPromise &promise) {
    CudaNativeDetection result;
    result.standard = standard;
    const auto candidates = configuredPath.isEmpty() ? installedCudaToolkitCompilers()
                                                     : QStringList{QFileInfo(configuredPath).absoluteFilePath()};
    if (candidates.isEmpty()) {
        result.capability.diagnostic =
            QStringLiteral("CUDA Toolkit не найден. Установите Toolkit или укажите путь к nvcc.");
        return result;
    }
    result.capability.path = candidates.constFirst();
    QTemporaryDir directory;
    QFile example(":/examples/matrix_multiplication/cuda_native.cu");
    QFile source(directory.filePath("probe.cu"));
    if (!directory.isValid() || !example.open(QIODevice::ReadOnly) || !source.open(QIODevice::WriteOnly)) {
        result.capability.diagnostic = QStringLiteral("Не удалось записать пробу CUDA во временный каталог.");
        return result;
    }
    const QByteArray expectedDialect = standard == CudaCppStandard::Cpp20 ? "202002L" : "201703L";
    const QByteArray verifyDialect =
        "#if defined(_MSVC_LANG)\n#define PARALLELLAB_CPP_LANG _MSVC_LANG\n"
        "#else\n#define PARALLELLAB_CPP_LANG __cplusplus\n#endif\n"
        "#if PARALLELLAB_CPP_LANG < " + expectedDialect +
        "\n#error nvcc did not enable the requested C++ standard\n#endif\n";
    const QByteArray content = verifyDialect + "#define main parallellabCudaMatrixProbe\n" + example.readAll() +
                               "\n#undef main\n" + gpuProbe;
    if (source.write(content) != content.size() || !source.flush()) {
        result.capability.diagnostic = QStringLiteral("Не удалось записать пробу CUDA во временный каталог.");
        return result;
    }
    source.close();

    auto hosts = hostCandidates(promise);
    QStringList failures;
    for (const auto &path : candidates) {
        if (promise.isCanceled())
            return {};
        const QFileInfo nvcc(path);
        ToolchainConfiguration toolchain;
        toolchain.cudaCppStandard = standard;
        auto &capability = toolchain.cudaNative;
        capability.path = path;
        const auto version = probe(path, {"--version"}, directory.path(), 5000,
                                   toolkitEnvironment(QProcessEnvironment::systemEnvironment(), nvcc), promise);
        auto error = failureText(version);
        if (error.isEmpty()) {
            const auto match = QRegularExpression(R"(V(\d+\.\d+\.\d+))")
                                   .match(QString::fromLocal8Bit(version.standardOutput));
            if (match.hasMatch())
                capability.version = match.captured(1);
            else
                error = QStringLiteral("Версия nvcc не распознана.");
        }
        const CudaNativeBackend backend;
        QProcessEnvironment environment;
        if (error.isEmpty()) {
            QStringList hostFailures;
            for (auto &host : hosts) {
                if (promise.isCanceled())
                    return {};
                const auto &hostVariables = hostEnvironment(host, promise);
                if (hostVariables.isEmpty())
                    continue;
                const auto attempt = toolkitEnvironment(hostVariables, nvcc);
                const auto build = backend.compileCommand(toolchain, {"probe.cu"}, directory.path());
                const auto buildError =
                    failureText(probe(build.program, build.arguments, build.workingDirectory, 30000,
                                      attempt, promise));
                if (buildError.isEmpty()) {
                    environment = attempt;
                    break;
                }
                hostFailures.append(buildError);
            }
            if (environment.isEmpty())
                error = hostFailures.isEmpty()
                            ? QStringLiteral("Нужны MSVC x64 и Windows SDK из Visual Studio или Build Tools.")
                            : hostFailures.constFirst();
        }
        if (error.isEmpty()) {
            const auto execute = backend.runCommand(directory.path(), {}, toolchain);
            const auto outcome =
                probe(execute.program, execute.arguments, execute.workingDirectory, 10000, environment, promise);
            error = failureText(outcome);
            if (error.isEmpty()) {
                capability.available = true;
                capability.diagnostic = QStringLiteral("Пробное ядро CUDA выполнено на GPU.");
                result.capability = capability;
                result.device = QString::fromLocal8Bit(outcome.standardOutput).trimmed().section('\n', -1);
                const auto msvc = environment.value("VCToolsVersion");
                if (!msvc.isEmpty())
                    result.capability.diagnostic += QStringLiteral(" MSVC: %1.").arg(msvc);
                for (const auto &key : {"PATH", "CUDA_PATH", "INCLUDE", "LIB", "LIBPATH", "VCToolsInstallDir",
                                        "VCINSTALLDIR", "WindowsSdkDir"})
                    if (environment.contains(key))
                        result.environment.insert(QString::fromLatin1(key), environment.value(key));
                return result;
            }
        }
        if (failures.isEmpty())
            result.capability = capability;
        failures.append(QStringLiteral("%1: %2").arg(path, error));
    }
    result.capability.diagnostic = QStringLiteral("Проверка с %1 завершилась ошибкой.\n%2")
                                       .arg(cudaCppStandardName(standard), failures.join('\n'));
    return result;
}
} // namespace

void detectCudaNative(QPromise<CudaNativeDetection> &promise, const QString &configuredPath,
                      CudaCppStandard standard) {
    if (!promise.isCanceled())
        promise.addResult(checkToolkit(configuredPath, standard, promise));
}
} // namespace pl
