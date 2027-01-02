#include "Editors.h"
#include "Platform.h"
#include "FrequencySpinBox.h"
#include "Touchstone.h"

#include <QComboBox>
#include <QAbstractItemView>
#include <QApplication>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

#include <cmath>
#include <functional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {
class ComponentDialog final : public QDialog
{
public:
    explicit ComponentDialog(QWidget* parent) : QDialog(parent)
    {
        qApp->installEventFilter(this);
    }

    ~ComponentDialog() override { qApp->removeEventFilter(this); }

    std::vector<QWidget*> tabControls;
    std::function<void()> acceptEdit;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        auto* widget = qobject_cast<QWidget*>(watched);
        if (!widget
            || (event->type() != QEvent::KeyPress && event->type() != QEvent::ShortcutOverride))
            return QDialog::eventFilter(watched, event);
        auto* owner = widget;
        while (owner && !qobject_cast<QDialog*>(owner)) owner = owner->parentWidget();
        if (owner != this) return QDialog::eventFilter(watched, event);
        auto* key = static_cast<QKeyEvent*>(event);
        const bool tab = key->key() == Qt::Key_Tab || key->key() == Qt::Key_Backtab;
        if (key->key() != Qt::Key_Return && key->key() != Qt::Key_Enter
            && key->key() != Qt::Key_Escape && !tab)
            return QDialog::eventFilter(watched, event);
        QComboBox* popup = nullptr;
        for (auto* combo : findChildren<QComboBox*>())
            if (combo->view()->isVisible()) {
                popup = combo;
                break;
            }
        if (tab && !popup) return QDialog::eventFilter(watched, event);
        key->accept();
        if (event->type() == QEvent::ShortcutOverride) return true;
        // A popup normally consumes Enter before the dialog sees it.
        if (popup) {
            if (key->key() != Qt::Key_Escape) {
                const auto index = popup->view()->currentIndex();
                if (index.isValid()) popup->setCurrentIndex(index.row());
            }
            popup->hidePopup();
        }
        if (tab) {
            popup->setFocus();
            return focusNextPrevChild(key->key() == Qt::Key_Tab
                                      && !(key->modifiers() & Qt::ShiftModifier));
        }
        if (key->key() != Qt::Key_Escape && acceptEdit) acceptEdit();
        return true;
    }

    bool focusNextPrevChild(bool next) override
    {
        const int count = static_cast<int>(tabControls.size());
        int current = -1;
        for (int i = 0; i < count; ++i) {
            if (tabControls[i] == focusWidget() || tabControls[i]->isAncestorOf(focusWidget())) {
                current = i;
                break;
            }
        }
        if (current < 0) return QDialog::focusNextPrevChild(next);
        for (int step = 1; step <= count; ++step) {
            const int index = (current + (next ? step : count - step)) % count;
            auto* control = tabControls[index];
            if (control->isVisible() && control->isEnabled()
                && (control->focusPolicy() & Qt::TabFocus)) {
                control->setFocus(next ? Qt::TabFocusReason : Qt::BacktabFocusReason);
                return true;
            }
        }
        return QDialog::focusNextPrevChild(next);
    }
};

QDoubleSpinBox* field(QFormLayout* form, const QString& label, double value,
                      const QString& name, int decimals, double minimum = 1e-9,
                      double maximum = 1e12)
{
    auto* result = new QDoubleSpinBox;
    result->setObjectName(name);
    result->setDecimals(decimals);
    result->setRange(minimum, maximum);
    result->setValue(value);
    result->setKeyboardTracking(false);
    form->addRow(label, result);
    return result;
}

QDialogButtonBox* buttons(QDialog& dialog, QVBoxLayout* layout)
{
    auto* result = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    result->button(QDialogButtonBox::Ok)->setDefault(true);
    layout->addWidget(result);
    QObject::connect(result, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    return result;
}
}

double fieldValue(const QDoubleSpinBox* spin, double original)
{
    const double shown = QString::number(original, 'f', spin->decimals()).toDouble();
    return spin->value() == shown ? original : spin->value();
}

QString measuredDescription(const rf::TouchstoneData& data)
{
    return QString("Touchstone %1, %2, %3 Ω, %4-%5 MHz (%6 samples)")
        .arg(QString::fromStdString(data.name),
             data.ports == 1 ? "one-port load" : "P1=input / P2=load",
             QString::number(data.referenceOhms, 'g', 7),
             QString::number(data.samples.front().frequencyMHz, 'g', 7),
             QString::number(data.samples.back().frequencyMHz, 'g', 7))
        .arg(data.samples.size());
}

