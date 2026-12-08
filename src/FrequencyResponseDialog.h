#pragma once

#include "FrequencyResponse.h"

#include <QDialog>
#include <QImage>

#include <utility>
#include <vector>

class QDoubleSpinBox;
class QSpinBox;
class FrequencySpinBox;
class QComboBox;
class QLabel;
class QTimer;
class ResponsePlotWidget;
class QCheckBox;
class QPushButton;
class MarkersLimitsDialog;

class FrequencyResponseDialog final : public QDialog
{
    Q_OBJECT

public:
    explicit FrequencyResponseDialog(const rf::Document& document, QWidget* parent = nullptr);

    /// @brief Select the type of termination
    /// @param terminated: True for S11 only
    ///                    False for two-port traces
    void setTerminated(bool terminated);
    void setNetwork(const rf::Document& document);
    QImage responseImage();
    bool plotHasFocus() const;
    void focusPlot();

signals:
    void frequencySelected(double frequencyMHz);
    void displayOptionsChanged(bool gmax, bool k, bool b1,
                               bool automaticScale, double ceilingDb, double floorDb,
                               double divisionDb, bool s11, bool s12, bool s21, bool s22, bool vswr);
    void sweepChanged(double startMHz, double stopMHz, int points,
                      bool logarithmic, double portOhms, bool terminated);
    void frequencyTuneRequested(int direction);
    /// @brief The user asked to store the current network as a new memory.
    void memorizeRequested();
    /// @brief The user picked a memory in the list: restore its network.
    void memoryRecalled(int index);
    void memoryVisibilityChanged(int index, bool visible);
    void memoryRenamed(int index, const QString& name);
    void memoryRemoved(int index);
    /// @brief The user edited the markers / limits in the separate window.
    void markersChanged(const std::vector<rf::ResponseMarker>& markers);
    void limitsChanged(const std::vector<rf::ResponseLimit>& limits);
    void memoriesOnPlotChanged(bool shown);

private:
    void updateMemoryControls();
    void updateMemoryTraces();
    void renameMemory();
    void showAnnotations();
    void updateAnnotations();
    rf::Complex memoryReflection(const rf::MemorizedNetwork& memory, double frequencyMHz) const;
    void applySweep();
    void autoApply();
    void calculate();
    void updateMarker();
    void exportPlot();
    void exportTouchstone();
    void constrainSweep();
    void applyDisplayOptions();
    void syncDivisionControl();
    void updateScaleLimits();
    void updateTraceControls();
    rf::Document document_;
    rf::Sweep sweep_;
    FrequencySpinBox* start_;
    FrequencySpinBox* stop_;
    QDoubleSpinBox* ports_;
    QSpinBox* points_;
    QComboBox* scale_;
    QComboBox* mode_;
    QCheckBox* traceS11_;
    QCheckBox* traceS12_;
    QCheckBox* traceS21_;
    QCheckBox* traceS22_;
    QCheckBox* stabilityGmax_;
    QCheckBox* stabilityK_;
    QCheckBox* stabilityB1_;
    QComboBox* yUnit_;
    QCheckBox* magnitudeAuto_;
    QDoubleSpinBox* magnitudeCeiling_;
    QDoubleSpinBox* magnitudeFloor_;
    QComboBox* magnitudeDivision_;
    QPushButton* memorize_;
    QComboBox* memoryList_;
    QCheckBox* memoryVisible_;
    QPushButton* memoryRename_;
    QPushButton* memoryRemove_;
    QLabel* memoryNote_;
    int lastMemoryCount_ = 0;
    MarkersLimitsDialog* annotations_ = nullptr;
    /// S11 samples of the memories currently drawn, keyed by MemorizedNetwork::colorIndex.
    std::vector<std::pair<int, std::vector<rf::ResponseSample>>> memorySamples_;
    QLabel* status_;
    QLabel* marker_;
    FrequencySpinBox* markerFrequency_;
    ResponsePlotWidget* plot_;
    bool terminated_ = false;
    bool singlePoint_ = false;
    bool updatingControls_ = false;
    bool divisionLocked_ = false;
    QTimer* displayTimer_ = nullptr;
};
