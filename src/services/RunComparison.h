#pragma once
#include "domain/Models.h"

namespace pl {
bool supportsComparison(Technology technology);
QString measurementIssue(const RunResult &result);
QString comparisonIssue(const RunResult &reference, const RunResult &result);
std::optional<double> computeSpeedup(const RunResult &sequential, const RunResult &parallel);
} // namespace pl
