#!/usr/bin/env bash
set -euo pipefail

# ohmydwl installer for Arch Linux
# Installs required build & runtime dependencies, compiles dwl + ohmydwl-share-picker,
# and installs binaries, session entry, and xdg-desktop-portal configs.

SCRIPT_PATH=${BASH_SOURCE[0]}
REPO_DIR=${SCRIPT_PATH%/*}
[[ $REPO_DIR == "$SCRIPT_PATH" ]] && REPO_DIR=.
REPO_DIR=$(cd -- "$REPO_DIR" && pwd)
DWL_DIR="$REPO_DIR/dwl"

DEPS_ONLY=0
RESET_CONFIG=0

usage() {
	cat <<'EOF'
Usage: ./install.sh [options]

Options:
  --deps-only     Install Arch Linux dependencies only (skip build & install)
  --reset-config  Recreate dwl/config.h from dwl/config.def.h before building
  -h, --help      Show this help message
EOF
}

while (($# > 0)); do
	case "$1" in
	--deps-only)
		DEPS_ONLY=1
		;;
	--reset-config)
		RESET_CONFIG=1
		;;
	-h|--help)
		usage
		exit 0
		;;
	*)
		printf 'Unknown option: %s\n' "$1" >&2
		usage >&2
		exit 1
		;;
	esac
	shift
done

if ((EUID == 0)); then
	printf 'Error: run ./install.sh as a normal user (sudo will be invoked only when needed).\n' >&2
	exit 1
fi

if ! command -v pacman >/dev/null 2>&1; then
	printf 'Error: pacman not found. This installer is designed for Arch Linux.\n' >&2
	exit 1
fi

# Core build, compositor (wlroots 0.20 + XWayland), GTK4 share picker, and portal deps
PKGS=(
	gcc
	make
	pkgconf
	wayland
	wayland-protocols
	wlroots0.20
	libinput
	libxkbcommon
	pixman
	libxcb
	xcb-util-wm
	xorg-xwayland
	gtk4
	pipewire
	wireplumber
	xdg-desktop-portal
	xdg-desktop-portal-wlr
	xdg-desktop-portal-gtk
	bubblewrap
	slurp
	grim
	wl-clipboard
	dbus
	noctalia
)

declare -A installed_map=()
mapfile -t installed_pkgs < <(pacman -Qq "${PKGS[@]}" 2>/dev/null || true)
for pkg in "${installed_pkgs[@]}"; do
	[[ -n $pkg ]] && installed_map["$pkg"]=1
done

missing_pkgs=()
for pkg in "${PKGS[@]}"; do
	[[ -z ${installed_map["$pkg"]+x} ]] && missing_pkgs+=("$pkg")
done

if ((${#missing_pkgs[@]} > 0)); then
	printf '==> Installing missing Arch Linux packages (%d): %s\n' \
		"${#missing_pkgs[@]}" "${missing_pkgs[*]}"
	sudo pacman -S --needed "${missing_pkgs[@]}"
else
	printf '==> All %d Arch Linux dependencies are already installed.\n' "${#PKGS[@]}"
fi

if ((DEPS_ONLY)); then
	printf '==> Done (--deps-only).\n'
	exit 0
fi

if ((RESET_CONFIG)) || [[ ! -f "$DWL_DIR/config.h" ]]; then
	rm -f "$DWL_DIR/config.h"
fi

printf '==> Building dwl and ohmydwl-share-picker...\n'
make -C "$DWL_DIR" clean all

printf '==> Installing binaries, Wayland session, and portal configs...\n'
sudo make -C "$DWL_DIR" install

# Ensure user-level portal configs exist without overwriting custom user edits
XDG_CFG=${XDG_CONFIG_HOME:-"$HOME/.config"}
if [[ ! -f "$XDG_CFG/xdg-desktop-portal/wlroots-portals.conf" ]]; then
	mkdir -p "$XDG_CFG/xdg-desktop-portal"
	cp -f "$DWL_DIR/wlroots-portals.conf" "$XDG_CFG/xdg-desktop-portal/wlroots-portals.conf"
fi
if [[ ! -f "$XDG_CFG/xdg-desktop-portal-wlr/config" ]]; then
	mkdir -p "$XDG_CFG/xdg-desktop-portal-wlr"
	cp -f "$DWL_DIR/xdg-desktop-portal-wlr.conf" "$XDG_CFG/xdg-desktop-portal-wlr/config"
fi

# Copy custom noctalia config to ~/.local/state/noctalia
XDG_STATE=${XDG_STATE_HOME:-"$HOME/.local/state"}
NOCTALIA_SRC="$REPO_DIR/noctalia"
NOCTALIA_DST="$XDG_STATE/noctalia"
if [[ -d "$NOCTALIA_SRC" ]] && [[ ! "$NOCTALIA_SRC" -ef "$NOCTALIA_DST" ]]; then
	printf '==> Copying noctalia config to %s...\n' "$NOCTALIA_DST"
	mkdir -p "$NOCTALIA_DST"
	cp -a "$NOCTALIA_SRC/." "$NOCTALIA_DST/"
fi

printf '==> Installation complete!\n'
printf '    Edit %s/config.def.h (e.g., monitor resolution/Hz), then run ./install.sh --reset-config.\n' "$DWL_DIR"
