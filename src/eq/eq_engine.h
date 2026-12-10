// CTRL EQ audio engine: 7 bands, each with its placement (MID/SIDE) and its dynamics, zero latency. From the standalone CTRL EQ
// 1.0.4's engine (8 bands, a DYNAMIC switch); since 2026-12-10 (the user):
//   * every band with a gain is dynamic: THRESH and RANGE always work; RANGE 0 dB (the Init) leaves the band static;
//   * DUCK: the band's detector listens to a CTRL Duck bus (the sidechain block handed to process()) instead of the band's signal;
//   * AUDITION: only the selected band's region of the input is heard (a 10 ms crossfade in and out).
// Every call comes from the audio thread under the wrapper's engine lock (setBand / setAudition / process), so nothing here is
// shared but the atomics the picture reads.
#pragma once
#include <atomic>
#include <cstdint>
#include "filter_design.h"

namespace cteq {

// Lock-free mono sample ring for the analyser (single writer = audio thread).
struct SpectrumTap {
    static constexpr int kSize = 8192;  // power of two
    float buf[kSize] = {};
    std::atomic<uint32_t> writePos{0};
    void push(const float* l, const float* r, int n);
    // Copy the newest `n` samples (n <= kSize) into dst, oldest first.
    void latest(float* dst, int n) const;
};

class EqEngine {
public:
    EqEngine();
    void setSampleRate(double fs);
    void reset();
    void setBand(int i, const BandSettings& s) { if (i >= 0 && i < kNumBands) bands_[i].target = s; }
    const BandSettings& band(int i) const { return bands_[i].target; }
    // the band heard alone (AUDITION), -1 = none
    void setAudition(int band) { audition_ = band; }
    // l, r: planar, in place, n <= 128. sc[b] = {L, R} of band b's sidechain block (DUCK on), or nullptr: its own signal.
    void process(float* l, float* r, int n, const float* const* scL, const float* const* scR);

    // Shared with the picture's thread.
    std::atomic<float> dynGainDb[kNumBands];   // current gain offset of each band's dynamics
    SpectrumTap tapIn, tapOut;
    double sampleRate() const { return fs_; }

private:
    static constexpr int kChunk = 32;  // coefficient update interval (samples)

    struct SectionState { double z1[2] = {0, 0}, z2[2] = {0, 0}; };

    struct Band {
        BandSettings target;
        // smoothed values
        float freq = 1000.f, gain = 0.f, q = 1.f;
        bool active = false;      // was processing last chunk
        int shape = -1, slopeIndex = -1;
        DigitalCascade dig;
        uint8_t methods[kMaxSections] = {};
        bool methodsValid = false;
        float lastDesignFreq = -1, lastDesignQ = -1, lastDesignGain = 1e9f;
        SectionState st[kMaxSections];
        // dynamics
        Biquad det;               // detector filter
        double detZ1[2] = {0, 0}, detZ2[2] = {0, 0};
        float detFreq = -1, detQ = -1; int detShape = -1;
        double env1 = 0, env2 = 0;  // linear peak envelopes (attack stage, smooth release stage)
        float dynDb = 0.f;
        float fade = 0.f;         // 0..1 on/off crossfade
    };

    void updateBand(Band& b, bool firstChunk);
    void designDetector(Band& b);
    void runBand(Band& b, double* L, double* R, int n, const float* scL, const float* scR);
    float gainComputer(const Band& b, double envLin) const;
    void designAudition(int band);

    double fs_ = 44100.0;
    Band bands_[kNumBands];
    float smoothCoef_ = 0.f;
    // AUDITION
    int audition_ = -1, audDesigned_ = -1;
    BandSettings audFor_;
    Biquad aud_[2];
    double audZ1_[2][2] = {}, audZ2_[2][2] = {};
    float audFade_ = 0.f;
};

}  // namespace cteq
