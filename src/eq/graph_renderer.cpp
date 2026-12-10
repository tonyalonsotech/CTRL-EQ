// graph_renderer.cpp -- see graph_renderer.h.
#include "graph_renderer.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "font_data.h"
#include "theme.h"
#include "filter_design.h"

namespace cteq {

using theme::kSpecTopDb;
using theme::kSpecBottomDb;

namespace {
constexpr double kPi = 3.14159265358979323846;

void fftInPlace(float* re, float* im, int n) {
    for (int i = 1, j = 0; i < n; ++i) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) { std::swap(re[i], re[j]); std::swap(im[i], im[j]); }
    }
    for (int len = 2; len <= n; len <<= 1) {
        const double ang = -2.0 * kPi / len;
        const float wr = float(std::cos(ang)), wi = float(std::sin(ang));
        for (int i = 0; i < n; i += len) {
            float cr = 1.f, ci = 0.f;
            for (int k = 0; k < len / 2; ++k) {
                const int a = i + k, b = a + len / 2;
                const float tr = re[b] * cr - im[b] * ci, ti = re[b] * ci + im[b] * cr;
                re[b] = re[a] - tr; im[b] = im[a] - ti;
                re[a] += tr; im[a] += ti;
                const float ncr = cr * wr - ci * wi;
                ci = cr * wi + ci * wr;
                cr = ncr;
            }
        }
    }
}
}  // namespace

constexpr int GraphRenderer::kFft;   // (C++11: odr-used)

// ---------------------------------------------------------------- geometry

float GraphGeometry::xOfFreq(float hz) const { return float(w - 1) * std::log(std::max(hz, 1.f) / 20.f) / std::log(1000.f); }
float GraphGeometry::freqOfX(float x) const { return 20.f * std::pow(1000.f, x / float(w - 1)); }
float GraphGeometry::yOfDb(float db) const { return 0.5f * h - db / theme::kDbRange * (0.5f * h - theme::kMarginY); }
float GraphGeometry::dbOfY(float y) const { return (0.5f * h - y) / (0.5f * h - theme::kMarginY) * theme::kDbRange; }

// A band's point: its frequency across; up and down its gain, or for a cut (no gain) its Q, as the standalone 1.0.x: the top is Q 18,
// the bottom Q 0.1 (Q's knob taper, 0.1 * 180^n). A drag on the graph moves the same way (src/engine/plugin.c touch()).
void GraphRenderer::bandPoint(const GraphGeometry& g, const BandSettings& b, float& x, float& y) {
    x = g.xOfFreq(b.freq);
    if (shapeHasGain(b.shape)) {
        y = g.yOfDb(std::max(-theme::kDbRange, std::min(theme::kDbRange, b.gain)));
    } else {
        const float qn = std::max(0.f, std::min(1.f, std::log(std::max(b.q, 0.1f) / 0.1f) / std::log(180.f)));
        y = theme::kMarginY + (1.f - qn) * (float(g.h) - 2.f * theme::kMarginY);
    }
}

// ---------------------------------------------------------------- setup

void GraphRenderer::init(int w, int h) {
    w_ = w; h_ = h;
    geo_.w = w; geo_.h = h;
    bg_.resize(w, h);
    bgSkin_ = -1;
    sum_.assign(w, 0.f); sumStatic_.assign(w, 0.f); tmpY_.assign(w, 0.f); tmpY2_.assign(w, 0.f);
    for (auto& c : curves_) { c.valid = false; c.db.assign(w, 0.f); }
    for (auto& c : ghosts_) { c.valid = false; c.db.assign(w, 0.f); }
    win_.resize(kFft); re_.resize(kFft); im_.resize(kFft); samples_.resize(kFft);
    double wsum = 0;
    for (int i = 0; i < kFft; ++i) { win_[i] = float(0.5 - 0.5 * std::cos(2 * kPi * i / (kFft - 1))); wsum += win_[i]; }
    const float norm = float(2.0 / wsum);  // sine of amplitude 1 -> 0 dB
    for (auto& v : win_) v *= norm;
    specIn_.assign(w, kSpecBottomDb); specOut_.assign(w, kSpecBottomDb);
    specFs_ = 0; phiFs_ = 0;
}

