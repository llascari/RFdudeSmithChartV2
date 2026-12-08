#pragma once

#include "RfModel.h"

#include <cmath>
#include <limits>

namespace rf {

struct Sweep
{
    double startMHz = 100;
    double stopMHz = 2000;
    int points = 401;
    bool logarithmic = false;
    double portOhms = 50;
};

/// @brief Voltage standing-wave ratio of a reflection coefficient.
/// Infinite for |Gamma| >= 1, which includes active (|Gamma| > 1) reflections.
inline double vswr(Complex reflection)
{
    const double magnitude = std::abs(reflection);
    return magnitude >= 1 - 1e-12 ? std::numeric_limits<double>::infinity()
                                  : (1 + magnitude) / (1 - magnitude);
}

struct StabilityMetrics
{
    bool kDefined = false;
    bool gmaxDefined = false;
    bool msgDefined = false;
    double k = 0;
    double deltaMagnitude = 0;
    double b1 = 0;
    double gmaxDb = -std::numeric_limits<double>::infinity();
    double msgDb = -std::numeric_limits<double>::infinity();
};

struct StabilityCircle
{
    Complex center{0, 0};
    double radius = 0;
    bool valid = false;
    bool originStable = false;
    bool originInside = false;
    bool originOutside = false;
};

struct StabilityCircles
{
    StabilityCircle source;
    StabilityCircle load;
};

// Equal, real power-wave references at both ports. Port 1 is the source/input.
// The starting and goal impedances are external terminations, not part of this two-port.
SParameters sParameters(const std::vector<Component>& components, double frequencyMHz,
                        double portOhms);
Complex inputReflection(const Document& document, double frequencyMHz, double portOhms);
StabilityMetrics stabilityMetrics(const SParameters& s);
StabilityCircles stabilityCircles(const SParameters& s);
/// @brief Outcome of checking one limit against a set of response samples.
struct LimitResult
{
    bool evaluated = false;  ///< False when the trace is undefined or no sample is in range.
    bool pass = true;
    double worstMarginDb = 0;        ///< Smallest margin to the limit; negative = violation.
    double worstFrequencyMHz = 0;    ///< Where the smallest margin occurs.
};

/// @brief Magnitude in dB of the S-parameter selected by @p trace (-300 dB for zero).
double limitTraceDb(const SParameters& s, LimitTrace trace);

/// @brief Checks @p limit at every sample inside its frequency range.
/// @param s11Only True when only S11 is defined (terminated view, memorized traces); limits on
/// other traces are then not evaluated.
LimitResult checkLimit(const ResponseLimit& limit, const std::vector<ResponseSample>& samples,
                       bool s11Only);
void validate(const Sweep& sweep);
std::vector<ResponseSample> frequencyResponse(const std::vector<Component>& components,
                                              const Sweep& sweep);

}
