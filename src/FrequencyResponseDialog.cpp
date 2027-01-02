#include "FrequencyResponseDialog.h"
#include "Platform.h"
#include "Editors.h"

#include "FrequencySpinBox.h"
#include "MarkersLimitsDialog.h"
#include "ResponsePlotWidget.h"
#include "Touchstone.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QGridLayout>
#include <QCheckBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidgetAction>

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <stdexcept>

namespace {
QDoubleSpinBox* field(const QString& name, double value, int decimals, QWidget* parent)
{
    auto* spin = new QDoubleSpinBox(parent);
    spin->setObjectName(name);
    spin->setDecimals(decimals);
    spin->setRange(1e-9, 1e12);
    spin->setValue(value);
    spin->setKeyboardTracking(false);
    return spin;
}

QDoubleSpinBox* decibelField(const QString& name, double minimum, double maximum, double value)
{
    auto* spin = new QDoubleSpinBox;
    spin->setObjectName(name);
    spin->setDecimals(0);
    spin->setRange(minimum, maximum);
    spin->setSingleStep(10);
    spin->setSuffix(QStringLiteral(" dB"));
    spin->setKeyboardTracking(false);
    spin->setAccelerated(true);
    spin->setValue(value);
    return spin;
}

FrequencySpinBox* frequencyField(const QString& name, double valueMHz)
{
    auto* spin = new FrequencySpinBox;
    spin->setObjectName(name);
    spin->setValue(valueMHz);
    return spin;
}

// Distinct from the four live trace colours; indexed by MemorizedNetwork::colorIndex so a
// memory keeps its colour when others are removed.
QColor memoryColor(int index)
{
    static const std::array<QColor, 8> palette{
        QColor(230, 126, 0), QColor(200, 30, 140), QColor(0, 150, 160), QColor(120, 85, 40),
        QColor(90, 90, 90), QColor(150, 160, 0), QColor(40, 40, 160), QColor(220, 60, 100)};
    return palette[static_cast<std::size_t>(index) % palette.size()];
}

QString vswrText(rf::Complex value)
{
    const double ratio = rf::vswr(value);
    return std::isinf(ratio) ? QStringLiteral("inf") : QString::number(ratio, 'f', 2);
}

QString limitText(const rf::LimitResult& result)
{
    if (!result.evaluated) return QStringLiteral("-");
    if (result.pass)
        return QObject::tr("PASS  %1 dB margin").arg(result.worstMarginDb, 0, 'f', 1);
    return QObject::tr("FAIL  %1 dB at %2 MHz")
        .arg(result.worstMarginDb, 0, 'f', 1).arg(result.worstFrequencyMHz, 0, 'g', 6);
}

QString magnitude(rf::Complex value)
{
    const double m = std::abs(value);
    return m == 0 ? QStringLiteral("-inf") : QString::number(20 * std::log10(m), 'f', 3);
}
}

