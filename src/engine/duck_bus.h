/* duck_bus.h -- the link between CTRL Duck instances: SENDERs publish their audio on a bus (1..8), RECEIVERs on that bus sum it.
 *
 * Every instance of a plugin lives in one MPC process with one copy of this library's statics (mpc-vst-plugins docs/NOTES.md,
 * verified on a Force 2026-09-30), so the buses are plain process-wide statics. MPC runs each instance's process() on a pool of
 * worker threads, concurrently and in no fixed order, so the link is producer/consumer and lock-free: no locks, no allocation,
 * no waiting (except the optional, bounded WAIT of the link test).
 *
 *   sender slot  one per SENDER instance (claimed while in SENDER mode): a ring of DUCK_BUS_RING blocks. The sender writes a
 *                block, its cycle stamp and length, then publishes it by storing seq (release). A receiver loads seq (acquire),
 *                copies block seq - 1, then checks seq again: a copy the sender overwrote meanwhile is dropped.
 *   cycle stamp  which host audio cycle a block belongs to: the first CTRL Duck instance to run in a cycle stores the time it
 *                started (duck_bus_cycle); every instance that runs within half a period of it gets the same stamp. A receiver
 *                whose cycle stamp equals the sender's newest block's got that block with no lag; one cycle older = one block
 *                (128 frames, about 2.9 ms) late.
 * Times are 32-bit microseconds of CLOCK_MONOTONIC (they wrap every 71 minutes; only differences are used). */
#pragma once
#include <stdint.h>
#include "ctrl_common.h"

#define DUCK_BUS_COUNT  8
#define DUCK_BUS_SLOTS  32      /* senders at once, all buses together */
#define DUCK_BUS_RING   8
#define DUCK_BUS_ACTIVE_US 100000u   /* a sender that has not published for this long is not counted */

/* (1.1.7) the link shared with other CTRL plugins (CTRL EQ's DUCK): on the MPC builds the link lives in a mapped file every CTRL
 * library in the MPC process shares (duck_bus.c); DUCK_BUS_ABI names its layout (bump it with any change to the link's structs).
 * Host builds keep process-wide statics unless built with -DDUCK_BUS_SHARED=1. */
#ifndef DUCK_BUS_SHARED
#if defined(__arm__) || defined(__aarch64__)
#define DUCK_BUS_SHARED 1
#else
#define DUCK_BUS_SHARED 0
#endif
#endif
#define DUCK_BUS_ABI 1
#define DUCK_BUS_ABI_TEXT "1"

/* map the shared link (instance creation only: file I/O; duck_bus_instance_add() calls it): 1 = shared, 0 = this library's own */
int duck_bus_attach(void);
int duck_bus_shared(void);

/* the clock: microseconds, monotonic. Tests replace it (duck_bus_set_clock) to play out host cycles exactly. */
uint32_t duck_bus_now_us(void);
void duck_bus_set_clock(uint32_t (*fn)(void));

/* instances: an id (never 0) for each, and how many are alive in this process (the link test's proof of sharing) */
uint32_t duck_bus_instance_add(void);
void duck_bus_instance_remove(void);
int duck_bus_instances(void);

/* the stamp of the host cycle running at `now` (see above); period_us = one block's duration */
uint32_t duck_bus_cycle(uint32_t now, uint32_t period_us);

/* SENDER: claim a slot (its index, or -1 if all are taken), publish blocks, release it */
int duck_bus_claim(uint32_t id);
void duck_bus_release(int slot);
void duck_bus_publish(int slot, int bus, const float *l, const float *r, int n, uint32_t stamp, uint32_t now);

/* RECEIVER: the sum of the newest block of every active sender on `bus` into l, r (n frames; zeros when none), and how each sender's
 * block stood: same (this cycle), late (an older cycle), none (nothing new since this receiver's last read). wait_us > 0: a
 * sender with nothing for this cycle yet is waited for, up to that long in total (the link test's WAIT); saved = blocks that
 * arrived in that wait. last_seq: the receiver's own memory of each slot (DUCK_BUS_SLOTS entries, zeroed at start). */
typedef struct { int senders, same, late, none, saved; } duck_bus_stat_t;
duck_bus_stat_t duck_bus_read(int bus, uint32_t *last_seq, float *l, float *r, int n, uint32_t cycle, uint32_t now,
                              uint32_t period_us, uint32_t wait_us);
