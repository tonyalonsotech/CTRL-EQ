// eq_types.h -- CTRL EQ's band model, shared by the DSP (eq_engine), the picture (graph_renderer) and the C bridge (eq_bridge).
// The order of every list here is the order of its menu in src/engine/params.def (the option index is the value).
#pragma once
#include <cstddef>

namespace cteq {

constexpr int kNumBands = 7;                 // (the user, 2026-12-10: 7, was 8)

// SHAPE menu
enum Shape : int { S_Bell = 0, S_LowShelf, S_HighShelf, S_LowCut, S_HighCut, S_Tilt, kNumShapes };
// MID/SIDE menu: where the band works
enum Placement : int { PL_Stereo = 0, PL_Mid, PL_Side, PL_Left, PL_Right, kNumPlacements };
// SLOPE menu (dB/oct): cuts, shelves and TILT; a bell has no slope
constexpr int kNumSlopes = 8;
constexpr int kSlopeDb[kNumSlopes] = {6, 12, 18, 24, 36, 48, 72, 96};

// Plain band settings (the C engine decodes the knobs into these).
struct BandSettings {
    bool on = false;
    int shape = S_Bell;
    int place = PL_Stereo;
    float freq = 1000.f;      // Hz, 20..20000
    float gain = 0.f;         // dB, -30..+30
    float q = 1.f;            // 0.1..18
    int slopeIndex = 1;
    float thresh = 0.f;       // dB, -72..0
    float range = 0.f;        // dB, -30..+30: how far the dynamics move the gain (0 = static; the Init)
    float attackMs = 10.f;
    float releaseMs = 100.f;
    bool duck = false;        // the detector listens to a CTRL Duck bus instead of the band's own signal
    int bus = 0;              // that bus, 0..7
    int slopeDb() const { return kSlopeDb[(slopeIndex >= 0 && slopeIndex < kNumSlopes) ? slopeIndex : 1]; }
};

// Shapes whose gain moves (the dynamics move it too); the cuts have none.
inline bool shapeHasGain(int s) { return s == S_Bell || s == S_LowShelf || s == S_HighShelf || s == S_Tilt; }
inline bool shapeHasSlope(int s) { return s >= 0; }   // (1.1.3) every shape: a bell steeper than 12 dB/oct is a plateau
inline bool shapeCanBeDynamic(int s) { return shapeHasGain(s); }

}  // namespace cteq
