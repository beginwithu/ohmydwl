# OHMYDWL

`dwl` config with:

- [alwayscenter](https://github.com/beginwithu/dwl-patch/blob/main/alwayscenter/alwayscenter.patch)
- [autostart](https://github.com/beginwithu/dwl-patch/blob/main/autostart/autostart.patch)
- [dwindle](https://github.com/beginwithu/dwl-patch/blob/main/dwindle/dwindle.patch)
- [ipc](https://github.com/beginwithu/dwl-patch/blob/main/ipc/ipc.patch)
- [swapandfocusdir](https://github.com/beginwithu/dwl-patch/blob/main/swapandfocusdir/swapandfocusdir.patch)
- [vanitygaps](https://github.com/beginwithu/dwl-patch/blob/main/vanitygaps/vanitygaps.patch)
- monitor resolution and refresh rate (`Hz`) in `dwl/config.def.h`
- `ohmydwl-share-picker` (GTK4 screen/window picker with live previews for `xdg-desktop-portal-wlr`)

## Monitor resolution and Hz

Set `resx`, `resy`, and `rate` in `monrules[]` inside `dwl/config.def.h`:

```c
static const MonitorRule monrules[] = {
	/* name     mfact  nmaster scale layout       rotate/reflect              x    y   resx  resy  rate */
	{ "DP-1",   0.55f, 1,      1.0f, &layouts[0], WL_OUTPUT_TRANSFORM_NORMAL, -1,  -1,  1920, 1080, 144.0f },
	{ NULL,     0.55f, 1,      1.0f, &layouts[0], WL_OUTPUT_TRANSFORM_NORMAL, -1,  -1,  0,    0,    0.0f   },
};
```

- `resx = 0, resy = 0`: monitor preferred resolution.
- `rate = 0.0f`: highest refresh rate available for that resolution.
- `rate` matches fixed modes within +/-1.0 Hz (e.g. `144.0f` matches `143.98 Hz`), tries a custom mode if none match, and falls back to preferred on failure.

## Install (Arch Linux / CachyOS)

```sh
./install.sh
```

Installs dependencies (including `noctalia`, `foot`, `luciole`, `brave-origin-bin`, `adw-gtk-theme`, `qt6ct`, `qt6-wayland`, `gnome-keyring`, PipeWire audio, and `xdg-desktop-portal-*`), builds `dwl` and `ohmydwl-share-picker`, installs the session and portal configs, sets dark mode defaults for GTK3, GTK4, `gsettings`, and `qt6ct`, and copies `noctalia/settings.toml` to `~/.local/state/noctalia/settings.toml` on first install.

Flags:
- `--deps-only`: install packages only.
- `--reset-config`: recreate `dwl/config.h` from `dwl/config.def.h` and overwrite `~/.local/state/noctalia/settings.toml`.
- `--native`: compile with `-march=native` for this machine.

Manual build:

```sh
cd dwl
make
sudo make install
```
