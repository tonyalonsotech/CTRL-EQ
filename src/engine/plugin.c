/* plugin.c -- the mpc_engine() glue of CTRL EQ: parameters in, INPUT, the EQ (src/eq/, through eq_bridge.h), OUTPUT, meters and
 * readouts out.
 *
 * Contract (mpc-vst-plugins wrapper/engine.h): 44.1 kHz, interleaved int16 stereo, 128-frame blocks, an effect implements process().
 *
 *   in -> INPUT -> [IN meter] -> [the EQ: 7 bands, their dynamics (DUCK: a CTRL Duck bus), AUDITION] -> OUTPUT -> [OUT meter] -> out
 *
 * The graph is drawn on the MPC screen by the overlay (src/eq/overlay.cpp, its own threads): this file feeds it the settings and shows
 * the instance's number on the page's marker strips (TAG), so the overlay finds the page.
 *
 * The selected band: MAIN's knobs and menus are stand-ins (sel_*) for the selected band's own parameters (b<n>_*). A write to a
 * stand-in goes to that band; a band's own parameter changed while it is selected (automation) moves its stand-in; selecting another
 * band moves every stand-in. Each stand-in the engine moves is reported (mpc_engine_changed(): the wrapper tells MPC, so the knobs,
 * menus and Q-Links show the selected band), as CTRL DJ's FX knobs are.
 *
 * Buttons drawn on the page (the band buttons, AUDITION): MPC sends a tap as two presses, one as the finger goes down and one as it
 * lifts (mpc-vst-plugins docs/PORTING.md; CTRL DJ's HOLD, confirmed on the device), so the engine sees a tap, a double tap and a hold.
 *
 * Presets and projects: the MPC saves the plugin through a "state" string served here (get_param("state") / set_param("state", ...)):
 * every band's parameters, the selected band, OUTPUT, INPUT, NOTES and TILT by KEY with an integer value, so a state saved by one
 * version still loads in a later one (unknown keys are skipped, missing keys take their default). The stand-ins, AUDITION and the skin
 * are never saved. The stock "Init" program comes from presets.json.
 *
 * Screen updates: MPC redraws plugin text only on a full UpdateDisplay, which this plugin does not send while meters run
 * (vst.json DISPLAY_REV_NO_UPDATE). The wrapper polls get_param("display_rev") every ~100 ms and redraws when it moved, so it is
 * bumped when a meter, readout, button picture or marker frame changes, and when a switch or option changes.
 *
 * Rules: no allocation, locking or I/O in process(); every stage works in float, only the final conversion clips to int16. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include "engine.h"
#include "ctrl_common.h"
#include "ctrl_simple.h"
#include "ctrl_taper.h"
#include "ctrl_meter.h"
#include "ctrl_readout.h"
#include "ctrl_skin.h"
#include "duck_bus.h"
#include "eq_bridge.h"
#include "version.h"                       /* PLUGIN_VERSION_TEXT, for BUILD (tools/gen_params.py, from vst.json) */

#if defined(__aarch64__)
#define BUILD_GEN "GEN 2"                  /* the aarch64 build: MPC Gen 2 */
#elif defined(__arm__)
#define BUILD_GEN "GEN 1"                  /* the armv7 build: MPC Gen 1 */
#else
#define BUILD_GEN "DESKTOP"                /* a host test build */
#endif

/* ---- parameter table, generated from the single .def ---- */
enum {
#define PRM(ID, key, name, kind, def, opts) P_##ID,
#include "params.def"
#undef PRM
    P_COUNT
};
typedef enum { K_OPT, K_KNOB, K_SW, K_METER, K_READ, K_TRIG } kind_t;
typedef struct { const char *key; kind_t kind; double def; const char *opts; } pdef_t;
static const pdef_t PDEF[P_COUNT] = {
#define PRM(ID, key, name, kind, def, opts) { key, K_##kind, def, opts },
#include "params.def"
#undef PRM
};

/* ---- the bands: b<n>_* in params.def, 13 fields each, in this order */
#define N_BANDS 7
enum { F_ON, F_SHAPE, F_PLACE, F_FREQ, F_GAIN, F_Q, F_SLOPE, F_THR, F_RANGE, F_ATK, F_REL, F_DUCK, F_BUS, N_FIELDS };
#define BP(b, f) (P_B1_ON + (b) * N_FIELDS + (f))
_Static_assert(P_B2_ON - P_B1_ON == N_FIELDS, "params.def: a band's fields must match the F_ list");
_Static_assert(P_B7_BUS == BP(6, F_BUS), "params.def: seven bands, each in the F_ order");

/* the stand-ins and the band field each one shows */
static const struct { int sel, field; } PROXY[] = {
    { P_SEL_GAIN, F_GAIN }, { P_SEL_FREQ, F_FREQ }, { P_SEL_Q, F_Q }, { P_SEL_THR, F_THR }, { P_SEL_RANGE, F_RANGE },
    { P_SEL_ATK, F_ATK }, { P_SEL_REL, F_REL }, { P_SEL_SHAPE, F_SHAPE }, { P_SEL_SLOPE, F_SLOPE }, { P_SEL_PLACE, F_PLACE },
    { P_SEL_BUS, F_BUS }, { P_SEL_DUCK, F_DUCK },
};
#define N_PROXY ((int)(sizeof PROXY / sizeof PROXY[0]))

