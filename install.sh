#!/usr/bin/env bash
set -euo pipefail

dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
deps_only=0 reset_config=0 native_build=0

for arg in "$@"; do
	case "$arg" in
	--deps-only) deps_only=1 ;;
	--reset-config) reset_config=1 ;;
	--native) native_build=1 ;;
	-h|--help) echo "usage: ./install.sh [--deps-only] [--reset-config] [--native]"; exit 0 ;;
	*) echo "unknown flag: $arg" >&2; exit 1 ;;
	esac
done

(( EUID == 0 )) && { echo "don't run as root" >&2; exit 1; }
command -v pacman >/dev/null || { echo "pacman not found" >&2; exit 1; }

pkgs=(
	gcc make pkgconf
	wayland wayland-protocols wlroots0.20 libinput libxkbcommon pixman
	libxcb xcb-util-wm xorg-xwayland
	gtk4 adw-gtk-theme qt6ct qt6-wayland dconf
	pipewire pipewire-pulse pipewire-alsa wireplumber
	xdg-desktop-portal xdg-desktop-portal-wlr xdg-desktop-portal-gtk
	xdg-utils xdg-user-dirs gnome-keyring libsecret upower
	bubblewrap slurp grim wl-clipboard dbus
	noctalia foot luciole
	ttf-jetbrains-mono-nerd noto-fonts-emoji
)

grep -qi 10de /sys/bus/pci/devices/*/vendor 2>/dev/null && pkgs+=(libva-nvidia-driver)
pacman -Si brave-origin-bin >/dev/null 2>&1 && pkgs+=(brave-origin-bin)

pacman -T "${pkgs[@]}" >/dev/null 2>&1 || sudo pacman -S --needed "${pkgs[@]}"

if ! pacman -T brave-origin-bin >/dev/null 2>&1; then
	helper=$(command -v paru || command -v yay || true)
	[[ -n $helper ]] && "$helper" -S --needed brave-origin-bin || echo "install brave-origin-bin from AUR" >&2
fi

(( deps_only )) && exit 0

(( reset_config )) && rm -f "$dir/dwl/config.h"
extra_cflags=""
(( native_build )) && extra_cflags="-march=native"

make -C "$dir/dwl" clean
make -C "$dir/dwl" -j"$(nproc)" EXTRA_CFLAGS="$extra_cflags" all
sudo make -C "$dir/dwl" install

cfg="${XDG_CONFIG_HOME:-$HOME/.config}"
state="${XDG_STATE_HOME:-$HOME/.local/state}"

[[ -f "$cfg/user-dirs.dirs" ]] || ! command -v xdg-user-dirs-update >/dev/null || xdg-user-dirs-update || true
[[ -f "$cfg/xdg-desktop-portal/wlroots-portals.conf" ]] || install -Dm644 "$dir/dwl/wlroots-portals.conf" "$cfg/xdg-desktop-portal/wlroots-portals.conf"
[[ -f "$cfg/xdg-desktop-portal-wlr/config" ]] || install -Dm644 "$dir/dwl/xdg-desktop-portal-wlr.conf" "$cfg/xdg-desktop-portal-wlr/config"

if (( reset_config )) || [[ ! -f "$state/noctalia/settings.toml" ]]; then
	[[ "$dir/noctalia/settings.toml" -ef "$state/noctalia/settings.toml" ]] || install -Dm644 "$dir/noctalia/settings.toml" "$state/noctalia/settings.toml"
fi

if [[ ! -f "$cfg/gtk-3.0/settings.ini" ]]; then
	mkdir -p "$cfg/gtk-3.0"
	printf '[Settings]\ngtk-application-prefer-dark-theme=true\ngtk-theme-name=adw-gtk3-dark\n' >"$cfg/gtk-3.0/settings.ini"
fi

if [[ ! -f "$cfg/gtk-4.0/settings.ini" ]]; then
	mkdir -p "$cfg/gtk-4.0"
	printf '[Settings]\ngtk-application-prefer-dark-theme=true\n' >"$cfg/gtk-4.0/settings.ini"
fi

if [[ ! -f "$cfg/qt6ct/qt6ct.conf" ]]; then
	mkdir -p "$cfg/qt6ct"
	cat >"$cfg/qt6ct/qt6ct.conf" <<EOF
[Appearance]
color_scheme_path=$cfg/qt6ct/colors/noctalia.conf
custom_palette=true
standard_dialogs=xdgdesktopportal
style=Fusion
EOF
fi

if command -v gsettings >/dev/null; then
	cmd="gsettings set org.gnome.desktop.interface color-scheme prefer-dark && gsettings set org.gnome.desktop.interface gtk-theme adw-gtk3-dark"
	if [[ -n "${DBUS_SESSION_BUS_ADDRESS:-}" ]]; then
		sh -c "$cmd" || true
	elif command -v dbus-run-session >/dev/null; then
		dbus-run-session -- sh -c "$cmd" || true
	fi
fi
