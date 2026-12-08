#include "MarkersLimitsDialog.h"

#include "FrequencySpinBox.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace {
// Fixed columns before the per-memory columns.
constexpr int markerFixedColumns = 6;  // Show, Name, Frequency, S11, VSWR, S21
constexpr int limitFixedColumns = 8;   // Show, Name, Trace, Type, Start, Stop, Level, Live

QTableWidgetItem* readOnlyItem(const QString& text)
{
    auto* item = new QTableWidgetItem(text);
    item->setFlags(Qt::ItemIsEnabled);
    return item;
}

QTableWidgetItem* checkItem(bool checked)
{
    auto* item = new QTableWidgetItem;
    item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
    item->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
    return item;
}

QTableWidgetItem* nameItem(const std::string& name)
{
    auto* item = new QTableWidgetItem(QString::fromStdString(name));
    item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsEditable | Qt::ItemIsSelectable);
    return item;
}

QTableWidget* makeTable(const QStringList& headers)
{
    auto* table = new QTableWidget(0, static_cast<int>(headers.size()));
    table->setHorizontalHeaderLabels(headers);
    table->verticalHeader()->hide();
    table->verticalHeader()->setDefaultSectionSize(32);
    table->setSelectionMode(QAbstractItemView::NoSelection);
    table->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    table->horizontalHeader()->setStretchLastSection(false);
    return table;
}

QString lowestUnusedName(const QString& prefix, const std::vector<std::string>& used)
{
    for (int number = 1;; ++number) {
        const QString candidate = prefix + QString::number(number);
        if (std::none_of(used.begin(), used.end(), [&](const std::string& name) {
                return name == candidate.toStdString(); }))
            return candidate;
    }
}
}

MarkersLimitsDialog::MarkersLimitsDialog(QWidget* parent) : QDialog(parent)
{
    setObjectName("markersLimits");
    setWindowTitle(tr("Markers and limits"));
    setModal(false);
    resize(1000, 440);
    auto* layout = new QVBoxLayout(this);
    auto* tabs = new QTabWidget;
    tabs->setObjectName("markersLimitsTabs");

    auto* markerPage = new QWidget;
    auto* markerLayout = new QVBoxLayout(markerPage);
    markerTable_ = makeTable({tr("Show"), tr("Name"), tr("Frequency"), tr("S11 (dB)"),
                              tr("VSWR"), tr("S21 (dB)"), QString{}});
    markerTable_->setObjectName("markerTable");
    markerLayout->addWidget(markerTable_, 1);
    auto* markerButtons = new QHBoxLayout;
    addMarker_ = new QPushButton(tr("Add marker at analysis frequency"));
    addMarker_->setObjectName("addMarker");
    markerButtons->addWidget(addMarker_);
    memoriesOnPlot_ = new QCheckBox(tr("Show markers on memorized traces"));
    memoriesOnPlot_->setObjectName("markersOnMemories");
    memoriesOnPlot_->setToolTip(tr("Draw a dot and a read-out on the plot for each memorized trace "
                                   "that is shown. The table always lists their values."));
    markerButtons->addWidget(memoriesOnPlot_);
    markerButtons->addStretch(1);
    markerLayout->addLayout(markerButtons);
    tabs->addTab(markerPage, tr("Markers"));

    auto* limitPage = new QWidget;
    auto* limitLayout = new QVBoxLayout(limitPage);
    limitTable_ = makeTable({tr("Show"), tr("Name"), tr("Trace"), tr("Type"), tr("Start"),
                             tr("Stop"), tr("Level"), tr("Live network"), QString{}});
    limitTable_->setObjectName("limitTable");
    limitLayout->addWidget(limitTable_, 1);
    auto* limitButtons = new QHBoxLayout;
    addLimit_ = new QPushButton(tr("Add limit"));
    addLimit_->setObjectName("addLimit");
    limitButtons->addWidget(addLimit_);
    limitButtons->addStretch(1);
    limitLayout->addLayout(limitButtons);
    tabs->addTab(limitPage, tr("Limits"));
    layout->addWidget(tabs, 1);

    note_ = new QLabel;
    note_->setObjectName("markersLimitsNote");
    note_->setWordWrap(true);
    note_->setTextFormat(Qt::PlainText);
    layout->addWidget(note_);

    connect(addMarker_, &QPushButton::clicked, this, [this] { addMarker(); });
    connect(addLimit_, &QPushButton::clicked, this, [this] { addLimit(); });
    connect(memoriesOnPlot_, &QCheckBox::toggled, this,
            [this](bool shown) { emit memoriesOnPlotChanged(shown); });

    // Show / Name cells. Readout cells are updated with signals blocked, so only user edits
    // reach these handlers.
    connect(markerTable_, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* item) {
        const int row = item->row();
        if (row < 0 || row >= static_cast<int>(markers_.size())) return;
        auto& marker = markers_[static_cast<std::size_t>(row)];
        if (item->column() == 0) {
            marker.visible = item->checkState() == Qt::Checked;
        } else if (item->column() == 1) {
            const QString name = item->text().trimmed().left(200);
            if (name.isEmpty()) {  // keep the old name rather than an unnamed marker
                const QSignalBlocker block(markerTable_);
                item->setText(QString::fromStdString(marker.name));
                return;
            }
            marker.name = name.toStdString();
        } else {
            return;
        }
        commitMarkers();
    });
    connect(limitTable_, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* item) {
        const int row = item->row();
        if (row < 0 || row >= static_cast<int>(limits_.size())) return;
        auto& limit = limits_[static_cast<std::size_t>(row)];
        if (item->column() == 0) {
            limit.visible = item->checkState() == Qt::Checked;
        } else if (item->column() == 1) {
            const QString name = item->text().trimmed().left(200);
            if (name.isEmpty()) {
                const QSignalBlocker block(limitTable_);
                item->setText(QString::fromStdString(limit.name));
                return;
            }
            limit.name = name.toStdString();
        } else {
            return;
        }
        commitLimits();
    });
}

