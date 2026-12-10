#include "overlay.h"
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#include "theme.h"

namespace cteq {

using namespace theme;

namespace {
double monoNow() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return double(ts.tv_sec) + 1e-9 * double(ts.tv_nsec);
}
double threadCpuNow() {
    timespec ts;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return double(ts.tv_sec) + 1e-9 * double(ts.tv_nsec);
}
void sleepUs(int us) {
    timespec ts{us / 1000000, long(us % 1000000) * 1000};
    nanosleep(&ts, nullptr);
}
// time since the most recent refresh (fmod would pull in a glibc 2.38 symbol)
inline double phaseOf(double t, double ref, double period) {
    const double d = std::max(0.0, t - ref);
    return d - period * std::floor(d / period);
}
inline bool near(uint32_t a, uint32_t b, int tol) {
    const int dr = int((a >> 16) & 0xff) - int((b >> 16) & 0xff);
    const int dg = int((a >> 8) & 0xff) - int((b >> 8) & 0xff);
    const int db = int(a & 0xff) - int(b & 0xff);
    return dr <= tol && dr >= -tol && dg <= tol && dg >= -tol && db <= tol && db >= -tol;
}
void setThreadNice(int nice) {
#if defined(__linux__)
    setpriority(PRIO_PROCESS, pid_t(syscall(SYS_gettid)), nice);
#else
    (void)nice;
#endif
}
constexpr int kProbeCols = 32, kProbeRows = 10, kProbes = kProbeCols * kProbeRows;
constexpr int kMaxBadProbes = 12;  // a few probes may sit under still-picture points
// (1.1.2) how far a pixel may be from the skin's still colours and still count as the graph's: 2, not 10. The page picture paints the
// area in exactly those colours, and the open menus' lists (ASHEVILLE, MANAGER, OGRE) are dark colours only 3 to 9 away from them: at 10
// an open list passed for the graph, which painted over it (1.1.1 on the user's MPC). tools/gen_eq_art.py keeps every list's colours at
// least 5 away.
constexpr int kProbeTolerance = 2;
inline void probePoint(int k, int& x, int& y) {
    const int i = k % kProbeCols, j = k / kProbeCols;
    x = 18 + i * (kGraphW - 36) / (kProbeCols - 1);
    y = 14 + j * (kGraphH - 28) / (kProbeRows - 1);
}
}  // namespace

std::mutex Overlay::globalMu_;
Overlay* Overlay::instance_ = nullptr;
int Overlay::refs_ = 0;
std::function<ScreenDevice*()> Overlay::factory_;

// ---------------------------------------------------------------- lifetime

Overlay& Overlay::acquire() {
    std::lock_guard<std::mutex> g(globalMu_);
    if (!instance_) {
        instance_ = new Overlay();
        instance_->start();
    }
    ++refs_;
    return *instance_;
}

void Overlay::release() {
    Overlay* dead = nullptr;
    {
        std::lock_guard<std::mutex> g(globalMu_);
        if (refs_ > 0 && --refs_ == 0) { dead = instance_; instance_ = nullptr; }
    }
    if (dead) { dead->stop(); delete dead; }
}

void Overlay::setDeviceFactory(std::function<ScreenDevice*()> f) {
    std::lock_guard<std::mutex> g(globalMu_);
    factory_ = std::move(f);
}

Overlay::Overlay() {
    back_.reset(new Canvas(kGraphW, kGraphH));
    ready_.reset(new Canvas(kGraphW, kGraphH));
    front_.reset(new Canvas(kGraphW, kGraphH));
}

Overlay::~Overlay() = default;

void Overlay::start() {
    ScreenDevice* d = nullptr;
    if (factory_) d = factory_();
    else {
#if defined(__aarch64__) || defined(__arm__)
        const bool allowed = std::getenv("CTEQ_NO_OVERLAY") == nullptr;
#else
        const bool allowed = std::getenv("CTEQ_FORCE_OVERLAY") != nullptr;  // desktop test builds: off by default
#endif
        if (allowed) d = createDrmDevice();
    }
    dev_.reset(d);
    log("CTRL EQ live picture: %s", dev_ ? dev_->name() : "disabled");
    quit_ = false;
    outThread_ = std::thread([this] { outputLoop(); });
    renderThread_ = std::thread([this] { renderLoop(); });
}

