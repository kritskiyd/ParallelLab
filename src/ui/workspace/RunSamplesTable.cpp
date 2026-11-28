#include "RunSamplesTable.h"
#include <QTableWidget>
#include <algorithm>

namespace pl {
void fillRunSamplesTable(QTableWidget &table, const QVector<RunSample> &samples, int plannedRepetitions,
                         bool finished, int activeRepetition) {
    const int count = plannedRepetitions > 0 ? plannedRepetitions : static_cast<int>(samples.size());
    table.setRowCount(count);
    const auto displayTime = [](const std::optional<double> &milliseconds, const QString &fallback) {
        return milliseconds ? QString::number(*milliseconds, 'f', 3) : fallback;
    };
    for (int row = 0; row < count; ++row) {
        const int repetition = plannedRepetitions > 0 ? row + 1 : samples.at(row).repetitionIndex;
        const auto sample =
            plannedRepetitions > 0
                ? std::find_if(samples.cbegin(), samples.cend(),
                               [repetition](const RunSample &s) { return s.repetitionIndex == repetition; })
                : samples.cbegin() + row;
        const bool hasSample = sample != samples.cend();
        QString status;
        if (hasSample)
            status = stateName(sample->status);
        else if (repetition == activeRepetition)
            status = QStringLiteral("Выполняется");
        else
            status = finished ? QStringLiteral("Не выполнено") : QStringLiteral("Запланировано");
        const QStringList cells{
            QString::number(repetition), status,
            hasSample ? QString::number(sample->exitCode) : QStringLiteral("—"),
            hasSample ? displayTime(sample->executionTimeMs, QStringLiteral("Нет измерения"))
                      : QStringLiteral("—"),
            hasSample ? displayTime(sample->processElapsedMs, QStringLiteral("Неизвестно"))
                      : QStringLiteral("—")};
        for (int column = 0; column < cells.size(); ++column)
            table.setItem(row, column, new QTableWidgetItem(cells.at(column)));
    }
}
} // namespace pl