void MarkersLimitsDialog::setState(const State& state)
{
    analysisMHz_ = state.analysisMHz;
    sweepStartMHz_ = state.sweepStartMHz;
    sweepStopMHz_ = state.sweepStopMHz;
    terminated_ = state.terminated;
    markerReadouts_ = state.markerReadouts;
    limitReadouts_ = state.limitReadouts;
    {
        const QSignalBlocker block(memoriesOnPlot_);  // only the user's clicks are reported
        memoriesOnPlot_->setChecked(state.memoriesOnPlot);
    }
    const bool namesChanged = memoryNames_ != state.memoryNames;
    memoryNames_ = state.memoryNames;
    // Rebuild only when the lists themselves differ from what the tables already show.
    if (namesChanged || markers_ != state.markers) {
        markers_ = state.markers;
        rebuildMarkers();
    }
    if (namesChanged || limits_ != state.limits) {
        limits_ = state.limits;
        rebuildLimits();
    }
    addMarker_->setEnabled(markers_.size() < rf::maxResponseMarkers);
    addLimit_->setEnabled(limits_.size() < rf::maxResponseLimits);
    note_->setText(terminated_
        ? tr("Terminated view: only S11 is defined, so limits on S12, S21 and S22 are not evaluated. "
             "Limit levels are in dB; with a VSWR axis they are drawn as the equivalent VSWR. "
             "Results use the plotted sweep points.")
        : tr("Limit levels are in dB; with a VSWR axis they are drawn as the equivalent VSWR. "
             "Results use the plotted sweep points. Memories are compared on S11 only."));
    refreshReadouts();
}

void MarkersLimitsDialog::rebuildMarkers()
{
    const QSignalBlocker block(markerTable_);
    // Dropping the rows also drops their cell widgets (clearContents() would keep them).
    markerTable_->setRowCount(0);
    const int memoryColumns = static_cast<int>(memoryNames_.size());
    QStringList headers{tr("Show"), tr("Name"), tr("Frequency"), tr("S11 (dB)"), tr("VSWR"),
                        tr("S21 (dB)")};
    for (const auto& name : memoryNames_) headers << tr("%1 S11 (dB)").arg(name);
    headers << QString{};
    markerTable_->setColumnCount(markerFixedColumns + memoryColumns + 1);
    markerTable_->setHorizontalHeaderLabels(headers);
    markerTable_->setRowCount(static_cast<int>(markers_.size()));
    for (int row = 0; row < static_cast<int>(markers_.size()); ++row) {
        const auto& marker = markers_[static_cast<std::size_t>(row)];
        markerTable_->setItem(row, 0, checkItem(marker.visible));
        markerTable_->setItem(row, 1, nameItem(marker.name));
        auto* spin = new FrequencySpinBox;
        spin->setObjectName(QStringLiteral("markerFrequency%1").arg(row));
        spin->setValue(marker.frequencyMHz);
        markerTable_->setCellWidget(row, 2, frequencyEditor(spin));
        connect(spin, &QDoubleSpinBox::valueChanged, this, [this, row](double value) {
            if (row >= static_cast<int>(markers_.size())) return;
            markers_[static_cast<std::size_t>(row)].frequencyMHz = value;
            commitMarkers();
        });
        for (int column = 3; column < markerFixedColumns + memoryColumns; ++column)
            markerTable_->setItem(row, column, readOnlyItem({}));
        auto* remove = new QToolButton;
        remove->setText(tr("Remove"));
        remove->setObjectName(QStringLiteral("removeMarker%1").arg(row));
        markerTable_->setCellWidget(row, markerFixedColumns + memoryColumns, remove);
        connect(remove, &QToolButton::clicked, this, [this, row] {
            if (row >= static_cast<int>(markers_.size())) return;
            markers_.erase(markers_.begin() + row);
            rebuildMarkers();
            addMarker_->setEnabled(markers_.size() < rf::maxResponseMarkers);
            commitMarkers();
        });
    }
    markerTable_->setColumnWidth(0, 50);
    markerTable_->setColumnWidth(1, 110);
    markerTable_->setColumnWidth(2, 190);
    for (int column = 3; column < markerFixedColumns + memoryColumns; ++column)
        markerTable_->setColumnWidth(column, column < markerFixedColumns ? 90 : 130);
    markerTable_->setColumnWidth(markerFixedColumns + memoryColumns, 80);
    refreshReadouts();
}