// The still part: the area's colour, the frequency lines, the dB lines (every 10 dB of +-30) and the numbers.
void GraphRenderer::buildBackground(int skin) {
    const theme::Skin& k = theme::kSkin[(skin >= 0 && skin < theme::kSkins) ? skin : 2];
    Canvas& c = bg_;
    c.clear(k.bg);
    static const float minor[] = {30, 40, 60, 70, 80, 90, 300, 400, 600, 700, 800, 900, 3000, 4000, 6000, 7000, 8000, 9000};
    static const float major[] = {20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000};
    for (float f : minor) c.vline(int(geo_.xOfFreq(f) + 0.5f), 0, h_, k.gridMinor);
    for (float f : major) c.vline(int(geo_.xOfFreq(f) + 0.5f), 0, h_, k.gridMajor);
    for (int db = -30; db <= 30; db += 10) c.hline(0, w_, int(geo_.yOfDb(float(db)) + 0.5f), db == 0 ? k.gridZero : k.gridMajor);
    char buf[16];
    for (int db = -20; db <= 20; db += 10) {
        if (!db) continue;
        snprintf(buf, sizeof buf, "%+d", db);
        c.text(kFontSmall, 6, int(geo_.yOfDb(float(db))) - kFontSmall.height / 2, buf, k.label, 220);
    }
    c.text(kFontSmall, 6, int(geo_.yOfDb(0)) - kFontSmall.height - 1, "0 dB", k.label, 220);
    static const struct { float f; const char* s; } labels[] = {{50, "50"}, {100, "100"}, {200, "200"}, {500, "500"}, {1000, "1k"},
                                                                {2000, "2k"}, {5000, "5k"}, {10000, "10k"}};
    for (auto& l : labels) c.text(kFontSmall, int(geo_.xOfFreq(l.f)) + 4, h_ - kFontSmall.height - 2, l.s, k.label, 220);
    bgSkin_ = skin;
}

// ---------------------------------------------------------------- curves

// A band's response in dB per column, from the very filters the sound goes through (designBand), so SLOPE, Q and the shape show
// exactly as they sound. Kept while nothing that changes it moves.
void GraphRenderer::updateCurve(BandCurve& bc, const BandSettings& b, float gainDb, double fs) {
    const BandSettings& o = bc.s;
    const bool same = bc.valid && bc.fs == fs && o.shape == b.shape && o.freq == b.freq && o.q == b.q &&
                      o.slopeIndex == b.slopeIndex && std::fabs(bc.gain - gainDb) < 0.02f;
    if (same) return;
    DigitalCascade d;
    designBand(b, gainDb, fs, d, nullptr, true);
    for (int x = 0; x < w_; ++x) {
        double m = 1.0;
        for (int s = 0; s < d.count; ++s) m *= biquadMagSqPhi(d.sec[s], phi_[x]);
        bc.db[x] = float(10.0 * std::log10(std::max(m * d.gainLin * d.gainLin, 1e-12)));
    }
    bc.valid = true; bc.s = b; bc.gain = gainDb; bc.fs = fs;
}

// ---------------------------------------------------------------- analyser

