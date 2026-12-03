#!/usr/bin/env bash
set -euo pipefail

dir=${BASH_SOURCE[0]%/*}
[[ $dir == "${BASH_SOURCE[0]}" ]] && dir=.
dir=$(cd -- "$dir" && pwd)

deps_only=0
reset_config=0

for arg in "$@"; do
	case "$arg" in
	--deps-only) deps_only=1 ;;
	--reset-config) reset_config=1 ;;
	-h|--help)
		echo "usage: ./install.sh [--deps-only] [--reset-config]"
		exit 0
		;;
	*)
		echo "unknown flag: $arg" >&2
		exit 1
		;;
	esac
done

(( EUID == 0 )) && { echo "don't run as root" >&2; exit 1; }
command -v pacman >/dev/null || { echo "pacman not found" >&2; exit 1; }

pkgs=(
	gcc make pkgconf
	wayland wayland-protocols wlroots0.20 libinput libxkbcommon pixman
	libxcb xcb-util-wm xorg-xwayland
	gtk4 pipewire wireplumber
	xdg-desktop-portal xdg-desktop-portal-wlr xdg-desktop-portal-gtk
	gnome-keyring libsecret
	bubblewrap slurp grim wl-clipboard dbus
	noctalia ttf-jetbrains-mono-nerd 
)

if ! pacman -T "${pkgs[@]}" >/dev/null 2>&1; then
	sudo pacman -S --needed "${pkgs[@]}"
fi

(( deps_only )) && exit 0

if (( reset_config )) || [[ ! -f "$dir/dwl/config.h" ]]; then
	rm -f "$dir/dwl/config.h"
fi

make -C "$dir/dwl" clean all
sudo make -C "$dir/dwl" install

cfg="${XDG_CONFIG_HOME:-$HOME/.config}"
state="${XDG_STATE_HOME:-$HOME/.local/state}"

if [[ ! -f "$cfg/xdg-desktop-portal/wlroots-portals.conf" ]]; then
	install -Dm644 "$dir/dwl/wlroots-portals.conf" "$cfg/xdg-desktop-portal/wlroots-portals.conf"
fi

if [[ ! -f "$cfg/xdg-desktop-portal-wlr/config" ]]; then
	install -Dm644 "$dir/dwl/xdg-desktop-portal-wlr.conf" "$cfg/xdg-desktop-portal-wlr/config"
fi

if [[ -f "$dir/noctalia/settings.toml" && ! "$dir/noctalia/settings.toml" -ef "$state/noctalia/settings.toml" ]]; then
	install -Dm644 "$dir/noctalia/settings.toml" "$state/noctalia/settings.toml"
fi