void MarkersLimitsDialog::rebuildLimits()
{
    const QSignalBlocker block(limitTable_);
    // Dropping the rows also drops their cell widgets (clearContents() would keep them).
    limitTable_->setRowCount(0);
    const int memoryColumns = static_cast<int>(memoryNames_.size());
    QStringList headers{tr("Show"), tr("Name"), tr("Trace"), tr("Type"), tr("Start"), tr("Stop"),
                        tr("Level"), tr("Live network")};
    for (const auto& name : memoryNames_) headers << name;
    headers << QString{};
    limitTable_->setColumnCount(limitFixedColumns + memoryColumns + 1);
    limitTable_->setHorizontalHeaderLabels(headers);
    limitTable_->setRowCount(static_cast<int>(limits_.size()));
    for (int row = 0; row < static_cast<int>(limits_.size()); ++row) {
        const auto& limit = limits_[static_cast<std::size_t>(row)];
        limitTable_->setItem(row, 0, checkItem(limit.visible));
        limitTable_->setItem(row, 1, nameItem(limit.name));

        auto* trace = new QComboBox;
        trace->addItems({QStringLiteral("S11"), QStringLiteral("S12"), QStringLiteral("S21"),
                         QStringLiteral("S22")});
        trace->setCurrentIndex(static_cast<int>(limit.trace));
        limitTable_->setCellWidget(row, 2, trace);
        connect(trace, &QComboBox::currentIndexChanged, this, [this, row](int index) {
            if (row >= static_cast<int>(limits_.size()) || index < 0) return;
            limits_[static_cast<std::size_t>(row)].trace = static_cast<rf::LimitTrace>(index);
            commitLimits();
        });

        auto* type = new QComboBox;
        type->addItems({tr("Maximum"), tr("Minimum")});
        type->setCurrentIndex(static_cast<int>(limit.type));
        type->setToolTip(tr("Maximum: the trace must stay at or below the level.\n"
                            "Minimum: the trace must stay at or above the level."));
        limitTable_->setCellWidget(row, 3, type);
        connect(type, &QComboBox::currentIndexChanged, this, [this, row](int index) {
            if (row >= static_cast<int>(limits_.size()) || index < 0) return;
            limits_[static_cast<std::size_t>(row)].type = static_cast<rf::LimitType>(index);
            commitLimits();
        });

        auto* start = new FrequencySpinBox;
        start->setObjectName(QStringLiteral("limitStart%1").arg(row));
        start->setValue(limit.startMHz);
        auto* stop = new FrequencySpinBox;
        stop->setObjectName(QStringLiteral("limitStop%1").arg(row));
        stop->setValue(limit.stopMHz);
        limitTable_->setCellWidget(row, 4, frequencyEditor(start));
        limitTable_->setCellWidget(row, 5, frequencyEditor(stop));
        // The range must stay ordered: moving one end past the other drags the other along.
        connect(start, &QDoubleSpinBox::valueChanged, this, [this, row, stop](double value) {
            if (row >= static_cast<int>(limits_.size())) return;
            auto& entry = limits_[static_cast<std::size_t>(row)];
            entry.startMHz = value;
            if (entry.stopMHz < value) {
                entry.stopMHz = value;
                const QSignalBlocker stopBlock(stop);
                stop->setValue(value);
            }
            commitLimits();
        });
        connect(stop, &QDoubleSpinBox::valueChanged, this, [this, row, start](double value) {
            if (row >= static_cast<int>(limits_.size())) return;
            auto& entry = limits_[static_cast<std::size_t>(row)];
            entry.stopMHz = value;
            if (entry.startMHz > value) {
                entry.startMHz = value;
                const QSignalBlocker startBlock(start);
                start->setValue(value);
            }
            commitLimits();
        });

        auto* level = new QDoubleSpinBox;
        level->setObjectName(QStringLiteral("limitLevel%1").arg(row));
        level->setRange(-150, 150);
        level->setDecimals(1);
        level->setSingleStep(1);
        level->setSuffix(QStringLiteral(" dB"));
        level->setKeyboardTracking(false);
        level->setValue(limit.levelDb);
        limitTable_->setCellWidget(row, 6, level);
        connect(level, &QDoubleSpinBox::valueChanged, this, [this, row](double value) {
            if (row >= static_cast<int>(limits_.size())) return;
            limits_[static_cast<std::size_t>(row)].levelDb = value;
            commitLimits();
        });

        for (int column = 7; column < limitFixedColumns + memoryColumns; ++column)
            limitTable_->setItem(row, column, readOnlyItem({}));
        auto* remove = new QToolButton;
        remove->setText(tr("Remove"));
        remove->setObjectName(QStringLiteral("removeLimit%1").arg(row));
        limitTable_->setCellWidget(row, limitFixedColumns + memoryColumns, remove);
        connect(remove, &QToolButton::clicked, this, [this, row] {
            if (row >= static_cast<int>(limits_.size())) return;
            limits_.erase(limits_.begin() + row);
            rebuildLimits();
            addLimit_->setEnabled(limits_.size() < rf::maxResponseLimits);
            commitLimits();
        });
    }
    limitTable_->setColumnWidth(0, 50);
    limitTable_->setColumnWidth(1, 100);
    limitTable_->setColumnWidth(2, 70);
    limitTable_->setColumnWidth(3, 100);
    limitTable_->setColumnWidth(4, 190);
    limitTable_->setColumnWidth(5, 190);
    limitTable_->setColumnWidth(6, 90);
    limitTable_->setColumnWidth(7, 180);
    for (int column = limitFixedColumns; column < limitFixedColumns + memoryColumns; ++column)
        limitTable_->setColumnWidth(column, 180);
    limitTable_->setColumnWidth(limitFixedColumns + memoryColumns, 80);
    refreshReadouts();
}