rf::TouchstoneData readTouchstoneFile(const QString& path, int ports)
{
    const auto suffix = QFileInfo(path).suffix().toLower();
    if (suffix != (ports == 1 ? "s1p" : "s2p"))
        throw std::invalid_argument(ports == 1 ? "Choose a one-port Touchstone .s1p file."
                                               : "Choose a two-port Touchstone .s2p file.");
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        throw std::runtime_error(file.errorString().toStdString());
    if (file.size() > 16 * 1024 * 1024)
        throw std::invalid_argument("Touchstone files must be at most 16 MiB.");
    const auto bytes = file.readAll();
    if (file.error() != QFileDevice::NoError)
        throw std::runtime_error(file.errorString().toStdString());
    return rf::parseTouchstone(std::string_view(bytes.constData(), bytes.size()), ports,
                               QFileInfo(path).fileName().toStdString());
}

static QString componentDescriptionBase(const rf::Component& c, int decimals)
{
    // decimals < 0 keeps full precision (used for export and editing); otherwise the
    // value is rounded to at most `decimals` places with trailing zeros removed.
    const auto n = [decimals](double value) {
        if (decimals < 0 || !std::isfinite(value)) return QString::number(value, 'g', 7);
        auto text = QString::number(value, 'f', decimals);
        if (text.contains('.')) {
            while (text.endsWith('0')) text.chop(1);
            if (text.endsWith('.')) text.chop(1);
        }
        if (text == "-0") text = "0";
        return text;
    };
    switch (c.kind) {
    case rf::Kind::Measured:
        return measuredDescription(c.measured);
    case rf::Kind::Resistor: return QString("R %1 Ω").arg(n(c.resistance));
    case rf::Kind::Capacitor: return QString("C %1 pF").arg(n(c.capacitancePf));
    case rf::Kind::Inductor: return QString("L %1 nH").arg(n(c.inductanceNh));
    case rf::Kind::Line:
        return QString("TL %1 Ω, %2 deg @ %3 MHz")
            .arg(n(c.lineOhms), n(c.lengthDegrees), n(c.referenceMHz));
    case rf::Kind::Transformer:
        return QString("Ideal transformer %1:1 (source:load)").arg(n(c.turnsRatio));
    case rf::Kind::Coax:
    case rf::Kind::Microstrip: {
        const auto parameters = rf::lineParameters(c);
        QString result = QString("%1 %2 Ω, %3 deg @ %4 MHz")
            .arg(c.kind == rf::Kind::Coax ? "Coax" : "Microstrip",
                 n(parameters.impedanceOhms), n(parameters.lengthDegrees), n(c.referenceMHz));
        if (c.lengthMode == rf::LengthMode::Physical)
            result += QString(", %1 mm").arg(n(c.physicalLengthMm));
        if (c.kind == rf::Kind::Coax)
            result += c.velocityMode == rf::VelocityMode::Factor
                ? QString(", VF %1").arg(n(c.velocityFactor))
                : QString(", Dk %1").arg(n(c.dielectricConstant));
        else
            result += QString(", W/H %1/%2 mm, Dk %3, DF %4")
                .arg(n(c.stripWidthMm), n(c.substrateHeightMm), n(c.substrateDk), n(c.lossTangent));
        return result;
    }
    case rf::Kind::SeriesRlc:
    case rf::Kind::ParallelRlc:
        return QString("%1: %2 Ω, %3 nH, %4 pF (tune %5)")
            .arg(QString::fromStdString(rf::kindName(c.kind)), n(c.resistance),
                 n(c.inductanceNh), n(c.capacitancePf),
                 c.tune == rf::Tune::Resistance ? "R" : c.tune == rf::Tune::Inductance ? "L" : "C");
    }
    throw std::invalid_argument("Unknown component type.");
}

QString componentDescription(const rf::Component& c, int decimals)
{
    auto text = componentDescriptionBase(c, decimals);
    if (rf::isTransmissionLine(c.kind) && c.tune == rf::Tune::Impedance)
        text += " (tune Z0)";
    return text;
}