void Overlay::stop() {
    quit_ = true;
    renderCv_.notify_all();
    if (outThread_.joinable()) outThread_.join();
    if (renderThread_.joinable()) renderThread_.join();
    flushDiagnostics(true);
}

int Overlay::attach(OverlayClient* c) {
    std::lock_guard<std::mutex> g(regMu_);
    for (int i = 0; i < 64; ++i)
        if (!clients_[i]) { clients_[i] = c; live_[i] = false; return i; }
    return -1;
}

void Overlay::detach(int id) {
    if (id < 0 || id >= 64) return;
    std::lock_guard<std::mutex> g(regMu_);
    clients_[id] = nullptr;
    live_[id] = false;
    if (visibleInstance_.load() == id) visibleInstance_ = -1;
}

bool Overlay::isLive(int id) const {
    if (id < 0 || id >= 64) return false;
    std::lock_guard<std::mutex> g(regMu_);
    return live_[id];
}

void Overlay::setLive(int id, bool live) {
    if (id < 0 || id >= 64) return;
    std::lock_guard<std::mutex> g(regMu_);
    if (live_[id] == live) return;
    live_[id] = live;
    if (clients_[id]) clients_[id]->liveChanged(live);
}

void Overlay::setFolder(const std::string& folder) {
    {
        std::lock_guard<std::mutex> g(logMu_);
        if (folder_ == folder) return;
        folder_ = folder;
    }
}

// ---------------------------------------------------------------- geometry

void Overlay::mapToFb(const FrameBuffer& fb, int turn, int lx, int ly, int& fx, int& fy) {
    switch (turn & 3) {
        case 0: fx = lx; fy = ly; break;
        case 1: fx = fb.width - 1 - ly; fy = lx; break;
        case 2: fx = fb.width - 1 - lx; fy = fb.height - 1 - ly; break;
        default: fx = ly; fy = fb.height - 1 - lx; break;
    }
}

void Overlay::mapFromFb(const FrameBuffer& fb, int turn, int fx, int fy, int& lx, int& ly) {
    switch (turn & 3) {
        case 0: lx = fx; ly = fy; break;
        case 1: lx = fy; ly = fb.width - 1 - fx; break;
        case 2: lx = fb.width - 1 - fx; ly = fb.height - 1 - fy; break;
        default: lx = fb.height - 1 - fy; ly = fx; break;
    }
}

static inline bool logicalPixel(const FrameBuffer& fb, int turn, int lx, int ly, uint32_t& v) {
    int fx, fy;
    Overlay::mapToFb(fb, turn, lx, ly, fx, fy);
    if (unsigned(fx) >= unsigned(fb.width) || unsigned(fy) >= unsigned(fb.height)) return false;
    v = fb.get(fx, fy) & 0xffffff;
    return true;
}

bool Overlay::decodeTag(const FrameBuffer& fb, int turn, int tx, int ty, bool reversed, int& id) {
    auto cell = [&](int k, uint32_t& v) { return logicalPixel(fb, turn, tx + k * kTagCell + kTagCell / 2, ty + 1, v); };
    uint32_t v;
    for (int k = 0; k < 4; ++k) {
        const uint32_t want = kTagSwatch[reversed ? 3 - k : k];
        if (!cell(k, v) || !near(v, want, kTagTolerance)) return false;
    }
    int bits = 0, ones = 0;
    for (int k = 0; k < 7; ++k) {
        if (!cell(4 + k, v)) return false;
        const bool one = near(v, kTagBit1, kTagTolerance * 3);
        const bool zero = near(v, kTagBit0, kTagTolerance * 3);
        if (one == zero) return false;
        if (k < 6) bits = (bits << 1) | (one ? 1 : 0);
        ones += one;
    }
    if (ones & 1) return false;  // even parity over 6 bits + parity cell
    if (!cell(11, v) || !near(v, kTagSwatch[reversed ? 3 : 0], kTagTolerance)) return false;
    id = bits;
    return true;
}

