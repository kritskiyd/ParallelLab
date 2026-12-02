#pragma once
#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QMetaType>
#include <QStringList>
#include <QVector>
#include <array>
#include <optional>

namespace pl {
enum class Technology { Sequential, OpenMP, MPI, CudaTranslator, CudaNative };
enum class CppStandard { Cpp17 = 17, Cpp20 = 20 };
using CudaCppStandard = CppStandard;
CudaCppStandard cudaCppStandardFromValue(int value);
QString cppStandardName(CppStandard standard);
inline QString cudaCppStandardName(CudaCppStandard standard) { return cppStandardName(standard); }
inline CppStandard gccCppStandardFromValue(int value) {
    return value == 17 ? CppStandard::Cpp17 : CppStandard::Cpp20;
}
inline QString cppStandardFlag(CppStandard standard) {
    return QStringLiteral("-std=") + cppStandardName(standard).toLower();
}
enum class ExecutionEnvironment { Native, Docker };
enum class ExecutionState { Idle, Compiling, Running, Completed, Failed, Cancelled, TimedOut };
QString technologyName(Technology technology);
QString computeModeName(Technology technology);
QString executionEnvironmentName(ExecutionEnvironment environment);
QString stateName(ExecutionState state);
QString newId();
struct Implementation {
    QString id;
    Technology technology = Technology::Sequential;
    QStringList sourceFiles;
    QStringList sourceDirectories{};
    QString name{};
    QString displayName() const { return name.isEmpty() ? technologyName(technology) : name; }
    bool operator==(const Implementation &) const = default;
};
struct Experiment {
    QString id, name, description;
    QString task = QStringLiteral("matrix_multiplication");
    QString directory;
    QDateTime createdAt, updatedAt;
    QVector<Implementation> implementations;
    int formatVersion = 1;
};
struct CudaLaunchDimensions {
    std::array<int, 3> grid{1, 1, 1};
    std::array<int, 3> block{1, 1, 1};
    bool isValid() const;
    QJsonObject toJson() const;
    static std::optional<CudaLaunchDimensions> fromJson(const QJsonObject &object);
};
struct RunConfiguration {
    static constexpr int maxSize = 4096;
    static constexpr int maxRepetitions = 30;
    ExecutionEnvironment environment = ExecutionEnvironment::Native;
    int size = 100;
    int repetitions = 1;
    int timeoutMs = 10000;
    QStringList arguments;
    std::optional<int> openMpThreads;
    std::optional<int> mpiProcesses;
    std::optional<CudaLaunchDimensions> cudaLaunch;
    bool hasValidSize() const { return size >= 1 && size <= maxSize; }
    bool hasValidRepetitions() const { return repetitions >= 1 && repetitions <= maxRepetitions; }
    bool hasValidParallelism(Technology technology) const;
    QJsonObject toJson() const;
};
struct SystemSnapshot {
    QString id, cpuModel;
    int logicalCores = 0;
    std::optional<int> physicalCores;
    std::optional<qint64> ramBytes;
    QString gpuModel, osName, osVersion, architecture;
    std::optional<bool> nvidiaGpuDetected;
    QJsonObject toolVersions;
    QDateTime capturedAt;
    QJsonObject toJson() const;
};
struct ToolchainConfiguration {
    struct Capability {
        QString path, version, diagnostic;
        bool available = false;
    };
    QString compilerPath, compilerVersion;
    bool available = false;
    QString diagnostic;
    Capability openMp, mpi, cudaCpu, cudaNative;
    QHash<QString, QString> cudaNativeEnvironment;
    QString cudaNativeDevice;
    CudaCppStandard cudaCppStandard = CudaCppStandard::Cpp17;
    CppStandard gccCppStandard = CppStandard::Cpp20;
    QString mpiCompilerWrapper, mpiIncludeDirectory, mpiLibraryFile;
    bool hasMpiBuildTools() const {
        return !mpiCompilerWrapper.isEmpty() || (!mpiIncludeDirectory.isEmpty() && !mpiLibraryFile.isEmpty());
    }
};
struct RunSample {
    int repetitionIndex = 0;
    std::optional<double> executionTimeMs;
    std::optional<double> processElapsedMs;
    ExecutionState status = ExecutionState::Idle;
    int exitCode = -1;
};
struct RunResult {
    QString id, experimentId, implementationId, experimentName;
    QString seriesId;
    Technology technology = Technology::Sequential;
    RunConfiguration configuration;
    QString sourceHash, sourceDirectory, compilerName, compilerVersion;
    QStringList compilerFlags;
    SystemSnapshot snapshot;
    ExecutionState status = ExecutionState::Idle;
    bool savedInHistory = false;
    std::optional<double> representativeTimeMs;
    int exitCode = -1;
    QString standardOutput, standardError, buildOutput;
    QVector<RunSample> samples;
    QDateTime createdAt;
};
} // namespace pl
Q_DECLARE_METATYPE(pl::ExecutionState)
Q_DECLARE_METATYPE(pl::RunResult)
