#include "eq_engine.h"
#include <cmath>
#include <cstring>
#include <algorithm>


namespace cteq {

namespace {
constexpr double kPi = 3.14159265358979323846;

inline double onePoleCoef(double ms, double fs) {
    const double n = std::max(ms, 0.01) * 0.001 * fs;
    return 1.0 - std::exp(-1.0 / n);
}
}  // namespace

// ---------------------------------------------------------------- spectrum tap

void SpectrumTap::push(const float* l, const float* r, int n) {
    uint32_t w = writePos.load(std::memory_order_relaxed);
    for (int i = 0; i < n; ++i) buf[(w + i) & (kSize - 1)] = 0.5f * (l[i] + r[i]);
    writePos.store(w + n, std::memory_order_release);
}

void SpectrumTap::latest(float* dst, int n) const {
    const uint32_t w = writePos.load(std::memory_order_acquire);
    for (int i = 0; i < n; ++i) dst[i] = buf[(w - n + i) & (kSize - 1)];
}

// ---------------------------------------------------------------- engine

constexpr int EqEngine::kChunk;   // (C++11: std::min takes it by reference)

EqEngine::EqEngine() {
    for (int i = 0; i < kNumBands; ++i) dynGainDb[i].store(0.f);
    setSampleRate(44100.0);
}

void EqEngine::setSampleRate(double fs) {
    fs_ = fs > 1000.0 ? fs : 44100.0;
    smoothCoef_ = float(1.0 - std::exp(-double(kChunk) / (0.025 * fs_)));
    reset();
}

void EqEngine::reset() {
    for (auto& b : bands_) {
        for (auto& s : b.st) s = SectionState();
        b.detZ1[0] = b.detZ1[1] = b.detZ2[0] = b.detZ2[1] = 0;
        b.env1 = b.env2 = 0;
        b.dynDb = 0;
        b.methodsValid = false;
        b.shape = -1;
        b.detShape = -1;
        b.active = false;
        b.fade = 0;
    }
    audDesigned_ = -1;
    audFade_ = 0.f;
    std::memset(audZ1_, 0, sizeof audZ1_);
    std::memset(audZ2_, 0, sizeof audZ2_);
}

void EqEngine::designDetector(Band& b) {
    // The detector listens to the band's own region: band pass for bells, low pass for low shelves and low cuts, high pass for
    // high shelves, high cuts and tilt.
    const double w0 = 2.0 * kPi * std::min(double(b.freq), 0.45 * fs_) / fs_;
    AnalogSection a;
    const int s = b.target.shape;
    if (s == S_LowShelf || s == S_LowCut) { a.n2 = 0; a.n1 = 0; a.n0 = 1; a.d2 = 1; a.d1 = 1.41421356; a.d0 = 1; }
    else if (s == S_HighShelf || s == S_HighCut || s == S_Tilt) { a.n2 = 1; a.n1 = 0; a.n0 = 0; a.d2 = 1; a.d1 = 1.41421356; a.d0 = 1; }
    else {
        const double q = std::max(0.3, double(b.q));
        a.n2 = 0; a.n1 = 1.0 / q; a.n0 = 0; a.d2 = 1; a.d1 = 1.0 / q; a.d0 = 1;
    }
    if (!designMatched(a, w0, b.det)) designBilinear(a, w0, b.det);
    b.detFreq = b.freq; b.detQ = b.q; b.detShape = s;
}

float EqEngine::gainComputer(const Band& b, double env) const {
    const float range = b.target.range;
    if (std::fabs(range) < 0.01f) return 0.f;
    const float lvl = env > 1e-7 ? float(20.0 * std::log10(env)) : -140.f;
    const float over = lvl - b.target.thresh;
    const float knee = std::min(18.f, 2.f + 0.5f * std::fabs(range));  // widens with the range
    float amt;
    if (over <= -0.5f * knee) amt = 0.f;
    else if (over < 0.5f * knee) { const float t = over + 0.5f * knee; amt = t * t / (2.f * knee); }
    else amt = over;
    amt = std::min(amt, std::fabs(range));
    return range < 0 ? -amt : amt;
}

void EqEngine::updateBand(Band& b, bool firstChunk) {
    const BandSettings& t = b.target;
    const bool structural = (t.shape != b.shape) || (t.slopeIndex != b.slopeIndex);
    if (structural || (firstChunk && !b.active)) {
        b.freq = t.freq; b.q = t.q; b.gain = t.gain;
    } else {
        const float c = smoothCoef_;
        b.freq = std::exp(std::log(b.freq) + c * (std::log(t.freq) - std::log(b.freq)));
        b.q = std::exp(std::log(b.q) + c * (std::log(t.q) - std::log(b.q)));
        b.gain += c * (t.gain - b.gain);
        if (std::fabs(b.freq - t.freq) < 1e-3f * t.freq) b.freq = t.freq;
        if (std::fabs(b.q - t.q) < 1e-4f * t.q) b.q = t.q;
        if (std::fabs(b.gain - t.gain) < 1e-3f) b.gain = t.gain;
    }
    const bool dyn = shapeCanBeDynamic(t.shape);
    const float g = b.gain + (dyn ? b.dynDb : 0.f);
    const bool geomChanged = structural || !b.methodsValid || b.freq != b.lastDesignFreq || b.q != b.lastDesignQ;
    const bool gainChanged = std::fabs(g - b.lastDesignGain) > 0.005f;
    if (geomChanged || gainChanged) {
        BandSettings s = t;
        s.freq = b.freq; s.q = b.q;
        const int oldCount = b.dig.count;
        // (1.1.3) the best conversion per section is picked again only when the shape changes or FREQ and Q have arrived: while they
        // glide (a knob turn, a drag) the last picks serve (a 96 dB/oct bell has 16 sections: picking every chunk was too dear on Gen 1)
        const bool settled = b.freq == t.freq && b.q == t.q;
        designBand(s, g, fs_, b.dig, b.methods, structural || !b.methodsValid || (geomChanged && settled));
        b.methodsValid = true;
        if (structural || b.dig.count != oldCount)
            for (int i = 0; i < kMaxSections; ++i) b.st[i] = SectionState();
        b.lastDesignFreq = b.freq; b.lastDesignQ = b.q; b.lastDesignGain = g;
        b.shape = t.shape; b.slopeIndex = t.slopeIndex;
    }
    if (dyn && (b.detShape != t.shape || b.detFreq != b.freq || b.detQ != b.q)) designDetector(b);
}

void EqEngine::runBand(Band& b, double* L, double* R, int n, const float* scL, const float* scR) {
    const BandSettings& t = b.target;
    // dynamics: only a band with a gain, and only when RANGE moves it (RANGE 0: the detector rests, the band is static)
    const bool dyn = shapeCanBeDynamic(t.shape) && std::fabs(t.range) >= 0.01f;
    const bool side = dyn && scL && scR;          // DUCK: the detector hears the bus
    const int place = t.place;
    const double fadeStep = 1.0 / (0.010 * fs_);  // 10 ms on/off crossfade
    const double aAtt = onePoleCoef(t.attackMs, fs_);
    const double aRel1 = onePoleCoef(0.5 * t.releaseMs, fs_);
    const double aRel2 = onePoleCoef(0.5 * t.releaseMs, fs_);
    const DigitalCascade& d = b.dig;
    const Biquad& det = b.det;
    const bool stereoPair = place == PL_Stereo;

    for (int i = 0; i < n; ++i) {
        // Route into one or two working channels.
        double x0, x1 = 0, s0 = 0, s1 = 0;
        const double l = L[i], r = R[i];
        const double sl = side ? double(scL[i]) : 0.0, sr = side ? double(scR[i]) : 0.0;
        switch (place) {
            case PL_Left: x0 = l; s0 = sl; break;
            case PL_Right: x0 = r; s0 = sr; break;
            case PL_Mid: x0 = 0.5 * (l + r); s0 = 0.5 * (sl + sr); break;
            case PL_Side: x0 = 0.5 * (l - r); s0 = 0.5 * (sl - sr); break;
            default: x0 = l; x1 = r; s0 = sl; s1 = sr; break;
        }
        const int nch = stereoPair ? 2 : 1;
        double y[2] = {x0, x1};
        double detPeak = 0;
        for (int c = 0; c < nch; ++c) {
            const double xin = c == 0 ? x0 : x1;
            if (dyn) {
                const double dx = side ? (c == 0 ? s0 : s1) : xin;
                const double dv = det.b0 * dx + b.detZ1[c];
                b.detZ1[c] = det.b1 * dx - det.a1 * dv + b.detZ2[c];
                b.detZ2[c] = det.b2 * dx - det.a2 * dv;
                detPeak = std::max(detPeak, std::fabs(dv));
            }
            double v = xin;
            for (int s = 0; s < d.count; ++s) {
                const Biquad& q = d.sec[s];
                SectionState& st = b.st[s];
                const double o = q.b0 * v + st.z1[c];
                st.z1[c] = q.b1 * v - q.a1 * o + st.z2[c];
                st.z2[c] = q.b2 * v - q.a2 * o;
                v = o;
            }
            y[c] = v * d.gainLin;
        }
        if (dyn) {
            b.env1 += (detPeak > b.env1 ? aAtt : aRel1) * (detPeak - b.env1);
            if (b.env1 > b.env2) b.env2 = b.env1;
            else b.env2 += aRel2 * (b.env1 - b.env2);
        }
        // On/off crossfade.
        const bool wantOn = t.on;
        if (wantOn && b.fade < 1.f) b.fade = float(std::min(1.0, b.fade + fadeStep));
        else if (!wantOn && b.fade > 0.f) b.fade = float(std::max(0.0, b.fade - fadeStep));
        const double f = b.fade;
        const double w0 = x0 + f * (y[0] - x0), w1 = x1 + f * (y[1] - x1);
        switch (place) {
            case PL_Left: L[i] = w0; break;
            case PL_Right: R[i] = w0; break;
            case PL_Mid: { const double s = 0.5 * (l - r); L[i] = w0 + s; R[i] = w0 - s; break; }
            case PL_Side: { const double m = 0.5 * (l + r); L[i] = m + w0; R[i] = m - w0; break; }
            default: L[i] = w0; R[i] = w1; break;
        }
    }
    if (dyn) b.dynDb = gainComputer(b, b.env2);
    else { b.dynDb = 0.f; b.env1 = b.env2 = 0; b.detZ1[0] = b.detZ1[1] = b.detZ2[0] = b.detZ2[1] = 0; }
}

// AUDITION's filter: the band's region of the input. Bell and tilt: a band pass at its frequency (its Q, at least 0.5; tilt 0.7);
// low shelf and low cut: the lows below it; high shelf and high cut: the highs above it (24 dB/oct each way).
void EqEngine::designAudition(int band) {
    const BandSettings& t = bands_[band].target;
    const double w0 = 2.0 * kPi * std::min(double(t.freq), 0.45 * fs_) / fs_;
    AnalogSection a;
    if (t.shape == S_LowShelf || t.shape == S_LowCut) { a.n2 = 0; a.n1 = 0; a.n0 = 1; a.d2 = 1; a.d1 = 1.41421356; a.d0 = 1; }
    else if (t.shape == S_HighShelf || t.shape == S_HighCut) { a.n2 = 1; a.n1 = 0; a.n0 = 0; a.d2 = 1; a.d1 = 1.41421356; a.d0 = 1; }
    else {
        const double q = t.shape == S_Tilt ? 0.7 : std::max(0.5, double(t.q));
        a.n2 = 0; a.n1 = 1.0 / q; a.n0 = 0; a.d2 = 1; a.d1 = 1.0 / q; a.d0 = 1;
    }
    if (!designMatched(a, w0, aud_[0])) designBilinear(a, w0, aud_[0]);
    aud_[1] = aud_[0];
    audDesigned_ = band;
    audFor_ = t;
}

void EqEngine::process(float* l, float* r, int frames, const float* const* scL, const float* const* scR) {
    double L[kChunk], R[kChunk], A[2][kChunk];
    bool first = true;
    for (int pos = 0; pos < frames; pos += kChunk) {
        const int n = std::min(kChunk, frames - pos);
        for (int i = 0; i < n; ++i) { L[i] = l[pos + i]; R[i] = r[pos + i]; }
        tapIn.push(l + pos, r + pos, n);
        // AUDITION: the selected band's region of the input, faded in and out over 10 ms
        const int ab = audition_ >= 0 && audition_ < kNumBands ? audition_ : -1;
        if (ab >= 0) {
            const BandSettings& t = bands_[ab].target;
            if (audDesigned_ != ab || audFor_.shape != t.shape || audFor_.freq != t.freq || audFor_.q != t.q) designAudition(ab);
        }
        const bool aud = audDesigned_ >= 0 && (ab >= 0 || audFade_ > 0.f);
        if (aud)
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < n; ++i) {
                    double v = c ? R[i] : L[i];
                    for (int s = 0; s < 2; ++s) {
                        const Biquad& q = aud_[s];
                        const double o = q.b0 * v + audZ1_[s][c];
                        audZ1_[s][c] = q.b1 * v - q.a1 * o + audZ2_[s][c];
                        audZ2_[s][c] = q.b2 * v - q.a2 * o;
                        v = o;
                    }
                    A[c][i] = v;
                }
        for (int bi = 0; bi < kNumBands; ++bi) {
            Band& b = bands_[bi];
            if (!b.target.on && b.fade <= 0.f) {
                if (b.active) {  // fully faded out: forget state
                    for (auto& s : b.st) s = SectionState();
                    b.env1 = b.env2 = 0; b.dynDb = 0;
                    b.active = false;
                }
                continue;
            }
            updateBand(b, first);
            b.active = true;
            runBand(b, L, R, n, (scL && scL[bi]) ? scL[bi] + pos : nullptr, (scR && scR[bi]) ? scR[bi] + pos : nullptr);
        }
        if (aud) {
            const float step = float(1.0 / (0.010 * fs_));
            for (int i = 0; i < n; ++i) {
                audFade_ = ab >= 0 ? std::min(1.f, audFade_ + step) : std::max(0.f, audFade_ - step);
                L[i] += audFade_ * (A[0][i] - L[i]);
                R[i] += audFade_ * (A[1][i] - R[i]);
            }
            if (ab < 0 && audFade_ <= 0.f) {   // faded out: rest the filter
                audDesigned_ = -1;
                std::memset(audZ1_, 0, sizeof audZ1_);
                std::memset(audZ2_, 0, sizeof audZ2_);
            }
        }
        for (int i = 0; i < n; ++i) { l[pos + i] = float(L[i]); r[pos + i] = float(R[i]); }
        tapOut.push(l + pos, r + pos, n);
        first = false;
    }
    for (int i = 0; i < kNumBands; ++i) dynGainDb[i].store(bands_[i].dynDb, std::memory_order_relaxed);
}

}  // namespace cteq
