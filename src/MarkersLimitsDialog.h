#pragma once

#include "RfModel.h"

#include <QDialog>
#include <QString>
#include <QStringList>

#include <vector>

class QCheckBox;
class QLabel;
class QPushButton;
class QTableWidget;

/// @brief Text read out for one marker (the values are formatted by the caller).
struct MarkerReadout
{
    QString s11Db;
    QString vswr;
    QString s21Db;
    QStringList memoryS11Db;  ///< One entry per memory column.
};

/// @brief Text read out for one limit: "PASS ...", "FAIL ..." or "-" when not evaluated.
struct LimitReadout
{
    QString live;
    QStringList memories;  ///< One entry per memory column.
};

/// @brief Separate window to place markers and define limits for the frequency response.
/// @details A view of the document's markers and limits. Edits are reported through
/// markersChanged() / limitsChanged(); the owner stores them in the document and sends the
/// result back through setState(). While the lists are unchanged setState() only refreshes the
/// read-outs, so an editor the user is working in is not rebuilt under them.
class MarkersLimitsDialog final : public QDialog
{
    Q_OBJECT

public:
    struct State
    {
        std::vector<rf::ResponseMarker> markers;
        std::vector<rf::ResponseLimit> limits;
        QStringList memoryNames;  ///< Shown memories; one read-out column each.
        std::vector<MarkerReadout> markerReadouts;
        std::vector<LimitReadout> limitReadouts;
        double analysisMHz = 1000;  ///< Where a new marker is placed.
        double sweepStartMHz = 100;  ///< Defaults of a new limit.
        double sweepStopMHz = 2000;
        bool terminated = true;
        bool memoriesOnPlot = false;  ///< Show markers on the memorized traces in the plot.
    };

    explicit MarkersLimitsDialog(QWidget* parent = nullptr);
    void setState(const State& state);

signals:
    void markersChanged(const std::vector<rf::ResponseMarker>& markers);
    void limitsChanged(const std::vector<rf::ResponseLimit>& limits);
    void memoriesOnPlotChanged(bool shown);

private:
    void rebuildMarkers();
    void rebuildLimits();
    void refreshReadouts();
    void addMarker();
    void addLimit();
    void commitMarkers();
    void commitLimits();

    std::vector<rf::ResponseMarker> markers_;
    std::vector<rf::ResponseLimit> limits_;
    QStringList memoryNames_;
    std::vector<MarkerReadout> markerReadouts_;
    std::vector<LimitReadout> limitReadouts_;
    double analysisMHz_ = 1000;
    double sweepStartMHz_ = 100;
    double sweepStopMHz_ = 2000;
    bool terminated_ = true;
    QTableWidget* markerTable_;
    QTableWidget* limitTable_;
    QPushButton* addMarker_;
    QCheckBox* memoriesOnPlot_;
    QPushButton* addLimit_;
    QLabel* note_;
};