FrequencyResponseDialog::FrequencyResponseDialog(const rf::Document& document, QWidget* parent)
    : QDialog(parent), document_(document)
{
    setObjectName("frequencyResponse");
    setWindowTitle(tr("Frequency response - S parameters"));
    resize(820, 820);
    setMinimumWidth(620);
    setMinimumHeight(560);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(6);
    auto* controls = new QGridLayout;
    if (document.frequencyResponseConfigured) {
        sweep_.startMHz = document.frequencyResponseStartMHz;
        sweep_.stopMHz = document.frequencyResponseStopMHz;
        sweep_.points = document.frequencyResponsePoints;
        sweep_.logarithmic = document.frequencyResponseLogarithmic;
        sweep_.portOhms = document.frequencyResponsePortOhms;
    } else {
        sweep_.startMHz = std::max(1e-9, document.frequencyMHz / 10);
        sweep_.stopMHz = std::min(1e12, document.frequencyMHz * 2);
        sweep_.portOhms = document.referenceOhms;
        const auto range = rf::measuredFrequencyRange(document);
        sweep_.startMHz = std::max(sweep_.startMHz, range.first);
        sweep_.stopMHz = std::min(sweep_.stopMHz, range.second);
        if (sweep_.startMHz >= sweep_.stopMHz && range.first > 0) {
            sweep_.startMHz = range.first;
            sweep_.stopMHz = range.second;
        }
    }
    terminated_ = document.frequencyResponseConfigured
        ? document.frequencyResponseTerminated
        : true; // S11 view is the default for projects without saved response settings.
    start_ = frequencyField("sweepStart", sweep_.startMHz);
    stop_ = frequencyField("sweepStop", sweep_.stopMHz);
    ports_ = field("sweepPorts", sweep_.portOhms, document.decimalPlaces, this);
    ports_->setToolTip(tr("Equal real reference impedance at both ports; independent of chart Z0 after opening."));
    points_ = new QSpinBox;
    points_->setObjectName("sweepPoints");
    points_->setRange(2, 2001);
    points_->setValue(sweep_.points);
    points_->setKeyboardTracking(false);
    scale_ = new QComboBox;
    scale_->setObjectName("sweepScale");
    scale_->addItems({tr("Linear"), tr("Logarithmic")});
    scale_->setCurrentIndex(sweep_.logarithmic ? 1 : 0);
    mode_ = new QComboBox;
    mode_->setObjectName("responseMode");
    mode_->addItems({tr("Two-port (S11/S21/S22)"),
                     tr("Two-port (S11/S12/S21/S22)"),
                     tr("Terminated (S11 only)")});
    mode_->setCurrentIndex(terminated_ ? 2 : document_.showS12 ? 1 : 0);
    const std::array<std::pair<QCheckBox**, const char*>, 4> traceBoxes{{
        {&traceS11_, "S11"}, {&traceS12_, "S12"},
        {&traceS21_, "S21"}, {&traceS22_, "S22"}}};
    for (const auto& [box, name] : traceBoxes) {
        *box = new QCheckBox(QString::fromLatin1(name));
        (*box)->setObjectName(QStringLiteral("trace") + QString::fromLatin1(name));
    }
    traceS11_->setChecked(document_.showS11);
    traceS12_->setChecked(document_.showS12);
    traceS21_->setChecked(document_.showS21);
    traceS22_->setChecked(document_.showS22);
    stabilityGmax_ = new QCheckBox(tr("Gmax / MSG"));
    stabilityGmax_->setObjectName("stabilityGmax");
    stabilityGmax_->setChecked(document_.stabilityGmax);
    stabilityK_ = new QCheckBox(tr("K"));
    stabilityK_->setObjectName("stabilityK");
    stabilityK_->setChecked(document_.stabilityK);
    stabilityB1_ = new QCheckBox(tr("B1"));
    stabilityB1_->setObjectName("stabilityB1");
    stabilityB1_->setChecked(document_.stabilityB1);
    yUnit_ = new QComboBox;
    yUnit_->setObjectName("responseYUnit");
    yUnit_->addItems({tr("dB"), tr("VSWR")});
    yUnit_->setCurrentIndex(document_.responseVswr ? 1 : 0);
    yUnit_->setToolTip(tr("Vertical axis. VSWR shows S11 (and S22) on an automatic 1..N axis; "
                          "S12, S21 and Gmax/MSG are dB-only and are hidden."));
    magnitudeAuto_ = new QCheckBox(tr("Auto"));
    magnitudeAuto_->setObjectName("magnitudeAutoScale");
    magnitudeAuto_->setChecked(document_.magnitudeAutoScale);
    magnitudeCeiling_ = decibelField("magnitudeCeiling", 0, 150, document_.magnitudeCeilingDb);
    magnitudeFloor_ = decibelField("magnitudeFloor", -150, 0, document_.magnitudeFloorDb);
    updateScaleLimits();
    // Typing commits on Enter/focus loss, but arrows and the wheel change the value on every
    // step. Each applied change is an undo entry, so wait for the value to settle first.
    displayTimer_ = new QTimer(this);
    displayTimer_->setSingleShot(true);
    displayTimer_->setInterval(300);
    connect(displayTimer_, &QTimer::timeout, this, [this] { applyDisplayOptions(); });
    // Reference text lives in a popup instead of permanently taking space above the plot.
    auto* helpButton = new QToolButton;
    helpButton->setObjectName("responseHelp");
    helpButton->setText(tr("Help"));
    helpButton->setPopupMode(QToolButton::InstantPopup);
    auto* helpMenu = new QMenu(helpButton);
    auto* helpText = new QLabel(tr(
        "Port 1 = source / input; port 2 = load end. Both ports use the port reference impedance.\n\n"
        "Start/goal impedances and the schematic source resistor are external and not included. "
        "S11 is the input match with port 2 matched; it may differ from the terminated Smith chart. "
        "Terminated-input mode instead includes the starting/measured load and plots S11 only.\n\n"
        "Microstrip dielectric loss and measured blocks are included. Measured data uses complex "
        "linear interpolation, with no extrapolation.\n\n"
        "Click a frequency in the plot to update the Smith chart (undoable). Marker values are "
        "calculated at the exact analysis frequency. S12 is dash-dot, S22 is dashed; "
        "coincident traces may overlap."));
    helpText->setObjectName("responseHelpText");
    helpText->setTextFormat(Qt::PlainText);
    helpText->setWordWrap(true);
    helpText->setFixedWidth(440);
    helpText->setMargin(8);
    auto* helpAction = new QWidgetAction(helpMenu);
    helpAction->setDefaultWidget(helpText);
    helpMenu->addAction(helpAction);
    helpButton->setMenu(helpMenu);
    magnitudeDivision_ = new QComboBox;
    magnitudeDivision_->setObjectName("magnitudeDivision");
    magnitudeDivision_->setToolTip(tr("Magnitude grid spacing in dB per division. Chosen automatically while Auto is checked."));
    magnitudeDivision_->addItem(tr("Auto"), 0.0);  // text shows the step chosen by the plot
    for (const double db : {1.0, 2.0, 5.0, 10.0, 20.0, 50.0, 100.0})
        magnitudeDivision_->addItem(tr("%1 dB").arg(db, 0, 'g', 5), db);
    magnitudeDivision_->setCurrentIndex(std::max(0, magnitudeDivision_->findData(document_.magnitudeDivisionDb)));
    updateTraceControls();
    const auto add = [&](int row, int column, const QString& text, QWidget* widget) {
        controls->addWidget(new QLabel(text), row, column);
        controls->addWidget(widget, row, column + 1);
    };
    // Sweep controls only: what is computed. Field columns stretch, label columns do not.
    controls->setHorizontalSpacing(8);
    controls->setVerticalSpacing(4);
    controls->setColumnStretch(1, 1);
    controls->setColumnStretch(3, 1);
    add(0, 0, tr("Start"), frequencyEditor(start_));
    add(0, 2, tr("Stop"), frequencyEditor(stop_));
    add(1, 0, tr("Points"), points_);
    add(1, 2, tr("Port Z (Ω)"), ports_);
    add(2, 0, tr("Scale"), scale_);
    add(2, 2, tr("Response"), mode_);
    controls->addWidget(helpButton, 2, 4);

    // Plot controls: how it is shown. They sit directly above the plot they act on.
    auto* traceStrip = new QHBoxLayout;
    traceStrip->addWidget(new QLabel(tr("Traces")));
    traceStrip->addWidget(traceS11_);
    traceStrip->addWidget(traceS12_);
    traceStrip->addWidget(traceS21_);
    traceStrip->addWidget(traceS22_);
    traceStrip->addSpacing(12);
    traceStrip->addWidget(stabilityGmax_);
    traceStrip->addWidget(stabilityK_);
    traceStrip->addWidget(stabilityB1_);
    traceStrip->addStretch(1);
    auto* axisStrip = new QHBoxLayout;
    axisStrip->addWidget(new QLabel(tr("Y axis")));
    axisStrip->addWidget(yUnit_);
    axisStrip->addWidget(magnitudeAuto_);
    axisStrip->addWidget(new QLabel(tr("Ceiling")));
    axisStrip->addWidget(magnitudeCeiling_);
    axisStrip->addWidget(new QLabel(tr("Floor")));
    axisStrip->addWidget(magnitudeFloor_);
    axisStrip->addWidget(new QLabel(tr("Div")));
    axisStrip->addWidget(magnitudeDivision_);
    axisStrip->addStretch(1);

    // Memories: tuned networks held so their S11 stays on the plot while the live one is adjusted.
    memorize_ = new QPushButton(tr("Memorize network"));
    memorize_->setObjectName("memorizeNetwork");
    memorize_->setAutoDefault(false);
    memorize_->setToolTip(tr("Store the current network. Its S11 stays on the plot so later "
                             "adjustments can be compared with it."));
    memoryList_ = new QComboBox;
    memoryList_->setObjectName("memoryList");
    memoryList_->setMinimumContentsLength(14);
    memoryList_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    memoryList_->setToolTip(tr("Memorized networks. Picking one restores that network (undoable) "
                               "and selects it for Show, Rename and Remove."));
    memoryVisible_ = new QCheckBox(tr("Show"));
    memoryVisible_->setObjectName("memoryVisible");
    memoryRename_ = new QPushButton(tr("Rename..."));
    memoryRename_->setObjectName("memoryRename");
    memoryRename_->setAutoDefault(false);
    memoryRemove_ = new QPushButton(tr("Remove"));
    memoryRemove_->setObjectName("memoryRemove");
    memoryRemove_->setAutoDefault(false);
    memoryNote_ = new QLabel;
    memoryNote_->setObjectName("memoryNote");
    memoryNote_->setTextFormat(Qt::PlainText);
    // The user tunes the network with the arrow keys. Clicking these controls must not take the
    // keyboard focus away from where it was (a focused combo box or check box would turn the
    // arrows into list/check changes); they remain reachable with Tab.
    for (QWidget* widget : std::initializer_list<QWidget*>{memorize_, memoryList_, memoryVisible_,
                                                            memoryRename_, memoryRemove_})
        widget->setFocusPolicy(Qt::TabFocus);
    auto* memoryStrip = new QHBoxLayout;
    memoryStrip->addWidget(new QLabel(tr("Memory")));
    memoryStrip->addWidget(memorize_);
    memoryStrip->addWidget(memoryList_, 1);
    memoryStrip->addWidget(memoryVisible_);
    memoryStrip->addWidget(memoryRename_);
    memoryStrip->addWidget(memoryRemove_);
    connect(memorize_, &QPushButton::clicked, this, [this] { emit memorizeRequested(); });
    connect(memoryList_, &QComboBox::currentIndexChanged, this, [this](int) {
        const QSignalBlocker block(memoryVisible_);
        const int index = memoryList_->currentIndex();
        memoryVisible_->setChecked(index >= 0 && index < static_cast<int>(document_.memories.size())
                                   && document_.memories[static_cast<std::size_t>(index)].visible);
    });
    // activated() fires only for a choice made by the user, not when the list is refreshed.
    connect(memoryList_, &QComboBox::activated, this, [this](int index) {
        if (index >= 0) emit memoryRecalled(index);
    });
    connect(memoryVisible_, &QCheckBox::toggled, this, [this](bool visible) {
        const int index = memoryList_->currentIndex();
        if (index >= 0) emit memoryVisibilityChanged(index, visible);
    });
    connect(memoryRename_, &QPushButton::clicked, this, [this] { renameMemory(); });
    connect(memoryRemove_, &QPushButton::clicked, this, [this] {
        const int index = memoryList_->currentIndex();
        if (index >= 0) emit memoryRemoved(index);
    });

    for (auto* spin : {static_cast<QDoubleSpinBox*>(start_), static_cast<QDoubleSpinBox*>(stop_), ports_})
        connect(spin, &QDoubleSpinBox::valueChanged, this, [this] { autoApply(); });
    connect(points_, &QSpinBox::valueChanged, this, [this] { autoApply(); });
    connect(scale_, &QComboBox::currentIndexChanged, this, [this] { autoApply(); });
    connect(mode_, &QComboBox::currentIndexChanged, this, [this] { autoApply(); });
    for (auto* box : {traceS11_, traceS12_, traceS21_, traceS22_})
        connect(box, &QCheckBox::toggled, this, [this](bool) { applyDisplayOptions(); });
    connect(stabilityGmax_, &QCheckBox::toggled, this, [this](bool) { applyDisplayOptions(); });
    connect(stabilityK_, &QCheckBox::toggled, this, [this](bool) { applyDisplayOptions(); });
    connect(stabilityB1_, &QCheckBox::toggled, this, [this](bool) { applyDisplayOptions(); });
    connect(yUnit_, &QComboBox::currentIndexChanged, this, [this](int) { applyDisplayOptions(); });
    connect(magnitudeAuto_, &QCheckBox::toggled, this, [this](bool) { applyDisplayOptions(); });
    for (auto* spin : {magnitudeCeiling_, magnitudeFloor_})
        connect(spin, &QDoubleSpinBox::valueChanged, this, [this] {
            updateScaleLimits();
            displayTimer_->start();
        });
    connect(magnitudeDivision_, &QComboBox::currentIndexChanged, this, [this](int) { applyDisplayOptions(); });

    layout->addLayout(controls);
    status_ = new QLabel;
    status_->setObjectName("responseStatus");
    status_->setWordWrap(true);
    status_->setTextFormat(Qt::PlainText);
    layout->addWidget(status_);
    layout->addLayout(traceStrip);
    layout->addLayout(axisStrip);
    layout->addLayout(memoryStrip);
    memoryNote_->setWordWrap(true);
    layout->addWidget(memoryNote_);
    memoryNote_->hide();
    plot_ = new ResponsePlotWidget;
    layout->addWidget(plot_, 1);
    auto* markerPanel = new QFrame;
    markerPanel->setObjectName("responseMarkerPanel");
    markerPanel->setFrameShape(QFrame::StyledPanel);
    markerPanel->setFrameShadow(QFrame::Plain);
    auto* markerLayout = new QHBoxLayout(markerPanel);
    markerLayout->setContentsMargins(8, 6, 8, 6);
    markerLayout->setSpacing(10);
    markerLayout->addWidget(new QLabel(tr("Analysis frequency")));
    markerFrequency_ = frequencyField("responseMarkerFrequency", document_.frequencyMHz);
    markerLayout->addWidget(frequencyEditor(markerFrequency_));
    marker_ = new QLabel;
    marker_->setObjectName("responseMarker");
    marker_->setTextFormat(Qt::PlainText);
    marker_->setWordWrap(true);
    marker_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    // Reserve three lines so the plot does not resize when the stability line appears.
    marker_->setMinimumHeight(3 * marker_->fontMetrics().lineSpacing());
    markerLayout->addWidget(marker_, 1);
    connect(markerFrequency_, &QDoubleSpinBox::valueChanged, this,
            [this](double frequency) {
                emit frequencySelected(rf::nearestMeasuredFrequency(document_, frequency));
            });
    layout->addWidget(markerPanel);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    auto* annotationsButton = buttons->addButton(tr("Markers / limits..."), QDialogButtonBox::ActionRole);
    annotationsButton->setObjectName("markersLimitsButton");
    annotationsButton->setAutoDefault(false);
    annotationsButton->setFocusPolicy(Qt::TabFocus);  // a click must not take the arrow keys
    connect(annotationsButton, &QPushButton::clicked, this, [this] { showAnnotations(); });
    auto* exportButton = buttons->addButton(tr("Export plot PNG..."), QDialogButtonBox::ActionRole);
    exportButton->setObjectName("exportResponse");
    exportButton->setAutoDefault(false);
    auto* touchstoneButton = buttons->addButton(tr("Export Touchstone..."), QDialogButtonBox::ActionRole);
    touchstoneButton->setObjectName("exportTouchstone");
    touchstoneButton->setAutoDefault(false);
    buttons->button(QDialogButtonBox::Close)->setAutoDefault(false);
    connect(exportButton, &QPushButton::clicked, this, &FrequencyResponseDialog::exportPlot);
    connect(touchstoneButton, &QPushButton::clicked, this, &FrequencyResponseDialog::exportTouchstone);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    // Kept outside the button box: the box may show hidden buttons again when it lays out.
    optimizeButton_ = new QPushButton(tr("Optimization"));
    optimizeButton_->setObjectName("optimizeButton");
    optimizeButton_->setAutoDefault(false);
    optimizeButton_->setFocusPolicy(Qt::TabFocus);  // a click must not take the arrow keys
    optimizeButton_->setToolTip(tr("Adjust the component values of the current network so that the "
                                   "limits defined in Markers / limits are met."));
    optimizeButton_->setVisible(!document_.responseLimits.empty());
    connect(optimizeButton_, &QPushButton::clicked, this,
            [this] { emit optimizationRequested(sweep_, terminated_); });
    auto* bottomRow = new QHBoxLayout;
    bottomRow->addWidget(optimizeButton_);
    bottomRow->addWidget(buttons, 1);
    layout->addLayout(bottomRow);
    connect(plot_, &ResponsePlotWidget::frequencySelected, this,
            [this](double frequency) {
                emit frequencySelected(rf::nearestMeasuredFrequency(document_, frequency));
            });
    connect(plot_, &ResponsePlotWidget::frequencyTuneRequested, this,
            [this](int direction) { emit frequencyTuneRequested(direction); });
    updateMemoryControls();
    applyDisplayOptions();
    calculate();
}

