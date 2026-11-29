#include "RunChartWidget.h"
#include "ui/theme/ThemeManager.h"
#include <QMouseEvent>
#include <QPainter>
#include <QSet>
#include <QToolTip>
#include <algorithm>
#include <array>
#include <cmath>

namespace pl {
namespace {
constexpr std::array technologies{Technology::Sequential, Technology::OpenMP, Technology::MPI,
                                  Technology::CudaTranslator};
constexpr std::array seriesRoles{ThemeRole::ChartSeries1, ThemeRole::ChartSeries2,
                                 ThemeRole::ChartSeries3, ThemeRole::ChartSeries4};
constexpr std::array lineStyles{Qt::SolidLine, Qt::DashLine, Qt::DotLine, Qt::DashDotLine};
const QStringList symbols{QStringLiteral("●"), QStringLiteral("■"), QStringLiteral("◆"), QStringLiteral("▲")};

int seriesIndexFor(Technology technology) {
    const auto it = std::find(technologies.cbegin(), technologies.cend(), technology);
    return it == technologies.cend() ? -1 : static_cast<int>(it - technologies.cbegin());
}

QColor seriesColor(int series) {
    if (series < 0 || series >= int(seriesRoles.size()))
        return ThemeManager::color(ThemeRole::Accent);
    return ThemeManager::color(seriesRoles[series]);
}

QString seriesLabel(Technology technology) {
    return technology == Technology::CudaTranslator
               ? technologyName(technology)
               : technologyName(technology) + QStringLiteral(" / ") + computeModeName(technology);
}

void drawMarker(QPainter &painter, const QPointF &center, int series, double radius, const QColor &haloColor) {
    const QColor fill = seriesColor(series);
    painter.setBrush(fill);
    painter.setPen(QPen(haloColor, 1.5));
    if (series == 0) {
        painter.drawEllipse(center, radius, radius);
    } else if (series == 1) {
        painter.drawRect(QRectF(center - QPointF(radius, radius), QSizeF(radius * 2.0, radius * 2.0)));
    } else if (series == 2) {
        const double d = radius * 1.15;
        painter.drawPolygon(QPolygonF({center + QPointF(0, -d), center + QPointF(d, 0),
                                       center + QPointF(0, d), center + QPointF(-d, 0)}));
    } else {
        const double h = radius * 1.1;
        painter.drawPolygon(QPolygonF({center + QPointF(0, -h), center + QPointF(h, h * 0.9),
                                       center + QPointF(-h, h * 0.9)}));
    }
}

double niceUpperBound(double maxVal, int intervals) {
    if (!std::isfinite(maxVal) || maxVal <= 0.0)
        return 1.0;
    const double rawStep = maxVal / std::max(1, intervals);
    const double magnitude = std::pow(10.0, std::floor(std::log10(rawStep)));
    const double normalized = rawStep / magnitude;
    double niceNormalized = 10.0;
    if (normalized <= 1.0)
        niceNormalized = 1.0;
    else if (normalized <= 1.5)
        niceNormalized = 1.5;
    else if (normalized <= 2.0)
        niceNormalized = 2.0;
    else if (normalized <= 2.5)
        niceNormalized = 2.5;
    else if (normalized <= 5.0)
        niceNormalized = 5.0;
    const double step = niceNormalized * magnitude;
    const double ceiling = std::ceil(maxVal / step) * step;
    return std::isfinite(ceiling) && ceiling >= maxVal ? ceiling : maxVal;
}

QString formatAxisNumber(double value, int precision) {
    return QString::number(value, 'g', precision);
}

bool sameX(double a, double b) {
    return std::abs(a - b) <= 1e-9 * std::max(1.0, std::max(std::abs(a), std::abs(b)));
}

struct ChartBounds {
    double xMin = 0.0;
    double xMax = 0.0;
    double yCeiling = 1.0;
    QRectF plotRect;
};

ChartBounds computeBounds(const QRectF &widgetRect, const QVector<RunPlotPoint> &points,
                          double headerBottom) {
    ChartBounds bounds;
    if (points.isEmpty())
        return bounds;
    bounds.xMin = points.first().value.x();
    bounds.xMax = bounds.xMin;
    double yMax = points.first().value.y();
    for (const auto &point : points) {
        bounds.xMin = qMin(bounds.xMin, point.value.x());
        bounds.xMax = qMax(bounds.xMax, point.value.x());
        yMax = qMax(yMax, point.value.y());
    }
    bounds.yCeiling = niceUpperBound(yMax, 4);
    const double top = std::max(headerBottom + ThemeManager::Space8, double(ThemeManager::Space16));
    bounds.plotRect = QRectF(widgetRect.left() + 82.0, top, widgetRect.width() - 82.0 - 24.0,
                             widgetRect.height() - top - 52.0);
    return bounds;
}

QPointF mapPoint(const QPointF &value, const ChartBounds &bounds) {
    const double innerPad = bounds.xMin == bounds.xMax ? 0.0 : 12.0;
    const double usableWidth = std::max(1.0, bounds.plotRect.width() - innerPad * 2.0);
    const double xFraction = bounds.xMin == bounds.xMax
                                 ? 0.5
                                 : (value.x() - bounds.xMin) / (bounds.xMax - bounds.xMin);
    const double x = bounds.plotRect.left() + innerPad + xFraction * usableWidth;
    const double yFraction = bounds.yCeiling > 0.0 ? std::clamp(value.y() / bounds.yCeiling, 0.0, 1.0) : 0.0;
    const double y = bounds.plotRect.bottom() - yFraction * bounds.plotRect.height();
    return {x, y};
}

double drawLegendHeader(QPainter &painter, const QRectF &cardRect, const QString &verticalAxis,
                        const QVector<RunPlotPoint> &points) {
    QSet<Technology> observed;
    for (const auto &point : points)
        observed.insert(point.technology);

    QFont metricFont = ThemeManager::baseFont();
    metricFont.setPixelSize(ThemeManager::FontSecondaryPx);
    metricFont.setWeight(QFont::DemiBold);

    QFont legendFont = ThemeManager::baseFont();
    legendFont.setPixelSize(ThemeManager::FontSmallPx);
    legendFont.setWeight(QFont::Medium);

    const double padX = ThemeManager::Space16;
    const double topY = cardRect.top() + ThemeManager::Space12;
    const QFontMetrics metricFm(metricFont);
    const QFontMetrics legendFm(legendFont);

    // Accent bar + active metric title on the left
    const QColor accent = ThemeManager::color(ThemeRole::Accent);
    painter.save();
    painter.setPen(Qt::NoPen);
    painter.setBrush(accent);
    painter.drawRoundedRect(QRectF(cardRect.left() + padX, topY + 2.0, 3.0, 14.0), 1.5, 1.5);
    painter.setFont(metricFont);
    painter.setPen(ThemeManager::color(ThemeRole::TextPrimary));
    const double metricLeft = cardRect.left() + padX + 9.0;
    const QString metricText = verticalAxis.isEmpty() ? QStringLiteral("График") : verticalAxis;
    const double metricWidth = metricFm.horizontalAdvance(metricText) + 12.0;
    painter.drawText(QRectF(metricLeft, topY, metricWidth, 18.0), Qt::AlignVCenter | Qt::AlignLeft,
                     metricText);

    // Legend items with line style + marker shape
    struct LegendEntry {
        int series;
        QString text;
        double width;
    };
    QVector<LegendEntry> entries;
    constexpr double swatchW = 20.0;
    constexpr double gap = 6.0;
    constexpr double itemSpacing = 14.0;
    double totalLegendW = 0.0;
    for (int i = 0; i < int(technologies.size()); ++i) {
        if (!observed.contains(technologies[i]))
            continue;
        const QString text = seriesLabel(technologies[i]);
        const double w = swatchW + gap + legendFm.horizontalAdvance(text);
        entries.append({i, text, w});
        totalLegendW += w + (entries.size() > 1 ? itemSpacing : 0.0);
    }

    const double availableRightW = cardRect.right() - padX - (metricLeft + metricWidth + 12.0);
    const bool singleRow = totalLegendW <= availableRightW;
    double curX = singleRow ? (cardRect.right() - padX - totalLegendW) : (cardRect.left() + padX);
    double curY = singleRow ? topY : (topY + 22.0);
    const double rightLimit = cardRect.right() - padX;
    const QColor surface = ThemeManager::color(ThemeRole::Surface);

    painter.setFont(legendFont);
    for (const auto &entry : entries) {
        if (!singleRow && curX > cardRect.left() + padX && curX + entry.width > rightLimit) {
            curX = cardRect.left() + padX;
            curY += 18.0;
        }
        const double cy = curY + 9.0;
        QPen linePen(seriesColor(entry.series), 2.0, lineStyles[entry.series]);
        linePen.setCapStyle(Qt::RoundCap);
        painter.setPen(linePen);
        painter.drawLine(QPointF(curX, cy), QPointF(curX + swatchW, cy));
        drawMarker(painter, QPointF(curX + swatchW * 0.5, cy), entry.series, 4.0, surface);

        painter.setPen(ThemeManager::color(ThemeRole::TextSecondary));
        painter.drawText(QRectF(curX + swatchW + gap, curY, entry.width - swatchW - gap + 2.0, 18.0),
                         Qt::AlignVCenter | Qt::AlignLeft, entry.text);
        curX += entry.width + itemSpacing;
    }

    const double bottomY = curY + 22.0;
    painter.setPen(QPen(ThemeManager::color(ThemeRole::ChartGrid), 1.0));
    painter.drawLine(QPointF(cardRect.left() + padX, bottomY), QPointF(cardRect.right() - padX, bottomY));
    painter.restore();
    return bottomY;
}
} // namespace

RunChartWidget::RunChartWidget(QWidget *parent) : QWidget(parent) {
    setObjectName("analysisChart");
    setAccessibleName(QStringLiteral("График измерений"));
    setMinimumHeight(210);
    setMouseTracking(true);
    setAttribute(Qt::WA_StyledBackground, true);
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, [this] { update(); });
}

