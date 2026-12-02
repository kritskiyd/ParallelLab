#include "Models.h"
#include <QJsonArray>
#include <QUuid>
#include <algorithm>
namespace pl {
CudaCppStandard cudaCppStandardFromValue(int value) {
    return value == 20 ? CudaCppStandard::Cpp20 : CudaCppStandard::Cpp17;
}
QString cppStandardName(CppStandard standard) {
    return QStringLiteral("C++%1").arg(static_cast<int>(standard));
}
QString newId() {
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}
QString technologyName(Technology t) {
    switch (t) {
    case Technology::Sequential:
        return QStringLiteral("Sequential C++");
    case Technology::OpenMP:
        return QStringLiteral("OpenMP");
    case Technology::MPI:
        return QStringLiteral("MPI");
    case Technology::CudaTranslator:
        return QStringLiteral("CUDA-транслятор / CPU");
    case Technology::CudaNative:
        return QStringLiteral("CUDA Native");
    }
    return {};
}
QString computeModeName(Technology technology) {
    switch (technology) {
    case Technology::Sequential:
    case Technology::OpenMP:
    case Technology::MPI:
    case Technology::CudaTranslator:
        return QStringLiteral("CPU");
    case Technology::CudaNative:
        return QStringLiteral("GPU");
    }
    return QStringLiteral("Неизвестно");
}
QString stateName(ExecutionState s) {
    switch (s) {
    case ExecutionState::Idle:
        return QStringLiteral("Готово");
    case ExecutionState::Compiling:
        return QStringLiteral("Компиляция");
    case ExecutionState::Running:
        return QStringLiteral("Выполнение");
    case ExecutionState::Completed:
        return QStringLiteral("Успешно");
    case ExecutionState::Failed:
        return QStringLiteral("Ошибка");
    case ExecutionState::Cancelled:
        return QStringLiteral("Отменено");
    case ExecutionState::TimedOut:
        return QStringLiteral("Тайм-аут");
    }
    return {};
}
QString executionEnvironmentName(ExecutionEnvironment environment) {
    switch (environment) {
    case ExecutionEnvironment::Native:
        return QStringLiteral("Native");
    case ExecutionEnvironment::Docker:
        return QStringLiteral("Docker");
    }
    return {};
}
bool CudaLaunchDimensions::isValid() const {
    const auto validAxis = [](int axis) { return axis >= 1 && axis <= 65535; };
    if (!std::all_of(grid.begin(), grid.end(), validAxis) ||
        !std::all_of(block.begin(), block.end(), validAxis))
        return false;
    const auto gridVolume = quint64(grid[0]) * grid[1] * grid[2];
    const auto blockVolume = quint64(block[0]) * block[1] * block[2];
    return blockVolume <= 1024 && gridVolume <= 16777216 / blockVolume;
}
QJsonObject CudaLaunchDimensions::toJson() const {
    return {{"grid", QJsonArray{grid[0], grid[1], grid[2]}},
            {"block", QJsonArray{block[0], block[1], block[2]}}};
}
std::optional<CudaLaunchDimensions> CudaLaunchDimensions::fromJson(const QJsonObject &object) {
    const auto gridValues = object.value("grid").toArray();
    const auto blockValues = object.value("block").toArray();
    if (gridValues.size() != 3 || blockValues.size() != 3)
        return std::nullopt;
    CudaLaunchDimensions dimensions;
    for (int axis = 0; axis < 3; ++axis) {
        dimensions.grid[axis] = gridValues[axis].toInt();
        dimensions.block[axis] = blockValues[axis].toInt();
    }
    return dimensions.isValid() ? std::optional<CudaLaunchDimensions>{dimensions} : std::nullopt;
}
QJsonObject RunConfiguration::toJson() const {
    QJsonObject object{
        {"executionEnvironment", environment == ExecutionEnvironment::Docker ? "docker" : "native"},
        {"size", size},
        {"repetitions", repetitions},
        {"timeoutMs", timeoutMs},
        {"arguments", QJsonArray::fromStringList(arguments)},
        {"metric", "wall-clock process time"}};
    if (openMpThreads)
        object["openMpThreads"] = *openMpThreads;
    if (mpiProcesses)
        object["mpiProcesses"] = *mpiProcesses;
    if (cudaLaunch)
        object["cudaLaunch"] = cudaLaunch->toJson();
    return object;
}
bool RunConfiguration::hasValidParallelism(Technology technology) const {
    return (technology != Technology::OpenMP || openMpThreads.value_or(0) > 0) &&
           (technology != Technology::MPI || mpiProcesses.value_or(0) > 0) &&
           (technology != Technology::CudaTranslator || !cudaLaunch || cudaLaunch->isValid());
}
QJsonObject SystemSnapshot::toJson() const {
    QJsonObject o{{"cpuModel", cpuModel},
                  {"logicalCores", logicalCores},
                  {"gpuModel", gpuModel},
                  {"osName", osName},
                  {"osVersion", osVersion},
                  {"architecture", architecture},
                  {"capturedAt", capturedAt.toString(Qt::ISODateWithMs)}};
    if (physicalCores)
        o["physicalCores"] = *physicalCores;
    if (ramBytes)
        o["ramBytes"] = static_cast<double>(*ramBytes);
    if (nvidiaGpuDetected)
        o["nvidiaGpuDetected"] = *nvidiaGpuDetected;
    if (!toolVersions.isEmpty())
        o["toolVersions"] = toolVersions;
    return o;
}
} // namespace pl
