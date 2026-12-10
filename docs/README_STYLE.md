# Public README style (user manual)

The README.md of a published CTRL repo is the plugin's **user manual**, read by MPC owners on GitHub and on
tonyalonso.tech/wiki. The user rewrote the four published ones in this style on 2026-12-05: CTRL MixBus, CTRL Manager,
CTRL Manager (Desktop) and CTRL Brick. Use them as the model (MixBus is the fullest effect, Brick the shortest).
Developer notes (building, layout, tools) do not go in it: keep them in a separate file (for example `docs/DEVELOPING.md`).

## Opening

```
# CTRL NAME                        <- all caps

![CTRL Name banner](https://tonyalonso.tech/wiki/plugins/gfx/ctrlName/preview.png)

**Plugin Documentation**           <- "App Documentation" for the desktop app

*User Manual | Version X.Y.Z*

**One-line bold tagline.**         <- optional (Brick)
```

Then:

1. A short intro paragraph: what it is and what it is for, for MPC standalone hardware.
2. Feature bullets, `- **NAME:** what it does.`, one per main control or tab.
3. Which devices it runs on ("runs on all Gen 1 and Gen 2 MPCs and Forces").
4. Download links, one per line:
   `[Download for Gen 2](https://tonyalonso.tech/wiki/plugins/download/CTRL-Name-X.Y.Z-Gen2.zip)` and Gen 1.
5. Version history: `- **X.Y.Z:** what changed, in plain words.`

Major sections are separated by `---`.

## Installation

- Requirements first, as a note or a quote block: **MPC OS 3.10.1** or later; Menu → Preferences → Enhancements, turn on
  **Enable Enhancements** and **External Plugin Support**. Link the
  [Beta Info](https://tonyalonso.tech/wiki/plugins/Beta-Test-Tips.html) page and, where used, the
  [Plugin Manager installation instructions](https://open-mpc.github.io/install.html).
- `### Option 1: Install with CTRL Manager`, `### Option 2: Install with Plugin Manager`, `### Option 3: Install Manually`.
  Each starts with "Your MPC must be connected to the internet..." where it applies. Numbered steps, one tap per step, every
  on-screen name in bold: Save your project, open, tap **PLUGINS**, **INSTALL**, **APPLY**, **OK, RESTART**.
- Manual: the Gen 2 / Gen 1 ZIPs with their device lists (Gen 2: MPC Live III, MPC One G2, MPC Key G2, MPC XL, Akai Force G2;
  Gen 1: MPC Live, Live II, One, X, Key 61, Key 37, Akai Force); the **CTRL - VST - CTRL Name** folder; **Controller Mode**;
  **MPC User** drive; create **VST2 Plugins** in the root; "Copy the folder itself, not the files inside it"; safely eject;
  **Standalone**; restart the first time (not when updating). Then how to update.
- `### Find CTRL Name` / `### Load CTRL Name`: where it appears (**External Plugins → CTRL**, Mixer insert slot, etc.).

## Body

- `## Signal Flow` (effects): the chain on one line in code spans joined by `→`, then numbered stages with a bold name and
  one or two sentences each.
- One `##` section per page or processing section, opening with its screenshot (hosted under
  `tonyalonso.tech/wiki/plugins/gfx/<ctrlName>/`) and a sentence saying which page it is on and where it sits.
- Controls as `- **CONTROL:** what it does.` with the on-screen name in caps, or as a table
  `| Control | Range | What it does |` when ranges matter. Use the real symbols: -∞, →, ×, dB, Hz, %.
- Modes get a `###` heading, an italic one-line subtitle (`*DJ-style EQ*`), and a table of bands or values.
- `## ON/OFF Buttons` where stages have bypasses: lit = processing, dimmed = off; bypassing leaves the rest of the chain running.
- `## Utility Page` (or `Utility Tab`): meters; `### DSP` (DSP LOAD, DSP PEAK, OVERLOADS, BUILD, RESET PEAK); other banks;
  `### ABOUT` (logo, created by TonyAlonso.Tech, version) and the **Skin** note: save, then re-open the project to apply.
- Optional: `## How It Sounds`, `## Tips & Troubleshooting` (bold problem, then the fix).

## Ending

- `## Q-Link Quick Reference` (`| Page | Q-Link Bank A (1-4) | ...`) for plugins, or `## Quick Reference` (every tab/page in
  one table) for apps.
- Licence or `## Legal Notice` last.

## Voice

Second person ("you"), present tense, short plain sentences. Explain what a control does to the sound, not how the code
does it. On-screen names in bold or caps exactly as the screen shows them. No other makers' trademarks (Akai aside).
No internal file names, tool names or build details.
