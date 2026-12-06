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
	gtk4 adw-gtk-theme qt6ct dconf pipewire wireplumber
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

set_ini_key() {
	local file=$1 section=$2 key=$3 value=$4 tmp
	mkdir -p "${file%/*}"
	if [[ ! -f "$file" ]]; then
		printf '[%s]\n%s=%s\n' "$section" "$key" "$value" >"$file"
		return
	fi
	tmp=$(mktemp "${file}.XXXXXX")
	awk -v section="$section" -v key="$key" -v value="$value" '
		BEGIN { in_sec = 0; seen_sec = 0; updated = 0 }
		/^[[:space:]]*\[.*\][[:space:]]*$/ {
			if (in_sec && !updated) {
				print key "=" value
				updated = 1
			}
			sec = $0
			sub(/^[[:space:]]*\[/, "", sec)
			sub(/\][[:space:]]*$/, "", sec)
			in_sec = (sec == section)
			if (in_sec) seen_sec = 1
			print
			next
		}
		in_sec && index($0, key "=") == 1 {
			print key "=" value
			updated = 1
			next
		}
		{ print }
		END {
			if (in_sec && !updated) {
				print key "=" value
			} else if (!seen_sec) {
				print ""
				print "[" section "]"
				print key "=" value
			}
		}
	' "$file" >"$tmp"
	mv "$tmp" "$file"
}

set_ini_key "$cfg/gtk-3.0/settings.ini" "Settings" "gtk-application-prefer-dark-theme" "true"
set_ini_key "$cfg/gtk-3.0/settings.ini" "Settings" "gtk-theme-name" "adw-gtk3-dark"
set_ini_key "$cfg/gtk-4.0/settings.ini" "Settings" "gtk-application-prefer-dark-theme" "true"

if command -v gsettings >/dev/null 2>&1; then
	gsettings set org.gnome.desktop.interface color-scheme 'prefer-dark' || true
	gsettings set org.gnome.desktop.interface gtk-theme 'adw-gtk3-dark' || true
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