void GraphRenderer::updateSpectrum(const SpectrumTap* tap, std::vector<float>& smooth, float dt, double fs, float tilt) {
    if (specFs_ != fs) {
        colBin0_.resize(w_); colBin1_.resize(w_);
        for (int x = 0; x < w_; ++x) {
            const double f0 = geo_.freqOfX(x - 0.5f), f1 = geo_.freqOfX(x + 0.5f);
            // whole bins inside the column (a column with fewer than two uses the smooth curve)
            colBin0_[x] = std::max(1, int(std::ceil(f0 * kFft / fs)));
            colBin1_[x] = std::min(kFft / 2 - 1, int(std::floor(f1 * kFft / fs)));
        }
        specFs_ = fs;
    }
    tap->latest(samples_.data(), kFft);
    for (int i = 0; i < kFft; ++i) { re_[i] = samples_[i] * win_[i]; im_[i] = 0.f; }
    fftInPlace(re_.data(), im_.data(), kFft);
    // power per bin (reuse re_)
    for (int i = 0; i < kFft / 2; ++i) re_[i] = re_[i] * re_[i] + im_[i] * im_[i];
    const float fall = 30.f * dt;  // dB per frame
    for (int x = 0; x < w_; ++x) {
        float p = 0.f, db;
        const int b0 = colBin0_[x], b1 = colBin1_[x];
        if (b1 <= b0) {
            // sparse low end: Catmull-Rom through the bins' levels in dB. Straight lines in power put
            // a kink (triangle) at every bin, and mixing in peak-of-3-bins columns drew spikes.
            const double fb = geo_.freqOfX(float(x)) * kFft / fs;
            const int i0 = std::max(1, std::min(kFft / 2 - 3, int(fb)));
            const float t = std::min(1.f, std::max(0.f, float(fb - i0)));
            auto bdb = [&](int k) { return re_[k] > 1e-14f ? 10.f * std::log10(re_[k]) : -140.f; };
            const float d0 = bdb(i0 - 1), d1 = bdb(i0), d2 = bdb(i0 + 1), d3 = bdb(i0 + 2);
            db = d1 + 0.5f * t * (d2 - d0 + t * (2.f * d0 - 5.f * d1 + 4.f * d2 - d3 + t * (3.f * (d1 - d2) + d3 - d0)));
            db = std::min(db, std::max(d1, d2) + 1.f);   // no big overshoot past the bins
        } else {
            for (int b = b0; b <= b1; ++b) p = std::max(p, re_[b]);
            db = p > 1e-14f ? 10.f * std::log10(p) : -140.f;
        }
        db += tilt * std::log2(std::max(geo_.freqOfX(float(x)), 20.f) / 1000.f);  // the display tilt (TILT), round 1 kHz
        float& s = smooth[x];
        s = db > s ? db : std::max(db, s - fall);
        s = std::max(s, kSpecBottomDb - 6.f);
    }
}

void GraphRenderer::drawSpectrum(Canvas& c, const std::vector<float>& s, uint32_t colour, int aTop, int aBottom, int lineAlpha) {
    for (int x = 0; x < w_; ++x) {
        // light spatial smoothing
        const float v = 0.25f * s[std::max(0, x - 1)] + 0.5f * s[x] + 0.25f * s[std::min(w_ - 1, x + 1)];
        tmpY_[x] = float(h_) * (kSpecTopDb - v) / (kSpecTopDb - kSpecBottomDb);
    }
    c.fillUnder(tmpY_.data(), w_, colour, aTop, aBottom);
    if (lineAlpha > 0) c.curve(tmpY_.data(), w_, colour, 1.2f, lineAlpha);
}

// ---------------------------------------------------------------- frame