bool Overlay::findPage(const FrameBuffer& fb, PageLocation& out) {
    const uint32_t s0 = kTagSwatch[0];
    for (int fy = 0; fy < fb.height; fy += 2) {
        const uint32_t* row = fb.px + size_t(fy) * fb.stride;
        for (int fx = 0; fx < fb.width; ++fx) {
            if (!near(row[fx] & 0xffffff, s0, kTagTolerance)) continue;
            for (int turn = 0; turn < 4; ++turn) {
                int lx, ly;
                mapFromFb(fb, turn, fx, fy, lx, ly);
                uint32_t v;
                for (int k = 0; k < kTagCell && logicalPixel(fb, turn, lx - 1, ly, v) && near(v, s0, kTagTolerance); ++k) --lx;
                for (int k = 0; k < kTagH && logicalPixel(fb, turn, lx, ly - 1, v) && near(v, s0, kTagTolerance); ++k) --ly;
                int id;
                if (!decodeTag(fb, turn, lx, ly, false, id)) continue;
                const int gx = lx - kTagAX, gy = ly - kTagAY;
                const int lw = (turn & 1) ? fb.height : fb.width, lh = (turn & 1) ? fb.width : fb.height;
                if (gx < 0 || gy < 0 || gx + kGraphW > lw || gy + kGraphH > lh) continue;
                int idB;
                if (!decodeTag(fb, turn, gx + kTagBX, gy + kTagBY, true, idB) || idB != id) continue;
                out.valid = true; out.turn = turn; out.gx = gx; out.gy = gy; out.instance = id;
                return true;
            }
        }
    }
    return false;
}

// ---------------------------------------------------------------- probing + copying

Overlay::ProbeRecord& Overlay::recordFor(uint32_t fbId) {
    for (auto& r : records_) if (r.fbId == fbId) return r;
    ProbeRecord& r = records_[nextRecord_++ % 6];
    r.fbId = fbId;
    r.seq = 0;
    std::memset(r.v, 0xff, sizeof r.v);
    return r;
}

int Overlay::probe(const FrameBuffer& fb, const PageLocation& p, const Canvas& pic, ProbeRecord* rec, uint32_t* firstBad) {
    uint32_t palette[kProbeColours];
    probePalette(skin_.load(std::memory_order_relaxed), palette);
    const uint32_t menu = menuColour(skin_.load(std::memory_order_relaxed));
    int bad = 0;
    for (int k = 0; k < kProbes; ++k) {
        int x, y;
        probePoint(k, x, y);
        uint32_t v;
        if (!logicalPixel(fb, p.turn, p.gx + x, p.gy + y, v)) { ++bad; continue; }
        // (1.1.4) a menu list's plate is never the graph, even where the picture's faint fills happen to blend to that very colour
        // (ASHEVILLE's spectrum fill near the bottom: 1.1.3 on the user's MPC painted over the open lists); unmarkPicture() keeps the
        // picture off it at the probe points
        if (near(v, menu, 1)) { if (!bad && firstBad) *firstBad = v; ++bad; continue; }
        if (v == (pic.at(x, y) & 0xffffff)) continue;
        if (rec && v == rec->v[k]) continue;
        bool ok = false;
        for (uint32_t c : palette) if (near(v, c, kProbeTolerance)) { ok = true; break; }
        if (ok) continue;
        if (!bad && firstBad) *firstBad = v;
        ++bad;
    }
    return bad;
}

bool Overlay::picturePresent(const FrameBuffer& fb, const PageLocation& p, const Canvas& pic) {
    for (int k = 3; k < kProbes; k += 21) {
        int x, y;
        probePoint(k, x, y);
        uint32_t v;
        if (!logicalPixel(fb, p.turn, p.gx + x, p.gy + y, v) || v != (pic.at(x, y) & 0xffffff)) return false;
    }
    return true;
}