void MarkersLimitsDialog::refreshReadouts()
{
    {
        const QSignalBlocker block(markerTable_);
        const int memoryColumns = static_cast<int>(memoryNames_.size());
        for (int row = 0; row < markerTable_->rowCount()
                          && row < static_cast<int>(markerReadouts_.size()); ++row) {
            const auto& readout = markerReadouts_[static_cast<std::size_t>(row)];
            const auto set = [&](int column, const QString& text) {
                if (auto* item = markerTable_->item(row, column)) item->setText(text);
            };
            set(3, readout.s11Db);
            set(4, readout.vswr);
            set(5, readout.s21Db);
            for (int m = 0; m < memoryColumns && m < readout.memoryS11Db.size(); ++m)
                set(markerFixedColumns + m, readout.memoryS11Db[m]);
        }
    }
    {
        const QSignalBlocker block(limitTable_);
        const int memoryColumns = static_cast<int>(memoryNames_.size());
        for (int row = 0; row < limitTable_->rowCount()
                          && row < static_cast<int>(limitReadouts_.size()); ++row) {
            const auto& readout = limitReadouts_[static_cast<std::size_t>(row)];
            const auto set = [&](int column, const QString& text) {
                if (auto* item = limitTable_->item(row, column)) item->setText(text);
            };
            set(7, readout.live);
            for (int m = 0; m < memoryColumns && m < readout.memories.size(); ++m)
                set(limitFixedColumns + m, readout.memories[m]);
        }
    }
}

void MarkersLimitsDialog::addMarker()
{
    if (markers_.size() >= rf::maxResponseMarkers) return;
    std::vector<std::string> used;
    for (const auto& marker : markers_) used.push_back(marker.name);
    rf::ResponseMarker marker;
    marker.name = lowestUnusedName(QStringLiteral("M"), used).toStdString();
    marker.frequencyMHz = analysisMHz_;
    markers_.push_back(std::move(marker));
    rebuildMarkers();
    addMarker_->setEnabled(markers_.size() < rf::maxResponseMarkers);
    commitMarkers();
}

void MarkersLimitsDialog::addLimit()
{
    if (limits_.size() >= rf::maxResponseLimits) return;
    std::vector<std::string> used;
    for (const auto& limit : limits_) used.push_back(limit.name);
    rf::ResponseLimit limit;
    limit.name = lowestUnusedName(QStringLiteral("L"), used).toStdString();
    limit.startMHz = sweepStartMHz_;
    limit.stopMHz = sweepStopMHz_;
    limit.levelDb = -10;
    limits_.push_back(std::move(limit));
    rebuildLimits();
    addLimit_->setEnabled(limits_.size() < rf::maxResponseLimits);
    commitLimits();
}

void MarkersLimitsDialog::commitMarkers()
{
    emit markersChanged(markers_);
}

void MarkersLimitsDialog::commitLimits()
{
    emit limitsChanged(limits_);
}
