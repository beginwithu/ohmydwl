# OHMYDWL

Personal `dwl` build with:

- [alwayscenter](https://github.com/beginwithu/dwl-patch/blob/main/alwayscenter/alwayscenter.patch)
- [autostart](https://github.com/beginwithu/dwl-patch/blob/main/autostart/autostart.patch)
- [dwindle](https://github.com/beginwithu/dwl-patch/blob/main/dwindle/dwindle.patch)
- [ipc](https://github.com/beginwithu/dwl-patch/blob/main/ipc/ipc.patch)
- [swapandfocusdir](https://github.com/beginwithu/dwl-patch/blob/main/swapandfocusdir/swapandfocusdir.patch)
- [vanitygaps](https://github.com/beginwithu/dwl-patch/blob/main/vanitygaps/vanitygaps.patch)
- monitor resolution and refresh rate (`Hz`) in `dwl/config.def.h`
- `ohmydwl-share-picker`, a GTK4 screen and window picker for `xdg-desktop-portal-wlr`

## Monitor resolution and Hz

Set `resx`, `resy`, and `rate` in `monrules[]` inside `dwl/config.def.h`:

```c
static const MonitorRule monrules[] = {
	/* name     mfact  nmaster scale layout       rotate/reflect              x    y   resx  resy  rate */
	{ "DP-1",   0.55f, 1,      1.0f, &layouts[0], WL_OUTPUT_TRANSFORM_NORMAL, -1,  -1,  1920, 1080, 144.0f },
	{ NULL,     0.55f, 1,      1.0f, &layouts[0], WL_OUTPUT_TRANSFORM_NORMAL, -1,  -1,  0,    0,    0.0f   },
};
```

- `resx = 0, resy = 0`: use the monitor's preferred resolution.
- `rate = 0.0f`: use the highest refresh rate available at that resolution.
- `rate` matches fixed modes within +/-1.0 Hz (for example `144.0f` matches `143.98 Hz`), tries a custom mode if none match, and falls back to the preferred mode on failure.

## Install

For CachyOS (or Arch with the CachyOS repo):

```sh
./install.sh
```

This installs the packages from `install.sh`, builds `dwl` and `ohmydwl-share-picker`, sets up the portals and dark theme defaults, and copies `noctalia/settings.toml` on first run.

Flags:

- `--deps-only`: install packages only
- `--reset-config`: rebuild `dwl/config.h` from `dwl/config.def.h` and overwrite `noctalia/settings.toml`
- `--native`: compile with `-march=native`

Manual build:

```sh
cd dwl
make
sudo make install
```