void Overlay::copyPicture(FrameBuffer& fb, const PageLocation& p, const Canvas& pic, ProbeRecord& rec) {
    const int W = kGraphW, H = kGraphH;
    const bool side = p.turn & 1;
    const int rows = side ? W : H, cols = side ? H : W;  // graph size in buffer order
    // picture index of buffer-order element (r, c) = base + r * ar + c * ac
    ptrdiff_t base = 0, ar = W, ac = 1;
    int lx = p.gx, ly = p.gy;  // logical point that lands on the graph's top-left buffer corner
    switch (p.turn & 3) {
        case 1: base = ptrdiff_t(H - 1) * W; ar = 1; ac = -W; ly += H - 1; break;
        case 2: base = ptrdiff_t(H - 1) * W + (W - 1); ar = -W; ac = -1; lx += W - 1; ly += H - 1; break;
        case 3: base = W - 1; ar = -1; ac = W; lx += W - 1; break;
        default: break;
    }
    int fx, fy;
    mapToFb(fb, p.turn, lx, ly, fx, fy);
    uint32_t* dst = fb.px + ptrdiff_t(fy) * fb.stride + fx;
    const uint32_t* src = pic.data() + base;
    // Top rows first, like the scan-out: the copy outruns the beam, so nothing is shown half-written.
    if (!side) {
        for (int r = 0; r < rows; ++r) {
            uint32_t* d = dst + ptrdiff_t(r) * fb.stride;
            const uint32_t* q = src + ptrdiff_t(r) * ar;
            if (ac == 1) std::memcpy(d, q, sizeof(uint32_t) * cols);
            else for (int c = 0; c < cols; ++c) d[c] = q[-c];
        }
    } else {
        // Turned screen: picture columns become buffer rows. Each buffer row is written in one
        // sequential run; rows go in bands of 16, whose picture reads (16 neighbouring pixels of
        // every picture row) stay in cache.
        constexpr int TR = 16;
        for (int r0 = 0; r0 < rows; r0 += TR) {
            const int r1 = std::min(r0 + TR, rows);
            for (int r = r0; r < r1; ++r) {
                uint32_t* d = dst + ptrdiff_t(r) * fb.stride;
                const uint32_t* q = src + ptrdiff_t(r) * ar;
                for (int c = 0; c < cols; ++c) d[c] = q[c * ac];
            }
        }
    }
    for (int k = 0; k < kProbes; ++k) {
        int x, y;
        probePoint(k, x, y);
        rec.v[k] = pic.at(x, y) & 0xffffff;
    }
}

// ---------------------------------------------------------------- threads