/* ---- the knobs' ranges (eq_types.h, the standalone CTRL EQ's) */
#define GAIN_DB 30.0                       /* GAIN, RANGE: -30..+30 dB (the user, 2026-12-10) */
#define THR_MIN_DB (-72.0)
static double freq_hz(double n) { return 20.0 * pow(1000.0, n); }
static double q_of(double n) { return 0.1 * pow(180.0, n); }
static double atk_ms(double n) { return 0.1 * pow(2000.0, n); }
static double rel_ms(double n) { return 5.0 * pow(400.0, n); }
static const float TILT_DB[] = { 0.0f, 1.5f, 3.0f, 4.5f, 6.0f };

#define TAG_FRAMES 64                      /* art/tag_*.png: one frame per instance number */
#define LOOK_FRAMES 4                      /* look_<n>: off, on, off + selected, on + selected */
#define N_METER_FRAMES 8                   /* m_in_l/r, m_out_l/r, in_db_i/t, out_db_i/t */
#define DOUBLE_S 0.40                      /* a second tap within this of the first: a double tap */
#define RESYNC_S 1.50                      /* a press this long after the last one is always a finger going down */
#define HOLD_S 0.30                        /* AUDITION held longer than this from off: on only while held */

static const char *const SKIN_NAME[] = { "asheville", "beta", "manager", "ogre" };   /* = the SKIN options, the skin folders */
#define SKIN_COUNT 4
#define SKIN_DEFAULT 2                     /* MANAGER (the user, 2026-11-27: every plugin) */

typedef struct {
    double v[P_COUNT];                     /* current value of every parameter (knob 0..1, or option index) */
    ctrl_gain_t gin, gout;                 /* INPUT, OUTPUT (smoothed: a knob turn never steps) */
    ctrl_meter_t min, mout;
    ctrl_readout_t rd_in, rd_out;
    int last_frame[N_METER_FRAMES];
    eq_t *eq;                              /* the EQ, its graph and the overlay (NULL: out of memory: the sound passes through) */
    double tag;                            /* this instance's marker frame / 63 */
    unsigned char changed[P_COUNT];        /* engine-made changes not yet reported to the host (mpc_engine_changed) */
    /* the band buttons: the finger down (between the two presses of a tap), the last press, the last tap's time and whether the band
     * was on before it (a double tap turns off only a band that was already on) */
    int tap_down[N_BANDS], tap_was_on[N_BANDS];
    double tap_t[N_BANDS], tap_first[N_BANDS];
    /* AUDITION */
    int aud_on, aud_down, aud_from_off;
    double aud_t;
    /* (1.1.2) touch on the graph (the standalone's gesture): the last pad write, the gesture's start, the band dragged and the offset
     * from the finger to its point (so a point grabbed off-centre doesn't jump) */
    int gesture, first_axis, drag_band;
    double touch_t, gesture_t0;
    double off_x, off_y;
    /* the skin (ui.txt when the plugin started) and the plugin's folder (vst.json MODULE_SUBDIR "."), for the SKIN menu */
    char dir[600];
    int skin_shown;
    /* DSP bank */
    double load_us;                        /* DSP LOAD: smoothed time of a 128-frame block */
    int load_frames, load_shown, peak_shown;   /* tenths of a %; the text moves at most twice a second */
    unsigned overloads;
    unsigned rev;                          /* display_rev */
    /* (1.1.4) SENDER: this instance's id on the Duck link and its sender slot (-1: none) */
    uint32_t duck_id;
    int slot;
    /* (1.1.7) POST as the user set it: the switch shows it while SENDER is on, off (and can't be turned on) while SENDER is off */
    double post_pref;
} inst_t;

static int find_key(const char *key)
{
    for (int i = 0; i < P_COUNT; i++) if (!strcmp(PDEF[i].key, key)) return i;
    return -1;
}

static int opt_count(const pdef_t *p)
{
    int n = 1;
    for (const char *c = p->opts; *c; c++) if (*c == '|') n++;
    return n;
}

/* an option arrives as its INDEX in digits (the wrapper always sends that) or, from anything else (tests, a hand-written state), as
 * its LABEL. Digits are an index FIRST (a latent bug with labels that are numbers, found in CTRL Duck). */
static int opt_label_index(const pdef_t *p, const char *val)
{
    const char *s = p->opts;
    for (int i = 0; ; i++) {
        const char *e = strchr(s, '|');
        size_t len = e ? (size_t)(e - s) : strlen(s);
        if (strlen(val) == len && !strncasecmp(val, s, len)) return i;
        if (!e) break;
        s = e + 1;
    }
    return -1;
}

static double parse_value(const pdef_t *p, const char *val)
{
    if (p->kind == K_OPT) {
        const char *c = val + (val[0] == '-');
        int digits = *c != 0;
        for (; *c; c++) if (*c < '0' || *c > '9') digits = 0;
        if (digits) {
            int n = atoi(val), top = opt_count(p) - 1;
            return n < 0 ? 0 : n > top ? top : n;
        }
        int li = opt_label_index(p, val);
        return li >= 0 ? li : p->def;
    }
    if (p->kind == K_SW) {
        if (!strcasecmp(val, "on") || !strcasecmp(val, "true")) return 1.0;
        if (!strcasecmp(val, "off") || !strcasecmp(val, "false")) return 0.0;
    }
    double d = atof(val);
    return d < 0.0 ? 0.0 : d > 1.0 ? 1.0 : d;
}

static int on(const inst_t *s, int id) { return s->v[id] >= 0.5; }
static int sel(const inst_t *s) { int b = (int)s->v[P_BAND]; return b < 0 ? 0 : b >= N_BANDS ? N_BANDS - 1 : b; }
static int proxy_of(int id) { for (int k = 0; k < N_PROXY; k++) if (PROXY[k].sel == id) return k; return -1; }
static int is_band_param(int id) { return id >= P_B1_ON && id <= P_B7_BUS; }

