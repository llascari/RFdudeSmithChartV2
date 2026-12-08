#include "ResponsePlotWidget.h"

#include <QFontMetricsF>
#include <QLineF>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QKeyEvent>
#include <QWheelEvent>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace {
double db(rf::Complex value)
{
    const double magnitude = std::abs(value);
    return magnitude == 0 ? -300 : 20 * std::log10(magnitude);
}

// A round step (1, 2 or 5 times a power of ten) giving about eight divisions.
double niceDivisionDb(double range)
{
    constexpr double targetDivisions = 8;
    const double raw = std::max(range, 1.0) / targetDivisions;
    const double decade = std::pow(10.0, std::floor(std::log10(raw)));
    for (const double multiple : {1.0, 2.0, 5.0, 10.0})
        if (multiple * decade >= raw) return multiple * decade;
    return 10 * decade;
}

// Smallest axis maximum (axis runs from 1) that holds the data; a range of at least 1
// keeps the plot's range guards from distorting the scale.
double coarseVswrCeiling(double maximum)
{
    for (const double ceiling : {2.0, 3.0, 5.0, 10.0, 20.0, 50.0})
        if (maximum <= ceiling) return ceiling;
    return 100;
}

double coarseCeilingDb(double maximum)
{
    if (!std::isfinite(maximum)) return 0;
    if (maximum <= 0) return 0;
    if (maximum <= 10) return 10;
    if (maximum <= 20) return 20;
    if (maximum <= 50) return 50;
    if (maximum <= 100) return 100;
    return std::ceil(maximum / 100) * 100;
}
}

ResponsePlotWidget::ResponsePlotWidget(QWidget* parent) : QWidget(parent)
{
    setObjectName("responsePlot");
    setAccessibleName(tr("S parameter magnitude and stability versus frequency"));
    setMinimumSize(560, 340);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setFocusPolicy(Qt::StrongFocus);
    setToolTip(tr("Click the plot to set the analysis frequency. "
                  "Up/Down or wheel while focused changes frequency."));
}

void ResponsePlotWidget::setFocusBorderEnabled(bool enabled)
{
    if (focusBorderEnabled_ == enabled) return;
    focusBorderEnabled_ = enabled;
    update();
}

void ResponsePlotWidget::setResponse(const rf::Sweep& sweep, std::vector<rf::ResponseSample> samples, bool onePort)
{
    sweep_ = sweep;
    samples_ = std::move(samples);
    onePort_ = onePort;
    double maximum = -300;
    for (const auto& sample : samples_) {
        // Only visible traces count towards the automatic ceiling.
        if (showS11_) maximum = std::max(maximum, db(sample.s.s11));
        if (!onePort_ && showS12_) maximum = std::max(maximum, db(sample.s.s12));
        if (!onePort_ && showS21_) maximum = std::max(maximum, db(sample.s.s21));
        if (!onePort_ && showS22_) maximum = std::max(maximum, db(sample.s.s22));
        if (!onePort_ && showGmax_) {
            const auto metrics = rf::stabilityMetrics(sample.s);
            if (showGmax_ && metrics.gmaxDefined)
                maximum = std::max(maximum, metrics.gmaxDb);
            if (showGmax_ && metrics.msgDefined)
                maximum = std::max(maximum, metrics.msgDb);
        }
    }
    for (const auto& trace : memoryTraces_)
        for (const auto& sample : trace.samples) maximum = std::max(maximum, db(sample.s.s11));
    double maximumVswr = 1;
    if (vswrMode_) {
        for (const auto& trace : memoryTraces_) {
            for (const auto& sample : trace.samples) {
                const double ratio = rf::vswr(sample.s.s11);
                if (std::isfinite(ratio)) maximumVswr = std::max(maximumVswr, ratio);
            }
        }
        for (const auto& sample : samples_) {
            for (const auto& [shown, value] : {std::pair{showS11_, sample.s.s11},
                                               std::pair{!onePort_ && showS22_, sample.s.s22}}) {
                const double ratio = rf::vswr(value);
                if (shown && std::isfinite(ratio)) maximumVswr = std::max(maximumVswr, ratio);
            }
        }
    }
    // In VSWR mode the axis always starts at 1 and is automatic; floorDb_/ceilingDb_ then
    // hold VSWR values so the dB geometry below is reused unchanged.
    floorDb_ = vswrMode_ ? 1.0 : magnitudeAutoScale_ ? -100.0 : std::clamp(floorSettingDb_, -150.0, 0.0);
    if (vswrMode_)
        ceilingDb_ = coarseVswrCeiling(maximumVswr);
    else if (magnitudeAutoScale_)
        ceilingDb_ = coarseCeilingDb(maximum);
    else
        ceilingDb_ = std::max(magnitudeCeilingDb_, floorDb_ + 1);

    stabilityMinimum_ = -1;
    stabilityMaximum_ = 5;
    if (!onePort_) {
        for (const auto& sample : samples_) {
            const auto metrics = rf::stabilityMetrics(sample.s);
            if (showK_ && metrics.kDefined)
                stabilityMinimum_ = std::min(stabilityMinimum_, metrics.k);
            if (showB1_)
                stabilityMinimum_ = std::min(stabilityMinimum_, metrics.b1);
            if (showK_ && metrics.kDefined)
                stabilityMaximum_ = std::max(stabilityMaximum_, metrics.k);
            if (showB1_)
                stabilityMaximum_ = std::max(stabilityMaximum_, metrics.b1);
        }
        if (!std::isfinite(stabilityMinimum_)) stabilityMinimum_ = -1;
        if (!std::isfinite(stabilityMaximum_) || stabilityMaximum_ < 5)
            stabilityMaximum_ = 5;
        if (stabilityMaximum_ <= 10) stabilityMaximum_ = std::ceil(stabilityMaximum_);
        else if (stabilityMaximum_ <= 100) stabilityMaximum_ = std::ceil(stabilityMaximum_ / 10) * 10;
        else stabilityMaximum_ = std::ceil(stabilityMaximum_ / 100) * 100;
    }
    update();
}

