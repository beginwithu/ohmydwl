.POSIX:
.SUFFIXES:

include config.mk

# flags for compiling
DWLCPPFLAGS = -I. -DWLR_USE_UNSTABLE -D_POSIX_C_SOURCE=200809L \
	-DVERSION=\"$(VERSION)\" $(XWAYLAND) $(CPPFLAGS)
DWLDEVCFLAGS = -Wpedantic -Wall -Wextra -Wdeclaration-after-statement \
	-Wno-unused-parameter -Wshadow -Wunused-macros -Werror=strict-prototypes \
	-Werror=implicit -Werror=return-type -Werror=incompatible-pointer-types \
	-Wfloat-conversion

# CFLAGS / LDFLAGS
PKGS      = wayland-server xkbcommon libinput pixman-1 $(XLIBS)
DWLCFLAGS = `$(PKG_CONFIG) --cflags $(PKGS)` $(WLR_INCS) $(DWLCPPFLAGS) $(DWLDEVCFLAGS) $(CFLAGS)
LDLIBS    = `$(PKG_CONFIG) --libs $(PKGS)` $(WLR_LIBS) -lm $(LIBS)
PICKERPKGS   = gtk4 wayland-client
PICKERCFLAGS = `$(PKG_CONFIG) --cflags $(PICKERPKGS)` -I. $(DWLDEVCFLAGS) $(CFLAGS)
PICKERLIBS   = `$(PKG_CONFIG) --libs $(PICKERPKGS)` $(LIBS)

all: dwl ohmydwl-share-picker
dwl: dwl.c client.h config.h ime.h util.h config.mk cursor-shape-v1-protocol.h \
	ext-image-copy-capture-v1-protocol.h \
	pointer-constraints-unstable-v1-protocol.h wlr-layer-shell-unstable-v1-protocol.h \
	wlr-output-power-management-unstable-v1-protocol.h xdg-shell-protocol.h \
	dwl-ipc-unstable-v2-protocol.h dwl-ipc-unstable-v2-protocol.c
	$(CC) dwl.c dwl-ipc-unstable-v2-protocol.c $(DWLCFLAGS) $(LDFLAGS) $(LDLIBS) -o $@

ohmydwl-share-picker: share-picker.c config.mk \
	ext-foreign-toplevel-list-v1-client-protocol.h \
	ext-foreign-toplevel-list-v1-protocol.c \
	ext-image-capture-source-v1-client-protocol.h \
	ext-image-capture-source-v1-protocol.c \
	ext-image-copy-capture-v1-client-protocol.h \
	ext-image-copy-capture-v1-protocol.c
	$(CC) share-picker.c \
		ext-foreign-toplevel-list-v1-protocol.c \
		ext-image-capture-source-v1-protocol.c \
		ext-image-copy-capture-v1-protocol.c \
		$(PICKERCFLAGS) $(LDFLAGS) $(PICKERLIBS) -o $@

# wayland-scanner is a tool which generates C headers and rigging for Wayland
# protocols, which are specified in XML. wlroots requires you to rig these up
# to your build system yourself and provide them in the include path.
WAYLAND_SCANNER   = `$(PKG_CONFIG) --variable=wayland_scanner wayland-scanner`
WAYLAND_PROTOCOLS = `$(PKG_CONFIG) --variable=pkgdatadir wayland-protocols`

cursor-shape-v1-protocol.h:
	$(WAYLAND_SCANNER) enum-header \
		$(WAYLAND_PROTOCOLS)/staging/cursor-shape/cursor-shape-v1.xml $@
ext-image-copy-capture-v1-protocol.h:
	$(WAYLAND_SCANNER) enum-header \
		$(WAYLAND_PROTOCOLS)/staging/ext-image-copy-capture/ext-image-copy-capture-v1.xml $@
pointer-constraints-unstable-v1-protocol.h:
	$(WAYLAND_SCANNER) enum-header \
		$(WAYLAND_PROTOCOLS)/unstable/pointer-constraints/pointer-constraints-unstable-v1.xml $@
wlr-layer-shell-unstable-v1-protocol.h:
	$(WAYLAND_SCANNER) enum-header \
		protocols/wlr-layer-shell-unstable-v1.xml $@
wlr-output-power-management-unstable-v1-protocol.h:
	$(WAYLAND_SCANNER) server-header \
		protocols/wlr-output-power-management-unstable-v1.xml $@
xdg-shell-protocol.h:
	$(WAYLAND_SCANNER) server-header \
		$(WAYLAND_PROTOCOLS)/stable/xdg-shell/xdg-shell.xml $@
dwl-ipc-unstable-v2-protocol.h:
	$(WAYLAND_SCANNER) server-header \
		protocols/dwl-ipc-unstable-v2.xml $@
