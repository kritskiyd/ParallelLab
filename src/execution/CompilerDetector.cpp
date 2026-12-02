#include "CompilerDetector.h"
#include "execution/cuda/CudaCpuTranslator.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
namespace pl {
namespace {
constexpr int probeTimeoutMs = 5000;
constexpr int compilationTimeoutMs = 20000;

bool writeProbe(const QString &path, const QByteArray &source) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(source) == source.size() && file.flush();
}

QString probeFailure(const ProcessOutcome &outcome) {
    if (outcome.timedOut)
        return QStringLiteral("Превышено время проверки.");
    if (outcome.started && outcome.exitCode == 0 && !outcome.crashed && !outcome.cancelled &&
        outcome.error.isEmpty())
        return {};
    const auto detail = (outcome.error + ' ' + QString::fromLocal8Bit(outcome.standardError)).trimmed();
    return detail.isEmpty() ? QStringLiteral("Проба завершилась с кодом %1.").arg(outcome.exitCode)
                            : detail.left(2048);
}
} // namespace
CompilerDetector::CompilerDetector(QObject *parent) : QObject(parent) {
    connect(&runner_, &ProcessRunner::finished, this, &CompilerDetector::step);
}
void CompilerDetector::check(const QString &configuredPath, CppStandard standard) {
    if (busy())
        return;
    configuration_ = {};
    configuration_.gccCppStandard = standard;
    configuration_.cudaCpu.version = CudaCpuTranslator{}.version();
    configuration_.compilerPath = configuredPath.isEmpty() ? QStandardPaths::findExecutable("g++")
                                                           : QFileInfo(configuredPath).absoluteFilePath();
    if (configuration_.compilerPath.isEmpty() || !QFileInfo(configuration_.compilerPath).isExecutable()) {
        compilerFailed(QStringLiteral("GCC не найден. Укажите путь к g++ в разделе «Окружение»."));
        return;
    }
    phase_ = Phase::IdentifyCompiler;
    environment_ = toolchainEnvironment(configuration_.compilerPath);
    runner_.start(configuration_.compilerPath, {"--version"},
                  QFileInfo(configuration_.compilerPath).absolutePath(), probeTimeoutMs, environment_);
}
void CompilerDetector::compilerFailed(const QString &diagnostic) {
    configuration_.diagnostic = diagnostic;
    configuration_.openMp.diagnostic = QStringLiteral("Требуется рабочий GCC с поддержкой %1.")
                                          .arg(cppStandardName(configuration_.gccCppStandard));
    configuration_.cudaCpu.diagnostic =
        QStringLiteral("Компилятор не прошёл проверку. Укажите рабочий GCC в разделе «Окружение».");
    checkMpi();
}
void CompilerDetector::checkCudaCpu() {
    auto &cuda = configuration_.cudaCpu;
    cuda.path = configuration_.compilerPath;
    const auto generated = CudaCpuTranslator{}.translate(QStringLiteral(R"CPP(
__global__ void probe(int *out) { out[threadIdx.x] = int(threadIdx.x) * 2; }
int main() { int out[2]{}; probe<<<1, 2>>>(out); return out[1] == 2 ? 0 : 1; }
)CPP"));
    QFile header(":/cuda-cpu/parallellab_cuda_cpu.h");
    if (!generated.error.isEmpty() || !header.open(QIODevice::ReadOnly) ||
        !writeProbe(temporary_->filePath("parallellab_cuda_cpu.h"), header.readAll()) ||
        !writeProbe(temporary_->filePath("cuda-probe.cpp"), generated.source.toUtf8())) {
        cuda.diagnostic = QStringLiteral(
            "Не удалось подготовить пробу CPU-транслятора. Проверьте сборку и доступ к временному каталогу.");
        if (!generated.error.isEmpty())
            cuda.diagnostic += ' ' + generated.error;
        checkOpenMp();
        return;
    }
    phase_ = Phase::CompileCudaCpu;
    runner_.start(configuration_.compilerPath, {"-std=c++17", "cuda-probe.cpp", "-o", "cuda-probe.exe"},
                  temporary_->path(), compilationTimeoutMs, environment_);
}
void CompilerDetector::checkOpenMp() {
    configuration_.openMp.path = configuration_.compilerPath;
    if (!writeProbe(temporary_->filePath("openmp.cpp"), R"CPP(#include <omp.h>
#include <cstdio>
int main() {
    int threads = 0;
    #pragma omp parallel num_threads(2)
    {
        #pragma omp single
        threads = omp_get_num_threads();
    }
    if (threads != 2) return 1;
    std::printf("%d\n", _OPENMP);
    return 0;
}
)CPP")) {
        configuration_.openMp.diagnostic = QStringLiteral("Не удалось записать исходник пробы OpenMP.");
        checkMpi();
        return;
    }
    phase_ = Phase::CompileOpenMp;
    runner_.start(configuration_.compilerPath,
                  {cppStandardFlag(configuration_.gccCppStandard), "-fopenmp", "openmp.cpp", "-o", "openmp.exe"},
                  temporary_->path(), compilationTimeoutMs, environment_);
}
void CompilerDetector::checkMpi() {
    auto &mpi = configuration_.mpi;
#ifdef Q_OS_WIN
    mpi.path = QStandardPaths::findExecutable("mpiexec");
    const auto msmBin = qEnvironmentVariable("MSMPI_BIN");
    if (mpi.path.isEmpty() && !msmBin.isEmpty())
        mpi.path = QStandardPaths::findExecutable("mpiexec", {msmBin});
    const QStringList args{"/?"};
#else
    mpi.path = QStandardPaths::findExecutable("mpiexec.openmpi");
    if (mpi.path.isEmpty())
        mpi.path = QStandardPaths::findExecutable("mpiexec");
    if (mpi.path.isEmpty())
        mpi.path = QStandardPaths::findExecutable("mpirun");
    const QStringList args{"--version"};
#endif
    if (mpi.path.isEmpty()) {
        mpi.diagnostic = QStringLiteral("Не найдено средство запуска MPI (mpiexec или mpirun).");
        finish();
        return;
    }
    QString versionTool = mpi.path;
#ifndef Q_OS_WIN
    const QFileInfo launcher(mpi.path);
    // Пакетный mpiexec может зависеть от отсутствующих файлов справки PRRTE для --version.
    const auto target = QFileInfo(launcher.canonicalFilePath());
    if (target.fileName() == "mpirun.openmpi") {
        const auto info = QStandardPaths::findExecutable("ompi_info", {target.absolutePath()});
        if (!info.isEmpty())
            versionTool = info;
    }
#endif
    phase_ = Phase::IdentifyMpi;
    runner_.start(versionTool, args, QFileInfo(versionTool).absolutePath(), probeTimeoutMs);
}
void CompilerDetector::finish() {
    if (configuration_.mpi.available) {
#ifdef Q_OS_WIN
        const auto include = qEnvironmentVariable("MSMPI_INC");
        const auto library = qEnvironmentVariable("MSMPI_LIB64");
        const auto header = QDir(include).filePath("mpi.h");
        const auto importLibrary = QDir(library).filePath("msmpi.lib");
        if (!include.isEmpty() && QFileInfo(header).isFile() && QFileInfo(header).isReadable())
            configuration_.mpiIncludeDirectory = QDir(include).absolutePath();
        if (!library.isEmpty() && QFileInfo(importLibrary).isFile() && QFileInfo(importLibrary).isReadable())
            configuration_.mpiLibraryFile = QFileInfo(importLibrary).absoluteFilePath();
#else
        const QStringList directories{QFileInfo(configuration_.mpi.path).absolutePath()};
        configuration_.mpiCompilerWrapper = QStandardPaths::findExecutable("mpic++.openmpi", directories);
        if (configuration_.mpiCompilerWrapper.isEmpty())
            configuration_.mpiCompilerWrapper = QStandardPaths::findExecutable("mpic++", directories);
#endif
    }
    phase_ = Phase::Idle;
    temporary_.reset();
    emit finished(configuration_);
}
void CompilerDetector::step(const ProcessOutcome &o) {
    const auto error = probeFailure(o);
    if (phase_ == Phase::CompileCudaCpu || phase_ == Phase::RunCudaCpu) {
        if (phase_ == Phase::CompileCudaCpu && error.isEmpty()) {
            phase_ = Phase::RunCudaCpu;
            runner_.start(temporary_->filePath("cuda-probe.exe"), {}, temporary_->path(), probeTimeoutMs,
                          environment_);
            return;
        }
        auto &cuda = configuration_.cudaCpu;
        cuda.available = error.isEmpty();
        cuda.diagnostic = cuda.available
                              ? QStringLiteral("Трансляция, сборка C++17 и вычисление на CPU проверены.")
                              : QStringLiteral("Проба CPU-транслятора завершилась ошибкой. Проверьте GCC и "
                                               "доступ к временному каталогу. ") +
                                    error;
        checkOpenMp();
        return;
    }
    if (phase_ == Phase::IdentifyMpi) {
        auto &mpi = configuration_.mpi;
        if (error.isEmpty()) {
            const auto version =
                QString::fromLocal8Bit(o.standardOutput).trimmed().section('\n', 0, 0).trimmed();
#ifdef Q_OS_WIN
            mpi.available = version.contains("Microsoft MPI", Qt::CaseInsensitive);
#else
            mpi.available = version.contains("Open MPI", Qt::CaseInsensitive);
#endif
            if (mpi.available)
                mpi.version = version;
        }
        mpi.diagnostic = mpi.available      ? QStringLiteral("Средство запуска MPI обнаружено.")
                         : !error.isEmpty() ? QStringLiteral("Проверка MPI завершилась ошибкой. ") + error
                                            : QStringLiteral("Версия средства запуска MPI не распознана.");
        finish();
        return;
    }
    if (phase_ == Phase::CompileOpenMp || phase_ == Phase::RunOpenMp) {
        if (phase_ == Phase::CompileOpenMp && error.isEmpty()) {
            phase_ = Phase::RunOpenMp;
            auto openMpEnvironment = environment_;
            openMpEnvironment.insert("OMP_DYNAMIC", "FALSE");
            openMpEnvironment.insert("OMP_NUM_THREADS", "2");
            openMpEnvironment.insert("OMP_THREAD_LIMIT", "2");
            runner_.start(temporary_->filePath("openmp.exe"), {}, temporary_->path(), probeTimeoutMs,
                          openMpEnvironment);
            return;
        }
        auto &openMp = configuration_.openMp;
        const int api = o.standardOutput.trimmed().toInt();
        openMp.available = error.isEmpty() && api > 0;
        if (openMp.available)
            openMp.version = QStringLiteral("_OPENMP %1").arg(api);
        openMp.diagnostic = openMp.available ? QStringLiteral("Проба с двумя потоками прошла.")
                            : !error.isEmpty()
                                ? QStringLiteral("Проверка OpenMP завершилась ошибкой. ") + error
                                : QStringLiteral("Проба не вернула версию OpenMP.");
        checkMpi();
        return;
    }
    if (!error.isEmpty()) {
        compilerFailed(QStringLiteral("Проверка GCC завершилась ошибкой. ") + error);
        return;
    }
    if (phase_ == Phase::IdentifyCompiler) {
        configuration_.compilerVersion =
            QString::fromLocal8Bit(o.standardOutput).section('\n', 0, 0).trimmed();
        if (!configuration_.compilerVersion.contains("g++", Qt::CaseInsensitive) &&
            !configuration_.compilerVersion.contains("GCC")) {
            compilerFailed(QStringLiteral("Выбранный инструмент не идентифицирован как GCC."));
            return;
        }
        temporary_ = std::make_unique<QTemporaryDir>();
        const auto standard = configuration_.gccCppStandard;
        const QByteArray probe = standard == CppStandard::Cpp20
            ? "#include <span>\n#include <concepts>\nstatic_assert(std::integral<int>);\n"
              "int main(){int a[]{1,2};return std::span(a).size()==2?0:1;}\n"
            : "#include <optional>\nint main(){return std::optional<int>{1}.value()-1;}\n";
        if (!temporary_->isValid() || !writeProbe(temporary_->filePath("probe.cpp"), probe)) {
            compilerFailed(QStringLiteral("Не удалось записать исходник пробы %1.").arg(cppStandardName(standard)));
            return;
        }
        phase_ = Phase::CompileCpp;
        runner_.start(configuration_.compilerPath, {cppStandardFlag(standard), "probe.cpp", "-o", "probe.exe"},
                      temporary_->path(), compilationTimeoutMs, environment_);
    } else if (phase_ == Phase::CompileCpp) {
        phase_ = Phase::RunCpp;
        runner_.start(temporary_->filePath("probe.exe"), {}, temporary_->path(), probeTimeoutMs,
                      environment_);
    } else if (phase_ == Phase::RunCpp) {
        configuration_.available = true;
        configuration_.diagnostic = QStringLiteral("Компиляция и выполнение %1 проверены.")
                                        .arg(cppStandardName(configuration_.gccCppStandard));
        checkCudaCpu();
    }
}
} // namespace pl