/* a value the engine set by itself: kept, and reported to the host when it changed */
static void engine_set(inst_t *s, int id, double val)
{
    if (s->v[id] != val) { s->v[id] = val; s->changed[id] = 1; s->rev++; }
}

/* ---- pushing settings into the EQ */
static void push_band(inst_t *s, int b)
{
    const double *v = &s->v[BP(b, 0)];
    eq_band_t e;
    e.on = v[F_ON] >= 0.5;
    e.shape = (int)v[F_SHAPE];
    e.place = (int)v[F_PLACE];
    e.freq = (float)freq_hz(v[F_FREQ]);
    e.gain = (float)(-GAIN_DB + 2.0 * GAIN_DB * v[F_GAIN]);
    e.q = (float)q_of(v[F_Q]);
    e.slope = (int)v[F_SLOPE];
    e.thresh = (float)(THR_MIN_DB * (1.0 - v[F_THR]));
    e.range = (float)(-GAIN_DB + 2.0 * GAIN_DB * v[F_RANGE]);
    e.attack_ms = (float)atk_ms(v[F_ATK]);
    e.release_ms = (float)rel_ms(v[F_REL]);
    e.duck = v[F_DUCK] >= 0.5;
    e.bus = (int)v[F_BUS];
    if (s->eq) eq_set_band(s->eq, b, &e);
}

static int tilt_index(const inst_t *s) { int t = (int)s->v[P_TILT]; return t < 0 ? 0 : t > 4 ? 4 : t; }
static void push_send(inst_t *s)
{
    engine_set(s, P_SEND_SHOW, on(s, P_SEND_ON) ? 1 : 0);
    engine_set(s, P_SEND_POST, on(s, P_SEND_ON) ? s->post_pref : 0.0);   /* (1.1.7) POST always shown: off while SENDER is off */
    if (s->eq) eq_self_bus(s->eq, on(s, P_SEND_ON) && on(s, P_SEND_POST) ? (int)s->v[P_SEND_BUS] : -1);
}

static void push_view(inst_t *s)
{
    if (s->eq) eq_view(s->eq, sel(s), s->aud_on, s->skin_shown, TILT_DB[tilt_index(s)]);
}

/* the band buttons' and AUDITION's pictures */
static void looks(inst_t *s)
{
    for (int b = 0; b < N_BANDS; b++)
        engine_set(s, P_LOOK_1 + b, (on(s, BP(b, F_ON)) + 2 * (b == sel(s))) / (double)(LOOK_FRAMES - 1));
    engine_set(s, P_AUD_LOOK, s->aud_on ? 1.0 : 0.0);
    s->changed[P_AUD_LOOK] = 0;            /* (display only: no need to tell the host's automation) */
    for (int b = 0; b < N_BANDS; b++) s->changed[P_LOOK_1 + b] = 0;
}

/* every stand-in to the selected band's values (a band picked, a state loaded) */
static void proxies_from_band(inst_t *s)
{
    const int b = sel(s);
    for (int k = 0; k < N_PROXY; k++) engine_set(s, PROXY[k].sel, s->v[BP(b, PROXY[k].field)]);
}

/* push parameter `id`'s value into the DSP */
static void apply(inst_t *s, int id)
{
    if (is_band_param(id)) { push_band(s, (id - P_B1_ON) / N_FIELDS); if ((id - P_B1_ON) % N_FIELDS == F_ON) looks(s); return; }
    switch (id) {
    case P_IN_GAIN: ctrl_gain_set_db(&s->gin, ctrl_taper_gain_db((float)s->v[P_IN_GAIN], CTRL_IN_N0, CTRL_IN_MAX_DB)); break;
    case P_OUT_GAIN: ctrl_gain_set_db(&s->gout, ctrl_taper_gain_db((float)s->v[P_OUT_GAIN], CTRL_OUT_N0, CTRL_OUT_MAX_DB)); break;
    case P_BAND: proxies_from_band(s); looks(s); push_view(s); break;
    case P_TILT: push_view(s); break;
    case P_SEND_ON: case P_SEND_BUS: case P_SEND_POST: push_send(s); break;
    default: break;   /* stand-ins (set_param routes them), meters, readouts */
    }
}

static void select_band(inst_t *s, int b)
{
    if (b == sel(s)) return;
    engine_set(s, P_BAND, b);
    apply(s, P_BAND);
}

static void set_band_on(inst_t *s, int b, int v)
{
    engine_set(s, BP(b, F_ON), v ? 1.0 : 0.0);
    apply(s, BP(b, F_ON));
}

/* ---------------------------------------------------------------------------------------------------------- */
static double now_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + t.tv_nsec * 1e-9;
}

/* a press on band button b. Finger down: an OFF band turns on and is selected; an ON band is selected; a second tap within DOUBLE_S
 * on a band that was ON before the first one turns it off (the user's spec). Finger up: nothing. */
