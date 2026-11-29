#!/bin/sh
exec >/dev/null 2>&1

# Clipboard
wl-paste --type text --watch cliphist store &
wl-clip-persist --clipboard regular --reconnect-tries 0 &

