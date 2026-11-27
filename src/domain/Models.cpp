#include "Models.h"
#include <QJsonArray>
#include <QUuid>
namespace pl {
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
    return object;
}
bool RunConfiguration::hasValidParallelism(Technology technology) const {
    return (technology != Technology::OpenMP || openMpThreads.value_or(0) > 0) &&
           (technology != Technology::MPI || mpiProcesses.value_or(0) > 0);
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