static void band_press(inst_t *s, int b)
{
    const double t = now_s();
    if (s->tap_down[b] && t - s->tap_t[b] > RESYNC_S) s->tap_down[b] = 0;   /* a lost press: start afresh */
    s->tap_t[b] = t;
    if (s->tap_down[b]) { s->tap_down[b] = 0; return; }                    /* the finger lifting */
    s->tap_down[b] = 1;
    const int was_on = on(s, BP(b, F_ON));
    const int dbl = was_on && s->tap_was_on[b] && sel(s) == b && t - s->tap_first[b] < DOUBLE_S;
    if (dbl) {
        set_band_on(s, b, 0);
        s->tap_first[b] = -10.0;           /* a third tap starts a new pair */
        return;
    }
    s->tap_first[b] = t;
    s->tap_was_on[b] = was_on;
    if (!was_on) set_band_on(s, b, 1);
    select_band(s, b);
}

/* a press on AUDITION (as CTRL DJ's latch()). Down: off turns on, on turns off. Up: if that press turned it on and the finger stayed
 * down longer than HOLD_S, it was a hold: off again. */
static void audition_press(inst_t *s)
{
    const double t = now_s();
    if (s->aud_down && t - s->aud_t > 30.0) s->aud_down = 0;               /* a lost press, long ago */
    if (!s->aud_down) {
        s->aud_down = 1; s->aud_t = t;
        s->aud_from_off = !s->aud_on;
        s->aud_on = !s->aud_on;
    } else {
        s->aud_down = 0;
        if (s->aud_from_off && t - s->aud_t > HOLD_S) s->aud_on = 0;
    }
    looks(s);
    push_view(s);
}

static void *create(const char *data_dir)
{
    inst_t *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    for (int i = 0; i < P_COUNT; i++) s->v[i] = PDEF[i].def;
    s->post_pref = PDEF[P_SEND_POST].def;
    s->v[P_SEND_POST] = 0.0;               /* SENDER is off at Init: POST shows off */
    ctrl_gain_init(&s->gin, CTRL_FS); ctrl_gain_init(&s->gout, CTRL_FS);
    ctrl_meter_init(&s->min, CTRL_FS); ctrl_meter_init(&s->mout, CTRL_FS);
    ctrl_readout_init(&s->rd_in, CTRL_FS); ctrl_readout_init(&s->rd_out, CTRL_FS);
    snprintf(s->dir, sizeof s->dir, "%s", data_dir ? data_dir : "");
    s->v[P_SKIN] = ctrl_skin_read(s->dir, SKIN_NAME, SKIN_COUNT, SKIN_DEFAULT);
    s->skin_shown = (int)s->v[P_SKIN];
    s->eq = eq_create();
    s->duck_id = duck_bus_instance_add();
    s->slot = -1;
    int id = eq_instance(s->eq);
    s->tag = id >= 0 ? id / (double)(TAG_FRAMES - 1) : 0.0;
    for (int b = 0; b < N_BANDS; b++) s->tap_first[b] = -10.0;
    for (int i = 0; i < P_COUNT; i++) apply(s, i);
    push_view(s);
    ctrl_gain_reset(&s->gin); ctrl_gain_reset(&s->gout);   /* start settled at the stored values: no ramp from defaults */
    for (int i = 0; i < N_METER_FRAMES; i++) s->last_frame[i] = -1;
    memset(s->changed, 0, sizeof s->changed);
    s->rev = 1;
    return s;
}

static void destroy(void *inst)
{
    inst_t *s = inst;
    if (!s) return;
    duck_bus_release(s->slot);
    duck_bus_instance_remove();
    eq_destroy(s->eq);
    free(s);
}

static void midi(void *inst, const uint8_t *msg, int len) { (void)inst; (void)msg; (void)len; }

/* ---- (1.1.2) touch on the graph: the standalone 1.0.x's gesture (its src/plugin.cpp handleTouch, applyDrag), on this engine.
 * The pad (tools/skin_post.py touch_pad()) covers the live area (src/eq/theme.h kGraphW x kGraphH); MPC sends X and Y as two writes.
 * A write more than TOUCH_GAP_S after the last starts a gesture: it waits for the other axis (or AXIS_WAIT_S), then picks the band
 * whose point is nearest (within GRAB_PX), else the selected band, which jumps to the finger; that band is selected and turned on.
 * Every write then moves it: across = FREQ (the graph's x is FREQ's own taper), up and down = GAIN (+-30 dB), or Q for a cut.
 * The geometry is the graph's (src/eq/graph_renderer.cpp GraphGeometry, bandPoint). */
#define GRAPH_W 900.0
#define GRAPH_H 520.0
#define GRAPH_MARGIN 14.0                  /* theme.h kMarginY: +-30 dB, and Q's ends, sit this far inside */
#define GRAB_PX 38.0
#define TOUCH_GAP_S 0.15
#define AXIS_WAIT_S 0.04
enum { G_IDLE, G_WAITING, G_DRAGGING };

static int shape_has_gain(int shape) { return shape != 3 && shape != 4; }   /* LOW CUT, HIGH CUT: Q up and down instead */