dwl-ipc-unstable-v2-protocol.c:
	$(WAYLAND_SCANNER) private-code \
		protocols/dwl-ipc-unstable-v2.xml $@
ext-foreign-toplevel-list-v1-client-protocol.h:
	$(WAYLAND_SCANNER) client-header \
		$(WAYLAND_PROTOCOLS)/staging/ext-foreign-toplevel-list/ext-foreign-toplevel-list-v1.xml $@
ext-foreign-toplevel-list-v1-protocol.c:
	$(WAYLAND_SCANNER) private-code \
		$(WAYLAND_PROTOCOLS)/staging/ext-foreign-toplevel-list/ext-foreign-toplevel-list-v1.xml $@
ext-image-capture-source-v1-client-protocol.h:
	$(WAYLAND_SCANNER) client-header \
		$(WAYLAND_PROTOCOLS)/staging/ext-image-capture-source/ext-image-capture-source-v1.xml $@
ext-image-capture-source-v1-protocol.c:
	$(WAYLAND_SCANNER) private-code \
		$(WAYLAND_PROTOCOLS)/staging/ext-image-capture-source/ext-image-capture-source-v1.xml $@
ext-image-copy-capture-v1-client-protocol.h:
	$(WAYLAND_SCANNER) client-header \
		$(WAYLAND_PROTOCOLS)/staging/ext-image-copy-capture/ext-image-copy-capture-v1.xml $@
ext-image-copy-capture-v1-protocol.c:
	$(WAYLAND_SCANNER) private-code \
		$(WAYLAND_PROTOCOLS)/staging/ext-image-copy-capture/ext-image-copy-capture-v1.xml $@

config.h:
	cp config.def.h $@
clean:
	rm -f dwl ohmydwl-share-picker *.o *-protocol.h *-protocol.c

dist: clean
	mkdir -p dwl-$(VERSION)
	cp -R Makefile client.h config.def.h config.mk protocols \
		dwl.1 dwl.c share-picker.c ime.h util.h dwl.desktop ohmydwl \
		wlroots-portals.conf xdg-desktop-portal-wlr.conf dwl-$(VERSION)
	tar -caf dwl-$(VERSION).tar.gz dwl-$(VERSION)
	rm -rf dwl-$(VERSION)

install: dwl ohmydwl-share-picker
	mkdir -p $(DESTDIR)$(PREFIX)/bin
	rm -f $(DESTDIR)$(PREFIX)/bin/dwl $(DESTDIR)$(PREFIX)/bin/ohmydwl \
		$(DESTDIR)$(PREFIX)/bin/ohmydwl-share-picker
	cp -f dwl $(DESTDIR)$(PREFIX)/bin/dwl
	chmod 755 $(DESTDIR)$(PREFIX)/bin/dwl
	cp -f ohmydwl $(DESTDIR)$(PREFIX)/bin/ohmydwl
	chmod 755 $(DESTDIR)$(PREFIX)/bin/ohmydwl
	cp -f ohmydwl-share-picker $(DESTDIR)$(PREFIX)/bin/ohmydwl-share-picker
	chmod 755 $(DESTDIR)$(PREFIX)/bin/ohmydwl-share-picker
	mkdir -p $(DESTDIR)$(MANDIR)/man1
	cp -f dwl.1 $(DESTDIR)$(MANDIR)/man1
	chmod 644 $(DESTDIR)$(MANDIR)/man1/dwl.1
	mkdir -p $(DESTDIR)/usr/share/wayland-sessions
	cp -f dwl.desktop $(DESTDIR)/usr/share/wayland-sessions/dwl.desktop
	chmod 644 $(DESTDIR)/usr/share/wayland-sessions/dwl.desktop
	mkdir -p $(DESTDIR)$(DATADIR)/xdg-desktop-portal
	cp -f wlroots-portals.conf $(DESTDIR)$(DATADIR)/xdg-desktop-portal/wlroots-portals.conf
	chmod 644 $(DESTDIR)$(DATADIR)/xdg-desktop-portal/wlroots-portals.conf
	mkdir -p $(DESTDIR)/etc/xdg/xdg-desktop-portal-wlr
	cp -f xdg-desktop-portal-wlr.conf $(DESTDIR)/etc/xdg/xdg-desktop-portal-wlr/config
	chmod 644 $(DESTDIR)/etc/xdg/xdg-desktop-portal-wlr/config
uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/dwl $(DESTDIR)$(PREFIX)/bin/ohmydwl \
		$(DESTDIR)$(PREFIX)/bin/ohmydwl-share-picker \
		$(DESTDIR)$(MANDIR)/man1/dwl.1 \
		$(DESTDIR)/usr/share/wayland-sessions/dwl.desktop \
		$(DESTDIR)$(DATADIR)/xdg-desktop-portal/wlroots-portals.conf \
		$(DESTDIR)/etc/xdg/xdg-desktop-portal-wlr/config
