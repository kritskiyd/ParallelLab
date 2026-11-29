#pragma once
#include "domain/Models.h"
#include <QWidget>

class QComboBox;
class QLabel;
class QScrollArea;
class QTableWidget;

namespace pl {
class RunChartWidget;
class RunAnalysisWidget : public QWidget {
  public:
    explicit RunAnalysisWidget(QWidget *parent = nullptr);
    void setRuns(const QVector<RunResult> &runs);

  private:
    struct PlotRow {
        Technology technology;
        int size;
        std::optional<int> workers;
        std::optional<double> time, speedup, efficiency;
        bool comparableAtSameSize, comparableAtDifferentSizes;
    };

    void updateSelection();
    void showConditions();
    void updateChart();

    QVector<RunResult> runs_;
    QStringList measurementIssues_;
    QList<int> selected_;
    QVector<PlotRow> plotRows_;
    QTableWidget *available_, *comparison_;
    QComboBox *baseline_;
    QComboBox *horizontalAxis_, *verticalAxis_;
    QLabel *prompt_, *comparisonEmpty_, *conditions_;
    QScrollArea *conditionScroll_;
    QLabel *pointCount_;
    RunChartWidget *chart_;
};
} // namespace pl