static double y_of_db(double db) { return 0.5 * GRAPH_H - db / GAIN_DB * (0.5 * GRAPH_H - GRAPH_MARGIN); }
static double db_of_y(double y) { return (0.5 * GRAPH_H - y) / (0.5 * GRAPH_H - GRAPH_MARGIN) * GAIN_DB; }
static double y_of_qn(double qn) { return GRAPH_MARGIN + (1.0 - qn) * (GRAPH_H - 2 * GRAPH_MARGIN); }
static double qn_of_y(double y) { return 1.0 - (y - GRAPH_MARGIN) / (GRAPH_H - 2 * GRAPH_MARGIN); }
static double clamp01(double v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

static void band_point(const inst_t *s, int b, double *x, double *y)
{
    *x = s->v[BP(b, F_FREQ)] * (GRAPH_W - 1);
    *y = shape_has_gain((int)s->v[BP(b, F_SHAPE)]) ? y_of_db(-GAIN_DB + 2.0 * GAIN_DB * s->v[BP(b, F_GAIN)])
                                                   : y_of_qn(s->v[BP(b, F_Q)]);
}

/* a band's own field set by the engine: the DSP, the host, and the stand-in when that band is selected */
static void set_field(inst_t *s, int b, int f, double v)
{
    const int id = BP(b, f);
    if (s->v[id] == v) return;
    engine_set(s, id, v);
    apply(s, id);
    if (b == sel(s))
        for (int j = 0; j < N_PROXY; j++) if (PROXY[j].field == f) engine_set(s, PROXY[j].sel, v);
}

static void touch(inst_t *s, int axis)
{
    const double t = now_s();
    const double px = s->v[P_TOUCH_X] * (GRAPH_W - 1), py = (1.0 - s->v[P_TOUCH_Y]) * (GRAPH_H - 1);
    if (t - s->touch_t > TOUCH_GAP_S) { s->gesture = G_WAITING; s->first_axis = axis; s->gesture_t0 = t; }
    s->touch_t = t;
    if (s->gesture == G_WAITING) {
        if (axis == s->first_axis && t - s->gesture_t0 < AXIS_WAIT_S) return;   /* the other axis is on its way */
        int best = -1;
        double best_d = GRAB_PX * GRAB_PX, bx = 0, by = 0;
        for (int b = 0; b < N_BANDS; b++) {
            if (!on(s, BP(b, F_ON)) && b != sel(s)) continue;
            double x, y;
            band_point(s, b, &x, &y);
            const double d = (x - px) * (x - px) + (y - py) * (y - py);
            if (d < best_d) { best_d = d; best = b; bx = x; by = y; }
        }
        if (best >= 0) { s->drag_band = best; s->off_x = bx - px; s->off_y = by - py; }
        else { s->drag_band = sel(s); s->off_x = s->off_y = 0.0; }   /* elsewhere: the selected band comes to the finger */
        select_band(s, s->drag_band);
        if (!on(s, BP(s->drag_band, F_ON))) set_band_on(s, s->drag_band, 1);
        s->gesture = G_DRAGGING;
    }
    const int b = s->drag_band;
    const double x = px + s->off_x, y = py + s->off_y;
    set_field(s, b, F_FREQ, clamp01(x / (GRAPH_W - 1)));
    if (shape_has_gain((int)s->v[BP(b, F_SHAPE)])) {
        double db = db_of_y(y);
        db = db < -GAIN_DB ? -GAIN_DB : db > GAIN_DB ? GAIN_DB : db;
        set_field(s, b, F_GAIN, (db + GAIN_DB) / (2.0 * GAIN_DB));
    } else {
        set_field(s, b, F_Q, clamp01(qn_of_y(y)));
    }
    s->rev++;
}

/* ---- the "state" string (the wrapper stores it as the plugin's chunk: MPC projects and presets) ----
 *   ctrl_eq:1;out_gain=800000;band=0;b1_on=0;b1_shape=3;...;in_gain=700000;notes=0;tilt=2;
 * Knobs and switches in millionths (0..1000000), options their index: integers only, so the text is the same under any locale. */
#define STATE_TAG "ctrl_eq:1;"

static int no_state(int id)
{
    const kind_t k = PDEF[id].kind;
    return k == K_METER || k == K_READ || k == K_TRIG || proxy_of(id) >= 0 || id == P_SKIN || id == P_SKIN_NOTE ||
           id == P_TOUCH_X || id == P_TOUCH_Y || id == P_SEND_SHOW;
}

static int state_write(const inst_t *s, char *buf, int cap)
{
    int n = snprintf(buf, (size_t)cap, "%s", STATE_TAG);
    for (int i = 0; i < P_COUNT && n >= 0 && n < cap; i++) {
        if (no_state(i)) continue;
        const double v = i == P_SEND_POST ? s->post_pref : s->v[i];   /* POST: the user's setting, also while SENDER is off */
        long val = PDEF[i].kind == K_OPT ? (long)v : lround(v * 1000000.0);
        n += snprintf(buf + n, (size_t)(cap - n), "%s=%ld;", PDEF[i].key, val);
    }
    return n >= 0 && n < cap ? n : 0;      /* 0 = did not fit: report failure rather than a cut-off state */
}

static void state_read(inst_t *s, const char *text)
{
    if (strncmp(text, STATE_TAG, strlen(STATE_TAG)) != 0) return;   /* not ours: leave everything alone */
    double nv[P_COUNT];
    for (int i = 0; i < P_COUNT; i++) nv[i] = PDEF[i].def;
    const char *p = text + strlen(STATE_TAG);
    while (*p) {
        const char *eq = strchr(p, '='), *end = strchr(p, ';');
        if (!end) end = p + strlen(p);
        if (eq && eq < end) {
            char key[40];
            size_t kl = (size_t)(eq - p);
            if (kl < sizeof key) {
                memcpy(key, p, kl); key[kl] = 0;
                int id = find_key(key);
                if (id >= 0 && !no_state(id)) {
                    long val = strtol(eq + 1, NULL, 10);
                    if (PDEF[id].kind == K_OPT) { int top = opt_count(&PDEF[id]) - 1; nv[id] = val < 0 ? 0 : val > top ? top : (double)val; }
                    else nv[id] = val < 0 ? 0.0 : val > 1000000 ? 1.0 : (double)val / 1000000.0;
                }
            }
        }
        p = *end ? end + 1 : end;
    }
    s->post_pref = nv[P_SEND_POST];
    for (int i = 0; i < P_COUNT; i++) if (!no_state(i) && s->v[i] != nv[i]) { s->v[i] = nv[i]; s->changed[i] = 1; }
    for (int i = 0; i < P_COUNT; i++) if (!no_state(i)) apply(s, i);   /* assign all, then apply all (P_BAND moves the stand-ins) */
    s->aud_on = 0;
    proxies_from_band(s);
    looks(s);
    push_view(s);
    s->rev++;
}

static void set_param(void *inst, const char *key, const char *val)
{
    inst_t *s = inst;
    if (!strcmp(key, "state")) { state_read(s, val); return; }
    int id = find_key(key);
    if (id < 0 || PDEF[id].kind == K_METER || PDEF[id].kind == K_READ) return;
    if (PDEF[id].kind == K_TRIG) {
        if (atof(val) < 0.5) return;
        if (id >= P_TAP_1 && id <= P_TAP_7) band_press(s, id - P_TAP_1);
        else if (id == P_AUD_TAP) audition_press(s);
        else if (id == P_DIAG_RST) { s->peak_shown = s->load_shown; s->overloads = 0; s->rev++; }
        return;
    }
    double old = s->v[id];
    s->v[id] = parse_value(&PDEF[id], val);
    if (id == P_SKIN) {                                                 /* a skin picked: it shows once the project is reloaded */
        if (s->v[id] != old && !ctrl_skin_apply(s->dir, SKIN_NAME, SKIN_COUNT, (int)s->v[id])) s->v[id] = old;
        engine_set(s, P_SKIN_NOTE, (int)s->v[id] != s->skin_shown);
        s->rev++;
        return;
    }
    if (id == P_SKIN_NOTE || id == P_SEND_SHOW) { s->v[id] = old; return; }   /* the engine's own */
    if (id == P_TOUCH_X || id == P_TOUCH_Y) { touch(s, id == P_TOUCH_Y); return; }
    if (id == P_SEND_POST) {                                            /* (1.1.7) only SENDER on lets POST change */
        if (on(s, P_SEND_ON)) s->post_pref = s->v[id];
        else if (s->v[id] != 0.0) { s->v[id] = 0.0; s->changed[id] = 1; s->rev++; return; }
    }
    const int k = proxy_of(id);
    if (k >= 0) {                                                       /* a stand-in: the selected band's own parameter */
        const int bp = BP(sel(s), PROXY[k].field);
        if (s->v[bp] != s->v[id]) { s->v[bp] = s->v[id]; s->changed[bp] = 1; }
        apply(s, bp);
    } else {
        apply(s, id);
        if (is_band_param(id) && (id - P_B1_ON) / N_FIELDS == sel(s)) {   /* the selected band changed by itself: its stand-in follows */
            const int f = (id - P_B1_ON) % N_FIELDS;
            for (int j = 0; j < N_PROXY; j++) if (PROXY[j].field == f) engine_set(s, PROXY[j].sel, s->v[id]);
        }
    }
    /* an option or a switch: report a real change (display_rev), so a Q-Link turn or a tap shows on screen; not the host's echo */
    if ((PDEF[id].kind == K_OPT || PDEF[id].kind == K_SW) && s->v[id] != old) s->rev++;
}

int mpc_engine_changed(void *inst, char *key, int len)
{
    inst_t *s = inst;
    for (int i = 0; i < P_COUNT; i++)
        if (s->changed[i]) {
            s->changed[i] = 0;
            snprintf(key, (size_t)len, "%s", PDEF[i].key);
            return 1;
        }
    return 0;
}

/* FREQ's text: Hz, or (NOTES) the nearest note and its cents */
static int fmt_freq(const inst_t *s, double hz, char *buf, int len)
{
    if (!on(s, P_NOTES)) return ctrl_fmt_hz(buf, len, (float)hz);
    static const char *const NAME[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    const double note = 69.0 + 12.0 * log2(hz / 440.0);
    const int n = (int)floor(note + 0.5);
    const int cents = (int)lround((note - n) * 100.0);
    const int pc = ((n % 12) + 12) % 12, oct = (int)floor(n / 12.0) - 1;
    if (!cents) return snprintf(buf, (size_t)len, "%s%d", NAME[pc], oct);
    return snprintf(buf, (size_t)len, "%s%d %+d", NAME[pc], oct, cents);
}

/* the on-screen value text of a knob or switch ("<key>_display") */
static int fmt(const inst_t *s, int id, char *buf, int len)
{
    int f = -1;
    const int k = proxy_of(id);
    if (k >= 0) f = PROXY[k].field;
    else if (is_band_param(id)) f = (id - P_B1_ON) % N_FIELDS;
    const double n = s->v[id];
    switch (f) {
    case F_FREQ: return fmt_freq(s, freq_hz(n), buf, len);
    case F_GAIN: case F_RANGE: return ctrl_fmt_db(buf, len, (float)(-GAIN_DB + 2.0 * GAIN_DB * n));
    case F_Q: return snprintf(buf, (size_t)len, "%.2f", q_of(n));
    case F_THR: return ctrl_fmt_db(buf, len, (float)(THR_MIN_DB * (1.0 - n)));
    case F_ATK: return ctrl_fmt_ms(buf, len, (float)atk_ms(n));
    case F_REL: return ctrl_fmt_ms(buf, len, (float)rel_ms(n));
    default: break;
    }
    switch (id) {
    case P_IN_GAIN: return ctrl_fmt_gain(buf, len, ctrl_taper_gain_db((float)n, CTRL_IN_N0, CTRL_IN_MAX_DB));
    case P_OUT_GAIN: return ctrl_fmt_gain(buf, len, ctrl_taper_gain_db((float)n, CTRL_OUT_N0, CTRL_OUT_MAX_DB));
    default:
        if (PDEF[id].kind == K_SW) return snprintf(buf, (size_t)len, "%s", on(s, id) ? "On" : "Off");
        return snprintf(buf, (size_t)len, "%.2f", n);
    }
}

/* the DSP bank's readouts: their value text, and a number that moves whenever that text does (MPC redraws a readout only when its
 * value moves) */
static int fmt_read(const inst_t *s, int id, char *buf, int len)
{
    if (id == P_DSP_LOAD) return snprintf(buf, (size_t)len, "%.1f %%", (s->load_shown > 0 ? s->load_shown : 0) / 10.0);
    if (id == P_DSP_PEAK) return snprintf(buf, (size_t)len, "%.1f %%", s->peak_shown / 10.0);
    if (id == P_OVERLOADS) return snprintf(buf, (size_t)len, "%u", s->overloads);
    if (id == P_BUILD) return snprintf(buf, (size_t)len, "%s %s", PLUGIN_VERSION_TEXT, BUILD_GEN);
    if (id == P_LINK) return snprintf(buf, (size_t)len, "%s", eq_link() ? "SHARED" : "OFF");
    return snprintf(buf, (size_t)len, "%s", "");
}
static double read_value(const inst_t *s, int id)
{
    if (id == P_DSP_LOAD) return ((s->load_shown > 0 ? s->load_shown : 0) % 1000) / 1000.0;
    if (id == P_DSP_PEAK) return (s->peak_shown % 1000) / 1000.0;
    if (id == P_OVERLOADS) return (s->overloads % 1000) / 1000.0;
    if (id == P_LINK) return eq_link() ? 1.0 : 0.0;
    return 0.0;
}

static int get_param(void *inst, const char *key, char *buf, int buf_len)
{
    inst_t *s = inst;
    if (buf_len <= 0) return 0;
    if (!strcmp(key, "display_rev")) return snprintf(buf, (size_t)buf_len, "%u", s->rev);
    if (!strcmp(key, "state")) return state_write(s, buf, buf_len);
    size_t kl = strlen(key);
    if (kl > 8 && !strcmp(key + kl - 8, "_display")) {
        char base[40];
        if (kl - 8 >= sizeof base) return 0;
        memcpy(base, key, kl - 8); base[kl - 8] = 0;
        int id = find_key(base);
        if (id >= 0 && PDEF[id].kind == K_READ) return fmt_read(s, id, buf, buf_len);
        if (id < 0 || (PDEF[id].kind != K_KNOB && PDEF[id].kind != K_SW)) return 0;
        return fmt(s, id, buf, buf_len);
    }
    int id = find_key(key);
    if (id < 0) return 0;
    switch (PDEF[id].kind) {
    case K_OPT: return snprintf(buf, (size_t)buf_len, "%d", (int)s->v[id]);
    case K_KNOB: case K_SW: return snprintf(buf, (size_t)buf_len, "%g", s->v[id]);
    case K_READ: return snprintf(buf, (size_t)buf_len, "%.4f", read_value(s, id));
    case K_TRIG: return snprintf(buf, (size_t)buf_len, "0");
    case K_METER: {
        double v;
        switch (id) {
        case P_TAG: v = s->tag; break;
        case P_M_IN_L: case P_M_IN_R: v = ctrl_meter_value01(&s->min, id == P_M_IN_R); break;
        case P_M_OUT_L: case P_M_OUT_R: v = ctrl_meter_value01(&s->mout, id == P_M_OUT_R); break;
        case P_IN_DB_I: v = ctrl_readout_int01(s->rd_in.held_db); break;
        case P_IN_DB_T: v = ctrl_readout_dec01(s->rd_in.held_db); break;
        case P_OUT_DB_I: v = ctrl_readout_int01(s->rd_out.held_db); break;
        case P_OUT_DB_T: v = ctrl_readout_dec01(s->rd_out.held_db); break;
        default: v = s->v[id]; break;   /* the band buttons' and AUDITION's pictures */
        }
        return snprintf(buf, (size_t)buf_len, "%.4f", v);
    }
    }
    return 0;
}

static void render(void *inst, int16_t *out_lr, int frames)
{
    (void)inst;                            /* an effect: no sound of its own */
    memset(out_lr, 0, (size_t)frames * 2 * sizeof(int16_t));
}

static int16_t to_i16(float x)
{
    float v = x * 32768.0f;
    if (!(v > -32768.0f)) return -32768;   /* also catches NaN */
    if (v > 32767.0f) return 32767;
    return (int16_t)lrintf(v);
}

/* Denormals (tiny floats as the filters fall silent) are very slow on ARM: flushed to zero while the engine runs, the host's own
 * setting given back after (as CTRL Giant) */
#if defined(__x86_64__) || defined(__i386__)
#include <xmmintrin.h>
#endif
typedef unsigned long fpstate_t;
static fpstate_t flush_denormals(void)
{
#if defined(__aarch64__)
    unsigned long r; __asm__ volatile("mrs %0, fpcr" : "=r"(r)); __asm__ volatile("msr fpcr, %0" :: "r"(r | (1UL << 24))); return r;
#elif defined(__arm__) && defined(__ARM_FP)
    unsigned int r; __asm__ volatile("vmrs %0, fpscr" : "=r"(r)); __asm__ volatile("vmsr fpscr, %0" :: "r"(r | (1U << 24))); return r;
#elif defined(__x86_64__) || defined(__i386__)
    unsigned int r = _mm_getcsr(); _mm_setcsr(r | 0x8040); return r;
#else
    return 0;
#endif
}
static void restore_fp(fpstate_t r)
{
#if defined(__aarch64__)
    __asm__ volatile("msr fpcr, %0" :: "r"(r));
#elif defined(__arm__) && defined(__ARM_FP)
    unsigned int v = (unsigned int)r; __asm__ volatile("vmsr fpscr, %0" :: "r"(v));
#elif defined(__x86_64__) || defined(__i386__)
    _mm_setcsr((unsigned int)r);
#else
    (void)r;
#endif
}

static double now_us(void) { return now_s() * 1e6; }

/* DSP LOAD: this call's time against the length of the audio it made, smoothed; the text moves at most twice a second; OVERLOADS:
 * calls that took longer than their audio (as CTRL MultiBand) */
static void dsp_load(inst_t *s, double us, int frames)
{
    double block_us = frames * 1e6 / CTRL_FS;
    if (frames <= 0) return;
    s->load_us += 0.02 * (us / block_us * 2902.0 - s->load_us);     /* (in us of a 128-frame block, 2902 us) */
    if (us > block_us) { s->overloads++; s->rev++; }
    if ((s->load_frames += frames) >= (int)(CTRL_FS / 2)) {
        s->load_frames = 0;
        int shown = (int)lround(s->load_us / 2902.0 * 1000.0);
        if (shown != s->load_shown) { s->load_shown = shown; s->rev++; }
        if (shown > s->peak_shown) s->peak_shown = shown;
    }
}

/* (1.1.4) SENDER: publish this block on SEND BUS (CTRL Duck's link, as its SENDER does); off: give the slot back */
static void send(inst_t *s, const float *l, const float *r, int n)
{
    if (!on(s, P_SEND_ON)) {
        if (s->slot >= 0) { duck_bus_release(s->slot); s->slot = -1; }
        return;
    }
    const uint32_t period = (uint32_t)(n * 1000000.0 / CTRL_FS + 0.5), now = duck_bus_now_us();
    const uint32_t cycle = duck_bus_cycle(now, period);
    if (s->slot < 0) s->slot = duck_bus_claim(s->duck_id);
    if (s->slot >= 0) duck_bus_publish(s->slot, (int)s->v[P_SEND_BUS], l, r, n, cycle, now);
}

static void process(void *inst, const int16_t *in_lr, int16_t *out_lr, int frames)
{
    inst_t *s = inst;
    const double t0 = now_us();
    const int total = frames;
    fpstate_t fp = flush_denormals();
    float l[CTRL_BLOCK], r[CTRL_BLOCK];
    while (frames > 0) {
        int n = frames > CTRL_BLOCK ? CTRL_BLOCK : frames;
        for (int i = 0; i < n; i++) { l[i] = (float)in_lr[2 * i] * (1.0f / 32768.0f); r[i] = (float)in_lr[2 * i + 1] * (1.0f / 32768.0f); }
        ctrl_gain_process(&s->gin, l, r, n);                       /* INPUT */
        ctrl_meter_push(&s->min, l, r, n);                         /* IN: after INPUT */
        ctrl_readout_push(&s->rd_in, ctrl_readout_lin_db(ctrl_block_peak(l, r, n)), n);
        const int post = on(s, P_SEND_POST);
        if (!post) send(s, l, r, n);                               /* SENDER, POST off: after INPUT, before the bands */
        eq_process(s->eq, l, r, n);                                /* the seven bands (NULL: passes through) */
        if (post) send(s, l, r, n);                                /* SENDER, POST on: after the bands, before OUTPUT */
        ctrl_gain_process(&s->gout, l, r, n);                      /* OUTPUT */
        ctrl_meter_push(&s->mout, l, r, n);                        /* OUT: the plugin's output */
        ctrl_readout_push(&s->rd_out, ctrl_readout_lin_db(ctrl_block_peak(l, r, n)), n);
        for (int i = 0; i < n; i++) { out_lr[2 * i] = to_i16(l[i]); out_lr[2 * i + 1] = to_i16(r[i]); }

        /* tell the wrapper when a meter's or a readout's filmstrip frame moved */
        const int top = CTRL_METER_FRAMES - 1;
        int f[N_METER_FRAMES] = { (int)lroundf(ctrl_meter_value01(&s->min, 0) * top), (int)lroundf(ctrl_meter_value01(&s->min, 1) * top),
                                  (int)lroundf(ctrl_meter_value01(&s->mout, 0) * top), (int)lroundf(ctrl_meter_value01(&s->mout, 1) * top) };
        ctrl_readout_frames(s->rd_in.held_db, &f[4], &f[5]);
        ctrl_readout_frames(s->rd_out.held_db, &f[6], &f[7]);
        for (int i = 0; i < N_METER_FRAMES; i++) if (f[i] != s->last_frame[i]) { s->last_frame[i] = f[i]; s->rev++; }

        in_lr += 2 * n; out_lr += 2 * n; frames -= n;
    }
    restore_fp(fp);
    dsp_load(s, now_us() - t0, total);
}

static const mpc_engine_t ENGINE = { create, destroy, midi, set_param, get_param, render, process, NULL };
const mpc_engine_t *mpc_engine(void) { return &ENGINE; }
