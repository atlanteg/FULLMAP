#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Robert Nisipeanu
# collect-logs.sh — gather what a report of the map on the cluster needs into
# one archive, to send back. Run it on the head unit as root:
#
#   sh /var/opt/fullmap-map/current/collect-logs.sh [-o <folder>] [--support]
#
# It writes woc-logs-<UTC date and time>.tar.gz into the folder (/tmp by
# default) and prints its path: both tools' log files (with their .1), the
# journal lines the journal service keeps (journal.log and its rotations),
# the renderer's, capture's and speed reader's status files, this boot's
# journal of the tools and of carplay (what the journal still holds), the list of boots,
# the carplay patch probe (where its edit sites are in this carplay), the
# tools' folders, their local settings, the time and the uptime,
# wifi.txt: CarPlay's Wi-Fi band as patchd last read it, each P2P
# interface's /proc/net/dev counters and the kernel's last 802.1X and DHCP
# lines for them, the aapd patch's status (aapd_patch.js status: its build,
# edits and backups, and the cluster coding), and what logs_extra.js reads:
# the patch records, the aapd boot recovery's state, the restart records the
# boot step kept, the cluster coding's
# KI_KOMBI_VARIANT, the deploy tool's versions and state, a short summary,
# a one-off CPU/memory snapshot, recognised Wi-Fi failures, and BMW's restart
# records, recmgr's crash table and the list of kept core dumps (root's to
# read: the logs service gets them from the snapshot its firewall unit takes
# as root, in SNAPSHOT; run by root, it takes them itself). Anything missing
# is left out. --support keeps a small set of bounded excerpts for upload.
# It changes nothing on the unit but the archive.
# POSIX sh, for the unit's shell.
set -u
umask 077

PROC_NET_DEV=${WOC_PROC_NET_DEV:-/proc/net/dev}
WIFI_BAND=${WOC_WIFI_FILE:-/dev/shm/fullmap-map/wifi-band.json}
SNAPSHOT=${WOC_LOGS_SNAPSHOT:-/run/fullmap-map-logs}

OUTDIR=/tmp
SUPPORT=0
while [ $# -gt 0 ]; do
    case "$1" in
        -o)
            [ -n "${2:-}" ] || exit 2
            OUTDIR=$2
            shift 2
            ;;
        --support)
            SUPPORT=1
            shift
            ;;
        *)
            echo "usage: collect-logs.sh [-o <folder>] [--support]" >&2
            exit 2
            ;;
    esac
done

STAMP=$(date -u +%Y%m%dT%H%M%SZ)
NAME=woc-logs-$STAMP
OUT=$OUTDIR/$NAME.tar.gz
PART=$OUTDIR/.$NAME.tar.gz.part
STAGE=$(mktemp -d /tmp/woc-logs.XXXXXX) || { echo "collect-logs: cannot make a folder in /tmp" >&2; exit 1; }
trap 'rm -rf "$STAGE"; rm -f "$PART"' EXIT
trap 'exit 1' INT TERM
DIR=$STAGE/$NAME
mkdir -p "$DIR"

HERE=$(cd "$(dirname "$0")" 2>/dev/null && pwd)
NODE=$(command -v node || echo /usr/bin/node)
# Sample before the log reads, probes and compression can affect the load.
if [ -f "$HERE/logs_extra.js" ]; then
    "$NODE" "$HERE/logs_extra.js" processes "$DIR" > /dev/null 2>&1
fi

# copy SRC DEST_NAME: a regular file (never a link), silently skipped otherwise
copy() {
    if [ -f "$1" ] && [ ! -L "$1" ]; then
        cat "$1" > "$DIR/$2" 2>/dev/null || rm -f "$DIR/$2"
    fi
}

for tool in cluster-render fullmap-map; do
    for f in "$tool.log" "$tool.log.1"; do
        copy "${WOC_LOGS_ROOT:-}/var/opt/$tool/log/$f" "$f"
    done
    copy "/var/opt/$tool/$tool.local.conf" "$tool.local.conf"
