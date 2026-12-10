/* eq_bridge.h -- the C face of CTRL EQ's DSP and live graph (C++: eq_bridge.cpp), for src/engine/plugin.c.
 *
 * One handle per plugin instance. It holds the EQ (eq_engine: 7 bands, dynamics, AUDITION), the graph renderer and the instance's
 * place in the process-wide screen overlay (overlay.cpp: finds the page by its marker strips and paints the graph into the display
 * buffer after every page flip; the standalone CTRL EQ 1.0.3's method, CTRL Wave 1.1.1's code). The overlay runs on its own two
 * threads; nothing here blocks the audio thread or allocates in it.
 *
 * DUCK: a band whose DUCK is on (and whose RANGE moves it) hears a CTRL Duck bus in its detector. eq_process() reads each bus in use
 * once a block from the link CTRL Duck shares (duck_bus.h), waiting at most 0.25 ms in all for a sender of the same host cycle
 * (CTRL Duck's receiver waits the same, measured on the device: 100 % same cycle).
 *
 *   eq_create()          at instance creation (not the audio thread): attaches to the overlay and the Duck link; NULL if out of memory
 *   eq_instance()        the instance number 0..63 that the page's marker strips must show (-1: 64 instances already)
 *   eq_set_band()        band i's settings (set_param and process: the wrapper's engine lock)
 *   eq_view()            what the graph shows besides the bands: the selected band, AUDITION, the skin, the analyser's tilt
 *   eq_process()         one block in place (planar float, -1..1), after INPUT, before OUTPUT
 *   eq_dyn_db()          band i's dynamics right now (dB), for tests
 *   eq_live()            1 while the overlay paints this instance's page
 *   eq_link()            1 when the Duck link is the shared one (CTRL Duck's buses reach this plugin) */
#pragma once
#ifdef __cplusplus
extern "C" {
#endif

typedef struct eq_t eq_t;

typedef struct {
    int on, shape, place;            /* params.def's option indexes */
    float freq, gain, q;             /* Hz, dB, Q */
    int slope;                       /* SLOPE's index (6..96 dB/oct) */
    float thresh, range;             /* dB */
    float attack_ms, release_ms;
    int duck, bus;                   /* DUCK on, its bus 0..7 */
} eq_band_t;

eq_t *eq_create(void);
void eq_destroy(eq_t *e);
int eq_instance(const eq_t *e);
void eq_set_band(eq_t *e, int i, const eq_band_t *b);
void eq_view(eq_t *e, int selected, int audition, int skin, float tilt_db_oct);
void eq_process(eq_t *e, float *l, float *r, int frames);
/* (1.1.5) the bus this instance's SENDER publishes on after the bands (POST), or -1: a band listening to it takes its last block
 * without waiting (this instance publishes only after its bands ran) */
void eq_self_bus(eq_t *e, int bus);
float eq_dyn_db(const eq_t *e, int i);
int eq_live(const eq_t *e);
int eq_link(void);

#ifdef __cplusplus
}
#endif
