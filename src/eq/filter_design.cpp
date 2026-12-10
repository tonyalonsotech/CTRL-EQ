#include "filter_design.h"
#include <cmath>
#include <algorithm>

namespace cteq {

static constexpr double kPi = 3.14159265358979323846;

double AnalogSection::magSq(double W) const {
    const double W2 = W * W;
    const double nr = n0 - n2 * W2, ni = n1 * W;
    const double dr = d0 - d2 * W2, di = d1 * W;
    const double den = dr * dr + di * di;
    return den > 1e-300 ? (nr * nr + ni * ni) / den : 1e300;
}

// ---------------------------------------------------------------- analogue prototypes

static AnalogSection sec2(double n2, double n1, double n0, double d2, double d1, double d0) {
    AnalogSection s;
    s.n2 = n2; s.n1 = n1; s.n0 = n0; s.d2 = d2; s.d1 = d1; s.d0 = d0;
    return s;
}

static AnalogSection lowpass2(double q) { return sec2(0, 0, 1, 1, 1.0 / q, 1); }
static AnalogSection highpass2(double q) { return sec2(1, 0, 0, 1, 1.0 / q, 1); }
static AnalogSection lowpass1() { return sec2(0, 0, 1, 0, 1, 1); }
static AnalogSection highpass1() { return sec2(0, 1, 0, 0, 1, 1); }

static AnalogSection bell(double gainDb, double q) {
    const double A = std::pow(10.0, gainDb / 40.0);
    return sec2(1, A / q, 1, 1, 1.0 / (A * q), 1);
}
static AnalogSection lowShelf2(double gainDb, double q) {
    const double A = std::pow(10.0, gainDb / 40.0), sA = std::sqrt(A);
    return sec2(A, A * sA / q, A * A, A, sA / q, 1);
}
static AnalogSection highShelf2(double gainDb, double q) {
    const double A = std::pow(10.0, gainDb / 40.0), sA = std::sqrt(A);
    return sec2(A * A, A * sA / q, A, 1, sA / q, A);
}
static AnalogSection lowShelf1(double gainDb) {
    const double g = std::pow(10.0, gainDb / 20.0), sg = std::sqrt(g);
    return sec2(0, 1, sg, 0, 1, 1.0 / sg);
}
static AnalogSection highShelf1(double gainDb) {
    const double g = std::pow(10.0, gainDb / 20.0), sg = std::sqrt(g);
    return sec2(0, g, sg, 0, 1, sg);
}

// Butterworth pole Q for section k (0-based) of an order-N filter (pairs only).
static double butterQ(int N, int k) { return 1.0 / (2.0 * std::sin((2.0 * k + 1.0) * kPi / (2.0 * N))); }

void analogBand(const BandSettings& b, float gainDb, AnalogCascade& out) {
    out.count = 0;
    out.gainLin = 1.0;
    const double q = std::max(0.05, double(b.q));
    auto push = [&](const AnalogSection& s) { if (out.count < kMaxSections) out.sec[out.count++] = s; };
    auto capQ = [](double v) { return std::min(v, 12.0); };  // keep sections physically sensible
    const int order = std::max(1, b.slopeDb() / 6);
    const double qScale = q / 0.70710678;  // user resonance applied to the steepest pair

    // a shelf of `order` (1..16) poles: the gain shared out over its sections, the user's Q on the steepest pair
    // (TILT passes resonant = false: a tilt has no resonance, the Q knob leaves it alone); at r x the band's frequency
    auto shelf = [&](bool lo, double g, int ord, bool resonant, double r = 1.0) {
        const int sorder = std::min(std::max(ord, 1), 16);
        auto at = [r](AnalogSection s) { s.r = r; return s; };
        if (sorder == 1) { push(at(lo ? lowShelf1(g) : highShelf1(g))); return; }
        const int pairs = sorder / 2;
        const double perOrderDb = g / sorder;
        const double qs = resonant ? qScale : 1.0;
        if (sorder % 2) push(at(lo ? lowShelf1(perOrderDb) : highShelf1(perOrderDb)));
        for (int k = 0; k < pairs; ++k) {
            double qk = capQ((sorder == 2) ? (resonant ? q : 0.70710678) : butterQ(sorder, k) * (k == 0 ? qs : 1.0));
            push(at(lo ? lowShelf2(2 * perOrderDb, qk) : highShelf2(2 * perOrderDb, qk)));
        }
    };

    switch (b.shape) {
        case S_Bell:
            // (1.1.3, the user's docs/bells.png) 6 and 12 dB/oct: the classic bell. Steeper: a plateau, flat on top, its sides as steep as
            // SLOPE: a high shelf up (+gain) at the lower edge and one back down at the upper edge, Butterworth, order slope/6 each.
            // Its half-gain edges 0.8 x the bell's own bandwidth (the bell's: between its half-gain points, 1/Q = 2 sinh(ln2/2 BW)), as
            // the picture; the shelves' gain set so the top reaches GAIN even where the edges are close (a high Q).
            if (order <= 2 || std::fabs(gainDb) < 1e-6) { push(bell(gainDb, q)); break; }
            {
                const double bw = 2.0 / std::log(2.0) * std::asinh(1.0 / (2.0 * q));   // octaves
                double k = std::pow(2.0, 0.4 * bw), g = gainDb;
                auto build = [&]() {
                    out.count = 0;
                    shelf(false, g, order, false, 1.0 / k);
                    shelf(false, -g, order, false, k);
                    double m = 1.0;
                    for (int i = 0; i < out.count; ++i) m *= out.sec[i].magSq(1.0 / out.sec[i].r);
                    return 10.0 * std::log10(std::max(m, 1e-12));       // the top: the response at the band's frequency
                };
                // edges too close for the shelves to reach GAIN (a high Q): wider, just enough (found at 12 dB, kept per Q and order:
                // a dynamic band's moving gain never repeats it); then the last few tenths by the gain
                thread_local double cQ = -1.0, cK = 1.0;
                thread_local int cOrder = -1;
                if (cQ == q && cOrder == order) {
                    k = cK;
                } else {
                    const double keep = g;
                    g = 12.0;
                    for (int it = 0; it < 60 && build() < 0.9 * 12.0; ++it) k *= 1.04;
                    g = keep;
                    cQ = q; cOrder = order; cK = k;
                }
                for (int it = 0; it < 4; ++it) {
                    const double top = build();
                    if (std::fabs(top - gainDb) < 0.01 || std::fabs(top) < 1e-6) break;
                    g *= std::min(1.2, std::max(0.8, gainDb / top));
                }
            }
            break;
        case S_Tilt:
            // (2026-12-10) a tilt round the band's frequency: half the gain down below it, half up above it, as steep as SLOPE
            // (6 dB/oct: one pole each side, as before; steeper: shelves of that order, kMaxSections shared between the two)
            if (order <= 1) { push(lowShelf1(-gainDb * 0.5)); push(highShelf1(gainDb * 0.5)); }
            else { const int o = std::min(order, 8); shelf(true, -gainDb * 0.5, o, false); shelf(false, gainDb * 0.5, o, false); }
            break;
        case S_LowCut:
        case S_HighCut: {
            const bool hp = b.shape == S_LowCut;
            if (order % 2) push(hp ? highpass1() : lowpass1());
            const int pairs = order / 2;
            for (int k = 0; k < pairs; ++k) {
                double qk = butterQ(order, k);
                if (k == 0) qk *= qScale;  // k == 0 has the highest Q
                qk = capQ(qk);
                push(hp ? highpass2(qk) : lowpass2(qk));
            }
            break;
        }
        case S_LowShelf:
        case S_HighShelf: shelf(b.shape == S_LowShelf, gainDb, order, true); break;
        default: break;
    }
}

// ---------------------------------------------------------------- digital conversion

double biquadMagSq(const Biquad& q, double w) {
    const double s = std::sin(0.5 * w);
    return biquadMagSqPhi(q, s * s);
}

void designBilinear(const AnalogSection& a, double w0, Biquad& out) {
    const double K = std::tan(0.5 * std::min(w0, kPi * 0.999));
    if (a.firstOrder()) {
        const double nz0 = a.n1 + a.n0 * K, nz1 = -a.n1 + a.n0 * K;
        const double dz0 = a.d1 + a.d0 * K, dz1 = -a.d1 + a.d0 * K;
        out.b0 = nz0 / dz0; out.b1 = nz1 / dz0; out.b2 = 0;
        out.a1 = dz1 / dz0; out.a2 = 0;
        return;
    }
    const double K2 = K * K;
    const double nz0 = a.n2 + a.n1 * K + a.n0 * K2, nz1 = 2 * (a.n0 * K2 - a.n2), nz2 = a.n2 - a.n1 * K + a.n0 * K2;
    const double dz0 = a.d2 + a.d1 * K + a.d0 * K2, dz1 = 2 * (a.d0 * K2 - a.d2), dz2 = a.d2 - a.d1 * K + a.d0 * K2;
    out.b0 = nz0 / dz0; out.b1 = nz1 / dz0; out.b2 = nz2 / dz0;
    out.a1 = dz1 / dz0; out.a2 = dz2 / dz0;
}

bool designMatched(const AnalogSection& a, double w0, Biquad& out, int anchor) {
    if (w0 <= 0 || w0 >= kPi) return false;
    const double Hdc = a.magSq(0.0);
    const double Hny = a.magSq(kPi / w0);
    if (a.firstOrder()) {
        if (a.d1 == 0) return false;
        const double pole = a.d0 / a.d1 * w0;  // pole radius in rad/sample
        const double p = std::exp(-pole);
        out.a1 = -p; out.a2 = 0;
        const double sdc = std::sqrt(Hdc) * (1.0 - p), sny = std::sqrt(Hny) * (1.0 + p);
        out.b0 = 0.5 * (sdc + sny);
        out.b1 = 0.5 * (sdc - sny);
        out.b2 = 0;
        return std::isfinite(out.b0) && std::isfinite(out.b1);
    }
    // Poles from the denominator: s^2 + (d1/d2) s + d0/d2  (s normalised to w0).
    if (a.d2 == 0) return false;
    const double c1 = a.d1 / a.d2, c0 = a.d0 / a.d2;
    if (c0 <= 0) return false;
    const double wn = std::sqrt(c0) * w0;          // natural frequency, rad/sample
    const double zeta = c1 / (2.0 * std::sqrt(c0));
    if (zeta < 1.0) {
        const double wd = wn * std::sqrt(1.0 - zeta * zeta);
        if (wd >= kPi) return false;
        const double r = std::exp(-zeta * wn);
        out.a1 = -2.0 * r * std::cos(wd);
    } else {
        const double r = std::exp(-zeta * wn);
        out.a1 = -2.0 * r * std::cosh(wn * std::sqrt(zeta * zeta - 1.0));
    }
    out.a2 = std::exp(-2.0 * zeta * wn);

    // Numerator: match |H|^2 at DC, Nyquist and wm.
    double wm = std::min(std::max(wn, 1e-4), 0.85 * kPi);
    switch (anchor) {
        case 1: wm = 0.5 * (wm + kPi * 0.92); break;      // between the pole and Nyquist
        case 2: wm = wm * 0.7; break;                     // below the pole
        case 3: wm = wm * 0.45; break;
        case 4: wm = std::min(wm * 1.25, 0.9 * kPi); break;
        default: break;
    }
    const double sa0 = 1.0 + out.a1 + out.a2, sa1 = 1.0 - out.a1 + out.a2;
    const double A0 = sa0 * sa0, A1 = sa1 * sa1, A2 = -4.0 * out.a2;
    const double s = std::sin(0.5 * wm), phi1 = s * s, phi0 = 1.0 - phi1, phi2 = 4.0 * phi0 * phi1;
    const double Am = A0 * phi0 + A1 * phi1 + A2 * phi2;
    const double Hm = a.magSq(wm / w0);
    const double B0 = Hdc * A0, B1 = Hny * A1, Bm = Hm * Am;
    if (phi2 < 1e-12) return false;
    const double B2 = (Bm - B0 * phi0 - B1 * phi1) / phi2;
    const double r0 = std::sqrt(B0), r1 = std::sqrt(B1);
    const double W = 0.5 * (r0 + r1);
    double disc = W * W + B2;
    if (disc < 0) disc = 0;  // cannot hit wm exactly; closest realisable
    out.b0 = 0.5 * (W + std::sqrt(disc));
    out.b1 = 0.5 * (r0 - r1);
    out.b2 = W - out.b0;
    return std::isfinite(out.b0) && std::isfinite(out.b1) && std::isfinite(out.b2) && out.b0 > 0;
}

double sectionErrorDb(const AnalogSection& a, double w0, const Biquad& d, double fs) {
    const double fHi = std::min(20000.0, 0.47 * fs);
    double worst = 0;
    constexpr int N = 72;
    for (int i = 0; i < N; ++i) {
        const double f = 20.0 * std::pow(fHi / 20.0, double(i) / (N - 1));
        const double w = 2.0 * kPi * f / fs;
        const double ta = std::max(a.magSq(w / w0), 1e-6);   // -60 dB floor (notch)
        const double td = std::max(biquadMagSq(d, w), 1e-6);
        const double e = std::fabs(10.0 * std::log10(td / ta));
        // The top octave counts a little less (nothing can be perfect at Nyquist).
        worst = std::max(worst, f > 0.5 * fHi ? e * 0.6 : e);
    }
    return worst;
}

void designBand(const BandSettings& b, float gainDb, double fs, DigitalCascade& out, uint8_t* methods, bool choose) {
    AnalogCascade ac;
    analogBand(b, gainDb, ac);
    out.count = ac.count;
    out.gainLin = ac.gainLin;
    for (int i = 0; i < ac.count; ++i) {
        const double w0 = 2.0 * kPi * std::min(double(b.freq) * ac.sec[i].r, 0.4999 * fs) / fs;   // the section's own frequency
        Biquad m, bl;
        designBilinear(ac.sec[i], w0, bl);
        if (methods && !choose) {
            if (methods[i] < kNumAnchors && designMatched(ac.sec[i], w0, m, methods[i])) out.sec[i] = m;
            else out.sec[i] = bl;
            continue;
        }
        double best = sectionErrorDb(ac.sec[i], w0, bl, fs);
        uint8_t pick = DM_Bilinear;
        Biquad bestQ = bl;
        for (int an = 0; an < kNumAnchors; ++an) {
            if (!designMatched(ac.sec[i], w0, m, an)) continue;
            const double e = sectionErrorDb(ac.sec[i], w0, m, fs);
            if (e < best - 1e-9 || (an == 0 && e <= best)) { best = e; pick = uint8_t(an); bestQ = m; }
        }
        out.sec[i] = bestQ;
        if (methods) methods[i] = pick;
    }
}

}  // namespace cteq