void FrequencyResponseDialog::applySweep()
{
    sweep_ = {start_->value(), stop_->value(), points_->value(),
              scale_->currentIndex() == 1, fieldValue(ports_, sweep_.portOhms)};
    const int mode = mode_->currentIndex();
    terminated_ = mode == 2;
    if (mode == 0) {
        const QSignalBlocker s12Block(traceS12_);
        traceS12_->setChecked(false);
    } else if (mode == 1) {
        const QSignalBlocker s12Block(traceS12_);
        traceS12_->setChecked(true);
    }
    applyDisplayOptions();
    updateTraceControls();
    calculate();
    if (sweep_.stopMHz > sweep_.startMHz)
        emit sweepChanged(sweep_.startMHz, sweep_.stopMHz, sweep_.points,
                          sweep_.logarithmic, sweep_.portOhms, terminated_);
}

void FrequencyResponseDialog::applyDisplayOptions()
{
    const bool gmaxPreference = stabilityGmax_->isChecked();
    const bool kPreference = stabilityK_->isChecked();
    const bool b1Preference = stabilityB1_->isChecked();
    const bool s11 = traceS11_->isChecked();
    const bool s12 = traceS12_->isChecked();
    const bool s21 = traceS21_->isChecked();
    const bool s22 = traceS22_->isChecked();
    const bool gmax = !terminated_ && gmaxPreference;
    const bool k = !terminated_ && kPreference;
    const bool b1 = !terminated_ && b1Preference;
    const bool automatic = magnitudeAuto_->isChecked();
    const bool vswr = yUnit_->currentIndex() == 1;
    displayTimer_->stop();  // a pending delayed apply is superseded by this one
    double ceiling = magnitudeCeiling_->value();
    double floor = magnitudeFloor_->value();
    // While locked (auto scale) the combo shows the plot's own choice, not a user value,
    // so the stored manual value is kept; it is restored when auto scale is switched off.
    const double division = (automatic || divisionLocked_)
        ? document_.magnitudeDivisionDb : magnitudeDivision_->currentData().toDouble();
    if (!automatic && floor >= ceiling) {
        // updateScaleLimits() normally prevents this; keep the model valid regardless.
        floor = std::max(-150.0, ceiling - 1);
        const QSignalBlocker block(magnitudeFloor_);
        magnitudeFloor_->setValue(floor);
        floor = magnitudeFloor_->value();
    }
    // The VSWR axis is always automatic, so the dB scale controls do not apply to it.
    magnitudeAuto_->setEnabled(!vswr);
    magnitudeCeiling_->setEnabled(!automatic && !vswr);
    magnitudeFloor_->setEnabled(!automatic && !vswr);
    document_.responseVswr = vswr;
    document_.showS11 = s11;
    document_.showS12 = s12;
    document_.showS21 = s21;
    document_.showS22 = s22;
    document_.stabilityGmax = gmaxPreference;
    document_.stabilityK = kPreference;
    document_.stabilityB1 = b1Preference;
    document_.magnitudeAutoScale = automatic;
    document_.magnitudeCeilingDb = ceiling;
    document_.magnitudeFloorDb = floor;
    document_.magnitudeDivisionDb = division;
    plot_->setVswrMode(vswr);
    plot_->setVisibleTraces(s11, s12, s21, s22);
    plot_->setStabilityTraces(gmax, k, b1);
    updateTraceControls();
    plot_->setMagnitudeScale(automatic, ceiling, floor, division);
    syncDivisionControl();
    if (!terminated_) {
        const QSignalBlocker modeBlock(mode_);
        mode_->setCurrentIndex(s12 ? 1 : 0);
    }
    emit displayOptionsChanged(gmaxPreference, kPreference, b1Preference,
                               automatic, ceiling, floor, division, s11, s12, s21, s22, vswr);
}

