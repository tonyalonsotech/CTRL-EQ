// eq_bridge.cpp -- see eq_bridge.h. The OverlayClient of one plugin instance: the house C engine (src/engine/plugin.c) feeds it
// settings and audio; the overlay's render thread asks it for the picture.
#include "eq_bridge.h"
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <mutex>
#include <new>
#include <string>
#include "eq_engine.h"
#include "graph_renderer.h"
#include "overlay.h"
#include "theme.h"
extern "C" {
#include "duck_bus.h"
}

using namespace cteq;

static_assert(kNumBands == theme::kBands, "theme.h's band colours must match the band count");

namespace {
constexpr double kFs = 44100.0;          // the platform's rate (mpc-vst-plugins wrapper/engine.h)
constexpr uint32_t kWaitUs = 250;        // the bounded wait for a same-cycle sender (CTRL Duck's receiver: the same)

std::string pluginFolder() {
    // <drive>/VST2 Plugins/CTRL - VST - CTRL EQ/ctrl_eq.so -> that folder (the overlay writes ctrl-eq-diagnose.txt there)
    Dl_info info{};
    if (dladdr(reinterpret_cast<void*>(&eq_create), &info) && info.dli_fname) {
        std::string p = info.dli_fname;
        const size_t s = p.find_last_of('/');
        if (s != std::string::npos && s > 0) return p.substr(0, s);
    }
    if (const char* env = std::getenv("MPC_PLUGIN_FOLDER")) return env;
    return std::string();
}

BandSettings toSettings(const eq_band_t& b) {
    BandSettings s;
    s.on = b.on != 0;
    s.shape = (b.shape >= 0 && b.shape < kNumShapes) ? b.shape : S_Bell;
    s.place = (b.place >= 0 && b.place < kNumPlacements) ? b.place : PL_Stereo;
    s.freq = b.freq; s.gain = b.gain; s.q = b.q;
    s.slopeIndex = (b.slope >= 0 && b.slope < kNumSlopes) ? b.slope : 1;
    s.thresh = b.thresh; s.range = b.range; s.attackMs = b.attack_ms; s.releaseMs = b.release_ms;
    s.duck = b.duck != 0;
    s.bus = (b.bus >= 0 && b.bus < DUCK_BUS_COUNT) ? b.bus : 0;
    return s;
}
}  // namespace

struct eq_t final : public OverlayClient {
    EqEngine engine;
    GraphRenderer renderer;
    Overlay* overlay = nullptr;
    int id = -1;
    std::atomic<bool> live{false};
    std::atomic<uint32_t> version{1};

    // what the picture shows: written by the engine side (try_lock: the audio thread never waits), copied by the render thread
    std::mutex viewMu;
    GraphModel view;          // guarded by viewMu
    GraphModel pending;       // the engine side's own copy
    bool dirty = false;       // pending not yet in view

    // the Duck link (audio thread only)
    uint32_t lastSeq[DUCK_BUS_COUNT][DUCK_BUS_SLOTS] = {};
    std::atomic<int> selfBus{-1};                        // (1.1.5) eq_self_bus()
    float busL[DUCK_BUS_COUNT][CTRL_BLOCK], busR[DUCK_BUS_COUNT][CTRL_BLOCK];

    eq_t() {
        engine.setSampleRate(kFs);
        renderer.init(theme::kGraphW, theme::kGraphH);
        pending.fs = view.fs = kFs;
        duck_bus_attach();
        overlay = &Overlay::acquire();
        overlay->setFolder(pluginFolder());
        id = overlay->attach(this);
    }
    ~eq_t() override {
        if (overlay) {
            overlay->detach(id);
            Overlay::release();
        }
    }
    // hand the engine side's view to the picture (never waiting); a missed hand-over is retried next block
    void publish() {
        if (!dirty) return;
        if (viewMu.try_lock()) {
            view = pending;
            viewMu.unlock();
            dirty = false;
            version.fetch_add(1, std::memory_order_relaxed);
            if (overlay) overlay->requestRedraw();
        }
    }

