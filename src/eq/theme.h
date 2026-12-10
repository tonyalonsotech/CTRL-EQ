// CTRL EQ live graph: colours (one set per skin) and page geometry. tools/gen_layout.py and tools/gen_eq_art.py read the constexpr
// lines below, so the MPC page, the marker strips and the live picture always agree on colours and positions.
// Skins in the SKIN menu's order (params.def "skin"): 0 ASHEVILLE, 1 BETA, 2 MANAGER (the default), 3 OGRE.
#pragma once
#include <cstdint>

namespace cteq {
namespace theme {

// ---- page geometry (page pixels: the MPC plugin page is 1280 x 628; layout y = page y + 86)
constexpr int kPageW = 1280, kPageH = 628;
constexpr int kGraphX = 232, kGraphY = 46;             // the live area, inside the SPECTRUM bank (x 228..1136, y 10..574)
constexpr int kGraphW = 900, kGraphH = 520;            // right edge 1132: keep it at or left of 1264 (scanned first on the turned screen)

// ---- the graph's scales
constexpr float kDbRange = 30.f;                       // the curve's scale: +-30 dB, always (the user, 2026-12-10)
constexpr float kMarginY = 14.f;                       // +-30 dB sit this far inside the area's top and bottom
constexpr float kSpecTopDb = 0.f, kSpecBottomDb = -90.f;   // the analyser's scale

// ---- page marker ("tag") strips drawn by the MPC from a 64-frame filmstrip whose frame is the instance number. 12 cells of
// 8 x 3 px: 4 reference swatches, 6 id bits (MSB first), even parity, guard swatch. Tag A (above the area, left) uses swatch order
// 0123, tag B (below, right) uses 3210. The swatches are CTRL EQ's own (CTRL Wave's differ), so the two never claim each other's page.
constexpr int kTagW = 96, kTagH = 3, kTagCell = 8;
constexpr int kTagAX = 12, kTagAY = -5;                 // relative to the live area's top left
constexpr int kTagBX = kGraphW - 108, kTagBY = kGraphH + 2;
constexpr uint32_t kTagSwatch[4] = {0x23307a, 0xc9a227, 0x8d96a6, 0x3a2a0e};
constexpr uint32_t kTagBit1 = 0xe6c200;
constexpr uint32_t kTagBit0 = 0x101a3a;
constexpr int kTagTolerance = 8;  // per channel

// ---- the bands' own colours (the curve of each band, its point, the stripe on its button), the same in every skin
constexpr int kBands = 7;
constexpr uint32_t kBandColour[kBands] = {0xff5d5d, 0xffa53a, 0x4ee06a, 0x41c7e8, 0x6f8cff, 0xb46bff, 0xff5ad2};

// ---- one skin's graph colours
struct Skin {
    uint32_t bg;          // the area (the page picture paints it too: the probe accepts it)
    uint32_t gridMinor;   // the minor frequency lines (each skin's at least 5 away from its menu lists' colours: overlay.cpp kProbeTolerance)
    uint32_t gridMajor;   // the major frequency lines and the +-10 / +-20 dB lines
    uint32_t gridZero;    // 0 dB
    uint32_t label;       // the scale's numbers
    uint32_t specOut;     // the analyser after the EQ (filled, outlined)
    uint32_t specIn;      // the analyser before it (filled, behind)
    uint32_t curve;       // the sum of every band
    uint32_t halo;        // the dark edge round the sum
    uint32_t ghost;       // a dynamic band's static curve
    uint32_t menu;        // (1.1.4) the skin's open menu lists' plate colour (tools/gen_eq_art.py checks it against art/<skin>/list_*.png):
                          // never taken for the graph (overlay.cpp probe), and never left at a probe point of the picture
};
constexpr int kSkins = 4;
constexpr Skin kSkin[kSkins] = {
    // ASHEVILLE: CTRL DJ's black faceplate
    {0x0b0b0d, 0x1b1b1f, 0x232327, 0x3c3c43, 0x8a8a92, 0xc9c9ce, 0x4a4a55, 0xf5c400, 0x000000, 0xc9c9ce, 0x131315},
    // BETA: the house plum
    {0x15081a, 0x231028, 0x321838, 0x55305e, 0xa98fb0, 0xc4b6c9, 0x5c3a6a, 0xf5c400, 0x07020a, 0xc4b6c9, 0x33033c},
    // MANAGER: CTRL Manager's dark blue (as CTRL Wave's)
    {0x070b14, 0x0c1220, 0x1d2739, 0x3b3352, 0x8b97b3, 0xa4b1cd, 0x34406a, 0xffd23f, 0x02040a, 0xa4b1cd, 0x111927},
    // OGRE: black
    {0x0a0a0b, 0x1c1c1f, 0x232326, 0x3c3c42, 0x8e8e96, 0xc8c8cc, 0x3f5a3c, 0xf5c400, 0x000000, 0xc8c8cc, 0x101012},
};

// Colours the MPC's still picture shows inside the live area in skin s (what the probe accepts besides our own last picture).
constexpr int kProbeColours = 4;
inline uint32_t menuColour(int s) { return kSkin[(s >= 0 && s < kSkins) ? s : 2].menu; }
inline void probePalette(int s, uint32_t out[kProbeColours]) {
    const Skin& k = kSkin[(s >= 0 && s < kSkins) ? s : 2];
    out[0] = k.bg; out[1] = k.gridMinor; out[2] = k.gridMajor; out[3] = k.gridZero;
}

}  // namespace theme
}  // namespace cteq
