#!/bin/sh
# Host test of pick_android() from android/tile/init (no emulator).
set -eu
INIT=$(cd "$(dirname "$0")/../android/tile" && pwd)/init
[ -f "$INIT" ] || { echo "FAIL no $INIT"; exit 1; }
# Isolate just the function
F=$(mktemp)
sed -n '/^pick_android()/,/^}$/p' "$INIT" > "$F"
# shellcheck: function uses /mnt/ipod
pass=0
fail=0
ok() { pass=$((pass+1)); echo "PASS $1"; }
bad() { fail=$((fail+1)); echo "FAIL $1 (got: $2)"; }

run() { # args: desc expected setup-fn
    desc=$1; exp=$2; shift 2
    t=$(mktemp -d)
    mkdir -p "$t/Android" "$t/Sailfish"
    ( cd "$t" && eval "$1" )
    got=$(mntipod="$t" sh -c '
        pick_android() { :; }
        . "$1"
        # rewrite paths by wrapping: temporarily alias /mnt/ipod
        # re-source with a patched copy
    ' _ "$F" 2>/dev/null || true)
    # Use a patched copy of the function
    P=$(mktemp)
    sed "s#/mnt/ipod#$t#g" "$F" > "$P"
    got=$(. "$P"; pick_android "$3" 2>/dev/null || true)
    # third arg is optional path to pick_android
    rm -f "$P"
    rm -rf "$t"
}

# Redefine run more clearly
check() {
    desc=$1; exp=$2; path=${3:-}; body=$4
    t=$(mktemp -d)
    mkdir -p "$t/Android" "$t/Sailfish"
    eval "$body"
    P=$(mktemp)
    sed "s#/mnt/ipod#$t#g" "$F" > "$P"
    # shellcheck disable=SC1090
    got=$(. "$P"; pick_android "$path" || true)
    rm -f "$P"
    rm -rf "$t"
    if [ "$got" = "$exp" ]; then ok "$desc"
    else bad "$desc" "$got"; fi
}

check "one android-*.sqfs" "Android/android-1.6.sqfs" "" '
    touch "$t/Android/android-1.6.sqfs"
'
check "only android.sqfs" "Android/android.sqfs" "" '
    touch "$t/Android/android.sqfs"
'
check "two images, no default, empty" "" "" '
    touch "$t/Android/android-1.6.sqfs" "$t/Android/android-2.2.sqfs"
'
check "two images, .autostart name" "Android/android-2.2.sqfs" "" '
    touch "$t/Android/android-1.6.sqfs" "$t/Android/android-2.2.sqfs"
    echo android-2.2.sqfs > "$t/Android/.autostart"
'
check "two images, .autostart full path" "Android/android-1.6.sqfs" "" '
    touch "$t/Android/android-1.6.sqfs" "$t/Android/android-2.2.sqfs"
    echo Android/android-1.6.sqfs > "$t/Android/.autostart"
'
check "explicit path wins" "Android/android-2.2.sqfs" "android-2.2.sqfs" '
    touch "$t/Android/android-1.6.sqfs" "$t/Android/android-2.2.sqfs"
    echo android-1.6.sqfs > "$t/Android/.autostart"
'
check "explicit full path" "Android/android-1.6.sqfs" "Android/android-1.6.sqfs" '
    touch "$t/Android/android-1.6.sqfs" "$t/Android/android-2.2.sqfs"
'
# a tile names one image: that one or none (PID 1 says it is missing), never another
check "missing explicit: none, not the .autostart one" "" "nope.sqfs" '
    touch "$t/Android/android-1.6.sqfs" "$t/Android/android-2.2.sqfs"
    echo android-2.2.sqfs > "$t/Android/.autostart"
'
check "no images" "" "" '
    true
'
check "autostart missing file, one other image" "Android/android-1.6.sqfs" "" '
    touch "$t/Android/android-1.6.sqfs"
    echo android-9.9.sqfs > "$t/Android/.autostart"
'

rm -f "$F"
echo "pick_android_test: $pass passed, $fail failed"
[ "$fail" = 0 ]