void Overlay::outputLoop() {
    auto logfn = [this](const char* s) { log("%s", s); };
    bool devOk = false, announced = false, blocked = false, raised = false;
    int openFails = 0;
    double lastOpenTry = -100, lastScan = -100, lastPaint = 0, lastFlip = 0, lastPresentCheck = 0, blockedSince = 0;
    uint32_t lastFb = 0;
    int lastFoundInstance = -2, lastFoundTurn = -1, lastFoundX = -1, lastFoundY = -1;
    // Refresh timing. The shown buffer is polled all the time (every 200 us near the expected flip,
    // 600 us otherwise), and a flip is answered at once. The copy runs top row first and is much
    // faster than the scan-out, so nothing is shown half-written. Pictures without a flip go out
    // just after a vblank when the display reports vblank times; otherwise only with flips (or when
    // the MPC has not flipped for a while).
    double vblankEst = -1;   // time of some recent refresh (-1 = unknown)
    bool vblankFromDevice = false, vblankLogged = false;
    double lastPoll = 0;
    setThreadNice(10);
    while (!quit_) {
        const double now = monoNow();
        flushDiagnostics(false);
        if (!dev_) { sleepUs(200000); continue; }
        if (!devOk) {
            if (now - lastOpenTry > (openFails < 3 ? 2.0 : 15.0)) {
                lastOpenTry = now;
                devOk = dev_->open(logfn);
                if (!devOk) ++openFails;
                if (devOk || !announced) {
                    log(devOk ? "display: reachable, live graph available" : "display: not reachable, still picture only");
                    announced = true;
                }
            }
            if (!devOk) { sleepUs(100000); continue; }
        }
        const double period = dev_->refreshPeriod();
        {
            double lv;
            if (dev_->lastVblank(lv) && std::fabs(lv - now) < 1.0) { vblankEst = lv; vblankFromDevice = true; }
            if (!vblankLogged && page_.valid) {
                log(vblankFromDevice ? "timing: vblank times from the display" : "timing: no vblank times, estimated from flips");
                vblankLogged = true;
                stats_.vblankDevice = vblankFromDevice;
            }
        }
        // time since the last refresh (large = unknown)
        const double sinceV = vblankEst < 0 ? 1.0 : phaseOf(now, vblankEst, period);
        const bool fresh = vblankFromDevice && sinceV < 0.0015;  // the scan-out is still near the top
        const uint32_t fbId = dev_->currentBuffer();
        // The query can wait while a flip is pending, so time flips from when it answered.
        const double seen = monoNow();
        const double pollGap = lastPoll > 0 ? seen - lastPoll : 0;
        lastPoll = seen;
        if (!fbId) {
            log("display: no buffer shown (graphics mode changed), reopening");
            dev_->close();
            devOk = false;
            page_.valid = false;
            continue;
        }
        const bool flip = fbId != lastFb;
        if (flip) {
            if (lastFb && page_.valid) {
                ++stats_.flips;
                if (lastFlip > 0) stats_.longestGap = std::max(stats_.longestGap, (now - lastFlip) * 1000.0);
            }
            lastFb = fbId;
            lastFlip = seen;
            if (page_.valid) {
                if (vblankFromDevice) {
                    const double ph = phaseOf(seen, vblankEst, period);
                    const int bin = int(ph * 1000.0);
                    ++stats_.phaseHist[bin >= 0 && bin < 17 ? bin : 17];
                    if (ph > period - 0.0015) ++stats_.early;  // seen just before its refresh
                }
                const double g = std::min(pollGap, 0.1) * 1000.0;
                stats_.flipGapMs += (g - stats_.flipGapMs) * 0.05;
                stats_.flipGapMax = std::max(stats_.flipGapMax, g);
            }
            if (!vblankFromDevice) vblankEst = seen - 0.0002;  // flips happen at refreshes
        }
        FrameBuffer* fb = dev_->map(fbId, logfn);
        if (!fb) { sleepUs(100000); continue; }

        // ---- where is the page?
        bool pageOk = false;
        if (page_.valid) {
            int id;
            pageOk = decodeTag(*fb, page_.turn, page_.gx + kTagAX, page_.gy + kTagAY, false, id) && id == page_.instance;
            if (!pageOk) {
                page_.valid = false;
                ++stats_.pageLost;
                visibleInstance_ = -1;
            }
        }
        if (!pageOk && now - lastScan > 0.25) {
            lastScan = now;
            PageLocation p;
            if (findPage(*fb, p)) {
                bool known;
                {
                    std::lock_guard<std::mutex> g(regMu_);
                    known = clients_[p.instance] != nullptr;
                }
                if (known) {
                    page_ = p;
                    pageOk = true;
                    if (p.instance != lastFoundInstance || p.turn != lastFoundTurn || p.gx != lastFoundX || p.gy != lastFoundY)
                        log("page found: buffer %dx%d turn %d graph at %d,%d instance %d", fb->width, fb->height, p.turn * 90, p.gx, p.gy, p.instance);
                    lastFoundInstance = p.instance; lastFoundTurn = p.turn; lastFoundX = p.gx; lastFoundY = p.gy;
                    visibleInstance_ = p.instance;
                    requestRedraw();
                }
            }
        }
        if (!pageOk) {
            if (raised) { setThreadNice(10); raised = false; }
            // page gone: the live flag of every instance falls back to the still picture
            if (now - lastPaint > 1.0) for (int i = 0; i < 64; ++i) setLive(i, false);
            sleepUs(40000);
            continue;
        }
        if (!raised) {
            raised = true;
            setThreadNice(-8);
        }


        // ---- newest picture
        {
            std::lock_guard<std::mutex> g(picMu_);
            if (readySeq_ != frontSeq_) { std::swap(ready_, front_); frontSeq_ = readySeq_; }
        }
        if (!frontSeq_ || !paintEnabled_.load()) {
            if (!paintEnabled_.load()) setLive(page_.instance, false);
            sleepUs(2000);
            continue;
        }
        ProbeRecord& rec = recordFor(fbId);
        // New pictures go out right after a vblank (writes then stay ahead of the scan-out). Without
        // vblank waits they only go out with a flip, or when the MPC has not flipped for a while.
        bool need = flip || (rec.seq != frontSeq_ && (fresh || (!vblankFromDevice && now - lastFlip > 0.04)));
        if (!need && (fresh || (!vblankFromDevice && now - lastFlip > 0.04)) && now - lastPresentCheck > 0.05) {
            lastPresentCheck = now;
            need = !picturePresent(*fb, page_, *front_);
        }
        if (need) {
            uint32_t firstBad = 0;
            const double tp = monoNow(), cp = threadCpuNow();
            const int bad = probe(*fb, page_, *front_, &rec, &firstBad);
            const double probeMs = (monoNow() - tp) * 1000.0;
            if (bad > kMaxBadProbes) {
                ++stats_.notFree;
                if (!blocked) {
                    log("instance %d: graph area not free (%d of %d probes, e.g. %06x): live graph paused", page_.instance, bad, kProbes, firstBad);
                    blocked = true;
                    blockedSince = now;
                }
                if (now - blockedSince > 0.5) setLive(page_.instance, false);
            } else {
                if (blocked) { log("instance %d: graph area free again", page_.instance); blocked = false; }
                const double t0 = monoNow();
                copyPicture(*fb, page_, *front_, rec);
                const double t1 = monoNow();
                if (vblankFromDevice && !flip && sinceV > 0.004) ++stats_.late;
                if (flip) {
                    const double cm = (t1 - t0) * 1000.0, wall = t1 - tp, cpu = threadCpuNow() - cp;
                    stats_.probeMs += (probeMs - stats_.probeMs) * 0.05;
                    stats_.probeMax = std::max(stats_.probeMax, probeMs);
                    stats_.flipCopyMs += (cm - stats_.flipCopyMs) * 0.05;
                    stats_.flipCopyMax = std::max(stats_.flipCopyMax, cm);
                    if (wall > 0) stats_.cpuShare += (std::min(1.0, cpu / wall) - stats_.cpuShare) * 0.05;
                }
                rec.seq = frontSeq_;
                ++stats_.copies;
                stats_.copyMs += ((t1 - t0) * 1000.0 - stats_.copyMs) * 0.05;
                if (flip) {
                    ++stats_.frames;
                    const double ans = (t1 - seen) * 1000.0;  // from the moment the flip was seen
                    stats_.answerMs += (ans - stats_.answerMs) * 0.05;
                    stats_.answerMax = std::max(stats_.answerMax, ans);
                }
                lastPaint = now;
                setLive(page_.instance, true);
            }
        }
        // keep looking: closely around the expected flip, a little less often in between
        const double since = vblankEst < 0 ? 0.0 : phaseOf(monoNow(), vblankEst, period);
        sleepUs(since < 0.001 || since > period - 0.0015 ? 200 : 600);
    }
    if (dev_) dev_->close();
}

