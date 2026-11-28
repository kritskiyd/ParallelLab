#pragma once
#include "domain/Models.h"
#include <QWidget>

class QComboBox;
class QLabel;
class QTableWidget;

namespace pl {
class RunAnalysisWidget : public QWidget {
  public:
    explicit RunAnalysisWidget(QWidget *parent = nullptr);
    void setRuns(const QVector<RunResult> &runs);

  private:
    void updateSelection();
    void showConditions();

    QVector<RunResult> runs_;
    QStringList measurementIssues_;
    QList<int> selected_;
    QTableWidget *available_, *comparison_;
    QComboBox *baseline_;
    QLabel *prompt_, *conditions_;
};
} // namespace pl
