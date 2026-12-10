# Building CTRL EQ from source

The user manual is README.md. This file is for building the plugin from this repository.

Needs Docker (with QEMU binfmt for arm32/arm64) and Python 3 with Pillow. The mpc-vst-plugins checkout is found as
`../mpc-vst-plugins` (or set `MPC_VST_PLUGINS`), at upstream 20f91bf for the build.

```
tools/build_device.sh
MPC_VST_PLUGINS=<checkout of upstream main> tools/make_release.sh
```

`build_device.sh` builds both targets (armv7 for Gen 1, aarch64 for Gen 2) into `build/`, with the pictures in `art/` and the
layouts (`layout*.conf`) as committed. `make_release.sh` writes the release zips to `dist/`. 2.0.0 was packaged with upstream
`main` at 43bf04b.

The live graph is C++ (`src/eq/`), drawn straight onto the MPC screen while the SPECTRUM page shows. CTRL EQ's DUCK hears CTRL
Duck's sidechain buses through `src/engine/duck_bus.c` (the same file as CTRL Duck's).