void FrequencyResponseDialog::updateTraceControls()
{
    const bool twoPort = !terminated_;
    const bool vswr = yUnit_->currentIndex() == 1;
    traceS12_->setEnabled(twoPort && !vswr);   // S12 and S21 have no VSWR form
    traceS21_->setEnabled(twoPort && !vswr);   // S21 and Gmax/MSG have no VSWR form
    traceS22_->setEnabled(twoPort);
    stabilityGmax_->setEnabled(twoPort && !vswr);
    stabilityK_->setEnabled(twoPort);
    stabilityB1_->setEnabled(twoPort);
}

void FrequencyResponseDialog::updateScaleLimits()
{
    // The model requires 0 <= ceiling <= 150, -150 <= floor <= 0 and ceiling > floor. Since
    // the ranges only meet at 0, forbid the two from both being 0 rather than reject later.
    const QSignalBlocker ceilingBlock(magnitudeCeiling_);
    const QSignalBlocker floorBlock(magnitudeFloor_);
    magnitudeCeiling_->setMinimum(magnitudeFloor_->value() >= 0 ? 1 : 0);
    magnitudeFloor_->setMaximum(magnitudeCeiling_->value() <= 0 ? -1 : 0);
}

void FrequencyResponseDialog::syncDivisionControl()
{
    const bool vswr = yUnit_->currentIndex() == 1;
    const bool locked = magnitudeAuto_->isChecked() || vswr;  // the VSWR axis is always automatic
    const QSignalBlocker block(magnitudeDivision_);
    // Item 0 is "Auto": its text reports the step the plot currently uses.
    magnitudeDivision_->setItemText(0, (vswr ? tr("Auto (%1)") : tr("Auto (%1 dB)"))
                                           .arg(plot_->effectiveDivisionDb(), 0, 'g', 5));
    magnitudeDivision_->setCurrentIndex(
        locked ? 0 : std::max(0, magnitudeDivision_->findData(document_.magnitudeDivisionDb)));
    magnitudeDivision_->setEnabled(!locked);
    divisionLocked_ = locked;
}

bool FrequencyResponseDialog::plotHasFocus() const
{
    return plot_ && plot_->hasFocus();
}

void FrequencyResponseDialog::focusPlot()
{
    if (plot_) plot_->setFocus(Qt::OtherFocusReason);
}

