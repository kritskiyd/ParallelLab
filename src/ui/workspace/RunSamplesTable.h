#pragma once
#include "domain/Models.h"

class QTableWidget;

namespace pl {
void fillRunSamplesTable(QTableWidget &table, const QVector<RunSample> &samples, int plannedRepetitions = 0,
                         bool finished = true, int activeRepetition = 0);
} // namespace pl
