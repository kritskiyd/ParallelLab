#pragma once
#include "domain/Models.h"

namespace pl {
bool supportsComparison(Technology technology);
QString measurementIssue(const RunResult &result);
QString comparisonIssue(const RunResult &reference, const RunResult &result,
                        bool allowDifferentSizes = false);
std::optional<double> computeSpeedup(const RunResult &sequential, const RunResult &parallel);
std::optional<int> parallelWorkers(const RunResult &run);
std::optional<double> computeEfficiencyPercent(const RunResult &run, std::optional<double> speedup);
} // namespace pl
