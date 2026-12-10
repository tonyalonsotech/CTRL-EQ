// CTRL EQ live-picture overlay (the screen technique from CTRL EQ, with a generic client).
//
// One process-wide Overlay serves every plugin instance. Two threads:
//   * output thread: watches which buffer the display shows (page flips), finds the plugin page
//     on screen by its marker strips (also giving rotation and instance number), checks the graph
//     area is not covered (probe grid), and copies the latest picture into the shown buffer right
//     after each flip;
//   * render thread: draws the picture of the instance whose page is visible, up to 30 fps.
// Neither thread ever blocks the audio thread: they only read atomics / lock-free rings.
#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "canvas.h"
#include "screen.h"

namespace cteq {

class OverlayClient {
public:
    virtual ~OverlayClient() = default;
    // Draw the whole live picture (theme::kGraphW x kGraphH) into c. dt = seconds since the
    // previous call. Called on the overlay's render thread, only while this instance's page shows.
    virtual void renderPicture(Canvas& c, float dt) = 0;
    // true while the picture moves on its own (redraw every frame); false = redraw on version change.
    virtual bool animating() = 0;
    // Changes whenever something affecting the picture changes (parameters).
    virtual uint32_t graphVersion() = 0;
    // Overlay -> instance: live painting on/off for this instance (called from overlay threads;
    // the instance forwards it to the host from its UI thread).
    virtual void liveChanged(bool live) = 0;
};

struct PageLocation {
    bool valid = false;
    int turn = 0;        // 0..3 quarter turns between the UI and the scan-out buffer
    int gx = 0, gy = 0;  // graph origin in UI (logical) coordinates
    int instance = -1;
};

class Overlay {
public:
    static Overlay& acquire();   // first call starts the threads
    static void release();       // last call stops them
    // Testing: replace the device factory (must be called before the first acquire()).
    static void setDeviceFactory(std::function<ScreenDevice*()> f);

    int attach(OverlayClient* c);  // returns instance number 0..63 (-1 if full)
    void detach(int id);
    void requestRedraw() { redraw_.fetch_add(1, std::memory_order_relaxed); renderCv_.notify_one(); }
    bool isLive(int id) const;
    void setFolder(const std::string& folder);
    // the skin on show (theme.h kSkin order): the probe accepts that skin's still-picture colours. One for the process: MPC shows
    // every instance of a plugin in the skin its Plugin Skins/ui.txt names.
    void setSkin(int s) { skin_.store(s, std::memory_order_relaxed); }
    const PageLocation& lastPage() const { return page_; }
    uint32_t lateCopies() const { return stats_.late; }
    void statsLine(char* buf, size_t n) const;

    // ---- exposed for tests
    static bool decodeTag(const FrameBuffer& fb, int turn, int tx, int ty, bool reversed, int& id);
    static bool findPage(const FrameBuffer& fb, PageLocation& out);
    static void mapToFb(const FrameBuffer& fb, int turn, int lx, int ly, int& fx, int& fy);
    static void mapFromFb(const FrameBuffer& fb, int turn, int fx, int fy, int& lx, int& ly);

private:
    Overlay();
    ~Overlay();
    void start();
    void stop();
    void outputLoop();
    void renderLoop();
    void log(const char* fmt, ...);
    void flushDiagnostics(bool force);
    void setLive(int id, bool live);

    struct ProbeRecord { uint32_t fbId = 0; uint32_t seq = 0; uint32_t v[320]; };
    int probe(const FrameBuffer& fb, const PageLocation& p, const Canvas& pic, ProbeRecord* rec, uint32_t* firstBad);
    void copyPicture(FrameBuffer& fb, const PageLocation& p, const Canvas& pic, ProbeRecord& rec);
    bool picturePresent(const FrameBuffer& fb, const PageLocation& p, const Canvas& pic);
    void unmarkPicture(Canvas& pic);
    ProbeRecord& recordFor(uint32_t fbId);

    static std::mutex globalMu_;
    static Overlay* instance_;
    static int refs_;
    static std::function<ScreenDevice*()> factory_;

    std::unique_ptr<ScreenDevice> dev_;
    std::thread outThread_, renderThread_;
    std::atomic<bool> quit_{false};

    mutable std::mutex regMu_;
    OverlayClient* clients_[64] = {};
    bool live_[64] = {};

    // pictures: render thread fills back_, swaps into ready_; output thread takes ready_ -> front_
    std::mutex picMu_;
    std::unique_ptr<Canvas> back_, ready_, front_;
    uint32_t readySeq_ = 0, frontSeq_ = 0;
    std::atomic<int> visibleInstance_{-1};
    std::atomic<bool> paintEnabled_{true};
    std::atomic<uint32_t> redraw_{0};
    std::mutex renderMu_;
    std::condition_variable renderCv_;

    PageLocation page_;
    std::atomic<int> skin_{2};
    ProbeRecord records_[6];
    int nextRecord_ = 0;


    // diagnostics
    std::mutex logMu_;
    std::string folder_;
    std::vector<std::string> logLines_;
    bool logDirty_ = false;
    double lastFlush_ = 0;
    struct Stats {
        uint32_t flips = 0, frames = 0, copies = 0, notFree = 0, pageLost = 0, renders = 0, late = 0, early = 0;
        double copyMs = 0, renderMs = 0, renderCpuMs = 0, answerMs = 0, answerMax = -1e9, longestGap = 0;
        // per flip: detection gap (time since the previous look), probe, copy, copy CPU share
        double flipGapMs = 0, flipGapMax = 0, probeMs = 0, probeMax = 0, flipCopyMs = 0, flipCopyMax = 0, cpuShare = 1;
        uint32_t phaseHist[18] = {};  // flips by ms after the display's vblank (device clock)
        bool vblankDevice = false;
    } stats_;
};

}  // namespace cteq
