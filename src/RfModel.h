#pragma once

#include <array>
#include <complex>
#include <optional>
#include <string>
#include <vector>

namespace rf {

using Complex = std::complex<double>;

struct SParameters
{
    Complex s11;
    Complex s21;
    Complex s12;
    Complex s22;
    bool operator==(const SParameters&) const = default;
};

struct ResponseSample
{
    double frequencyMHz;
    SParameters s;
    bool operator==(const ResponseSample&) const = default;
};

struct TouchstoneData
{
    std::string name;
    int ports = 2;
    double referenceOhms = 50;
    std::vector<ResponseSample> samples;
    bool operator==(const TouchstoneData&) const = default;
};

// Homogeneous impedance keeps ideal opens and shorts well-defined through a network.
struct Impedance
{
    Complex numerator;
    Complex denominator;

    static Impedance fromOhms(Complex value);
    static Impedance open();
    static Impedance ratio(Complex numerator, Complex denominator);
    Complex reflection(double referenceOhms) const;
    bool isOpen() const;
    Complex ohms() const;
};

enum class Kind { Resistor = 10, Capacitor, Inductor, Line, ParallelRlc, SeriesRlc,
                  Transformer, Coax, Microstrip, Measured };
enum class Connection { Series = 1, Shunt, ThroughLine, OpenStub, ShortStub };



/// @brief Parameter adjusted when a component is tuned with the keyboard or mouse wheel.
/// Resistance, Inductance and Capacitance apply to series and parallel RLC blocks.
/// Impedance and Length apply to transmission lines, coax, microstrip and stubs.
/// Other component kinds ignore this setting.
enum class Tune {
    Resistance,  ///< RLC block: tune the resistance.
    Inductance,  ///< RLC block: tune the inductance.
    Capacitance, ///< RLC block: tune the capacitance.
    Impedance,   ///< Transmission line: tune the characteristic impedance Z0.
    Length       ///< Transmission line: tune the electrical or physical length.
};
enum class LengthMode { Electrical, Physical };
enum class VelocityMode { Factor, Permittivity };

struct Component
{
    Kind kind = Kind::Capacitor;
    Connection connection = Connection::Series;
    Tune tune = Tune::Capacitance;               ///< Parameter changed by keyboard tuning; see Tune.
    double resistance = 50;
    double capacitancePf = 3.183098861837907;
    double inductanceNh = 7.957747154594767;
    double lineOhms = 50;
    double lengthDegrees = 45;
    double referenceMHz = 1000;
    double turnsRatio = 1; // Source-side turns / load-side turns.
    LengthMode lengthMode = LengthMode::Electrical;
    VelocityMode velocityMode = VelocityMode::Factor;
    double physicalLengthMm = 10;
    double velocityFactor = 0.66;
    double dielectricConstant = 2.25;
    double substrateHeightMm = 1.5;
    double stripWidthMm = 3;
    double substrateDk = 4.2;
    double lossTangent = 0.02;
    TouchstoneData measured;
    bool operator==(const Component&) const = default;
};

/// @brief A matching network stored so its S11 can be compared with the live network.
/// @details Holds everything the terminated input reflection depends on (components, starting
/// impedance and measured load), so the stored trace stays frozen while the live network is tuned.
struct MemorizedNetwork
{
    std::string name;
    bool visible = true;
    int colorIndex = 0;  ///< Unique within a document; selects the trace colour.
    Complex startOhms = {50, 0};
    std::optional<TouchstoneData> measuredLoad;
    std::vector<Component> components;
    bool operator==(const MemorizedNetwork&) const = default;
};

inline constexpr std::size_t maxMemorizedNetworks = 50;

/// @brief A named frequency on the response plot, read out in the markers window.
struct ResponseMarker
{
    std::string name;
    double frequencyMHz = 1000;
    bool visible = true;  ///< Drawn on the plot; the readout is always available.
    bool operator==(const ResponseMarker&) const = default;
};

enum class LimitTrace { S11 = 0, S12, S21, S22 };
enum class LimitType { Maximum = 0, Minimum };

/// @brief A pass/fail limit on one S-parameter magnitude over a frequency range.
/// Maximum: the trace must stay at or below levelDb. Minimum: at or above it.
struct ResponseLimit
{
    std::string name;
    LimitTrace trace = LimitTrace::S11;
    LimitType type = LimitType::Maximum;
    double startMHz = 100;
    double stopMHz = 2000;
    double levelDb = -10;
    bool visible = true;  ///< Drawn on the plot; the pass/fail result is always available.
    bool operator==(const ResponseLimit&) const = default;
};

inline constexpr std::size_t maxResponseMarkers = 20;
inline constexpr std::size_t maxResponseLimits = 20;

struct Document
{
    std::string title = "Untitled network";
    double frequencyMHz = 1000;
    double referenceOhms = 50;
    Complex startOhms = {50, 0};
    Complex goalOhms = {50, 0};
    double tunePercent = 2.5;
    std::array<double, 3> frequencyPresets = {1000, 1000, 1000};
    bool admittance = false;
    bool polar = false;
    bool qCurves = false;
    bool markers = true;
    bool vswrCircle = false;
    bool stabilitySourceCircle = false;
    bool stabilityLoadCircle = false;
    bool stabilityUnstableShade = false;
    bool showS11 = true;  // frequency-response trace visibility
    bool showS12 = false;
    bool showS21 = true;
    bool showS22 = true;
    bool stabilityGmax = false;
    bool stabilityK = false;
    bool stabilityB1 = false;
    bool magnitudeAutoScale = true;
    double magnitudeCeilingDb = 0;
    double magnitudeFloorDb = -100;
    bool responseVswr = false;  // y axis shows VSWR (S11, S22) instead of dB
    double magnitudeDivisionDb = 0;  // dB per y-axis division; 0 = automatic (5 divisions)
    bool frequencyResponseConfigured = false;
    double frequencyResponseStartMHz = 100;
    double frequencyResponseStopMHz = 2000;
    int frequencyResponsePoints = 401;
    bool frequencyResponseLogarithmic = false;
    double frequencyResponsePortOhms = 50;
    bool frequencyResponseTerminated = true;
    bool s11Trajectory = false;
    bool s22Trajectory = false;
    bool simpleTrajectories = false;
    double simpleTrajectorySpanPercent = 10;
    double trajectoryStartMHz = 100;
    double trajectoryStopMHz = 2000;
    int trajectoryPoints = 401;
    bool trajectoryLogarithmic = false;
    int selected = -1;
    std::vector<Component> components;
    std::optional<TouchstoneData> measuredLoad;
    std::optional<TouchstoneData> referenceOverlay;
    bool referenceOverlayVisible = false;
    std::vector<MemorizedNetwork> memories;
    std::vector<ResponseMarker> responseMarkers;
    bool responseMarkersOnMemories = false;  ///< Draw dots and read-outs of shown memories at markers.
    std::vector<ResponseLimit> responseLimits;
    bool operator==(const Document&) const = default;
};

struct Evaluation
{
    std::vector<Impedance> nodes;
    std::vector<std::vector<Complex>> trajectories;
    double maxQ = 0;
    bool qDefined = true;
};

struct MicrostripParameters
{
    double impedanceOhms;
    double effectivePermittivity;
    double dielectricFilling;
};

struct LineParameters
{
    double impedanceOhms;
    double lengthDegrees;
    double attenuationNepers;
};

bool isTransmissionLine(Kind kind);
MicrostripParameters microstrip(double widthMm, double heightMm, double dk);
double microstripWidth(double impedanceOhms, double heightMm, double dk);
LineParameters lineParameters(const Component& component);
Impedance lumpedImpedance(const Component& component, double frequencyMHz);
void validate(const Component& component);
void validate(const Document& document);
Component defaultComponent(Kind kind, double frequencyMHz, double referenceOhms);
Impedance apply(const Impedance& input, const Component& component, double frequencyMHz,
                double fraction = 1);
/// @brief Snapshot of the current network (components, start impedance, measured load) with
/// the lowest unused name ("Memory N") and trace colour index.
MemorizedNetwork memorize(const Document& document);
/// @brief Restore a memorized network into @p document (components, starting impedance and
/// measured load). Frequency, display settings and the memories themselves are kept.
void recall(Document& document, const MemorizedNetwork& memory);
/// @brief Copy of @p document whose network is replaced by the memorized one.
Document memorizedDocument(const Document& document, const MemorizedNetwork& memory);
Evaluation evaluate(const Document& document);
Evaluation evaluateAtFrequency(const Document& document, double frequencyMHz);
std::vector<double> simpleTrajectoryFrequencies(const Document& document);
void tune(Component& component, double percent, bool increase);
std::string kindName(Kind kind);
std::string connectionName(Connection connection);

}