double ResponsePlotWidget::effectiveDivisionDb() const
{
    const double range = std::max(ceilingDb_ - floorDb_, 1.0);
    // With auto scale the plot chooses the step; a manual step is kept unless it would
    // draw an unreadable number of lines (or is 0, meaning automatic).
    if (!vswrMode_ && !magnitudeAutoScale_ && divisionDb_ > 0 && range / divisionDb_ <= 40)
        return divisionDb_;
    return niceDivisionDb(range);
}

void ResponsePlotWidget::setVisibleTraces(bool s11, bool s12, bool s21, bool s22)
{
    showS11_ = s11;
    showS12_ = s12;
    showS21_ = s21;
    showS22_ = s22;
    setResponse(sweep_, samples_, onePort_);
}

void ResponsePlotWidget::setVswrMode(bool vswr)
{
    vswrMode_ = vswr;
    setResponse(sweep_, samples_, onePort_);
}

double ResponsePlotWidget::levelOf(rf::Complex value) const
{
    return vswrMode_ ? rf::vswr(value) : db(value);
}

void ResponsePlotWidget::setStabilityTraces(bool gmax, bool k, bool b1)
{
    showGmax_ = gmax;
    showK_ = k;
    showB1_ = b1;
    setResponse(sweep_, samples_, onePort_);
}

void ResponsePlotWidget::setMagnitudeScale(bool automatic, double ceilingDb, double floorDb,
                                           double divisionDb)
{
    divisionDb_ = std::max(0.0, divisionDb);
    magnitudeAutoScale_ = automatic;
    magnitudeCeilingDb_ = std::clamp(ceilingDb, 0.0, 150.0);
    floorSettingDb_ = floorDb;  // setResponse() derives the effective floor
    setResponse(sweep_, samples_, onePort_);
}

void ResponsePlotWidget::setMemoryTraces(std::vector<MemoryTrace> traces)
{
    memoryTraces_ = std::move(traces);
    setResponse(sweep_, samples_, onePort_);  // the automatic scale must also fit the held traces
}

void ResponsePlotWidget::setMarkerMarks(std::vector<MarkerMark> marks)
{
    markerMarks_ = std::move(marks);
    update();
}

void ResponsePlotWidget::setLimitLines(std::vector<LimitLine> lines)
{
    limitLines_ = std::move(lines);
    update();
}