void Overlay::renderLoop() {
    setThreadNice(5);
    uint32_t lastVersion = 0, lastRedraw = 0;
    int lastId = -1;
    double lastT = monoNow();
    while (!quit_) {
        {
            std::unique_lock<std::mutex> lk(renderMu_);
            renderCv_.wait_for(lk, std::chrono::milliseconds(visibleInstance_.load() >= 0 ? 33 : 100));
        }
        if (quit_) break;
        const int id = visibleInstance_.load();
        if (id < 0) continue;
        const double now = monoNow();
        if (now - lastT < 0.030 && redraw_.load() == lastRedraw) continue;  // cap at ~30 fps
        bool rendered = false;
        {
            std::lock_guard<std::mutex> g(regMu_);
            OverlayClient* c = clients_[id];
            if (!c) continue;
            const uint32_t ver = c->graphVersion(), rd = redraw_.load();
            if (c->animating() || ver != lastVersion || rd != lastRedraw || id != lastId) {
                const double t0 = monoNow(), c0 = threadCpuNow();
                c->renderPicture(*back_, float(std::min(0.1, now - lastT)));
                stats_.renderMs += ((monoNow() - t0) * 1000.0 - stats_.renderMs) * 0.05;
                stats_.renderCpuMs += ((threadCpuNow() - c0) * 1000.0 - stats_.renderCpuMs) * 0.05;
                ++stats_.renders;
                lastVersion = ver; lastRedraw = rd; lastId = id; lastT = now;
                rendered = true;
            }
        }
        if (rendered) {
            unmarkPicture(*back_);
            std::lock_guard<std::mutex> g(picMu_);
            std::swap(back_, ready_);
            ++readySeq_;
            if (!readySeq_) readySeq_ = 1;
        }
    }
}

