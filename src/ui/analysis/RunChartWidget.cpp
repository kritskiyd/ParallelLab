#include "RunChartWidget.h"
#include <QPainter>
#include <QSet>
#include <algorithm>
#include <array>

namespace pl {
namespace {
const std::array technologies{Technology::Sequential, Technology::OpenMP, Technology::MPI,
                              Technology::CudaTranslator};
const std::array colors{QColor("#2359ba"), QColor("#994b19"), QColor("#087563"), QColor("#7841a2")};
const QStringList symbols{QStringLiteral("●"), QStringLiteral("■"), QStringLiteral("◆"), QStringLiteral("▲")};

void drawMarker(QPainter &painter, const QPointF &center, int series) {
    painter.setBrush(colors[series]);
    painter.setPen(Qt::NoPen);
    constexpr double offset = 4.5;
    if (series == 0) {
        painter.drawEllipse(center, offset, offset);
    } else if (series == 1) {
        painter.drawRect(QRectF(center - QPointF(offset, offset), QSizeF(offset * 2, offset * 2)));
    } else if (series == 2) {
        painter.drawPolygon(
            QPolygonF(QList<QPointF>{center + QPointF(0, -offset), center + QPointF(offset, 0),
                                     center + QPointF(0, offset), center + QPointF(-offset, 0)}));
    } else {
        painter.drawPolygon(
            QPolygonF(QList<QPointF>{center + QPointF(0, -offset), center + QPointF(offset, offset),
                                     center + QPointF(-offset, offset)}));
    }
}
} // namespace

RunChartWidget::RunChartWidget(QWidget *parent) : QWidget(parent) {
    setObjectName("analysisChart");
    setAccessibleName(QStringLiteral("График измерений"));
    setMinimumHeight(180);
}

void RunChartWidget::setData(QString horizontalAxis, QString verticalAxis, QVector<RunPlotPoint> points) {
    horizontalAxis_ = std::move(horizontalAxis);
    verticalAxis_ = std::move(verticalAxis);
    points_ = std::move(points);
    setAccessibleDescription(
        QStringLiteral("%1. %2. Точек: %3.").arg(horizontalAxis_, verticalAxis_).arg(points_.size()));
    update();
}

QString RunChartWidget::legend() const {
    QSet<Technology> observed;
    for (const auto &point : points_)
        observed.insert(point.technology);
    QStringList labels;
    for (int i = 0; i < int(technologies.size()); ++i) {
        const auto technology = technologies[i];
        if (!observed.contains(technology))
            continue;
        const auto text = technology == Technology::CudaTranslator
                              ? technologyName(technology)
                              : technologyName(technology) + " / " + computeModeName(technology);
        labels.append(symbols.at(i) + " " + text);
    }
    return labels.join(QStringLiteral("     "));
}

void RunChartWidget::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const auto foreground = palette().color(QPalette::WindowText);
    painter.setPen(foreground);
    if (points_.isEmpty()) {
        painter.drawText(rect(), Qt::AlignCenter, QStringLiteral("Нет измерений для выбранных осей."));
        return;
    }
    const QRectF plot = QRectF(rect()).adjusted(76, 12, -36, -49);
    if (plot.width() < 60 || plot.height() < 45)
        return;
    double xMin = points_.first().value.x();
    double xMax = xMin;
    double yMax = points_.first().value.y();
    for (const auto &point : points_) {
        xMin = qMin(xMin, point.value.x());
        xMax = qMax(xMax, point.value.x());
        yMax = qMax(yMax, point.value.y());
    }
    const auto gridColor = palette().color(QPalette::Midlight);
    const int ticks = 4;
    for (int tick = 0; tick <= ticks; ++tick) {
        const double fraction = double(tick) / ticks;
        const double y = plot.bottom() - fraction * plot.height();
        painter.setPen(gridColor);
        painter.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
        painter.setPen(foreground);
        painter.drawText(QRectF(23, y - 9, plot.left() - 28, 18), Qt::AlignVCenter | Qt::AlignRight,
                         QString::number(yMax * fraction, 'g', 4));
        if (xMin != xMax || tick == ticks / 2) {
            const double x = plot.left() + fraction * plot.width();
            painter.drawText(QRectF(x - 31, plot.bottom() + 5, 62, 18), Qt::AlignCenter,
                             QString::number(xMin + (xMax - xMin) * fraction, 'g', 5));
        }
    }
    painter.drawLine(plot.bottomLeft(), plot.bottomRight());
    painter.drawLine(plot.bottomLeft(), plot.topLeft());
    painter.drawText(QRectF(plot.left(), plot.bottom() + 25, plot.width(), 20), Qt::AlignCenter,
                     horizontalAxis_);
    painter.save();
    painter.translate(7, plot.center().y());
    painter.rotate(-90);
    painter.drawText(QRectF(-plot.height() / 2, -4, plot.height(), 19), Qt::AlignCenter, verticalAxis_);
    painter.restore();
    for (const auto &point : points_) {
        const auto series = std::find(technologies.cbegin(), technologies.cend(), point.technology);
        if (series == technologies.cend())
            continue;
        const auto fraction = xMin == xMax ? 0.5 : (point.value.x() - xMin) / (xMax - xMin);
        drawMarker(painter,
                   QPointF(plot.left() + fraction * plot.width(),
                           plot.bottom() - (point.value.y() / yMax) * plot.height()),
                   static_cast<int>(series - technologies.cbegin()));
    }
}
} // namespace pl