std::optional<rf::Component> editComponent(QWidget* parent, const rf::Component& original,
                                           int decimals, Placement* placement)
{
    if (original.kind == rf::Kind::Measured) {
        QMessageBox::information(parent, "Measured two-port",
            componentDescription(original) + "\n\nMeasured data is read-only. Delete this block and import another file to replace it.");
        return std::nullopt;
    }
    ComponentDialog dialog(parent);
    dialog.setObjectName("componentEditor");
    dialog.setWindowTitle("Component");
    dialog.setStyleSheet(
        "QComboBox, QDoubleSpinBox { border: 3px solid palette(mid); padding: 3px; }"
        "QComboBox:focus, QDoubleSpinBox:focus { border-color: palette(highlight); }"
        "QComboBox:focus, QDoubleSpinBox:focus QLineEdit {"
        " background-color: palette(highlight); color: palette(highlighted-text); }");
    auto* layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(12);
    auto* form = new QFormLayout;
    form->setHorizontalSpacing(20);
    form->setVerticalSpacing(8);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    layout->addLayout(form);
    auto* kind = new QComboBox;
    kind->setObjectName("componentKind");
    for (int i = 10; i <= static_cast<int>(rf::Kind::Microstrip); ++i)
        kind->addItem(QString::fromStdString(rf::kindName(static_cast<rf::Kind>(i))), i);
    kind->setCurrentIndex(kind->findData(static_cast<int>(original.kind)));
    form->addRow("Type", kind);
    auto* connection = new QComboBox;
    connection->setObjectName("componentConnection");
    form->addRow("Connection", connection);
    auto* resistance = field(form, "Resistance (Ω)", original.resistance, "resistance", decimals);
    auto* inductance = field(form, "Inductance (nH)", original.inductanceNh, "inductance", decimals);
    auto* capacitance = field(form, "Capacitance (pF)", original.capacitancePf, "capacitance", decimals);
    auto* lineOhms = field(form, "Line impedance (Ω)", original.lineOhms, "lineOhms", decimals);
    auto* length = field(form, "Electrical length (deg)", original.lengthDegrees, "length", decimals, 0, 36000);
    auto* reference = addFrequencyRow(form, "Length reference", "lineFrequency", original.referenceMHz);
    auto* ratio = field(form, "Turns ratio (source : load = N : 1)", original.turnsRatio,
                        "turnsRatio", decimals, 1e-6, 1e6);
    auto* lengthMode = new QComboBox;
    lengthMode->setObjectName("lengthMode");
    lengthMode->addItems({"Electrical length", "Physical length (mm)"});
    lengthMode->setCurrentIndex(static_cast<int>(original.lengthMode));
    form->addRow("Length input", lengthMode);
    auto* physical = field(form, "Physical length (mm)", original.physicalLengthMm, "physicalLength", decimals, 0, 1e9);
    auto* velocityMode = new QComboBox;
    velocityMode->setObjectName("velocityMode");
    velocityMode->addItems({"Velocity factor", "Dielectric constant"});
    velocityMode->setCurrentIndex(static_cast<int>(original.velocityMode));
    form->addRow("Coax propagation", velocityMode);
    auto* velocity = field(form, "Velocity factor (v/c)", original.velocityFactor, "velocityFactor", decimals, 1e-9, 1);
    auto* dielectric = field(form, "Coax dielectric constant", original.dielectricConstant, "dielectricConstant", decimals, 1, 128);
    auto* height = field(form, "Substrate height (mm)", original.substrateHeightMm, "substrateHeight", decimals, 1e-6, 1e6);
    auto* width = field(form, "Strip width (mm)", original.stripWidthMm, "stripWidth", decimals, 1e-6, 1e8);
    auto* dk = field(form, "Substrate Dk", original.substrateDk, "substrateDk", decimals, 1, 128);
    auto* df = field(form, "Loss tangent / DF", original.lossTangent, "lossTangent",
                     std::max(decimals, 4), 0, 0.1);  // typical DF is 0.001-0.02
    auto* target = field(form, "Target impedance (Ω)", original.lineOhms, "targetImpedance", decimals);
    auto* solve = new QPushButton("Calculate width from target impedance");
    solve->setObjectName("calculateWidth");
    solve->setAutoDefault(false);
    form->addRow(solve);
    auto* preview = new QLabel;
    preview->setObjectName("linePreview");
    preview->setWordWrap(true);
    preview->setTextFormat(Qt::PlainText);
    preview->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto* results = new QGroupBox("Calculated results");
    auto* resultsLayout = new QVBoxLayout(results);
    resultsLayout->addWidget(preview);
    layout->addWidget(results);
    auto* modelNotes = new QGroupBox("Microstrip model / limits");
    modelNotes->setObjectName("microstripModelNotes");
    auto* notesLayout = new QVBoxLayout(modelNotes);
    auto* notes = new QLabel(
        "Hammerstad-Jensen: quasi-static, zero copper thickness, infinite ground.\n"
        "Dielectric loss only. Excludes copper/roughness loss, solder mask, radiation, "
        "discontinuities, dispersion, and open-end correction.\n"
        "Supported: W/H 0.01-100; Dk 1-128; DF 0-0.1.");
    notes->setWordWrap(true);
    notesLayout->addWidget(notes);
    layout->addWidget(modelNotes);
    auto* tuning = new QComboBox;
    tuning->setObjectName("tuningParameter");
    form->addRow("Keyboard tuning parameter", tuning);
    QComboBox* side = nullptr;
    if (placement) {
        side = new QComboBox;
        side->setObjectName("componentPlacement");
        side->addItem("Left of selected component", static_cast<int>(Placement::Left));
        side->addItem("Right of selected component", static_cast<int>(Placement::Right));
        side->setCurrentIndex(side->findData(static_cast<int>(*placement)));
        form->addRow("Position", side);
    }
    bool tuningForLine = false;
    bool tuningPopulated = false;
    for (auto* control : dialog.findChildren<QComboBox*>())
        control->setFocusPolicy(Qt::StrongFocus);
    QDialogButtonBox* buttonBox = nullptr;
    const auto updateTabOrder = [&] {
        std::vector<QWidget*> controls;
        const auto append = [&](QWidget* control) {
            if (control) controls.push_back(control);
        };
        const auto isControl = [](QWidget* w) {
            return qobject_cast<QComboBox*>(w) || qobject_cast<QDoubleSpinBox*>(w);
        };
        for (int row = 0; row < form->rowCount(); ++row) {
            auto* item = form->itemAt(row, QFormLayout::FieldRole);
            auto* widget = item ? item->widget() : nullptr;
            if (!widget) continue;
            if (isControl(widget)) {
                append(widget);
            } else {
                // Frequency rows wrap a spin box and its unit combo: spin first, then combo.
                for (auto* child : widget->findChildren<QWidget*>(Qt::FindDirectChildrenOnly))
                    if (isControl(child)) append(child);
            }
        }
        dialog.tabControls = std::move(controls);
    };
    const auto update = [&] {
        const auto k = static_cast<rf::Kind>(kind->currentData().toInt());
        const bool line = rf::isTransmissionLine(k);
        const bool coax = k == rf::Kind::Coax;
        const bool strip = k == rf::Kind::Microstrip;
        const bool transformer = k == rf::Kind::Transformer;
        const bool compound = k == rf::Kind::SeriesRlc || k == rf::Kind::ParallelRlc;
        const int previous = connection->currentData().toInt();
        connection->clear();
        for (int i = line || transformer ? 3 : 1; i <= (line ? 5 : transformer ? 3 : 2); ++i)
            connection->addItem(QString::fromStdString(rf::connectionName(static_cast<rf::Connection>(i))), i);
        const int index = connection->findData(previous);
        connection->setCurrentIndex(index >= 0 ? index : 0);
        form->setRowVisible(resistance, compound || k == rf::Kind::Resistor);
        form->setRowVisible(inductance, compound || k == rf::Kind::Inductor);
        form->setRowVisible(capacitance, compound || k == rf::Kind::Capacitor);
        form->setRowVisible(lineOhms, line && !strip);
        form->setRowVisible(lengthMode, coax || strip);
        form->setRowVisible(length, line && (k == rf::Kind::Line || lengthMode->currentIndex() == 0));
        form->setRowVisible(physical, (coax || strip) && lengthMode->currentIndex() == 1);
        form->setRowVisible(reference->parentWidget(), line);
        form->setRowVisible(ratio, transformer);
        form->setRowVisible(velocityMode, coax);
        form->setRowVisible(velocity, coax && velocityMode->currentIndex() == 0);
        form->setRowVisible(dielectric, coax && velocityMode->currentIndex() == 1);
        for (auto* control : {height, width, dk, df, target}) form->setRowVisible(control, strip);
        form->setRowVisible(solve, strip);
        if (!tuningPopulated || tuningForLine != line) {
            const int wanted = tuningPopulated ? tuning->currentData().toInt()
                                               : static_cast<int>(original.tune);
            tuning->clear();
            if (line) {
                tuning->addItem("Length", static_cast<int>(rf::Tune::Length));
                tuning->addItem("Characteristic impedance", static_cast<int>(rf::Tune::Impedance));
            } else {
                tuning->addItem("Resistance", static_cast<int>(rf::Tune::Resistance));
                tuning->addItem("Inductance", static_cast<int>(rf::Tune::Inductance));
                tuning->addItem("Capacitance", static_cast<int>(rf::Tune::Capacitance));
            }
            const int found = tuning->findData(wanted);
            tuning->setCurrentIndex(found >= 0 ? found : 0);
            tuningForLine = line;
            tuningPopulated = true;
        }
        form->setRowVisible(tuning, compound || line);
        dialog.setWindowTitle(strip ? "Microstrip calculator / element" : "Component");
        dialog.setMinimumWidth(strip ? 640 : 480);
        results->setVisible(line || transformer);
        modelNotes->setVisible(strip);
        updateTabOrder();
    };
    QObject::connect(kind, &QComboBox::currentIndexChanged, &dialog, update);
    update();
    connection->setCurrentIndex(connection->findData(static_cast<int>(original.connection)));
    const auto focusValue = [&] {
        switch (static_cast<rf::Kind>(kind->currentData().toInt())) {
        case rf::Kind::Resistor: return resistance;
        case rf::Kind::Inductor: return inductance;
        case rf::Kind::Capacitor: return capacitance;
        case rf::Kind::Line:
            return tuning->currentData().toInt() == static_cast<int>(rf::Tune::Impedance) ? lineOhms : length;
        case rf::Kind::Transformer: return ratio;
        case rf::Kind::Coax:
            if (tuning->currentData().toInt() == static_cast<int>(rf::Tune::Impedance)) return lineOhms;
            return lengthMode->currentIndex() == 1 ? physical : length;
        case rf::Kind::Microstrip:
            if (tuning->currentData().toInt() == static_cast<int>(rf::Tune::Impedance)) return width;
            return lengthMode->currentIndex() == 1 ? physical : length;
        case rf::Kind::ParallelRlc:
        case rf::Kind::SeriesRlc:
            return original.tune == rf::Tune::Resistance ? resistance
                : original.tune == rf::Tune::Inductance ? inductance : capacitance;
        case rf::Kind::Measured: break;
        }
        throw std::invalid_argument("Unknown component type.");
    };
    auto* initialValue = focusValue();
    initialValue->setFocus(Qt::TabFocusReason);
    initialValue->selectAll();
    auto result = original;
    buttonBox = buttons(dialog, layout);
    auto* box = buttonBox;
    for (auto* button : box->buttons()) {
        button->setFocusPolicy(Qt::NoFocus);
        if (auto* push = qobject_cast<QPushButton*>(button)) push->setAutoDefault(false);
    }
    solve->setFocusPolicy(Qt::NoFocus);
    dialog.acceptEdit = [&] {
        for (auto* spin : dialog.findChildren<QDoubleSpinBox*>())
            if (spin->isVisible()) spin->interpretText();
        box->button(QDialogButtonBox::Ok)->click();
    };
    updateTabOrder();
    const auto read = [&] {
        auto value = original;
        value.kind = static_cast<rf::Kind>(kind->currentData().toInt());
        value.connection = static_cast<rf::Connection>(connection->currentData().toInt());
        if (tuning->currentIndex() >= 0 && (rf::isTransmissionLine(value.kind)
            || value.kind == rf::Kind::SeriesRlc || value.kind == rf::Kind::ParallelRlc))
            value.tune = static_cast<rf::Tune>(tuning->currentData().toInt());
        value.resistance = fieldValue(resistance, original.resistance);
        value.inductanceNh = fieldValue(inductance, original.inductanceNh);
        value.capacitancePf = fieldValue(capacitance, original.capacitancePf);
        value.lineOhms = fieldValue(lineOhms, original.lineOhms);
        value.lengthDegrees = fieldValue(length, original.lengthDegrees);
        value.referenceMHz = reference->value();
        value.turnsRatio = fieldValue(ratio, original.turnsRatio);
        value.lengthMode = static_cast<rf::LengthMode>(lengthMode->currentIndex());
        value.velocityMode = static_cast<rf::VelocityMode>(velocityMode->currentIndex());
        value.physicalLengthMm = fieldValue(physical, original.physicalLengthMm);
        value.velocityFactor = fieldValue(velocity, original.velocityFactor);
        value.dielectricConstant = fieldValue(dielectric, original.dielectricConstant);
        value.substrateHeightMm = fieldValue(height, original.substrateHeightMm);
        value.stripWidthMm = fieldValue(width, original.stripWidthMm);
        value.substrateDk = fieldValue(dk, original.substrateDk);
        value.lossTangent = fieldValue(df, original.lossTangent);
        return value;
    };
    const auto showPreview = [&] {
        if (connection->currentIndex() < 0) return;
        try {
            const auto value = read();
            rf::validate(value);
            box->button(QDialogButtonBox::Ok)->setEnabled(true);
            if (value.kind == rf::Kind::Transformer) {
                preview->setText(QString("Z(source) = %1 x Z(load). Ideal, lossless, frequency-independent.")
                                    .arg(value.turnsRatio * value.turnsRatio, 0, 'g', 8));
            } else if (rf::isTransmissionLine(value.kind)) {
                const auto p = rf::lineParameters(value);
                QString message = QString("Z0: %1 Ω\nElectrical length: %2 deg @ %3 MHz")
                    .arg(p.impedanceOhms, 0, 'g', 6).arg(p.lengthDegrees, 0, 'g', 6)
                    .arg(value.referenceMHz, 0, 'g', 6);
                if (value.kind == rf::Kind::Microstrip) {
                    const auto m = rf::microstrip(value.stripWidthMm, value.substrateHeightMm, value.substrateDk);
                    message += QString("\nEffective Dk: %1\nMatched dielectric loss: %2 dB @ %3 MHz")
                        .arg(m.effectivePermittivity, 0, 'g', 6)
                        .arg(p.attenuationNepers * 20 / std::log(10.0), 0, 'g', 6)
                        .arg(value.referenceMHz, 0, 'g', 6);
                } else {
                    message += "\nIdeal lossless line.";
                }
                preview->setText(message);
            }
        } catch (const std::exception& e) {
            box->button(QDialogButtonBox::Ok)->setEnabled(false);
            results->show();
            preview->setText(QString("Invalid component: %1").arg(e.what()));
        }
    };
    for (auto* spin : dialog.findChildren<QDoubleSpinBox*>())
        QObject::connect(spin, &QDoubleSpinBox::valueChanged, &dialog, showPreview);
    QObject::connect(kind, &QComboBox::currentIndexChanged, &dialog, showPreview);
    QObject::connect(connection, &QComboBox::currentIndexChanged, &dialog, showPreview);
    QObject::connect(lengthMode, &QComboBox::currentIndexChanged, &dialog, [&] { update(); showPreview(); });
    QObject::connect(velocityMode, &QComboBox::currentIndexChanged, &dialog, [&] { update(); showPreview(); });
    QObject::connect(solve, &QPushButton::clicked, &dialog, [&] {
        try {
            const double calculated = rf::microstripWidth(target->value(), height->value(), dk->value());
            if (calculated < width->minimum() || calculated > width->maximum())
                throw std::invalid_argument("Calculated width is outside the editor's supported dimensions.");
            width->setValue(calculated);
            showPreview();
        } catch (const std::exception& e) {
            QMessageBox::warning(&dialog, "Cannot calculate microstrip width", e.what());
        }
    });
    showPreview();
    QObject::connect(box, &QDialogButtonBox::accepted, &dialog, [&] {
        try {
            result = read();
            rf::validate(result);
            dialog.accept();
        } catch (const std::exception& e) {
            QMessageBox::warning(&dialog, "Invalid component", e.what());
        }
    });
    if (dialog.exec() != QDialog::Accepted) return std::nullopt;
    if (placement) *placement = static_cast<Placement>(side->currentData().toInt());
    return result;
}