void RunChartWidget::setData(QString horizontalAxis, QString verticalAxis, QVector<RunPlotPoint> points) {
    horizontalAxis_ = std::move(horizontalAxis);
    verticalAxis_ = std::move(verticalAxis);
    points_ = std::move(points);
    markerPositions_.clear();
    hoveredIndex_ = -1;
    setAccessibleDescription(
        QStringLiteral("%1. %2. Точек: %3. %4").arg(horizontalAxis_, verticalAxis_).arg(points_.size()).arg(legend()));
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
        labels.append(symbols.at(i) + QStringLiteral(" ") + seriesLabel(technology));
    }
    return labels.join(QStringLiteral("     "));
}

void RunChartWidget::mouseMoveEvent(QMouseEvent *event) {
    int nearest = -1;
    double bestDistSq = 18.0 * 18.0;
    for (int i = 0; i < markerPositions_.size(); ++i) {
        const QPointF delta = markerPositions_[i] - event->position();
        const double distSq = delta.x() * delta.x() + delta.y() * delta.y();
        if (distSq <= bestDistSq) {
            bestDistSq = distSq;
            nearest = i;
        }
    }

    if (nearest != hoveredIndex_) {
        hoveredIndex_ = nearest;
        update();
    }

    if (hoveredIndex_ >= 0) {
        const auto &pt = points_[hoveredIndex_];
        const QString tip = QStringLiteral("%1\n%2: %3\n%4: %5")
                                .arg(seriesLabel(pt.technology), horizontalAxis_,
                                     formatAxisNumber(pt.value.x(), 6), verticalAxis_,
                                     QString::number(pt.value.y(), 'f', 3));
        QToolTip::showText(event->globalPosition().toPoint(), tip, this);
    } else {
        QToolTip::hideText();
    }
}