bool ResponsePlotWidget::limitDisplayLevel(const LimitLine& line, double& level) const
{
    // Only traces that exist in the current view get a limit line.
    if (onePort_ && line.trace != rf::LimitTrace::S11) return false;
    if (vswrMode_) {
        if (line.trace == rf::LimitTrace::S12 || line.trace == rf::LimitTrace::S21) return false;
        const double reflection = std::pow(10.0, line.levelDb / 20);
        if (reflection >= 1) return false;
        level = (1 + reflection) / (1 - reflection);
    } else {
        level = line.levelDb;
    }
    // A line outside the plotted range would be clamped onto the frame and mislead.
    return level >= floorDb_ && level <= ceilingDb_;
}

void ResponsePlotWidget::setMarker(double frequencyMHz)
{
    markerMHz_ = frequencyMHz;
    markerVisible_ = true;
    update();
}

void ResponsePlotWidget::clearMarker()
{
    markerVisible_ = false;
    update();
}

void ResponsePlotWidget::focusInEvent(QFocusEvent* event)
{
    QWidget::focusInEvent(event);
    update();
}

void ResponsePlotWidget::focusOutEvent(QFocusEvent* event)
{
    QWidget::focusOutEvent(event);
    update();
}

bool ResponsePlotWidget::event(QEvent* event)
{
    if (event->type() == QEvent::ShortcutOverride) {
        const auto key = static_cast<QKeyEvent*>(event)->key();
        if (key == Qt::Key_Left || key == Qt::Key_Right
            || key == Qt::Key_Up || key == Qt::Key_Down) {
            event->accept();
            return true;
        }
    }
    return QWidget::event(event);
}

QRectF ResponsePlotWidget::plotRect() const
{
    // Margins leave room for tick labels plus a rotated axis title on the left/right
    // and a title under the x tick labels.
    const int leftMargin = 70;
    const int rightMargin = (!onePort_ && (showK_ || showB1_)) ? 90 : 24;
    const int topMargin = 52;
    const int bottomMargin = 52;
    return QRectF(leftMargin, 52,
                  std::max(1, width() - leftMargin - rightMargin),
                  std::max(1, height() - topMargin - bottomMargin));
}

double ResponsePlotWidget::fraction(double frequencyMHz) const
{
    if (sweep_.logarithmic)
        return (std::log(frequencyMHz) - std::log(sweep_.startMHz))
            / (std::log(sweep_.stopMHz) - std::log(sweep_.startMHz));
    return (frequencyMHz - sweep_.startMHz) / (sweep_.stopMHz - sweep_.startMHz);
}

QPointF ResponsePlotWidget::pointForSample(double frequencyMHz, double decibels) const
{
    const auto rect = plotRect();
    const double clipped = std::clamp(decibels, floorDb_, ceilingDb_);
    const double denominator = ceilingDb_ - floorDb_;
    return {rect.left() + fraction(frequencyMHz) * rect.width(),
            rect.top() + std::clamp((ceilingDb_ - clipped) / std::max(denominator, 1.0),
                                    0.0, 1.0) * rect.height()};
}

QPointF ResponsePlotWidget::pointForStability(double frequencyMHz, double value) const
{
    const auto rect = plotRect();
    const double fractionValue =
        std::clamp((value - stabilityMinimum_) / (stabilityMaximum_ - stabilityMinimum_), 0.0, 1.0);
    return {rect.left() + fraction(frequencyMHz) * rect.width(),
            rect.top() + (1.0 - fractionValue) * rect.height()};
}