void FrequencyResponseDialog::autoApply()
{
    if (updatingControls_) return;
    // Mid-edit the range can be briefly inconsistent (e.g. start raised above stop before
    // stop is raised). That is not an error: keep the last good plot and wait.
    if (start_->value() > stop_->value()) {
        status_->setText(tr("Start must be below stop; the plot updates once the range is valid."));
        return;
    }
    applySweep();
}

void FrequencyResponseDialog::setNetwork(const rf::Document& document)
{
    const bool memoriesChanged = document_.memories != document.memories;
    const bool changed = document_.components != document.components
        || document_.measuredLoad != document.measuredLoad
        || (terminated_ && document_.startOhms != document.startOhms);
    const bool rangeChanged = rf::measuredFrequencyRange(document_) != rf::measuredFrequencyRange(document);
    const bool loadChanged = document_.measuredLoad.has_value() != document.measuredLoad.has_value();
    const bool responseChanged =
        document_.frequencyResponseConfigured != document.frequencyResponseConfigured
        || document_.frequencyResponseStartMHz != document.frequencyResponseStartMHz
        || document_.frequencyResponseStopMHz != document.frequencyResponseStopMHz
        || document_.frequencyResponsePoints != document.frequencyResponsePoints
        || document_.frequencyResponseLogarithmic != document.frequencyResponseLogarithmic
        || document_.frequencyResponsePortOhms != document.frequencyResponsePortOhms
        || document_.frequencyResponseTerminated != document.frequencyResponseTerminated;
    document_ = document;
    updatingControls_ = true;
    {
        const QSignalBlocker portsBlock(ports_);
        ports_->setDecimals(document_.decimalPlaces);
        ports_->setValue(sweep_.portOhms);
    }
    if (document_.frequencyResponseConfigured) {
        const QSignalBlocker startBlock(start_);
        const QSignalBlocker stopBlock(stop_);
        const QSignalBlocker pointsBlock(points_);
        const QSignalBlocker scaleBlock(scale_);
        const QSignalBlocker portsBlock(ports_);
        const QSignalBlocker modeBlock(mode_);
        start_->setValue(document_.frequencyResponseStartMHz);
        stop_->setValue(document_.frequencyResponseStopMHz);
        points_->setValue(document_.frequencyResponsePoints);
        scale_->setCurrentIndex(document_.frequencyResponseLogarithmic ? 1 : 0);
        ports_->setValue(document_.frequencyResponsePortOhms);
        mode_->setCurrentIndex(document_.frequencyResponseTerminated ? 2
                               : document_.showS12 ? 1 : 0);
        sweep_ = {document_.frequencyResponseStartMHz, document_.frequencyResponseStopMHz,
                  document_.frequencyResponsePoints, document_.frequencyResponseLogarithmic,
                  document_.frequencyResponsePortOhms};
        terminated_ = document_.frequencyResponseTerminated;
    }
    {
        const QSignalBlocker unitBlock(yUnit_);
        const QSignalBlocker s11Block(traceS11_);
        const QSignalBlocker s12Block(traceS12_);
        const QSignalBlocker s21Block(traceS21_);
        const QSignalBlocker s22Block(traceS22_);
        const QSignalBlocker gmaxBlock(stabilityGmax_);
        const QSignalBlocker kBlock(stabilityK_);
        const QSignalBlocker b1Block(stabilityB1_);
        const QSignalBlocker autoBlock(magnitudeAuto_);
        const QSignalBlocker ceilingBlock(magnitudeCeiling_);
        const QSignalBlocker floorBlock(magnitudeFloor_);
        yUnit_->setCurrentIndex(document_.responseVswr ? 1 : 0);
        traceS11_->setChecked(document_.showS11);
        traceS12_->setChecked(document_.showS12);
        traceS21_->setChecked(document_.showS21);
        traceS22_->setChecked(document_.showS22);
        stabilityGmax_->setChecked(document_.stabilityGmax);
        stabilityK_->setChecked(document_.stabilityK);
        stabilityB1_->setChecked(document_.stabilityB1);
        magnitudeAuto_->setChecked(document_.magnitudeAutoScale);
        magnitudeCeiling_->setMinimum(0);  // widen first; updateScaleLimits() narrows again
        magnitudeFloor_->setMaximum(0);
        // A spin box edit that is still waiting to be applied must survive this refresh;
        // overwriting it from the document would silently drop what the user just typed.
        if (!displayTimer_->isActive()) {
            magnitudeCeiling_->setValue(document_.magnitudeCeilingDb);
            magnitudeFloor_->setValue(document_.magnitudeFloorDb);
        }
        magnitudeAuto_->setEnabled(!document_.responseVswr);
        magnitudeCeiling_->setEnabled(!document_.magnitudeAutoScale && !document_.responseVswr);
        magnitudeFloor_->setEnabled(!document_.magnitudeAutoScale && !document_.responseVswr);
    }
    updateScaleLimits();
    updateTraceControls();
    plot_->setVswrMode(document_.responseVswr);
    plot_->setVisibleTraces(document_.showS11, document_.showS12,
                            document_.showS21, document_.showS22);
    plot_->setStabilityTraces(!terminated_ && document_.stabilityGmax,
                              !terminated_ && document_.stabilityK,
                              !terminated_ && document_.stabilityB1);
    plot_->setMagnitudeScale(document_.magnitudeAutoScale,
                             document_.magnitudeCeilingDb,
                             document_.magnitudeFloorDb,
                             document_.magnitudeDivisionDb);
    syncDivisionControl();
    if (loadChanged && document.measuredLoad) {
        // A measured load only exists in the terminated view; removing it leaves the mode as is.
        terminated_ = true;
        mode_->setCurrentIndex(2);
        updateTraceControls();
        plot_->setStabilityTraces(false, false, false);
    }
    updatingControls_ = false;
    if (memoriesChanged) updateMemoryControls();
    if (changed || responseChanged) {
        if (rangeChanged) constrainSweep();
        calculate();
    } else {
        if (memoriesChanged) updateMemoryTraces();  // also refreshes the annotations
        else updateAnnotations();  // markers/limits edited, or only the analysis frequency moved
        updateMarker();
    }
}

void FrequencyResponseDialog::constrainSweep()
{
    const auto range = rf::measuredFrequencyRange(document_);
    if (sweep_.startMHz >= range.first && sweep_.stopMHz <= range.second
        && (sweep_.startMHz < sweep_.stopMHz || range.first == range.second)) return;
    sweep_.startMHz = std::max(sweep_.startMHz, range.first);
    sweep_.stopMHz = std::min(sweep_.stopMHz, range.second);
    if (sweep_.startMHz >= sweep_.stopMHz) {
        sweep_.startMHz = std::max({1e-9, document_.frequencyMHz / 10, range.first});
        sweep_.stopMHz = std::min({1e12, document_.frequencyMHz * 2, range.second});
        if (sweep_.startMHz >= sweep_.stopMHz && range.first > 0) {
            sweep_.startMHz = range.first;
            sweep_.stopMHz = range.second;
        }
    }
    updatingControls_ = true;
    start_->setValue(sweep_.startMHz);
    stop_->setValue(sweep_.stopMHz);
    updatingControls_ = false;
}

