#pragma once
#include "domain/Models.h"
#include <QPointF>
#include <QWidget>

namespace pl {
struct RunPlotPoint {
    Technology technology;
    QPointF value;
    QString curveKey;
    QString details;
};

class RunChartWidget : public QWidget {
    Q_OBJECT
  public:
    explicit RunChartWidget(QWidget *parent = nullptr);
    void setData(QString horizontalAxis, QString verticalAxis, QVector<RunPlotPoint> points, QString emptyHint);
    const QVector<RunPlotPoint> &points() const { return points_; }
    QString legend() const;

  protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;

  private:
    QString horizontalAxis_, verticalAxis_, emptyHint_;
    QVector<RunPlotPoint> points_;
    QVector<QPointF> markerPositions_;
    int hoveredIndex_ = -1;
};
} // namespace pl