std::optional<rf::Document> editSettings(QWidget* parent, const rf::Document& original,
                                       const QString& focusField)
{
    QDialog dialog(parent);
    dialog.setObjectName("networkSettings");
    dialog.setWindowTitle("Network setup");
    auto* layout = new QVBoxLayout(&dialog);
    // Settings are grouped into titled boxes laid out in two columns instead of one long form.
    auto* columns = new QHBoxLayout;
    auto* leftColumn = new QVBoxLayout;
    auto* rightColumn = new QVBoxLayout;
    columns->addLayout(leftColumn);
    columns->addLayout(rightColumn);
    layout->addLayout(columns);
    const auto section = [&dialog](QVBoxLayout* column, const QString& name) {
        auto* group = new QGroupBox(name, &dialog);
        auto* groupForm = new QFormLayout(group);
        column->addWidget(group);
        return groupForm;
    };
    const int decimals = original.decimalPlaces;
    auto* form = section(leftColumn, "Network");
    auto* title = new QLineEdit(QString::fromStdString(original.title));
    title->setObjectName("networkTitle");
    form->addRow("Title", title);
    auto* frequency = addFrequencyRow(form, "Frequency", "frequency", original.frequencyMHz);
    auto* z0 = field(form, "Chart reference Z0 (Ω)", original.referenceOhms, "z0", decimals);
    auto* referenceOverlay = new QCheckBox("Show imported reference Touchstone overlay");
    referenceOverlay->setObjectName("referenceOverlayVisible");
    referenceOverlay->setChecked(original.referenceOverlay.has_value()
                                 && original.referenceOverlayVisible);
    referenceOverlay->setEnabled(original.referenceOverlay.has_value());
    form->addRow(referenceOverlay);
    // The starting load can come from a one-port Touchstone file. Choosing a file here does what
    // importing it from the File menu does; the samples are embedded in the project.
    form = section(leftColumn, "Imported load (S1P)");
    std::optional<rf::TouchstoneData> imported = original.measuredLoad;
    bool newLoad = false;  // a file was chosen in this dialog
    auto* loadFile = new QLabel;
    loadFile->setObjectName("loadFileLabel");
    loadFile->setWordWrap(true);
    loadFile->setTextInteractionFlags(Qt::TextSelectableByMouse);
    form->addRow(loadFile);
    auto* chooseLoad = new QPushButton("Choose S1P file…");
    chooseLoad->setObjectName("chooseLoadFile");
    chooseLoad->setAutoDefault(false);
    chooseLoad->setToolTip("Use the impedance in a one-port Touchstone (.s1p) file as the starting load. "
                           "The samples are stored in the project, so the file is not needed afterwards.");
    form->addRow(chooseLoad);
    auto* measuredLoad = new QCheckBox("Use imported one-port load");
    measuredLoad->setObjectName("useMeasuredLoad");
    measuredLoad->setChecked(imported.has_value());
    measuredLoad->setEnabled(imported.has_value());
    form->addRow(measuredLoad);
    const auto showLoadFile = [&] {
        loadFile->setText(imported ? measuredDescription(*imported) : QString("No S1P file chosen."));
    };
    showLoadFile();
    form = section(leftColumn, "Load and goal impedance");
    auto* startR = field(form, "Starting resistance (Ω)", original.startOhms.real(), "startR", decimals, 0);
    auto* startX = field(form, "Starting reactance (Ω)", original.startOhms.imag(), "startX", decimals, -1e12);
    const auto loadState = [=] {
        startR->setEnabled(!measuredLoad->isChecked());
        startX->setEnabled(!measuredLoad->isChecked());
    };
    QObject::connect(measuredLoad, &QCheckBox::toggled, &dialog, loadState);
    loadState();
    QObject::connect(chooseLoad, &QPushButton::clicked, &dialog, [&, loadState] {
        platform::chooseFileToOpen(&dialog, "Choose a one-port Touchstone load",
            "Touchstone one-port files (*.s1p);;All files (*)",
            [&, loadState, open = QPointer<QDialog>(&dialog)](const QString& path) {
                if (!open) return;  // in the browser the dialog may be gone by now
                try {
                    imported = readTouchstoneFile(path, 1);
                    newLoad = true;
                    measuredLoad->setEnabled(true);
                    measuredLoad->setChecked(true);
                    showLoadFile();
                    loadState();
                } catch (const std::exception& e) {
                    QMessageBox::warning(&dialog, "Cannot import load", e.what());
                }
            });
    });
    auto* goalR = field(form, "Goal resistance (Ω)", original.goalOhms.real(), "goalR", decimals);
    auto* goalX = field(form, "Goal reactance (Ω)", original.goalOhms.imag(), "goalX", decimals, -1e12);
    form = section(leftColumn, "Tuning and frequency presets");
    auto* step = field(form, "Tuning step (%)", original.tunePercent, "step", decimals, 0.000001, 99.999);
    std::array<QDoubleSpinBox*, 3> presets{};
    for (int i = 0; i < 3; ++i)
        presets[static_cast<std::size_t>(i)] = addFrequencyRow(form, QString("F%1 preset").arg(i + 1),
                                               QString("preset%1").arg(i + 1), original.frequencyPresets[static_cast<std::size_t>(i)]);
    leftColumn->addStretch();
    form = section(rightColumn, "Stability");
    auto* stabilityGmax = new QCheckBox("Show Gmax / MSG frequency trace");
    stabilityGmax->setObjectName("stabilityGmax");
    stabilityGmax->setChecked(original.stabilityGmax);
    form->addRow(stabilityGmax);
    auto* stabilityK = new QCheckBox("Show K stability-factor trace");
    stabilityK->setObjectName("stabilityK");
    stabilityK->setChecked(original.stabilityK);
    form->addRow(stabilityK);
    auto* stabilityB1 = new QCheckBox("Show B1 stability-factor trace");
    stabilityB1->setObjectName("stabilityB1");
    stabilityB1->setChecked(original.stabilityB1);
    form->addRow(stabilityB1);
    auto* stabilitySourceCircle = new QCheckBox("Show source stability circle");
    stabilitySourceCircle->setObjectName("stabilitySourceCircle");
    stabilitySourceCircle->setChecked(original.stabilitySourceCircle);
    form->addRow(stabilitySourceCircle);
    auto* stabilityLoadCircle = new QCheckBox("Show load stability circle");
    stabilityLoadCircle->setObjectName("stabilityLoadCircle");
    stabilityLoadCircle->setChecked(original.stabilityLoadCircle);
    form->addRow(stabilityLoadCircle);
    auto* stabilityUnstableShade = new QCheckBox("Shade unstable circle regions");
    stabilityUnstableShade->setObjectName("stabilityUnstableShade");
    stabilityUnstableShade->setChecked(original.stabilityUnstableShade);
    form->addRow(stabilityUnstableShade);
    form = section(rightColumn, "Trajectories");
    auto* s11Trajectory = new QCheckBox("Show S11 trajectory over frequency");
    s11Trajectory->setObjectName("s11Trajectory");
    s11Trajectory->setChecked(original.s11Trajectory);
    form->addRow(s11Trajectory);
    auto* s22Trajectory = new QCheckBox("Show S22 trajectory over frequency");
    s22Trajectory->setObjectName("s22Trajectory");
    s22Trajectory->setChecked(original.s22Trajectory);
    form->addRow(s22Trajectory);
    auto* simpleTrajectories = new QCheckBox("Use simple 3-frequency component/S-parameter trajectories");
    simpleTrajectories->setObjectName("simpleTrajectories");
    simpleTrajectories->setChecked(original.simpleTrajectories);
    form->addRow(simpleTrajectories);
    auto* simpleTrajectorySpan = new QDoubleSpinBox;
    simpleTrajectorySpan->setObjectName("simpleTrajectorySpan");
    simpleTrajectorySpan->setRange(0.1, 100);
    simpleTrajectorySpan->setDecimals(decimals);
    simpleTrajectorySpan->setSuffix(" %");
    simpleTrajectorySpan->setValue(original.simpleTrajectorySpanPercent);
    simpleTrajectorySpan->setKeyboardTracking(false);
    form->addRow("Simple trajectory span", simpleTrajectorySpan);
    auto* trajectoryStart = addFrequencyRow(form, "Trajectory start", "trajectoryStart",
                                            original.trajectoryStartMHz);
    auto* trajectoryStop = addFrequencyRow(form, "Trajectory stop", "trajectoryStop",
                                           original.trajectoryStopMHz);
    auto* trajectoryPoints = new QSpinBox;
    trajectoryPoints->setObjectName("trajectoryPoints");
    trajectoryPoints->setRange(2, 2001);
    trajectoryPoints->setValue(original.trajectoryPoints);
    form->addRow("Trajectory points", trajectoryPoints);
    auto* trajectoryLog = new QCheckBox("Use logarithmic trajectory sweep");
    trajectoryLog->setObjectName("trajectoryLogarithmic");
    trajectoryLog->setChecked(original.trajectoryLogarithmic);
    form->addRow(trajectoryLog);
    const auto trajectoryState = [=] {
        const bool enabled = s11Trajectory->isChecked() || s22Trajectory->isChecked();
        const bool detailedSweep = enabled && !simpleTrajectories->isChecked();
        trajectoryStart->setEnabled(detailedSweep);
        trajectoryStop->setEnabled(detailedSweep);
        trajectoryPoints->setEnabled(detailedSweep);
        trajectoryLog->setEnabled(detailedSweep);
        simpleTrajectorySpan->setEnabled(simpleTrajectories->isChecked());
    };
    QObject::connect(s11Trajectory, &QCheckBox::toggled, &dialog, trajectoryState);
    QObject::connect(s22Trajectory, &QCheckBox::toggled, &dialog, trajectoryState);
    QObject::connect(simpleTrajectories, &QCheckBox::toggled, &dialog, trajectoryState);
    trajectoryState();
    form = section(rightColumn, "Settings");
    auto* decimalPlaces = new QSpinBox;
    decimalPlaces->setObjectName("decimalPlaces");
    decimalPlaces->setRange(1, 6);
    decimalPlaces->setValue(original.decimalPlaces);
    decimalPlaces->setToolTip("Decimal places for entering and displaying values.");
    form->addRow("Decimal places", decimalPlaces);
    rightColumn->addStretch();
    auto* box = buttons(dialog, layout);
    auto result = original;
    QObject::connect(box, &QDialogButtonBox::accepted, &dialog, [&] {
        result.title = title->text().toStdString();
        result.referenceOhms = fieldValue(z0, original.referenceOhms);
        result.startOhms = {fieldValue(startR, original.startOhms.real()),
                            fieldValue(startX, original.startOhms.imag())};
        // The load: none, the one the document already had, or the file chosen here, which also
        // sets the response sweep as the File-menu import does.
        if (measuredLoad->isChecked()) result.measuredLoad = imported;
        else result.measuredLoad.reset();
        try {
            if (newLoad && measuredLoad->isChecked() && imported) rf::setMeasuredLoad(result, *imported);
            result.frequencyMHz = rf::clampMeasuredFrequency(result, frequency->value());
        } catch (const std::exception& e) {
            QMessageBox::warning(&dialog, "Invalid network", e.what());
            return;
        }
        result.goalOhms = {fieldValue(goalR, original.goalOhms.real()),
                           fieldValue(goalX, original.goalOhms.imag())};
        result.tunePercent = fieldValue(step, original.tunePercent);
        result.decimalPlaces = decimalPlaces->value();
        for (std::size_t i = 0; i < 3; ++i) result.frequencyPresets[i] = presets[i]->value();
        result.stabilityGmax = stabilityGmax->isChecked();
        result.stabilityK = stabilityK->isChecked();
        result.stabilityB1 = stabilityB1->isChecked();
        result.s11Trajectory = s11Trajectory->isChecked();
        result.s22Trajectory = s22Trajectory->isChecked();
        result.simpleTrajectories = simpleTrajectories->isChecked();
        result.simpleTrajectorySpanPercent =
            fieldValue(simpleTrajectorySpan, original.simpleTrajectorySpanPercent);
        result.trajectoryStartMHz = trajectoryStart->value();
        result.trajectoryStopMHz = trajectoryStop->value();
        result.trajectoryPoints = trajectoryPoints->value();
        result.trajectoryLogarithmic = trajectoryLog->isChecked();
        result.stabilitySourceCircle = stabilitySourceCircle->isChecked();
        result.stabilityLoadCircle = stabilityLoadCircle->isChecked();
        result.stabilityUnstableShade = stabilityUnstableShade->isChecked();
        result.referenceOverlayVisible =
            result.referenceOverlay.has_value() && referenceOverlay->isChecked();
        try {
            rf::validate(result);
            dialog.accept();
        } catch (const std::exception& e) {
            QMessageBox::warning(&dialog, "Invalid network", e.what());
        }
    });

    if (auto* target = dialog.findChild<QDoubleSpinBox*>(focusField); target && !focusField.isEmpty()) {
        if (target->isEnabled()) {
            target->setFocus();
            target->selectAll();
        } else {
            measuredLoad->setFocus();  // an imported load replaces these fields; let the user switch it off
        }
    }

    if (dialog.exec() != QDialog::Accepted) return std::nullopt;
    return result;
}