void FrequencyResponseDialog::calculate()
{
    try {
        const auto range = rf::measuredFrequencyRange(document_);
        singlePoint_ = range.first == range.second && sweep_.startMHz == range.first
            && sweep_.stopMHz == range.second;
        auto plotSweep = sweep_;
        std::vector<rf::ResponseSample> samples;
        if (singlePoint_) {
            plotSweep.startMHz = range.first / 1.05;
            plotSweep.stopMHz = range.second * 1.05;
            samples.push_back({range.first, terminated_ ? rf::SParameters{}
                : rf::sParameters(document_.components, range.first, sweep_.portOhms)});
        } else {
            samples = rf::frequencyResponse(terminated_ ? std::vector<rf::Component>{} : document_.components, sweep_);
        }
        if (terminated_)
            for (auto& sample : samples)
                sample.s = {rf::inputReflection(document_, sample.frequencyMHz, sweep_.portOhms), 0, 0, 0};
        plot_->setResponse(plotSweep, std::move(samples), terminated_);
        updateMemoryTraces();
        syncDivisionControl();  // auto scale may have changed the ceiling, hence the step
        status_->setText(tr("%1 points; both ports %2 Ω. Component network only.")
            .arg(sweep_.points).arg(sweep_.portOhms, 0, 'g', 7));
        if (terminated_) status_->setText(tr("%1 points; input reference %2 Ω. Starting load included; no S21/S22.")
                                          .arg(sweep_.points).arg(sweep_.portOhms, 0, 'g', 7));
        if (singlePoint_) status_->setText(tr("Single measured frequency: %1 MHz. One point shown; no sweep or extrapolation.")
                                          .arg(range.first, 0, 'g', 9));
        updateMarker();
    } catch (const std::exception& e) {
        // Clear stale traces and readouts; the invalid sweep is not a successful result.
        plot_->setResponse(rf::Sweep{}, {});
        plot_->setMemoryTraces({});
        memorySamples_.clear();
        updateAnnotations();
        status_->setText(tr("Cannot calculate response: %1").arg(e.what()));
        marker_->clear();
    }
}

void FrequencyResponseDialog::updateMemoryControls()
{
    const QSignalBlocker listBlock(memoryList_);
    const QSignalBlocker visibleBlock(memoryVisible_);
    const int count = static_cast<int>(document_.memories.size());
    const int previousId = memoryList_->currentData().isValid() ? memoryList_->currentData().toInt() : -1;
    const int previousIndex = memoryList_->currentIndex();
    const bool added = count > lastMemoryCount_;
    memoryList_->clear();
    for (const auto& memory : document_.memories) {
        QPixmap swatch(12, 12);
        swatch.fill(memoryColor(memory.colorIndex));
        memoryList_->addItem(QIcon(swatch),
                             QString::fromStdString(memory.name)
                                 + (memory.visible ? QString{} : tr(" (hidden)")),
                             memory.colorIndex);
    }
    int index = -1;
    if (count > 0) {
        if (added) index = count - 1;  // a new memory is selected so it can be renamed at once
        else if (previousId >= 0) index = memoryList_->findData(previousId);
        if (index < 0) index = std::clamp(previousIndex, 0, count - 1);
    }
    memoryList_->setCurrentIndex(index);
    lastMemoryCount_ = count;
    memoryVisible_->setChecked(index >= 0 && document_.memories[static_cast<std::size_t>(index)].visible);
    memoryVisible_->setEnabled(index >= 0);
    memoryRename_->setEnabled(index >= 0);
    memoryRemove_->setEnabled(index >= 0);
    memoryList_->setEnabled(index >= 0);
    memorize_->setEnabled(document_.memories.size() < rf::maxMemorizedNetworks);
}

void FrequencyResponseDialog::updateMemoryTraces()
{
    std::vector<ResponsePlotWidget::MemoryTrace> traces;
    QStringList skipped;
    memorySamples_.clear();
    if (!plot_->samples().empty()) {
        for (const auto& memory : document_.memories) {
            if (!memory.visible) continue;
            ResponsePlotWidget::MemoryTrace trace;
            trace.name = QString::fromStdString(memory.name);
            trace.color = memoryColor(memory.colorIndex);
            try {
                // Same frequencies as the live trace; terminated view uses the memory's own
                // start/measured load, the two-port view only its component chain.
                const rf::Document network = rf::memorizedDocument(document_, memory);
                trace.samples.reserve(plot_->samples().size());
                for (const auto& sample : plot_->samples()) {
                    const double frequency = sample.frequencyMHz;
                    const rf::Complex s11 = terminated_
                        ? rf::inputReflection(network, frequency, sweep_.portOhms)
                        : rf::sParameters(memory.components, frequency, sweep_.portOhms).s11;
                    trace.samples.push_back({frequency, {s11, 0, 0, 0}});
                }
                memorySamples_.emplace_back(memory.colorIndex, trace.samples);
                traces.push_back(std::move(trace));
            } catch (const std::exception&) {
                skipped << trace.name;  // e.g. a measured block that does not cover this sweep
            }
        }
    }
    plot_->setMemoryTraces(std::move(traces));
    memoryNote_->setText(tr("Not shown for this sweep: %1").arg(skipped.join(QStringLiteral(", "))));
    memoryNote_->setVisible(!skipped.isEmpty());
    updateAnnotations();  // limits and markers also read the memories' samples
    syncDivisionControl();  // the automatic scale may have grown to fit the held traces
}

rf::Complex FrequencyResponseDialog::memoryReflection(const rf::MemorizedNetwork& memory,
                                                      double frequencyMHz) const
{
    return terminated_
        ? rf::inputReflection(rf::memorizedDocument(document_, memory), frequencyMHz, sweep_.portOhms)
        : rf::sParameters(memory.components, frequencyMHz, sweep_.portOhms).s11;
}