done
for f in /var/opt/fullmap-map/journal/journal.log*; do
    copy "$f" "kept-${f##*/}"
done
copy /var/opt/fullmap-map/boot-recovery.json boot-recovery.json
copy /var/opt/fullmap-map/shutdown boot-recovery-shutdown
copy "${WOC_LOGS_ROOT:-}/var/opt/fullmap-map/state/fullmap-map.state.conf.panel_lock" fullscreen-protection.txt

for f in "${WOC_LOGS_ROOT:-}"/run/cluster-render/*; do
    copy "$f" "run-cluster-render-${f##*/}"
done
for f in status.json probe.txt; do
    copy "${WOC_LOGS_ROOT:-}/run/fullmap-map/$f" "run-fullmap-map-$f"
done
copy "${WOC_LOGS_ROOT:-}/run/fullmap-map-speed/status.json" run-fullmap-map-speed-status.json

if command -v journalctl >/dev/null 2>&1; then
    for unit in cluster-render fullmap-map fullmap-map-patchd fullmap-map-bc-feed fullmap-map-boot fullmap-map-recovery \
            fullmap-map-capture fullmap-map-journal fullmap-map-journal.timer fullmap-map-logs \
            fullmap-map-logs-fw carplay; do
        journalctl -b -o short-precise --no-pager -u "$unit" > "$DIR/journal-$unit.txt" 2>/dev/null
    done
    journalctl --list-boots --no-pager > "$DIR/boots.txt" 2>/dev/null
    # Use time since boot for the speed reader and renderer so their startup
    # messages match map-transitions.jsonl even when the MGU's date jumps.
    journalctl -b -o short-monotonic --no-pager -u fullmap-map-speed \
        > "$DIR/journal-fullmap-map-speed.txt" 2>/dev/null
    journalctl -b -o short-monotonic --no-pager -n 300 -u cluster-render \
        > "$DIR/journal-cluster-render-monotonic.txt" 2>/dev/null
fi

MAP_LOG=${WOC_LOGS_ROOT:-}/var/opt/fullmap-map/log/fullmap-map.log
{
    for log in "$MAP_LOG.1" "$MAP_LOG"; do
        if [ -f "$log" ] && [ ! -L "$log" ]; then
            sed -n 's/^[^ ]* [^ ]* I map transition: //p' "$log"
        fi
    done
} | tail -n 96 > "$DIR/map-transitions.jsonl"

if [ -f "$HERE/carplay_patch.js" ]; then
    "$NODE" "$HERE/carplay_patch.js" probe > "$DIR/carplay-probe.txt" 2>&1
fi
if [ -f "$HERE/aapd_patch.js" ]; then
    "$NODE" "$HERE/aapd_patch.js" status > "$DIR/aapd-status.txt" 2>&1
fi
if [ -f "$HERE/logs_extra.js" ]; then
    if [ "$(id -u 2>/dev/null)" = 0 ]; then
        "$NODE" "$HERE/logs_extra.js" snapshot "$DIR" > /dev/null 2>&1
    else
        for f in "$SNAPSHOT"/*; do
            copy "$f" "${f##*/}"
        done
    fi
fi

ls -l /var/opt/cluster-render /var/opt/fullmap-map /var/opt/fullmap-map/journal /var/opt/fullmap-map/saved > "$DIR/ls.txt" 2>&1

# The kernel's lines for the P2P interfaces: the journal's (the logs
# service's group reads it), else dmesg's.
P2P_LINES='(802_1X|DHCP)\[p2p-'
{
    echo "-- CarPlay Wi-Fi band (patchd, $WIFI_BAND)"
    cat "$WIFI_BAND" 2>/dev/null || echo "(none)"
    echo "-- P2P interfaces in $PROC_NET_DEV"
    grep -E '^ *p2p-[^:]*:' "$PROC_NET_DEV" 2>/dev/null || echo "(none)"
    echo "-- 802.1X and DHCP lines for P2P interfaces (the last 60)"
    LINES=$(journalctl -k -b -o short-precise --no-pager 2>/dev/null | grep -E "$P2P_LINES" | tail -n 60)
    [ -n "$LINES" ] || LINES=$(dmesg 2>/dev/null | grep -E "$P2P_LINES" | tail -n 60)
    if [ -n "$LINES" ]; then echo "$LINES"; else echo "(none)"; fi
} > "$DIR/wifi.txt"