void GraphRenderer::render(const GraphModel& m, const SpectrumTap* in, const SpectrumTap* out, float dt, Canvas& c) {
    const int skin = (m.skin >= 0 && m.skin < theme::kSkins) ? m.skin : 2;
    const theme::Skin& k = theme::kSkin[skin];
    if (c.width() != w_ || c.height() != h_) c.resize(w_, h_);
    if (bgSkin_ != skin) buildBackground(skin);
    if (phiFs_ != m.fs) {
        phi_.resize(w_);
        for (int x = 0; x < w_; ++x) {
            const double f = std::min(double(geo_.freqOfX(float(x))), 0.4999 * m.fs);
            const double s = std::sin(kPi * f / m.fs);
            phi_[x] = s * s;
        }
        phiFs_ = m.fs;
        for (auto& bc : curves_) bc.valid = false;
        for (auto& bc : ghosts_) bc.valid = false;
    }
    c.copyFrom(bg_);

    // analyser: before the EQ (behind, faint) and after it
    if (in && out) {
        updateSpectrum(in, specIn_, dt, m.fs, m.tiltDbOct);
        updateSpectrum(out, specOut_, dt, m.fs, m.tiltDbOct);
        drawSpectrum(c, specIn_, k.specIn, 70, 25, 0);
        drawSpectrum(c, specOut_, k.specOut, 52, 10, 130);
    }

    // AUDITION: the selected band's region lit faintly
    const BandSettings& sb = m.bands[m.selected];
    if (m.audition) {
        int x0 = 0, x1 = w_;
        const float x = geo_.xOfFreq(sb.freq);
        if (sb.shape == S_LowShelf || sb.shape == S_LowCut) x1 = int(x);
        else if (sb.shape == S_HighShelf || sb.shape == S_HighCut) x0 = int(x);
        else {
            const float oct = 1.f / std::max(0.5f, sb.shape == S_Tilt ? 0.7f : sb.q);   // about the band pass's -3 dB width
            x0 = int(geo_.xOfFreq(sb.freq * std::pow(2.f, -0.5f * oct)));
            x1 = int(geo_.xOfFreq(sb.freq * std::pow(2.f, 0.5f * oct)));
        }
        x0 = std::max(0, x0); x1 = std::min(w_, x1);
        if (x1 > x0) c.fillRect(x0, 0, x1 - x0, h_, theme::kBandColour[m.selected], 34);
    }

    // band curves, the sum, and the sum without the dynamics (a ghost, only while a band's dynamics move it)
    std::fill(sum_.begin(), sum_.end(), 0.f);
    std::fill(sumStatic_.begin(), sumStatic_.end(), 0.f);
    bool anyDyn = false, anyOn = false;
    for (int i = 0; i < kNumBands; ++i) {
        const BandSettings& b = m.bands[i];
        if (!b.on) continue;
        anyOn = true;
        const bool dyn = shapeCanBeDynamic(b.shape) && std::fabs(m.dynDb[i]) > 0.05f;
        updateCurve(curves_[i], b, b.gain + (dyn ? m.dynDb[i] : 0.f), m.fs);
        for (int x = 0; x < w_; ++x) sum_[x] += curves_[i].db[x];
        if (dyn) {
            anyDyn = true;
            updateCurve(ghosts_[i], b, b.gain, m.fs);
            for (int x = 0; x < w_; ++x) sumStatic_[x] += ghosts_[i].db[x];
        } else {
            for (int x = 0; x < w_; ++x) sumStatic_[x] += curves_[i].db[x];
        }
    }
    const float zeroY = geo_.yOfDb(0.f);
    for (int i = 0; i < kNumBands; ++i) {
        const BandSettings& b = m.bands[i];
        if (!b.on) continue;
        for (int x = 0; x < w_; ++x) tmpY_[x] = geo_.yOfDb(std::max(-200.f, curves_[i].db[x]));
        const bool sel = i == m.selected;
        if (sel) c.fillToBaseline(tmpY_.data(), w_, zeroY, theme::kBandColour[i], 40);
        c.curve(tmpY_.data(), w_, theme::kBandColour[i], sel ? 1.6f : 1.1f, sel ? 210 : 110);
    }
    if (anyDyn) {
        for (int x = 0; x < w_; ++x) tmpY2_[x] = geo_.yOfDb(std::max(-200.f, sumStatic_[x]));
        c.curve(tmpY2_.data(), w_, k.ghost, 1.2f, 110);
    }
    if (anyOn) {
        for (int x = 0; x < w_; ++x) tmpY_[x] = geo_.yOfDb(std::max(-200.f, sum_[x]));
        c.fillToBaseline(tmpY_.data(), w_, zeroY, k.curve, 30);
        c.curve(tmpY_.data(), w_, k.halo, 5.0f, 120);  // dark halo for contrast over the analyser
        c.curve(tmpY_.data(), w_, k.curve, 2.6f, 255);
    }

    // band points: every band on, and the selected one (dim while off); the selected one ringed
    for (int i = 0; i < kNumBands; ++i) {
        const BandSettings& b = m.bands[i];
        const bool sel = i == m.selected;
        if (!b.on && !sel) continue;
        float px, py;
        bandPoint(geo_, b, px, py);
        if (shapeCanBeDynamic(b.shape) && b.on && std::fabs(m.dynDb[i]) > 0.05f) {   // where the dynamics have moved it
            const float gy = geo_.yOfDb(std::max(-theme::kDbRange, std::min(theme::kDbRange, b.gain + m.dynDb[i])));
            c.fillRect(int(px) - 1, int(std::min(py, gy)), 3, int(std::fabs(gy - py)) + 1, theme::kBandColour[i], 150);
            c.ring(px, gy, 5.f, 2.f, theme::kBandColour[i], 230);
        }
        const uint32_t col = theme::kBandColour[i];
        if (sel) c.ring(px, py, 13.f, 2.5f, 0xffffff, b.on ? 255 : 150);
        c.disc(px, py, 8.f, k.halo, 200);
        c.disc(px, py, 7.f, col, b.on ? 255 : 110);
    }
}

}  // namespace cteq
