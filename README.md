# CTRL EQ

![CTRL EQ banner](https://tonyalonso.tech/wiki/plugins/gfx/ctrlEq/preview.png)

**Plugin Documentation**

*User Manual | Version 2.0.0*

**See every band, hear every band.**

CTRL EQ is a 7-band visual parametric EQ for MPC standalone hardware. The curve and a live spectrum are drawn right on the MPC
screen, and every band is dynamic: it can stay put, or move with the music, or move with a sidechain sent from CTRL Duck.

- **7 BANDS:** Bell, Low Shelf, High Shelf, Low Cut, High Cut and Tilt, each with its own slope from 6 to 96 dB/oct.
- **SPECTRUM:** the curve, each band's own curve and point, and the spectrum before and after the EQ, live.
- **DYNAMIC:** every band has THRESH, RANGE, ATTACK and RELEASE. At Init they do nothing.
- **MID/SIDE:** each band works on Stereo, Center, Sides, Left or Right.
- **DUCK:** a band's dynamics can listen to a CTRL Duck sender instead of the band itself.
- **AUDITION:** hear only what a band is working on.

CTRL EQ runs on all Gen 1 and Gen 2 MPCs and Forces.

[Download for Gen 2](https://tonyalonso.tech/wiki/plugins/download/CTRL-EQ-2.0.0-Gen2.zip)
[Download for Gen 1](https://tonyalonso.tech/wiki/plugins/download/CTRL-EQ-2.0.0-Gen1.zip)

**Version history**

- **2.0.0:** First release.
- **1.1.7:** POST always shown (off while SENDER is off); UTILITY tidied.
- **1.1.6:** UTILITY page rearranged.
- **1.1.5:** POST button for SENDER: send the sound after the EQ (default) or before it.
- **1.1.4:** SENDER: a CTRL EQ can send to CTRL Duck and other CTRL EQs; menus no longer hide under the graph in ASHEVILLE; new logo and ASHEVILLE knobs.
- **1.1.3:** SLOPE shapes a Bell: steeper turns it into a flat-topped band with steep sides.
- **1.1.2:** Drag the bands on the graph again (as in 1.0.x); menus open over the graph; AUDITION button fixed.
- **1.1.1:** New design: 7 bands, always dynamic, a ±30 dB scale, SHAPE, SLOPE, MID/SIDE, AUDITION and DUCK under the graph,
  the house skins, and the Q-Links on the knobs.

---

## Installation

> **Requirements:** **MPC OS 3.10.1** or later. Go to Menu → Preferences → Enhancements and turn on **Enable Enhancements** and
> **External Plugin Support**. See [Beta Info](https://tonyalonso.tech/wiki/plugins/Beta-Test-Tips.html).

### Option 1: Install with CTRL Manager

Your MPC must be connected to the internet.

1. Save your project.
2. Open **CTRL Manager** and tap **PLUGINS**.
3. Tap **INSTALL** next to **CTRL EQ**, then **APPLY**.
4. Tap **OK, RESTART**.

### Option 2: Install Manually

1. Download the ZIP for your MPC:
   - **Gen 2:** MPC Live III, MPC One G2, MPC Key G2, MPC XL, Akai Force G2.
   - **Gen 1:** MPC Live, Live II, One, X, Key 61, Key 37, Akai Force.
2. Unzip it. Inside is the **CTRL - VST - CTRL EQ** folder.
3. Put the MPC in **Controller Mode** and connect it to your computer. Open the **MPC User** drive.
4. If there is no **VST2 Plugins** folder in the root, create it.
5. Copy the **CTRL - VST - CTRL EQ** folder into **VST2 Plugins**. Copy the folder itself, not the files inside it.
6. Safely eject the drive and go back to **Standalone**.
7. Restart the MPC the first time. Updates don't need a restart.

> **Coming from CTRL EQ 1.0.x?** Delete its old folder first, then restart the MPC once after installing. Later updates need no restart.

### Find CTRL EQ

CTRL EQ is under **External Plugins → CTRL**. Load it in any insert slot.

---

## Signal Flow

`INPUT` → `7 BANDS` → `OUT`

1. **INPUT:** the level going into the EQ (UTILITY page). The IN meter reads after it.
2. **7 BANDS:** each band filters its part of the sound, and its dynamics move its gain.
3. **OUT:** the level after the EQ. The OUT meter reads here.

---

## Main Page

### Bands

The seven numbered buttons on the left are the bands, low to high. Each has its own colour on the graph.

- **Tap a band that is off:** it turns on and is selected.
- **Tap a band that is on:** it is selected. The knobs and menus now show that band.
- **Double-tap a band that is on:** it turns off.

A lit button is on. A coloured ring shows the selected band.

### Band Knobs (Q-Links 1-4)

| Control | Range | What it does |
|---|---|---|
| **GAIN** | -30 to +30 dB | Boost or cut. Cuts have no gain. |
| **FREQ** | 20 Hz to 20 kHz | The band's frequency. |
| **Q** | 0.1 to 18 | How wide the band is: low is wide, high is narrow. |
| **OUT** | -∞ to +12 dB | The output level (0 dB at Init). |

### Touch the Graph

- **Drag a band's point:** left and right is FREQ; up and down is GAIN (for Low Cut and High Cut: Q, higher is more Q).
- **Touch an empty spot:** the selected band jumps there and turns on.
- Touching a band's point selects it.

### Dynamic Knobs (Q-Links 5-8)

| Control | Range | What it does |
|---|---|---|
| **THRESH** | -72 to 0 dB | The level where the band starts to move. |
| **RANGE** | -30 to +30 dB | How far the gain moves when the band goes over THRESH: below 0 it cuts, above 0 it boosts. 0 = no dynamics. |
| **ATTACK** | 0.1 to 200 ms | How fast it moves. |
| **RELEASE** | 5 to 2000 ms | How fast it comes back. |

When a band is moving, the graph shows its resting curve faintly behind the live one.

### The Strip Under the Graph

- **AUDITION:** plays only the sound inside the selected band. Tap to turn it on or off; hold it to listen only while your finger
  is down.
- **SHAPE:** Bell, Low Shelf, High Shelf, Low Cut, High Cut, Tilt.
- **SLOPE:** 6, 12, 18, 24, 36, 48, 72 or 96 dB/oct. The curve shows it. On a Bell, 6 and 12 give the classic bell; steeper gives a flat top with sides as steep as the slope.
- **MID/SIDE:** Stereo (both sides), Center, Sides, Left or Right.
- **SOURCE:** which CTRL Duck sender (1 to 8) the band's dynamics listen to when DUCK is on.
- **DUCK:** on: the band's dynamics follow the CTRL Duck sender picked in SOURCE instead of the band's own sound.

### Using DUCK

1. On the track that should push the EQ, put **CTRL Duck** (1.1.7 or later) set to send on a bus, or a CTRL EQ with **SENDER** on
   (UTILITY page).
2. In CTRL EQ, pick the band, set **SOURCE** to that bus and turn **DUCK** on.
3. Set **RANGE** below 0 (for example -6 dB) and lower **THRESH** until the band dips when the sender plays.

---

## Utility Page

- **IN / OUT:** the levels in and out, with their dB numbers.

### SETTINGS

- **INPUT:** the level going into the EQ, -∞ to +24 dB (Q-Link 1).
- **NOTES:** on: FREQ reads as a note and how far off it is (A4 +12). The knob still moves smoothly.
- **TILT:** tilts the spectrum display (0, 1.5, 3, 4.5 or 6 dB/oct) so it looks flatter. It changes only the picture.
- **SENDER:** on: this CTRL EQ sends its sound on **SEND BUS**, like a CTRL Duck sender. CTRL Duck receivers and any CTRL EQ band
  with DUCK on that bus can follow it.
- **SEND BUS:** the bus it sends on, 1 to 8.
- **POST** (only works while SENDER is on; with SENDER off it shows off): on (the default): it sends the sound after its EQ; off: the sound before its EQ (after INPUT).
- **DUCK LINK:** SHARED when CTRL EQ and CTRL Duck can reach each other.

### DSP

- **DSP LOAD / DSP PEAK:** how much of the audio time CTRL EQ uses, now and at most.
- **OVERLOADS:** how many times it ran out of time.
- **BUILD:** which build this is.
- **RESET PEAK:** clears DSP PEAK and OVERLOADS.

### ABOUT

The CTRL EQ logo, created by TonyAlonso.Tech, and the version.

**Skin:** MANAGER, ASHEVILLE, BETA or OGRE. Save your project, then re-open it to see the new skin.

---

## Tips & Troubleshooting

- **The graph is empty:** close any open menu. The graph pauses while something covers it.
- **DUCK does nothing:** check that CTRL Duck is 1.1.7 or later and **DUCK LINK** reads SHARED, that SOURCE matches the
  sender's bus, and that RANGE is not 0.
- **A band doesn't move:** RANGE is 0 at Init. Cuts (Low Cut, High Cut) are not dynamic.

---

Licence: AGPL-3.0-only. Building from source: [docs/DEVELOPING.md](docs/DEVELOPING.md).