{
    echo "date: $(date 2>/dev/null)"
    echo "utc: $(date -u 2>/dev/null)"
    echo "uptime: $(uptime 2>/dev/null)"
} > "$DIR/time.txt"

if [ -f "$HERE/logs_extra.js" ]; then
    "$NODE" "$HERE/logs_extra.js" report "$DIR" > /dev/null 2>&1
fi

# The regular export keeps all collected files. For upload, keep the summary,
# current state and recent evidence from the most relevant logs. Record
# truncation so a developer can tell what the shorter archive covers.
support_archive() {
    SUPPORT_DIR=$1/$NAME
    mkdir -p "$SUPPORT_DIR" || return 1
    SCOPE=$SUPPORT_DIR/support-scope.txt
    printf '%s\n' 'Compact FULLMAP support report. Use Save logs for the complete diagnostic archive.' > "$SCOPE" || return 1
    while read -r filename cap mode; do
        src=$DIR/$filename
        dst=$SUPPORT_DIR/$filename
        [ -f "$src" ] && [ ! -L "$src" ] || continue
        size=$(wc -c < "$src") || return 1
        cap=$((cap / $2))
        if [ "$size" -le "$cap" ]; then
            cat "$src" > "$dst" || return 1
        else
            case "$mode" in
                head) head -c "$cap" "$src" > "$dst" || return 1 ;;
                tail) tail -c "$cap" "$src" | sed '1d' > "$dst" || return 1 ;;
            esac
            if [ -f "$dst" ]; then
                printf '%s: %s excerpt from %d bytes\n' "$filename" "$mode" "$size" >> "$SCOPE" || return 1
            else
                printf '%s: omitted (%d bytes, kept whole only)\n' "$filename" "$size" >> "$SCOPE" || return 1
            fi
        fi
    done <<'SUPPORT_FILES'
0-summary.txt 8192 head
time.txt 1024 head
coding.txt 1024 head
fullscreen-protection.txt 1024 head
run-fullmap-map-status.json 4096 whole
run-fullmap-map-speed-status.json 3072 whole
map-transitions.jsonl 16384 tail
fullmap-map.log 12288 tail
cluster-render.log 6144 tail
journal-cluster-render-monotonic.txt 8192 tail
journal-fullmap-map-patchd.txt 6144 tail
journal-fullmap-map-bc-feed.txt 4096 tail
journal-fullmap-map-speed.txt 4096 head
journal-fullmap-map-boot.txt 4096 tail
journal-fullmap-map-logs.txt 1536 tail
journal-carplay.txt 6144 tail
carplay-probe.txt 3072 head
aapd-status.txt 3072 head
wifi.txt 4096 tail
wifi-power.txt 3072 tail
SUPPORT_FILES
}

pack() {
    tar -cf "$STAGE/$NAME.tar" -C "$1" "$NAME" 2>/dev/null && gzip -c "$STAGE/$NAME.tar" > "$PART"
}

if [ "$SUPPORT" -eq 1 ]; then
    # Cap the actual gzip size even when logs contain hard-to-compress lines.
    fits=0
    for divisor in 1 2 4 8; do
        if ! support_archive "$STAGE/support-$divisor" "$divisor" || ! pack "$STAGE/support-$divisor"; then
            break
        fi
        if [ "$(wc -c < "$PART")" -le 49152 ]; then
            fits=1
            break
        fi
    done
    if [ "$fits" -eq 0 ]; then
        echo "collect-logs: could not write a compact support report" >&2
        exit 1
    fi
elif ! pack "$STAGE"; then
    echo "collect-logs: could not pack $OUT" >&2
    exit 1
fi

if ! mv "$PART" "$OUT"; then
    echo "collect-logs: could not write $OUT" >&2
    exit 1
fi
echo "$OUT"
