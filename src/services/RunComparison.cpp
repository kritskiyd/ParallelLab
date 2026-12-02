#include "RunComparison.h"
#include <QSet>
#include <algorithm>
#include <cmath>

namespace pl {
namespace {
bool hasVerificationInEveryRepeat(const RunResult &result) {
    const auto header = QStringLiteral("[Повтор ");
    const auto check = QStringLiteral("verification=");
    int currentRepeat = 0;
    QSet<int> verified;
    for (const auto &raw : result.standardOutput.split('\n')) {
        const auto line = raw.trimmed();
        if (line.startsWith(header) && line.endsWith(']')) {
            currentRepeat = line.mid(header.size(), line.size() - header.size() - 1).toInt();
        } else if (line.startsWith(check)) {
            if (line.mid(check.size()) != "OK")
                return false;
            if (currentRepeat >= 1 && currentRepeat <= result.configuration.repetitions)
                verified.insert(currentRepeat);
        }
    }
    return verified.size() == result.configuration.repetitions;
}

bool hasKnownSystem(const SystemSnapshot &snapshot) {
    return !snapshot.cpuModel.isEmpty() && !snapshot.architecture.isEmpty() && snapshot.logicalCores > 0 &&
           !snapshot.osName.isEmpty() && !snapshot.osVersion.isEmpty();
}
} // namespace

bool supportsComparison(Technology technology) {
    return technology == Technology::Sequential || technology == Technology::OpenMP ||
           technology == Technology::MPI || technology == Technology::CudaTranslator ||
           technology == Technology::CudaNative;
}

QString measurementIssue(const RunResult &result) {
    if (!supportsComparison(result.technology))
        return QStringLiteral("Технология недоступна для сравнения.");
    if (result.status != ExecutionState::Completed || result.exitCode != 0)
        return QStringLiteral("Запуск не завершён успешно.");
    if (!result.representativeTimeMs || !std::isfinite(*result.representativeTimeMs) ||
        *result.representativeTimeMs <= 0)
        return QStringLiteral("Положительное измерение времени отсутствует.");
    if (!result.configuration.hasValidRepetitions() ||
        result.samples.size() != result.configuration.repetitions ||
        std::any_of(result.samples.cbegin(), result.samples.cend(), [](const RunSample &sample) {
            return sample.status != ExecutionState::Completed || !sample.executionTimeMs ||
                   !std::isfinite(*sample.executionTimeMs) || *sample.executionTimeMs < 0;
        }))
        return QStringLiteral("Сохранённые измерения повторов неполны.");
    if (!hasVerificationInEveryRepeat(result))
        return QStringLiteral("Нет подтверждения корректности каждого повтора.");
    return {};
}

QString comparisonIssue(const RunResult &reference, const RunResult &result, bool allowDifferentSizes) {
    if (reference.experimentId.isEmpty() || reference.experimentId != result.experimentId)
        return QStringLiteral("Записи относятся к разным экспериментам.");
    const auto &base = reference.configuration;
    const auto &configuration = result.configuration;
    if (!allowDifferentSizes && base.size != configuration.size)
        return QStringLiteral("Различается размер задачи (N = %1 и N = %2).").arg(base.size).arg(configuration.size);
    if (base.arguments != configuration.arguments)
        return QStringLiteral("Различаются аргументы запуска.");
    if (base.repetitions != configuration.repetitions)
        return QStringLiteral("Различается число повторов.");
    if (base.environment != configuration.environment)
        return QStringLiteral("Различаются среды выполнения.");
    const auto &left = reference.snapshot;
    const auto &right = result.snapshot;
    const bool leftGpu = reference.technology == Technology::CudaNative;
    const bool rightGpu = result.technology == Technology::CudaNative;
    const auto leftDevice = left.toolVersions.value("cudaDevice").toString();
    const auto rightDevice = right.toolVersions.value("cudaDevice").toString();
    if (!hasKnownSystem(left) || !hasKnownSystem(right) || reference.compilerVersion.isEmpty() ||
        result.compilerVersion.isEmpty())
        return QStringLiteral("Недостаточно сведений о системе или компиляторе.");
    if (left.cpuModel != right.cpuModel || left.logicalCores != right.logicalCores ||
        left.architecture != right.architecture || left.osName != right.osName ||
        left.osVersion != right.osVersion)
        return QStringLiteral("Различаются характеристики системы.");
    if ((leftGpu && leftDevice.isEmpty()) || (rightGpu && rightDevice.isEmpty()))
        return QStringLiteral("Не сохранены сведения об устройстве CUDA.");
    if (leftGpu && rightGpu && leftDevice != rightDevice)
        return QStringLiteral("Различаются устройства или драйверы CUDA.");
    if (leftGpu == rightGpu && reference.compilerVersion != result.compilerVersion)
        return QStringLiteral("Различаются версии компилятора.");
    return {};
}

std::optional<double> computeSpeedup(const RunResult &sequential, const RunResult &parallel) {
    if (sequential.technology != Technology::Sequential || parallel.technology == Technology::Sequential ||
        !measurementIssue(sequential).isEmpty() || !measurementIssue(parallel).isEmpty() ||
        !comparisonIssue(sequential, parallel).isEmpty())
        return std::nullopt;
    const double speedup = *sequential.representativeTimeMs / *parallel.representativeTimeMs;
    return std::isfinite(speedup) && speedup > 0 ? std::optional<double>{speedup} : std::nullopt;
}

std::optional<int> parallelWorkers(const RunResult &run) {
    std::optional<int> workers;
    if (run.technology == Technology::OpenMP)
        workers = run.configuration.openMpThreads;
    if (run.technology == Technology::MPI)
        workers = run.configuration.mpiProcesses;
    return workers.value_or(0) > 0 ? workers : std::nullopt;
}

std::optional<double> computeEfficiencyPercent(const RunResult &run, std::optional<double> speedup) {
    const auto workers = parallelWorkers(run);
    if (!workers || !speedup || !std::isfinite(*speedup) || *speedup <= 0)
        return std::nullopt;
    const auto percent = (*speedup / *workers) * 100;
    return std::isfinite(percent) && percent > 0 ? std::optional<double>{percent} : std::nullopt;
}
} // namespace pl