// (1.1.4) the picture never holds the skin's menu-list colour at a probe point (the probe takes that colour for an open list): such a
// pixel moves 3 steps in blue, which nobody can see
void Overlay::unmarkPicture(Canvas& pic) {
    const uint32_t menu = menuColour(skin_.load(std::memory_order_relaxed));
    uint32_t* px = pic.data();
    for (int k = 0; k < kProbes; ++k) {
        int x, y;
        probePoint(k, x, y);
        uint32_t& v = px[size_t(y) * size_t(pic.width()) + size_t(x)];
        if (near(v & 0xffffff, menu, 2)) {
            const uint32_t b = v & 0xff;
            v = (v & 0xffffff00u) | (b >= 0x80 ? b - 4 : b + 4);
        }
    }
}

// ---------------------------------------------------------------- diagnostics

void Overlay::log(const char* fmt, ...) {
    char msg[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    static const double t0 = monoNow();
    char line[440];
    snprintf(line, sizeof line, "[%8.3f] %s", monoNow() - t0, msg);
    std::lock_guard<std::mutex> g(logMu_);
    if (logLines_.size() < 400) logLines_.push_back(line);
    else if (logLines_.size() == 400) logLines_.push_back("... (log full)");
    logDirty_ = true;
    if (std::getenv("CTEQ_LOG_STDERR")) fprintf(stderr, "ctrl-eq: %s\n", msg);
}

void Overlay::statsLine(char* buf, size_t n) const {
    snprintf(buf, n, "flips %u (seen early %u) frames %u copies %u late %u | copy %.2f ms render %.2f ms flip answered in %.2f ms (longest %.2f)",
             stats_.flips, stats_.early, stats_.frames, stats_.copies, stats_.late, stats_.copyMs, stats_.renderMs, stats_.answerMs, stats_.answerMax);
}

void Overlay::flushDiagnostics(bool force) {
    const double now = monoNow();
    std::lock_guard<std::mutex> g(logMu_);
    if (folder_.empty()) return;
    if (!force && (now - lastFlush_ < 5.0)) return;
    if (!force && !logDirty_ && stats_.copies == 0) return;
    lastFlush_ = now;
    logDirty_ = false;
    const std::string path = folder_ + "/ctrl-eq-diagnose.txt";
    FILE* f = fopen(path.c_str(), "w");
    if (!f) return;
    fprintf(f, "CTRL EQ diagnostics (send this file with any report)\n\n");
    fprintf(f, "flips %u (seen just before their refresh %u)  frames %u  copies %u  not-free %u  page-lost %u  renders %u\n", stats_.flips, stats_.early, stats_.frames,
            stats_.copies, stats_.notFree, stats_.pageLost, stats_.renders);
    fprintf(f, "copy %.2f ms  render %.2f ms (CPU %.2f ms)  flip answered in %.2f ms (longest %.2f)  late copies %u  longest flip gap %.1f ms\n",
            stats_.copyMs, stats_.renderMs, stats_.renderCpuMs, stats_.answerMs, stats_.answerMax, stats_.late, stats_.longestGap);
    fprintf(f, "per flip: seen %.2f ms after the previous look (longest %.2f)  probe %.2f ms (longest %.2f)  copy %.2f ms (longest %.2f)  CPU share %.0f%%\n",
            stats_.flipGapMs, stats_.flipGapMax, stats_.probeMs, stats_.probeMax, stats_.flipCopyMs, stats_.flipCopyMax, stats_.cpuShare * 100.0);
    if (stats_.vblankDevice) {
        fprintf(f, "flips seen, by ms after the display's vblank:");
        for (int i = 0; i < 18; ++i) fprintf(f, " %s%u", i == 17 ? ">16:" : "", stats_.phaseHist[i]);
        fprintf(f, "\n");
    }
    fprintf(f, "\n");
    for (auto& l : logLines_) fprintf(f, "%s\n", l.c_str());
    fclose(f);
}

}  // namespace cteq
