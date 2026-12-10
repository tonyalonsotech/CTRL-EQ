// Renders CTRL EQ's live graph (analyser, band curves, their sum, band points) into a Canvas. From the standalone CTRL EQ 1.0.4's;
// since 2026-12-10 (the user): no header line, the scale always +-30 dB, the analyser's tilt from UTILITY's TILT menu, colours from
// the skin on show (theme.h), 7 bands.
#pragma once
#include <cstdint>
#include <vector>
#include "canvas.h"
#include "eq_engine.h"
#include "eq_types.h"

namespace cteq {

struct GraphModel {
    BandSettings bands[kNumBands];
    float dynDb[kNumBands] = {};
    int selected = 0;
    int skin = 2;              // theme.h kSkin
    float tiltDbOct = 3.f;     // the analyser's tilt round 1 kHz (UTILITY > SETTINGS > TILT)
    bool audition = false;     // AUDITION on: the selected band's region is lit
    double fs = 44100.0;
};

// Mapping between graph pixels and EQ values.
struct GraphGeometry {
    int w = 900, h = 520;
    float xOfFreq(float hz) const;
    float freqOfX(float x) const;
    float yOfDb(float db) const;
    float dbOfY(float y) const;
};

class GraphRenderer {
public:
    void init(int w, int h);
    // dt = seconds since last frame (analyser smoothing).
    void render(const GraphModel& m, const SpectrumTap* in, const SpectrumTap* out, float dt, Canvas& dst);
    const GraphGeometry& geometry() const { return geo_; }
    // Point position of a band in graph pixels.
    static void bandPoint(const GraphGeometry& g, const BandSettings& b, float& x, float& y);

private:
    struct BandCurve {
        bool valid = false;
        BandSettings s;
        float gain = 1e9f;
        double fs = 0;
        std::vector<float> db;
    };
    void buildBackground(int skin);
    void updateCurve(BandCurve& bc, const BandSettings& b, float gainDb, double fs);
    void updateSpectrum(const SpectrumTap* tap, std::vector<float>& smooth, float dt, double fs, float tilt);
    void drawSpectrum(Canvas& c, const std::vector<float>& s, uint32_t colour, int aTop, int aBottom, int lineAlpha);

    int w_ = 0, h_ = 0;
    GraphGeometry geo_;
    Canvas bg_;
    int bgSkin_ = -1;
    double phiFs_ = 0;
    std::vector<double> phi_;    // sin^2(w/2) per column
    BandCurve curves_[kNumBands], ghosts_[kNumBands];
    std::vector<float> sum_, sumStatic_, tmpY_, tmpY2_;
    // analyser
    static constexpr int kFft = 4096;
    std::vector<float> win_, re_, im_, samples_;
    std::vector<float> specIn_, specOut_;
    std::vector<int> colBin0_, colBin1_;
    double specFs_ = 0;
};

}  // namespace cteq