void ResponsePlotWidget::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillRect(rect(), Qt::white);
    const bool compact = width() < 600 || height() < 360;
    if (compact) {
        auto font = painter.font();
        font.setPointSize(std::max(7, font.pointSize() - 1));
        painter.setFont(font);
    }
    const auto area = plotRect();
    const std::array<QColor, 4> colors{
        QColor(190, 45, 40), QColor(111, 66, 193),
        QColor(30, 95, 200), QColor(15, 120, 65)};
    const std::array<QString, 4> names{"S11", "S12", "S21", "S22"};
    struct LegendEntry
    {
        QString name;
        QColor color;
        Qt::PenStyle style;
    };
    std::vector<LegendEntry> legendEntries;
    for (int i = 0; i < (onePort_ ? 1 : 4); ++i) {
        if (!traceVisible(i)) continue;
        legendEntries.push_back({names[i], colors[i],
                                 i == 1 ? Qt::DashDotLine
                                 : i == 3 ? Qt::DashLine : Qt::SolidLine});
    }
    const std::array<std::pair<bool, QColor>, 3> stabilityLegend{
        std::pair{showGmax_, QColor("#8a3fb4")},
        std::pair{showK_, QColor("#d06b18")},
        std::pair{showB1_, QColor("#008b8b")}
    };
    const std::array<QString, 3> stabilityNames{"Gmax/MSG", "K", "B1"};
    for (int i = 0; i < 3; ++i) {
        if (!stabilityLegend[static_cast<std::size_t>(i)].first || onePort_
            || (i == 0 && vswrMode_)) continue;  // Gmax/MSG is in dB
        legendEntries.push_back({stabilityNames[i],
                                 stabilityLegend[static_cast<std::size_t>(i)].second,
                                 i == 0 ? Qt::SolidLine : Qt::DashLine});
    }
    for (const auto& trace : memoryTraces_)
        legendEntries.push_back({tr("S11 %1").arg(trace.name), trace.color, Qt::SolidLine});
    int legendX = 12;
    int legendY = 17;
    constexpr int legendRowHeight = 24;
    constexpr int legendLineWidth = 24;
    constexpr int legendGap = 14;
    for (const auto& entry : legendEntries) {
        const int textWidth = painter.fontMetrics().horizontalAdvance(entry.name);
        const int itemWidth = legendLineWidth + 6 + textWidth + legendGap;
        if (legendX > 12 && legendX + itemWidth > width() - 12) {
            legendX = 12;
            legendY += legendRowHeight;
        }
        painter.setPen(QPen(entry.color, 2, entry.style));
        painter.drawLine(legendX, legendY, legendX + legendLineWidth, legendY);
        painter.setPen(Qt::black);
        painter.drawText(legendX + legendLineWidth + 6, legendY + 5, entry.name);
        legendX += itemWidth;
    }
    painter.setPen(Qt::black);
    painter.drawText(QRectF(area.left(), area.bottom() + 28, area.width(), 18),
                     Qt::AlignHCenter | Qt::AlignTop, tr("Frequency (MHz)"));
    painter.save();
    painter.translate(14, area.center().y());
    painter.rotate(-90);
    painter.drawText(QRectF(-area.height() / 2, -10, area.height(), 20),
                     Qt::AlignCenter, vswrMode_ ? tr("VSWR") : tr("Magnitude (dB)"));
    painter.restore();
    if (!onePort_ && (showK_ || showB1_)) {
        const QString stabilityTitle = showK_ && showB1_ ? tr("K / B1")
            : showK_ ? tr("K") : tr("B1");
        painter.save();
        painter.translate(width() - 12, area.center().y());
        painter.rotate(90);
        painter.drawText(QRectF(-area.height() / 2, -10, area.height(), 20),
                         Qt::AlignCenter, stabilityTitle);
        painter.restore();
    }
    // Magnitude grid lines are drawn every effectiveDivisionDb() from the ceiling.
    // The right (K / B1) axis keeps five equal divisions.
    const double magnitudeRange = std::max(ceilingDb_ - floorDb_, 1.0);
    const double division = effectiveDivisionDb();
    for (int i = 0; i <= 5; ++i) {
        const double y = area.top() + i * area.height() / 5;
        if (showK_ || showB1_) {
            if (!onePort_) {
                painter.setPen(Qt::black);
                painter.drawLine(QPointF(area.right(), y), QPointF(area.right() + 4, y));
                painter.drawText(QRectF(area.right() + 6, y - 10, 60, 20),
                                 Qt::AlignLeft | Qt::AlignVCenter,
                                 QString::number(std::lerp(stabilityMaximum_, stabilityMinimum_,
                                                           i / 5.0), 'g', 4));
            }
        }
        const double x = area.left() + i * area.width() / 5;
        painter.setPen(QColor(220, 220, 220));
        painter.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
        const double f = sweep_.logarithmic
            ? std::exp(std::lerp(std::log(sweep_.startMHz), std::log(sweep_.stopMHz), i / 5.0))
            : std::lerp(sweep_.startMHz, sweep_.stopMHz, i / 5.0);
        painter.setPen(Qt::black);
        painter.drawText(QRectF(x - 45, area.bottom() + 6, 90, 18), Qt::AlignHCenter | Qt::AlignTop,
                         QString::number(f, 'g', 5));
    }
    const int lines = static_cast<int>(std::floor(magnitudeRange / division + 1e-9));
    for (int i = 0; i <= lines; ++i) {
        const double value = ceilingDb_ - i * division;
        const double y = area.top() + (ceilingDb_ - value) / magnitudeRange * area.height();
        painter.setPen(QColor(220, 220, 220));
        painter.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
        painter.setPen(Qt::black);
        painter.drawText(QRectF(22, y - 10, 44, 20), Qt::AlignRight | Qt::AlignVCenter,
                         QString::number(value, 'g', 4));
    }
    // The grid runs down from the ceiling and may stop short of the floor; label the floor
    // (for VSWR that is 1) unless it would crowd the last grid label.
    if (magnitudeRange - lines * division > 0.25 * division) {
        painter.setPen(Qt::black);
        painter.drawText(QRectF(22, area.bottom() - 10, 44, 20), Qt::AlignRight | Qt::AlignVCenter,
                         QString::number(floorDb_, 'g', 4));
    }
    if (samples_.empty()) {
        painter.drawText(area, Qt::AlignCenter, tr("No response - apply a valid sweep."));
        return;
    }
    painter.save();
    painter.setClipRect(area.adjusted(1, 1, -1, -1));
    // Screen-space polylines of everything drawn below, so marker labels can keep clear of it.
    std::vector<QPolygonF> obstacles;
    const auto addObstacle = [&obstacles](const QPainterPath& path) {
        for (const QPolygonF& polygon : path.toSubpathPolygons()) obstacles.push_back(polygon);
    };
    // Limit lines: dashed at the limit, with ticks on the forbidden side. Green while the live
    // network meets the limit, red while it does not, grey when it cannot be evaluated.
    for (const auto& line : limitLines_) {
        double level = 0;
        if (!limitDisplayLevel(line, level)) continue;
        if (line.stopMHz < sweep_.startMHz || line.startMHz > sweep_.stopMHz) continue;
        const double from = std::max(line.startMHz, sweep_.startMHz);
        const double to = std::min(line.stopMHz, sweep_.stopMHz);
        const QPointF left = pointForSample(from, level);
        const QPointF right = pointForSample(to, level);
        const QColor color = line.state == LimitLine::State::Pass ? QColor(30, 140, 60)
            : line.state == LimitLine::State::Fail ? QColor(200, 30, 30) : QColor(100, 100, 100);
        const double outward = line.type == rf::LimitType::Maximum ? -1 : 1;  // forbidden side
        painter.setPen(QPen(color, 1.2));
        painter.drawLine(left, left + QPointF(0, 7 * outward));
        painter.drawLine(right, right + QPointF(0, 7 * outward));
        for (double x = left.x() + 12; x < right.x() - 4; x += 12)
            painter.drawLine(QPointF(x, left.y()), QPointF(x, left.y() + 5 * outward));
        painter.setPen(QPen(color, 2.2, Qt::DashLine));
        painter.drawLine(left, right);
        QPolygonF limitLine;
        limitLine << left << right;
        obstacles.push_back(limitLine);
    }
    // Held S11 traces of memorized networks, drawn first so the live traces stay on top. Each has
    // a wide translucent halo: right after memorizing, the live trace coincides with the memory
    // and would otherwise hide it completely.
    for (const auto& trace : memoryTraces_) {
        if (trace.samples.empty()) continue;
        QPainterPath path;
        bool first = true;
        for (const auto& sample : trace.samples) {
            const auto point = pointForSample(sample.frequencyMHz, levelOf(sample.s.s11));
            if (first) path.moveTo(point);
            else path.lineTo(point);
            first = false;
        }
        QColor halo = trace.color;
        halo.setAlpha(100);
        painter.setPen(QPen(halo, 3.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPath(path);
        painter.setPen(QPen(trace.color, 1.0));
        painter.drawPath(path);
        addObstacle(path);
        if (trace.samples.size() == 1) {
            painter.setBrush(trace.color);
            painter.drawEllipse(pointForSample(trace.samples.front().frequencyMHz,
                                               levelOf(trace.samples.front().s.s11)), 3, 3);
            painter.setBrush(Qt::NoBrush);
        }
    }
    for (int trace = 0; trace < (onePort_ ? 1 : 4); ++trace) {
        if (!traceVisible(trace)) continue;
        QPainterPath path;
        bool first = true;
        for (const auto& sample : samples_) {
            const auto value = trace == 0 ? sample.s.s11
                : trace == 1 ? sample.s.s12
                : trace == 2 ? sample.s.s21 : sample.s.s22;
            const auto point = pointForSample(sample.frequencyMHz, levelOf(value));
            if (first) path.moveTo(point);
            else path.lineTo(point);
            first = false;
        }
        painter.setPen(QPen(colors[trace], 1.8,
                            trace == 1 ? Qt::DashDotLine
                            : trace == 3 ? Qt::DashLine : Qt::SolidLine));
        painter.drawPath(path);
        addObstacle(path);
        if (samples_.size() == 1) {
            const auto& s = samples_.front().s;
            const auto value = trace == 0 ? s.s11
                : trace == 1 ? s.s12
                : trace == 2 ? s.s21 : s.s22;
            painter.drawEllipse(pointForSample(samples_.front().frequencyMHz, levelOf(value)), 3, 3);
        }
    }
    if (!onePort_) {
        if (showGmax_ && !vswrMode_) {
            QPainterPath gmaxPath;
            QPainterPath msgPath;
            bool gmaxFirst = true;
            bool msgFirst = true;
            for (const auto& sample : samples_) {
                const auto metrics = rf::stabilityMetrics(sample.s);
                if (metrics.gmaxDefined) {
                    const auto point = pointForSample(sample.frequencyMHz, metrics.gmaxDb);
                    if (gmaxFirst) gmaxPath.moveTo(point);
                    else gmaxPath.lineTo(point);
                    gmaxFirst = false;
                }
                if (metrics.msgDefined) {
                    const auto point = pointForSample(sample.frequencyMHz, metrics.msgDb);
                    if (msgFirst) msgPath.moveTo(point);
                    else msgPath.lineTo(point);
                    msgFirst = false;
                }
            }
            painter.setPen(QPen(QColor("#8a3fb4"), 2));
            painter.drawPath(gmaxPath);
            painter.setPen(QPen(QColor("#8a3fb4"), 2, Qt::DotLine));
            painter.drawPath(msgPath);
            addObstacle(gmaxPath);
            addObstacle(msgPath);
        }
        if (showK_) {
            QPainterPath path;
            bool first = true;
            for (const auto& sample : samples_) {
                const auto metrics = rf::stabilityMetrics(sample.s);
                if (!metrics.kDefined) continue;
                const auto point = pointForStability(sample.frequencyMHz, metrics.k);
                if (first) path.moveTo(point);
                else path.lineTo(point);
                first = false;
            }
            painter.setPen(QPen(QColor("#d06b18"), 1.8, Qt::DashLine));
            painter.drawPath(path);
            addObstacle(path);
            painter.setPen(QPen(QColor("#d06b18"), 1, Qt::DotLine));
            painter.drawLine(area.left(), pointForStability(sweep_.startMHz, 1).y(),
                             area.right(), pointForStability(sweep_.stopMHz, 1).y());
        }
        if (showB1_) {
            QPainterPath path;
            bool first = true;
            for (const auto& sample : samples_) {
                const auto metrics = rf::stabilityMetrics(sample.s);
                const auto point = pointForStability(sample.frequencyMHz, metrics.b1);
                if (first) path.moveTo(point);
                else path.lineTo(point);
                first = false;
            }
            painter.setPen(QPen(QColor("#008b8b"), 1.8, Qt::DashLine));
            painter.drawPath(path);
            addObstacle(path);
            painter.setPen(QPen(QColor("#008b8b"), 1, Qt::DotLine));
            painter.drawLine(area.left(), pointForStability(sweep_.startMHz, 0).y(),
                             area.right(), pointForStability(sweep_.stopMHz, 0).y());
        }
    }
    // User markers: dotted line, a dot on every S11 trace that has a value there, and a small
    // "name = value" label next to the live dot. The label sits just above or below the dot, on
    // the side of the marker line where it crosses no trace and no other label.
    const QFont normalFont = painter.font();
    QFont labelFont = normalFont;
    if (labelFont.pointSizeF() > 0)
        labelFont.setPointSizeF(std::max(6.5, labelFont.pointSizeF() * 0.85));
    else if (labelFont.pixelSize() > 0)
        labelFont.setPixelSize(std::max(8, static_cast<int>(labelFont.pixelSize() * 0.85)));
    const QFontMetricsF labelMetrics(labelFont);
    const auto segmentHits = [](const QPointF& a, const QPointF& b, const QRectF& box) {
        if (std::max(a.x(), b.x()) < box.left() || std::min(a.x(), b.x()) > box.right()) return false;
        if (std::max(a.y(), b.y()) < box.top() || std::min(a.y(), b.y()) > box.bottom()) return false;
        if (box.contains(a) || box.contains(b)) return true;
        const QLineF line(a, b);
        QPointF crossing;
        for (const QLineF& edge : {QLineF(box.topLeft(), box.topRight()),
                                   QLineF(box.topRight(), box.bottomRight()),
                                   QLineF(box.bottomRight(), box.bottomLeft()),
                                   QLineF(box.bottomLeft(), box.topLeft())})
            if (line.intersects(edge, &crossing) == QLineF::BoundedIntersection) return true;
        return false;
    };
    const auto traceCrossings = [&](const QRectF& box) {
        const QRectF padded = box.adjusted(-1.5, -1.5, 1.5, 1.5);  // pen width
        int crossings = 0;
        for (const auto& polygon : obstacles)
            for (qsizetype k = 1; k < polygon.size(); ++k)
                if (segmentHits(polygon[k - 1], polygon[k], padded)) ++crossings;
        return crossings;
    };
    std::vector<QRectF> placedLabels;
    // "name = value" in the units being plotted.
    const auto readoutText = [this](const QString& name, double level) {
        QString value;
        if (vswrMode_)
            value = std::isfinite(level) ? QLocale().toString(level, 'f', 2) + QStringLiteral(":1")
                                         : QStringLiteral("inf");
        else
            value = level <= -100 ? QStringLiteral("< -100 dB")
                                  : QLocale().toString(level, 'f', 1) + QStringLiteral(" dB");
        return name + QStringLiteral(" = ") + value;
    };
    // Puts a label beside the dot at @p anchor: just above or below it, on the side of the marker
    // line x where it crosses no trace and no earlier label.
    const auto placeLabel = [&](double x, const QPointF& anchor, const QString& text,
                                const QColor& color) {
        const double textHeight = labelMetrics.height();
        const double textWidth = labelMetrics.horizontalAdvance(text) + 4;
        QRectF best;
        double bestScore = std::numeric_limits<double>::infinity();
        for (int tier = 0; tier < 2 && bestScore > 0; ++tier) {
            const double dy = 6 + tier * (textHeight + 2);  // distance from the dot centre
            const std::array<QRectF, 4> candidates{
                QRectF(x + 5, anchor.y() - dy - textHeight, textWidth, textHeight),
                QRectF(x + 5, anchor.y() + dy, textWidth, textHeight),
                QRectF(x - 5 - textWidth, anchor.y() - dy - textHeight, textWidth, textHeight),
                QRectF(x - 5 - textWidth, anchor.y() + dy, textWidth, textHeight)};
            for (const QRectF& candidate : candidates) {
                double score = tier * 0.5 + traceCrossings(candidate);
                if (!area.contains(candidate)) score += 1e6;
                for (const QRectF& placed : placedLabels)
                    if (placed.intersects(candidate)) score += 1e4;
                if (score < bestScore) {
                    bestScore = score;
                    best = candidate;
                }
            }
        }
        placedLabels.push_back(best);
        painter.setFont(labelFont);
        painter.fillRect(best, QColor(255, 255, 255, 205));
        painter.setPen(color);
        painter.drawText(best, Qt::AlignCenter, text);
        painter.setFont(normalFont);
    };
    for (std::size_t i = 0; i < markerMarks_.size(); ++i) {
        const auto& mark = markerMarks_[i];
        if (mark.frequencyMHz < sweep_.startMHz || mark.frequencyMHz > sweep_.stopMHz) continue;
        const QColor markColor(70, 70, 100);
        const double x = pointForSample(mark.frequencyMHz, 0).x();
        painter.setPen(QPen(markColor, 1, Qt::DotLine));
        painter.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
        const auto drawDot = [&](const QColor& dotColor, rf::Complex value) {
            painter.setPen(QPen(dotColor, 1.6));
            painter.setBrush(Qt::white);
            painter.drawEllipse(pointForSample(mark.frequencyMHz, levelOf(value)), 4, 4);
            painter.setBrush(Qt::NoBrush);
        };
        for (const auto& [dotColor, value] : mark.memoryS11) drawDot(dotColor, value);
        const bool liveDot = mark.s11 && showS11_;
        if (liveDot) drawDot(colors[0], *mark.s11);

        // Labels: the live S11 first, then each memory's, in that memory's colour (a little
        // darker so the text stays legible). Later labels step aside for earlier ones.
        if (liveDot) {
            const double level = levelOf(*mark.s11);
            placeLabel(x, pointForSample(mark.frequencyMHz, level),
                       readoutText(mark.name, level), markColor);
        }
        for (const auto& [dotColor, value] : mark.memoryS11) {
            const double level = levelOf(value);
            placeLabel(x, pointForSample(mark.frequencyMHz, level),
                       readoutText(mark.name, level), dotColor.darker(130));
        }
        if (!liveDot && mark.memoryS11.empty()) {
            // Nothing to read out (S11 hidden, no memories): name only, staggered along the top.
            const double textHeight = labelMetrics.height();
            QRectF box(x + 3, area.top() + 3 + static_cast<double>(i % 3) * (textHeight + 1),
                       labelMetrics.horizontalAdvance(mark.name) + 4, textHeight);
            if (box.right() > area.right()) box.moveRight(x - 3);
            placedLabels.push_back(box);
            painter.setFont(labelFont);
            painter.fillRect(box, QColor(255, 255, 255, 205));
            painter.setPen(markColor);
            painter.drawText(box, Qt::AlignCenter, mark.name);
            painter.setFont(normalFont);
        }
    }
    if (markerVisible_ && markerMHz_ >= sweep_.startMHz && markerMHz_ <= sweep_.stopMHz) {
        const double x = pointForSample(markerMHz_, 0).x();
        painter.setPen(QPen(Qt::black, 1, Qt::DashLine));
        painter.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
    }
    painter.restore();

    painter.setPen(Qt::black);
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(area);

    if (focusBorderEnabled_ && hasFocus()) {
        painter.setPen(QPen(palette().color(QPalette::Highlight), 3));
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(rect().adjusted(1, 1, -2, -2));
    }
}

void ResponsePlotWidget::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton && !samples_.empty()
        && plotRect().contains(event->position())) {
        setFocus(Qt::MouseFocusReason);
        const double position = (event->position().x() - plotRect().left()) / plotRect().width();
        const double frequency = sweep_.logarithmic
            ? std::exp(std::lerp(std::log(sweep_.startMHz), std::log(sweep_.stopMHz), position))
            : std::lerp(sweep_.startMHz, sweep_.stopMHz, position);
        emit frequencySelected(samples_.size() == 1 ? samples_.front().frequencyMHz : frequency);
        event->accept();
    } else {
        QWidget::mousePressEvent(event);
    }
}

void ResponsePlotWidget::wheelEvent(QWheelEvent* event)
{
    wheelRemainder_ += event->angleDelta().y();
    while (std::abs(wheelRemainder_) >= 120) {
        const int direction = wheelRemainder_ > 0 ? 1 : -1;
        wheelRemainder_ -= direction * 120;
        emit frequencyTuneRequested(direction);
    }
    event->accept();
}

void ResponsePlotWidget::keyPressEvent(QKeyEvent* event)
{
    switch (event->key()) {
    case Qt::Key_Up:
        emit frequencyTuneRequested(1);
        event->accept();
        break;
    case Qt::Key_Down:
        emit frequencyTuneRequested(-1);
        event->accept();
        break;
    case Qt::Key_Right:
        emit frequencyTuneRequested(1);
        event->accept();
        break;
    case Qt::Key_Left:
        emit frequencyTuneRequested(-1);
        event->accept();
        break;
    default:
        QWidget::keyPressEvent(event);
        break;
    }
}
