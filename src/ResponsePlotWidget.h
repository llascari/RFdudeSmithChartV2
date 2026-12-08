#pragma once

#include "FrequencyResponse.h"

#include <QColor>
#include <QString>
#include <QWidget>

#include <optional>
#include <utility>
class ResponsePlotWidget final : public QWidget
{
    Q_OBJECT

public:
    /// @brief A held S11 trace of a memorized network, drawn behind the live traces' legend.
    struct MemoryTrace
    {
        QString name;
        QColor color;
        std::vector<rf::ResponseSample> samples;  ///< Only s11 is used.
    };
    explicit ResponsePlotWidget(QWidget* parent = nullptr);
    void setFocusBorderEnabled(bool enabled);
    void setResponse(const rf::Sweep& sweep, std::vector<rf::ResponseSample> samples, bool onePort = false);
    void setVisibleTraces(bool s11, bool s12, bool s21, bool s22);
    /// @brief Plot VSWR (S11, S22) on a 1..N axis instead of dB. S12, S21 and Gmax/MSG are not shown.
    void setVswrMode(bool vswr);
    void setStabilityTraces(bool gmax, bool k, bool b1);
    void setMagnitudeScale(bool automatic, double ceilingDb, double floorDb, double divisionDb = 0);
    /// @brief A user marker: a labelled vertical line with a dot on each S11 trace it reads.
    struct MarkerMark
    {
        QString name;
        double frequencyMHz = 0;
        std::optional<rf::Complex> s11;                        ///< Live S11 at the marker.
        std::vector<std::pair<QColor, rf::Complex>> memoryS11;  ///< S11 of each shown memory.
    };
    /// @brief A limit line. The level is in dB and is converted when the plot shows VSWR.
    struct LimitLine
    {
        QString name;
        rf::LimitTrace trace = rf::LimitTrace::S11;
        rf::LimitType type = rf::LimitType::Maximum;
        double startMHz = 0;
        double stopMHz = 0;
        double levelDb = 0;
        enum class State { NotEvaluated, Pass, Fail } state = State::NotEvaluated;
    };

    /// @brief Held S11 traces drawn in addition to the live response (empty clears them).
    void setMemoryTraces(std::vector<MemoryTrace> traces);
    void setMarkerMarks(std::vector<MarkerMark> marks);
    void setLimitLines(std::vector<LimitLine> lines);
    void setMarker(double frequencyMHz);
    void clearMarker();
    const std::vector<rf::ResponseSample>& samples() const { return samples_; }
    /// @brief dB per magnitude grid division actually drawn (the automatic choice when auto scale is on)
    double effectiveDivisionDb() const;
    QPointF pointForSample(double frequencyMHz, double decibels) const;

signals:
    void frequencySelected(double frequencyMHz);
    void frequencyTuneRequested(int direction);

protected:
    void paintEvent(QPaintEvent*) override;
    bool event(QEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    QRectF plotRect() const;
    double fraction(double frequencyMHz) const;
    QPointF pointForStability(double frequencyMHz, double value) const;
    rf::Sweep sweep_;
    std::vector<rf::ResponseSample> samples_;
    std::vector<MemoryTrace> memoryTraces_;
    std::vector<MarkerMark> markerMarks_;
    std::vector<LimitLine> limitLines_;
    double markerMHz_ = 1000;
    bool markerVisible_ = true;
    bool onePort_ = false;
    double ceilingDb_ = 0;
    double magnitudeCeilingDb_ = 0;
    double floorDb_ = -100;
    double divisionDb_ = 0;
    double floorSettingDb_ = -100;
    bool vswrMode_ = false;
    double stabilityMinimum_ = -1;
    double stabilityMaximum_ = 5;
    bool magnitudeAutoScale_ = true;
    bool traceVisible(int trace) const
    {
        if (vswrMode_ && (trace == 1 || trace == 2)) return false;  // S12 and S21 have no VSWR
        if (trace == 0) return showS11_;
        if (trace == 1) return showS12_;
        if (trace == 2) return showS21_;
        return showS22_;
    }
    double levelOf(rf::Complex value) const;
    /// Level of a limit in the units currently plotted; false if it cannot be drawn.
    bool limitDisplayLevel(const LimitLine& line, double& level) const;
    bool showS11_ = true;
    bool showS12_ = false;
    bool showS21_ = true;
    bool showS22_ = true;
    bool showGmax_ = false;
    bool showK_ = false;
    bool showB1_ = false;
    bool focusBorderEnabled_ = true;
    int wheelRemainder_ = 0;
};
