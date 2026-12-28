#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
set -eu

test_dir=$(mktemp -d)
trap 'rm -rf "$test_dir"' EXIT
export WOC_SOURCE_DIR="$test_dir/source"
export WOC_PROFILE_DIR="$test_dir/installed"
export WOC_LOCAL_CONF="$test_dir/fullmap-map.local.conf"
mkdir -p "$WOC_SOURCE_DIR/masks" "$WOC_PROFILE_DIR"
cp vehicles/F40.conf vehicles/ID7.conf "$WOC_SOURCE_DIR/"
mask=F40-816x336.r8
printf 'fullview_profile = ID7\n' > "$WOC_LOCAL_CONF"

reject_install() {
    if sh patch/fullview-profile.sh install F40 > "$test_dir/error" 2>&1; then
        echo "installed F40 without its required silhouette" >&2
        exit 1
    fi
    grep -qx 'fullview_profile = ID7' "$WOC_LOCAL_CONF"
}

reject_install
printf 'truncated\n' > "$WOC_SOURCE_DIR/masks/$mask"
reject_install
cp "vehicles/masks/$mask" "$WOC_SOURCE_DIR/masks/$mask"
touch "$WOC_PROFILE_DIR/masks"
reject_install
rm "$WOC_PROFILE_DIR/masks"

sh patch/fullview-profile.sh install F40 > "$test_dir/install"
grep -qx 'fullview_profile = F40' "$WOC_LOCAL_CONF"
cmp "vehicles/F40.conf" "$WOC_PROFILE_DIR/F40.conf"
cmp "vehicles/ID7.conf" "$WOC_PROFILE_DIR/ID7.conf"
cmp "vehicles/masks/$mask" "$WOC_PROFILE_DIR/masks/$mask"
echo "F40 installer: missing, truncated and unwritable masks leave ID7 selected; complete payload works"