void FrequencyResponseDialog::updateAnnotations()
{
    // Memories that are drawn get a read-out column and a dot on every marker.
    MarkersLimitsDialog::State state;
    std::vector<const rf::MemorizedNetwork*> shown;
    for (const auto& memory : document_.memories) {
        if (!memory.visible) continue;
        shown.push_back(&memory);
        state.memoryNames << QString::fromStdString(memory.name);
    }
    state.markers = document_.responseMarkers;
    state.limits = document_.responseLimits;
    state.analysisMHz = document_.frequencyMHz;
    state.sweepStartMHz = sweep_.startMHz;
    state.sweepStopMHz = sweep_.stopMHz;
    state.terminated = terminated_;
    state.memoriesOnPlot = document_.responseMarkersOnMemories;

    std::vector<ResponsePlotWidget::MarkerMark> marks;
    for (const auto& marker : document_.responseMarkers) {
        MarkerReadout readout;
        ResponsePlotWidget::MarkerMark mark;
        mark.name = QString::fromStdString(marker.name);
        mark.frequencyMHz = marker.frequencyMHz;
        try {
            const rf::SParameters s = terminated_
                ? rf::SParameters{rf::inputReflection(document_, marker.frequencyMHz, sweep_.portOhms), 0, 0, 0}
                : rf::sParameters(document_.components, marker.frequencyMHz, sweep_.portOhms);
            readout.s11Db = magnitude(s.s11);
            readout.vswr = vswrText(s.s11);
            readout.s21Db = terminated_ ? QStringLiteral("-") : magnitude(s.s21);
            mark.s11 = s.s11;
        } catch (const std::exception&) {  // e.g. outside the range of a measured block
            readout.s11Db = readout.vswr = readout.s21Db = tr("n/a");
        }
        for (const auto* memory : shown) {
            try {
                const rf::Complex s11 = memoryReflection(*memory, marker.frequencyMHz);
                readout.memoryS11Db << magnitude(s11);  // the table always lists the memories
                if (document_.responseMarkersOnMemories)  // the plot only on request: it can clutter
                    mark.memoryS11.emplace_back(memoryColor(memory->colorIndex), s11);
            } catch (const std::exception&) {
                readout.memoryS11Db << tr("n/a");
            }
        }
        state.markerReadouts.push_back(std::move(readout));
        if (marker.visible) marks.push_back(std::move(mark));
    }

    std::vector<ResponsePlotWidget::LimitLine> lines;
    for (const auto& limit : document_.responseLimits) {
        LimitReadout readout;
        const rf::LimitResult live = rf::checkLimit(limit, plot_->samples(), terminated_);
        readout.live = limitText(live);
        for (const auto* memory : shown) {
            const auto found = std::find_if(memorySamples_.begin(), memorySamples_.end(),
                [&](const auto& entry) { return entry.first == memory->colorIndex; });
            readout.memories << (found == memorySamples_.end()
                                     ? tr("n/a") : limitText(rf::checkLimit(limit, found->second, true)));
        }
        state.limitReadouts.push_back(std::move(readout));
        if (!limit.visible) continue;
        ResponsePlotWidget::LimitLine line;
        line.name = QString::fromStdString(limit.name);
        line.trace = limit.trace;
        line.type = limit.type;
        line.startMHz = limit.startMHz;
        line.stopMHz = limit.stopMHz;
        line.levelDb = limit.levelDb;
        line.state = !live.evaluated ? ResponsePlotWidget::LimitLine::State::NotEvaluated
            : live.pass ? ResponsePlotWidget::LimitLine::State::Pass
                        : ResponsePlotWidget::LimitLine::State::Fail;
        lines.push_back(std::move(line));
    }
    plot_->setMarkerMarks(std::move(marks));
    plot_->setLimitLines(std::move(lines));
    if (optimizeButton_) optimizeButton_->setVisible(!document_.responseLimits.empty());
    if (annotations_) annotations_->setState(state);
}

void FrequencyResponseDialog::showAnnotations()
{
    if (!annotations_) {
        annotations_ = new MarkersLimitsDialog(this);
        connect(annotations_, &MarkersLimitsDialog::markersChanged,
                this, &FrequencyResponseDialog::markersChanged);
        connect(annotations_, &MarkersLimitsDialog::limitsChanged,
                this, &FrequencyResponseDialog::limitsChanged);
        connect(annotations_, &MarkersLimitsDialog::memoriesOnPlotChanged,
                this, &FrequencyResponseDialog::memoriesOnPlotChanged);
    }
    updateAnnotations();
    annotations_->show();
    annotations_->raise();
    annotations_->activateWindow();
}

void FrequencyResponseDialog::renameMemory()
{
    const int index = memoryList_->currentIndex();
    if (index < 0 || index >= static_cast<int>(document_.memories.size())) return;
    bool accepted = false;
    const QString name = QInputDialog::getText(
        this, tr("Rename memory"), tr("Name"), QLineEdit::Normal,
        QString::fromStdString(document_.memories[static_cast<std::size_t>(index)].name), &accepted)
        .trimmed().left(200);
    if (accepted && !name.isEmpty()) emit memoryRenamed(index, name);
}

void FrequencyResponseDialog::updateMarker()
{
    if (plot_->samples().empty()) return;
    try {
        const auto s = terminated_
            ? rf::SParameters{rf::inputReflection(document_, document_.frequencyMHz, sweep_.portOhms), 0, 0, 0}
            : rf::sParameters(document_.components, document_.frequencyMHz, sweep_.portOhms);
        const QSignalBlocker markerBlock(markerFrequency_);
        markerFrequency_->setValue(document_.frequencyMHz);
        plot_->setMarker(document_.frequencyMHz);
        const bool showS12 = !terminated_ && !document_.responseVswr && document_.showS12;
        const QString analysisPrefix = tr("Analysis marker: %1 MHz%2\n")
            .arg(document_.frequencyMHz, 0, 'g', 9)
            .arg(document_.frequencyMHz < sweep_.startMHz || document_.frequencyMHz > sweep_.stopMHz
                 ? tr(" (outside sweep)") : QString{});
        if (showS12) {
            marker_->setText(analysisPrefix
                + tr("S11: %1 dB (VSWR %2)     S12: %3 dB     S21: %4 dB     S22: %5 dB (VSWR %6)")
                    .arg(magnitude(s.s11), vswrText(s.s11), magnitude(s.s12),
                         magnitude(s.s21), magnitude(s.s22), vswrText(s.s22)));
        } else if (!terminated_) {
            marker_->setText(analysisPrefix
                + tr("S11: %1 dB (VSWR %2)     S21: %3 dB     S22: %4 dB (VSWR %5)")
                    .arg(magnitude(s.s11), vswrText(s.s11),
                         magnitude(s.s21), magnitude(s.s22), vswrText(s.s22)));
        }
        if (!terminated_
            && (document_.stabilityGmax || document_.stabilityK || document_.stabilityB1)) {
            const auto stability = rf::stabilityMetrics(s);
            QString gainText = tr("N/A");
            if (stability.gmaxDefined)
                gainText = tr("Gmax %1 dB").arg(stability.gmaxDb, 0, 'f', 3);
            else if (stability.msgDefined)
                gainText = tr("MSG %1 dB").arg(stability.msgDb, 0, 'f', 3);
            marker_->setText(marker_->text() + tr("\n%1     K: %2     |Delta|: %3     B1: %4")
                .arg(gainText)
                .arg(stability.kDefined ? QString::number(stability.k, 'g', 7) : tr("N/A"))
                .arg(QString::number(stability.deltaMagnitude, 'g', 7))
                .arg(QString::number(stability.b1, 'g', 7)));
        }
        if (terminated_) marker_->setText(tr("Analysis marker: %1 MHz%2\nTerminated input S11: %3 dB (VSWR %4)")
            .arg(document_.frequencyMHz, 0, 'g', 9)
            .arg(document_.frequencyMHz < sweep_.startMHz || document_.frequencyMHz > sweep_.stopMHz
                     ? tr(" (outside sweep)") : QString{}).arg(magnitude(s.s11), vswrText(s.s11)));
    } catch (const std::exception& e) {
        plot_->clearMarker();
        marker_->setText(tr("Cannot calculate marker: %1").arg(e.what()));
    }
}