void RunChartWidget::leaveEvent(QEvent *event) {
    QWidget::leaveEvent(event);
    if (hoveredIndex_ != -1) {
        hoveredIndex_ = -1;
        QToolTip::hideText();
        update();
    }
}

void RunChartWidget::paintEvent(QPaintEvent *) {
    markerPositions_.clear();
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    const QRectF card = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    const QColor surface = ThemeManager::color(ThemeRole::Surface);
    const QColor border = ThemeManager::color(ThemeRole::Border);
    const QColor textPrimary = ThemeManager::color(ThemeRole::TextPrimary);
    const QColor textSecondary = ThemeManager::color(ThemeRole::TextSecondary);
    const QColor textMuted = ThemeManager::color(ThemeRole::TextMuted);
    const QColor gridColor = ThemeManager::color(ThemeRole::ChartGrid);
    const QColor axisColor = ThemeManager::color(ThemeRole::ChartAxis);
    const QColor accentText = ThemeManager::color(ThemeRole::AccentText);

    painter.setBrush(surface);
    painter.setPen(QPen(border, 1.0));
    painter.drawRoundedRect(card, ThemeManager::RadiusLarge, ThemeManager::RadiusLarge);

    if (points_.isEmpty()) {
        const QRectF content = card.adjusted(ThemeManager::Space24, ThemeManager::Space16,
                                             -ThemeManager::Space24, -ThemeManager::Space16);
        QFont titleFont = ThemeManager::baseFont();
        titleFont.setPixelSize(ThemeManager::FontSectionTitlePx);
        titleFont.setWeight(QFont::DemiBold);

        QFont hintFont = ThemeManager::baseFont();
        hintFont.setPixelSize(ThemeManager::FontSecondaryPx);

        QString hint = QStringLiteral("Отметьте сопоставимые запуски в списке выше или выберите другую пару осей.");
        if (verticalAxis_.contains(QStringLiteral("Ускорение")) ||
            verticalAxis_.contains(QStringLiteral("Эффективность"))) {
            hint = QStringLiteral("Для расчёта метрики выберите сопоставимую базу Sequential C++ и совместимые запуски.");
            if (horizontalAxis_.contains(QStringLiteral("Параллелизм"))) {
                hint += QStringLiteral("\nПо оси p отображаются только запуски OpenMP и MPI.");
            }
        } else if (horizontalAxis_.contains(QStringLiteral("Параллелизм"))) {
            hint = QStringLiteral("По оси параллелизма p отображаются сопоставимые запуски OpenMP (потоки) и MPI (процессы).");
        }

        const double centerY = content.center().y();
        painter.setFont(titleFont);
        painter.setPen(textPrimary);
        painter.drawText(QRectF(content.left(), centerY - 36.0, content.width(), 24.0), Qt::AlignCenter,
                         QStringLiteral("Нет измерений для выбранных осей."));

        painter.setFont(hintFont);
        painter.setPen(textMuted);
        painter.drawText(QRectF(content.left(), centerY - 8.0, content.width(), 44.0),
                         Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, hint);

        if (!horizontalAxis_.isEmpty() && !verticalAxis_.isEmpty()) {
            const QString axesBadge = QStringLiteral("%1  ×  %2").arg(horizontalAxis_, verticalAxis_);
            const QFontMetrics fm(hintFont);
            const double badgeW = std::min(content.width(), double(fm.horizontalAdvance(axesBadge) + 24));
            const QRectF badgeRect(content.center().x() - badgeW / 2.0, centerY + 42.0, badgeW, 24.0);
            painter.setBrush(ThemeManager::color(ThemeRole::SurfaceElevated));
            painter.setPen(QPen(border, 1.0));
            painter.drawRoundedRect(badgeRect, ThemeManager::Radius, ThemeManager::Radius);
            painter.setPen(textSecondary);
            painter.drawText(badgeRect, Qt::AlignCenter, axesBadge);
        }
        return;
    }

    const double headerBottom = drawLegendHeader(painter, card, verticalAxis_, points_);
    const ChartBounds bounds = computeBounds(card, points_, headerBottom);
    const QRectF &plot = bounds.plotRect;
    if (plot.width() < 60.0 || plot.height() < 45.0)
        return;

    QFont tickFont = ThemeManager::monoFont();
    tickFont.setPixelSize(ThemeManager::FontSmallPx);

    QFont axisTitleFont = ThemeManager::baseFont();
    axisTitleFont.setPixelSize(ThemeManager::FontSecondaryPx);

    // Horizontal gridlines & Y ticks
    constexpr int yTicks = 4;
    painter.setFont(tickFont);
    for (int tick = 0; tick <= yTicks; ++tick) {
        const double fraction = double(tick) / yTicks;
        const double y = plot.bottom() - fraction * plot.height();
        painter.setPen(QPen(gridColor, 1.0));
        painter.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));

        painter.setPen(axisColor);
        painter.drawLine(QPointF(plot.left() - 4.0, y), QPointF(plot.left(), y));

        painter.setPen(textMuted);
        painter.drawText(QRectF(card.left() + 26.0, y - 9.0, plot.left() - card.left() - 33.0, 18.0),
                         Qt::AlignVCenter | Qt::AlignRight,
                         formatAxisNumber(bounds.yCeiling * fraction, 4));
    }

    // Vertical gridlines & X ticks
    QVector<double> xTickValues;
    if (sameX(bounds.xMin, bounds.xMax)) {
        xTickValues.append(bounds.xMin);
    } else {
        const bool integerSpan =
            std::abs(bounds.xMin - std::round(bounds.xMin)) < 1e-9 &&
            std::abs(bounds.xMax - std::round(bounds.xMax)) < 1e-9 &&
            (bounds.xMax - bounds.xMin) >= 1.0 && (bounds.xMax - bounds.xMin) <= 6.0;
        if (integerSpan) {
            const int steps = int(std::round(bounds.xMax - bounds.xMin));
            for (int step = 0; step <= steps; ++step)
                xTickValues.append(bounds.xMin + step);
        } else {
            constexpr int xTicks = 4;
            for (int tick = 0; tick <= xTicks; ++tick) {
                const double fraction = double(tick) / xTicks;
                xTickValues.append(bounds.xMin + (bounds.xMax - bounds.xMin) * fraction);
            }
        }
    }

    QPen vGridPen(gridColor, 1.0, Qt::DotLine);
    for (double xVal : xTickValues) {
        const QPointF mapped = mapPoint({xVal, 0.0}, bounds);
        painter.setPen(vGridPen);
        painter.drawLine(QPointF(mapped.x(), plot.top()), QPointF(mapped.x(), plot.bottom()));

        painter.setPen(axisColor);
        painter.drawLine(QPointF(mapped.x(), plot.bottom()), QPointF(mapped.x(), plot.bottom() + 4.0));

        painter.setPen(textMuted);
        painter.drawText(QRectF(mapped.x() - 34.0, plot.bottom() + 6.0, 68.0, 16.0), Qt::AlignCenter,
                         formatAxisNumber(xVal, 5));
    }

    // Neutral axes
    painter.setPen(QPen(axisColor, 1.25));
    painter.drawLine(plot.bottomLeft(), plot.bottomRight());
    painter.drawLine(plot.bottomLeft(), plot.topLeft());

    // Axis titles (accented primary metric on Y axis)
    painter.setFont(axisTitleFont);
    painter.setPen(textSecondary);
    painter.drawText(QRectF(plot.left(), plot.bottom() + 24.0, plot.width(), 20.0), Qt::AlignCenter,
                     horizontalAxis_);

    painter.save();
    QFont yTitleFont = axisTitleFont;
    yTitleFont.setWeight(QFont::DemiBold);
    painter.setFont(yTitleFont);
    painter.setPen(accentText);
    painter.translate(card.left() + 14.0, plot.center().y());
    painter.rotate(-90.0);
    painter.drawText(QRectF(-plot.height() / 2.0, -9.0, plot.height(), 18.0), Qt::AlignCenter,
                     verticalAxis_);
    painter.restore();

    // Draw connecting straight lines per series without connecting repeated identical X or smoothing
    for (int s = 0; s < int(technologies.size()); ++s) {
        QVector<QPointF> seriesPoints;
        for (const auto &pt : points_) {
            if (pt.technology == technologies[s])
                seriesPoints.append(pt.value);
        }
        if (seriesPoints.size() < 2)
            continue;

        std::stable_sort(seriesPoints.begin(), seriesPoints.end(),
                         [](const QPointF &a, const QPointF &b) { return a.x() < b.x(); });

        const auto xIsUnique = [&seriesPoints](int idx) {
            const double x = seriesPoints[idx].x();
            return (idx == 0 || !sameX(seriesPoints[idx - 1].x(), x)) &&
                   (idx + 1 == seriesPoints.size() || !sameX(seriesPoints[idx + 1].x(), x));
        };

        QPen linePen(seriesColor(s), 2.0, lineStyles[s]);
        linePen.setCapStyle(Qt::RoundCap);
        linePen.setJoinStyle(Qt::MiterJoin);
        painter.setPen(linePen);

        for (int i = 0; i + 1 < seriesPoints.size(); ++i) {
            if (!xIsUnique(i) || !xIsUnique(i + 1))
                continue;
            painter.drawLine(mapPoint(seriesPoints[i], bounds), mapPoint(seriesPoints[i + 1], bounds));
        }
    }

    markerPositions_.reserve(points_.size());
    for (int i = 0; i < points_.size(); ++i) {
        const QPointF center = mapPoint(points_[i].value, bounds);
        markerPositions_.append(center);
        const int series = seriesIndexFor(points_[i].technology);
        if (series < 0)
            continue;
        if (i == hoveredIndex_) {
            painter.setBrush(Qt::NoBrush);
            painter.setPen(QPen(ThemeManager::color(ThemeRole::FocusOnAccent), 1.5));
            painter.drawEllipse(center, 8.0, 8.0);
        }
        drawMarker(painter, center, series, i == hoveredIndex_ ? 5.5 : 4.75, surface);
    }
}
} // namespace pl
