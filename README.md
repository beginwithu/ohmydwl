# OHMYDWL

This `dwl` build already includes:

- [alwayscenter](https://github.com/beginwithu/dwl-patch/blob/main/alwayscenter/alwayscenter.patch)
- [autostart](https://github.com/beginwithu/dwl-patch/blob/main/autostart/autostart.patch)
- [dwindle](https://github.com/beginwithu/dwl-patch/blob/main/dwindle/dwindle.patch)
- [ipc](https://github.com/beginwithu/dwl-patch/blob/main/ipc/ipc.patch)
- [swapandfocusdir](https://github.com/beginwithu/dwl-patch/blob/main/swapandfocusdir/swapandfocusdir.patch)
- [vanitygaps](https://github.com/beginwithu/dwl-patch/blob/main/vanitygaps/vanitygaps.patch)
- Native monitor resolution & refresh rate (`Hz`) configuration in `dwl/config.def.h`

## Monitor Resolution & Refresh Rate (`Hz`)

Edit `monrules[]` in `dwl/config.def.h`:

```c
static const MonitorRule monrules[] = {
	/* name     mfact  nmaster scale layout       rotate/reflect              x    y   resx  resy  rate */
	{ "DP-1",   0.55f, 1,      1.0f, &layouts[0], WL_OUTPUT_TRANSFORM_NORMAL, -1,  -1,  1920, 1080, 144.0f },
	{ NULL,     0.55f, 1,      1.0f, &layouts[0], WL_OUTPUT_TRANSFORM_NORMAL, -1,  -1,  0,    0,    0.0f   },
};
```

- `resx = 0, resy = 0`: use the monitor's preferred resolution.
- `rate = 0.0f`: use the highest available refresh rate for the chosen resolution (or preferred).
- Setting `rate` matches fixed EDID modes within ±1.0 Hz (e.g., `144.0f` matches `143.98 Hz`), falls back to custom mode if supported, and safely falls back to the monitor's preferred mode on error.

## Screen Sharing & File Picker Portals

`make install` installs `ohmydwl-share-picker` (a native GTK4 screen/window picker with live thumbnail previews via `ext-image-copy-capture-v1`), `dwl/wlroots-portals.conf` to `/usr/local/share/xdg-desktop-portal/wlroots-portals.conf`, and `dwl/xdg-desktop-portal-wlr.conf` to `/etc/xdg/xdg-desktop-portal-wlr/config`. `autostart[]` in `dwl/config.def.h` automatically syncs `WAYLAND_DISPLAY`, `DISPLAY`, `XDG_CURRENT_DESKTOP`, and `XDG_SESSION_TYPE` to D-Bus/systemd and restarts the portals.

Required packages for PipeWire screen sharing and GTK file dialogs:
- `gtk4`, `xdg-desktop-portal`, `xdg-desktop-portal-wlr`, `xdg-desktop-portal-gtk`, `pipewire`, `wireplumber`, `slurp`, `grim`

## Build & Install (Arch Linux)

Run the installer script to install all Arch Linux dependencies (including `noctalia`), compile `dwl` + `ohmydwl-share-picker`, install the session & portal configs, and copy `noctalia/` to `~/.local/state/noctalia`:

```sh
./install.sh
```

Useful flags:
- `./install.sh --deps-only` — install Arch Linux packages only.
- `./install.sh --reset-config` — regenerate `dwl/config.h` from `dwl/config.def.h` and rebuild/install.

Manual build:

```sh
cd dwl
rm -f config.h
make
sudo make install
```

Place `noctalia` in `~/.local/state/`.