void FrequencyResponseDialog::exportPlot()
{
    if (plot_->samples().empty()) {
        QMessageBox::warning(this, tr("Cannot export response"), tr("Apply a valid sweep first."));
        return;
    }
#ifdef Q_OS_WASM
    auto path = platform::downloadPath("frequency-response.png");
#else
    auto path = QFileDialog::getSaveFileName(this, tr("Export frequency response"),
                                            "frequency-response.png", tr("PNG image (*.png)"));
#endif
    if (path.isEmpty()) return;
    if (!path.endsWith(".png", Qt::CaseInsensitive)) path += ".png";
    if (!responseImage().save(path, "PNG"))
        QMessageBox::critical(this, tr("Export failed"), tr("Could not write response image to %1.").arg(path));
    else
        platform::finishSave(path);
}

void FrequencyResponseDialog::exportTouchstone()
{
    if (plot_->samples().empty()) {
        QMessageBox::warning(this, tr("Cannot export Touchstone"), tr("Apply a valid sweep first."));
        return;
    }
    const int ports = terminated_ ? 1 : 2;
    const QString filter = ports == 1
        ? tr("Touchstone 1-port (*.s1p)")
        : tr("Touchstone 2-port (*.s2p)");
    const QString defaultName = ports == 1
        ? "network-response.s1p" : "network-response.s2p";
#ifdef Q_OS_WASM
    auto path = platform::downloadPath(defaultName);
#else
    auto path = QFileDialog::getSaveFileName(this, tr("Export Touchstone response"),
                                             defaultName, filter);
#endif
    if (path.isEmpty()) return;
    if (!path.endsWith(ports == 1 ? ".s1p" : ".s2p", Qt::CaseInsensitive))
        path += ports == 1 ? ".s1p" : ".s2p";

    try {
        std::vector<rf::ResponseSample> exported = plot_->samples();
        if (ports == 1) {
            for (auto& sample : exported)
                sample.s = {sample.s.s11, 0, 0, 0};
        }
        const std::string text = rf::formatTouchstone(exported, ports, sweep_.portOhms);
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            throw std::runtime_error(file.errorString().toStdString());
        const QByteArray bytes(text.data(), static_cast<qsizetype>(text.size()));
        if (file.write(bytes) != bytes.size())
            throw std::runtime_error(file.errorString().toStdString());
        if (file.error() != QFileDevice::NoError)
            throw std::runtime_error(file.errorString().toStdString());
        file.close();
        platform::finishSave(path);
    } catch (const std::exception& e) {
        QMessageBox::critical(this, tr("Touchstone export failed"), e.what());
    }
}

QImage FrequencyResponseDialog::responseImage()
{
    if (plot_->samples().empty())
        throw std::invalid_argument(("Open Frequency response.\n"
                                     + status_->text()).toStdString());

    // Export at a fixed plot size so the PNG does not depend on the docked panel's size.
    const QSize plotSize(900, 460);
    const auto savedMinimum = plot_->minimumSize();
    const auto savedMaximum = plot_->maximumSize();
    plot_->setFixedSize(plotSize);
    plot_->setFocusBorderEnabled(false);
    const auto plot = plot_->grab();
    plot_->setFocusBorderEnabled(true);
    plot_->setMinimumSize(savedMinimum);
    plot_->setMaximumSize(savedMaximum);
    layout()->activate();  // put the on-screen plot back before returning to the event loop

    const int margin = 20;
    const int width = std::max(900, plotSize.width() + 2 * margin);
    const QString amplitude = document_.responseVswr
        ? tr("VSWR (S11, S22), automatic scale from 1")
        : tr("%1 dB to %2 dB")
              .arg(document_.magnitudeAutoScale ? tr("auto ceiling")
                                                : QString::number(document_.magnitudeCeilingDb, 'g', 7))
              .arg(document_.magnitudeAutoScale ? -100.0 : document_.magnitudeFloorDb, 0, 'g', 7);
    QString header = tr("%1\nFrequency response: %2 - %3 MHz, %4, %5 points; both ports %6 Ω\n"
        "Port 1: input; port 2: load end. External source/start/goal terminations excluded.\n"
        "Microstrip dielectric loss and measured blocks included; complex linear interpolation, no extrapolation.\n"
        "Amplitude %7.")
        .arg(QString::fromStdString(document_.title))
        .arg(sweep_.startMHz, 0, 'g', 8).arg(sweep_.stopMHz, 0, 'g', 8)
        .arg(sweep_.logarithmic ? tr("logarithmic") : tr("linear"))
        .arg(singlePoint_ ? 1 : sweep_.points).arg(sweep_.portOhms, 0, 'g', 8)
        .arg(amplitude);
    if (terminated_)
        header = tr("%1\nTerminated input S11: %2 - %3 MHz, %4, %5 points; input %6 Ω\n"
            "Starting/measured load included; S21/S22 not defined. Complex linear interpolation; no extrapolation.\n"
            "Microstrip dielectric loss and measured blocks included.\n"
            "Amplitude %7.")
            .arg(QString::fromStdString(document_.title))
            .arg(sweep_.startMHz, 0, 'g', 8).arg(sweep_.stopMHz, 0, 'g', 8)
            .arg(sweep_.logarithmic ? tr("logarithmic") : tr("linear"))
            .arg(singlePoint_ ? 1 : sweep_.points).arg(sweep_.portOhms, 0, 'g', 8)
            .arg(amplitude);
    if (singlePoint_) header += tr("\nSingle measured frequency only; no sweep or extrapolation.");
    QImage image(width, plotSize.height() + 240, QImage::Format_RGB32);
    if (image.isNull()) return image;
    image.fill(Qt::white);
    QPainter painter(&image);
    painter.setPen(Qt::black);
    painter.drawText(QRect(margin, margin, width - 2 * margin, 90),
                     Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, header);
    painter.drawPixmap(QRect(QPoint((width - plotSize.width()) / 2, 120), plotSize), plot);
    painter.drawText(QRect(margin, plotSize.height() + 140, width - 2 * margin, 80),
                     Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, marker_->text());
    return image;
}

void FrequencyResponseDialog::setTerminated(bool terminated){
    mode_->setCurrentIndex(terminated ? 2 : (traceS12_->isChecked() ? 1 : 0));
}