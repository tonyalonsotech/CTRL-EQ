// Analogue-prototype EQ section design for CTRL EQ.
//
// Every band is described as a cascade of analogue sections (1st or 2nd order, s normalised to
// the band frequency). Each section is converted to a digital biquad by two methods:
//   * matched: poles by impulse invariance, numerator solved so |H| matches the analogue
//     magnitude exactly at DC, Nyquist and the section frequency (Vicanek-style matching);
//   * bilinear with pre-warping at the section frequency.
// The method whose magnitude is closer to the analogue curve over the audio band is used. The
// choice is cached by the caller as long as only the gain moves (dynamic bands).
#pragma once
#include <cstdint>
#include "eq_types.h"

namespace cteq {

struct Biquad {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;  // y = b0 x + b1 x1 + b2 x2 - a1 y1 - a2 y2
};

// H(s) = (n2 s^2 + n1 s + n0) / (d2 s^2 + d1 s + d0), s normalised to the section's own frequency: r x the band's (r = 1 for every
// shape but a steep bell, whose plateau edges sit below and above the band's frequency). magSq takes omega normalised to that too.
struct AnalogSection {
    double n2 = 0, n1 = 0, n0 = 1, d2 = 0, d1 = 0, d0 = 1;
    double r = 1.0;
    bool firstOrder() const { return d2 == 0.0 && n2 == 0.0; }
    double magSq(double omegaNorm) const;  // |H(j*omegaNorm)|^2
};

constexpr int kMaxSections = 16;   // (1.1.3) a 96 dB/oct bell: two order-16 shelves, 8 sections each

struct AnalogCascade {
    int count = 0;
    AnalogSection sec[kMaxSections];
    double gainLin = 1.0;  // flat gain factor applied after the cascade
};

// 0..kNumAnchors-1 = matched with that anchor, kNumAnchors = bilinear.
enum DesignMethod : uint8_t { DM_Matched = 0, DM_Bilinear = 5 };

struct DigitalCascade {
    int count = 0;
    Biquad sec[kMaxSections];
    double gainLin = 1.0;
};

// Build the analogue description of a band. `gainDb` overrides settings.gain (dynamic bands).
void analogBand(const BandSettings& b, float gainDb, AnalogCascade& out);

// Convert one section. w0 = 2*pi*f0/fs (rad/sample).
// `anchor` selects the third matching frequency: 0 = pole frequency, 1..3 = alternatives
// spread towards Nyquist / below (used when the default cannot follow the analogue curve).
constexpr int kNumAnchors = 5;
bool designMatched(const AnalogSection& a, double w0, Biquad& out, int anchor = 0);
void designBilinear(const AnalogSection& a, double w0, Biquad& out);

// Worst-case magnitude error (dB) of `d` against `a` over the audio band.
double sectionErrorDb(const AnalogSection& a, double w0, const Biquad& d, double fs);

// Full band design. If `methods` is non-null and `chooseMethods` is true, the best method per
// section is chosen and written to `methods`; otherwise the given methods are reused.
void designBand(const BandSettings& b, float gainDb, double fs, DigitalCascade& out, uint8_t* methods, bool chooseMethods);

// Magnitude (squared) of a digital biquad at w (rad/sample), via precomputable terms.
double biquadMagSq(const Biquad& q, double w);

// Fast evaluation helper: given phi1 = sin^2(w/2), returns |H|^2 for a biquad.
inline double biquadMagSqPhi(const Biquad& q, double phi1) {
    const double phi0 = 1.0 - phi1, phi2 = 4.0 * phi0 * phi1;
    const double sb0 = q.b0 + q.b1 + q.b2, sb1 = q.b0 - q.b1 + q.b2;
    const double sa0 = 1.0 + q.a1 + q.a2, sa1 = 1.0 - q.a1 + q.a2;
    const double num = sb0 * sb0 * phi0 + sb1 * sb1 * phi1 - 4.0 * q.b0 * q.b2 * phi2;
    const double den = sa0 * sa0 * phi0 + sa1 * sa1 * phi1 - 4.0 * q.a2 * phi2;
    return den > 1e-300 ? (num > 0 ? num / den : 0.0) : 0.0;
}

}  // namespace cteq