    // ---- OverlayClient (the overlay's threads)
    void renderPicture(Canvas& c, float dt) override {
        GraphModel m;
        {
            std::lock_guard<std::mutex> g(viewMu);
            m = view;
        }
        for (int i = 0; i < kNumBands; ++i) m.dynDb[i] = engine.dynGainDb[i].load(std::memory_order_relaxed);
        renderer.render(m, &engine.tapIn, &engine.tapOut, dt, c);
    }
    bool animating() override { return true; }          // the analyser moves all the time
    uint32_t graphVersion() override { return version.load(std::memory_order_relaxed); }
    void liveChanged(bool on) override { live.store(on); }
};

extern "C" {

eq_t* eq_create(void) { return new (std::nothrow) eq_t(); }

void eq_destroy(eq_t* e) { delete e; }

int eq_instance(const eq_t* e) { return e ? e->id : -1; }

int eq_live(const eq_t* e) { return e && e->live.load() ? 1 : 0; }

int eq_link(void) { return duck_bus_shared(); }

void eq_set_band(eq_t* e, int i, const eq_band_t* b) {
    if (!e || !b || i < 0 || i >= kNumBands) return;
    const BandSettings s = toSettings(*b);
    e->engine.setBand(i, s);
    e->pending.bands[i] = s;
    e->dirty = true;
    e->publish();
}

void eq_view(eq_t* e, int selected, int audition, int skin, float tilt) {
    if (!e) return;
    if (selected < 0 || selected >= kNumBands) selected = 0;
    e->engine.setAudition(audition ? selected : -1);
    GraphModel& m = e->pending;
    if (m.selected != selected || m.audition != (audition != 0) || m.skin != skin || m.tiltDbOct != tilt) {
        m.selected = selected;
        m.audition = audition != 0;
        m.skin = skin;
        m.tiltDbOct = tilt;
        e->dirty = true;
    }
    if (e->overlay) e->overlay->setSkin(skin);
    e->publish();
}

float eq_dyn_db(const eq_t* e, int i) {
    return (e && i >= 0 && i < kNumBands) ? e->engine.dynGainDb[i].load(std::memory_order_relaxed) : 0.f;
}

void eq_process(eq_t* e, float* l, float* r, int frames) {
    if (!e || frames <= 0) return;
    e->publish();
    if (frames > CTRL_BLOCK) frames = CTRL_BLOCK;
    // DUCK: each bus a band listens to, read once (a band whose RANGE is 0 rests its detector: no read for it)
    const float* scL[kNumBands] = {};
    const float* scR[kNumBands] = {};
    bool want[DUCK_BUS_COUNT] = {}, any = false;
    for (int i = 0; i < kNumBands; ++i) {
        const BandSettings& b = e->engine.band(i);
        if (b.on && b.duck && shapeCanBeDynamic(b.shape) && std::abs(b.range) >= 0.01f) { want[b.bus] = true; any = true; }
    }
    if (any) {
        const uint32_t period = uint32_t(frames * 1000000.0 / kFs + 0.5), now = duck_bus_now_us();
        const uint32_t cycle = duck_bus_cycle(now, period);
        uint32_t spent = 0;
        for (int k = 0; k < DUCK_BUS_COUNT; ++k) {
            if (!want[k]) continue;
            const uint32_t t0 = duck_bus_now_us();
            const uint32_t wait = k == e->selfBus.load(std::memory_order_relaxed) ? 0 : spent < kWaitUs ? kWaitUs - spent : 0;
            duck_bus_read(k, e->lastSeq[k], e->busL[k], e->busR[k], frames, cycle, t0, period, wait);
            spent += duck_bus_now_us() - t0;
        }
        for (int i = 0; i < kNumBands; ++i) {
            const BandSettings& b = e->engine.band(i);
            if (b.on && b.duck && want[b.bus]) { scL[i] = e->busL[b.bus]; scR[i] = e->busR[b.bus]; }
        }
    }
    e->engine.process(l, r, frames, scL, scR);
}

void eq_self_bus(eq_t* e, int bus) {
    if (e) e->selfBus.store(bus, std::memory_order_relaxed);
}

}  // extern "C"
