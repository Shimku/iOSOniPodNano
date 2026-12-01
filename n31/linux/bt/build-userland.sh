#!/bin/sh
# Builds the Bluetooth userland for Linux on the iPod nano 7G, static, with
# the same musl and compiler as the rest (tools/musl-cc):
#   expat, zlib, D-Bus (dbus-daemon, libdbus), libffi, PCRE2, GLib, SBC, alsa-lib
#   (headers and the static library bluez-alsa builds against), BlueZ
#   (bluetoothd), bluez-alsa (bluealsa).
# Every source is downloaded at a fixed version and checked by SHA-256
# (bt/sources.txt); nothing from them is kept in this repository.
# Usage: bt/build-userland.sh OUT DLDIR SYSROOT CROSS
# Result: OUT/btroot (DESTDIR tree, prefix /usr) and OUT/bt-built.
set -eu
OUT=$1; DL=$2; SYSROOT=$3; CROSS=$4
HERE=$(cd "$(dirname "$0")" && pwd)
LINUXDIR=$(dirname "$HERE")
SRC=$OUT/btsrc
ROOT=$OUT/btroot
TOOLS=$OUT/bttools
JOBS=${JOBS:-$(nproc)}
HOSTT=arm-linux-musleabi
mkdir -p "$SRC" "$ROOT" "$TOOLS" "$DL"

# ---- cross tools: arm-linux-musleabi-* around the bare-metal GCC + musl ----
# -pthread: threads are in musl's libc; GCC 14 makes some old code errors;
# GLib needs int-sized enums as on Linux (the bare-metal GCC defaults to short).
cat > "$TOOLS/$HOSTT-gcc" <<EOT
#!/bin/sh
for a in "\$@"; do
    shift
    case "\$a" in -pthread) continue ;; esac
    set -- "\$@" "\$a"
done
SYSROOT=$SYSROOT CROSS=$CROSS exec $LINUXDIR/tools/musl-cc -Wno-error=incompatible-pointer-types \\
    -fno-short-enums -Wl,--no-enum-size-warning \\
    -I$ROOT/usr/include "\$@" -L$ROOT/usr/lib
EOT
chmod +x "$TOOLS/$HOSTT-gcc"
ln -sf "$HOSTT-gcc" "$TOOLS/$HOSTT-cc"
cat > "$TOOLS/$HOSTT-cpp" <<EOT
#!/bin/sh
exec $TOOLS/$HOSTT-gcc -E "\$@"
EOT
chmod +x "$TOOLS/$HOSTT-cpp"
for t in ar ranlib strip nm ld objcopy objdump readelf; do
    ln -sf "$(command -v ${CROSS}$t)" "$TOOLS/$HOSTT-$t"
done
export PATH="$TOOLS:$PATH"
export PKG_CONFIG_LIBDIR="$ROOT/usr/lib/pkgconfig:$ROOT/usr/share/pkgconfig"
export PKG_CONFIG_SYSROOT_DIR="$ROOT"
export PKG_CONFIG_PATH=
export CC=$HOSTT-gcc AR=$HOSTT-ar RANLIB=$HOSTT-ranlib STRIP=$HOSTT-strip
# the machine this runs on (autoconf's --build): unchanged on Linux; on a Mac,
# "arm64-linux-gnu" is not a name old config.sub scripts know
case "$(uname -s)" in
Darwin) BUILDT=$(uname -m | sed 's/^arm64$/aarch64/')-apple-darwin ;;
*) BUILDT=$(uname -m)-linux-gnu ;;
esac
CF="--host=$HOSTT --build=$BUILDT --prefix=/usr --sysconfdir=/etc --localstatedir=/var --disable-shared --enable-static"

fetch() {   # name url sha256 [dir]
    f="$DL/$1"
    if [ ! -s "$f" ]; then curl -sSLf -o "$f.part" "$2" && mv "$f.part" "$f"; fi
    echo "$3  $f" | sha256sum -c --quiet - || { echo "bad checksum: $f" >&2; rm -f "$f"; exit 1; }
}
unpack() {  # name dir
    [ -d "$SRC/$2" ] && return 0
    tar -xf "$DL/$1" -C "$SRC"
}
step() { echo "== bt userland: $1"; }
stamp() { [ -f "$SRC/.$1" ]; }
done_() { touch "$SRC/.$1"; }

while read -r name url sha dir; do
    case "$name" in ''|\#*) continue ;; esac
    fetch "$name" "$url" "$sha"
    unpack "$name" "$dir"
done < "$HERE/sources.txt"

if ! stamp expat; then step expat
    cd "$SRC/expat-2.6.4"; ./configure $CF --without-docbook --without-examples --without-tests --without-xmlwf >/dev/null
    make -j"$JOBS" >/dev/null; make install DESTDIR="$ROOT" >/dev/null; done_ expat; fi

if ! stamp dbus; then step dbus
    cd "$SRC/dbus-1.14.10"; ./configure $CF --disable-systemd --disable-selinux --disable-libaudit \
        --disable-tests --disable-doxygen-docs --disable-xml-docs --disable-ducktype-docs \
        --without-x --disable-x11-autolaunch --disable-launchd --disable-modular-tests \
        --disable-inotify --with-dbus-user=root --with-system-socket=/run/dbus/system_bus_socket \
        --with-system-pid-file=/run/dbus/pid >/dev/null
    make -j"$JOBS" >/dev/null; make install DESTDIR="$ROOT" >/dev/null; done_ dbus; fi

if ! stamp zlib; then step zlib
    cd "$SRC/zlib-1.3.1"; CHOST=$HOSTT ./configure --prefix=/usr --static >/dev/null
    make -j"$JOBS" libz.a >/dev/null; make install DESTDIR="$ROOT" >/dev/null; done_ zlib; fi

if ! stamp libffi; then step libffi
    cd "$SRC/libffi-3.4.6"; ./configure $CF --disable-docs --disable-multi-os-directory >/dev/null
    make -j"$JOBS" >/dev/null; make install DESTDIR="$ROOT" >/dev/null; done_ libffi; fi

if ! stamp pcre2; then step pcre2
    cd "$SRC/pcre2-10.44"; ./configure $CF --disable-pcre2grep-jit --disable-jit --enable-pcre2-8 \
        --disable-pcre2-16 --disable-pcre2-32 >/dev/null
    make -j"$JOBS" >/dev/null; make install DESTDIR="$ROOT" >/dev/null; done_ pcre2; fi

if ! stamp glib; then step glib
    cat > "$SRC/meson-cross.txt" <<EOT
[binaries]
c = '$TOOLS/$HOSTT-gcc'
ar = '$TOOLS/$HOSTT-ar'
strip = '$TOOLS/$HOSTT-strip'
pkg-config = 'pkg-config'
[host_machine]
system = 'linux'
cpu_family = 'arm'
cpu = 'armv7'
endian = 'little'
[properties]
needs_exe_wrapper = true
EOT
    cd "$SRC/glib-2.82.5"; rm -rf _b; meson setup _b --cross-file "$SRC/meson-cross.txt" \
        --prefix=/usr --sysconfdir=/etc --localstatedir=/var --default-library=static \
        --buildtype=minsize --wrap-mode=nodownload -Dtests=false -Dintrospection=disabled -Dnls=disabled \
        -Dselinux=disabled -Dxattr=false -Dlibmount=disabled -Dman-pages=disabled \
        -Ddocumentation=false -Dsysprof=disabled -Dglib_debug=disabled -Dlibelf=disabled \
        -Dinstalled_tests=false -Dbsymbolic_functions=false >/dev/null
    meson compile -C _b >/dev/null; DESTDIR="$ROOT" meson install -C _b >/dev/null; done_ glib; fi

if ! stamp sbc; then step sbc
    cd "$SRC/sbc-2.0"; ./configure $CF --disable-tester --disable-tools >/dev/null
    make -j"$JOBS" >/dev/null; make install DESTDIR="$ROOT" >/dev/null; done_ sbc; fi

if ! stamp alsa; then step alsa-lib
    cd "$SRC/alsa-lib-1.2.12"; ./configure $CF --disable-python --disable-topology \
        --disable-ucm --disable-alisp --disable-old-symbols --without-debug >/dev/null
    make -j"$JOBS" >/dev/null; make install DESTDIR="$ROOT" >/dev/null; done_ alsa; fi

if ! stamp bluez; then step bluez
    # musl has MAX_INPUT only in linux/limits.h; BAP, BASS and ASHA stay in
    # (5.79 does not link without them), unused without LE
    cd "$SRC/bluez-5.79"; CPPFLAGS=-DMAX_INPUT=255 ./configure $CF --disable-udev --disable-systemd --disable-cups \
        --disable-obex --disable-client --disable-manpages --disable-monitor --disable-tools \
        --disable-mesh --disable-midi --disable-hog --disable-hid --disable-network \
        --disable-mcp --disable-vcp --disable-micp --disable-ccp \
        --disable-csip --enable-a2dp --enable-avrcp --disable-datafiles --enable-library \
        --with-dbusconfdir=/etc >/dev/null
    make -j"$JOBS" >/dev/null
    make install-libLTLIBRARIES install-pkgincludeHEADERS install-pkgconfigDATA DESTDIR="$ROOT" >/dev/null
    install -D -m755 src/bluetoothd "$ROOT/usr/libexec/bluetooth/bluetoothd"
    install -D -m644 src/bluetooth.conf "$ROOT/etc/dbus-1/system.d/bluetooth.conf"
    done_ bluez; fi

if ! stamp bluealsa; then step bluez-alsa
    cd "$SRC/bluez-alsa-4.3.1"; { [ -x configure ] || autoreconf -fi >/dev/null 2>&1; }
    ./configure $CF --disable-aplay --enable-cli --disable-rfcomm --disable-hcitop \
        --disable-ctl --disable-test --disable-manpages --with-bluealsauser=root \
        --with-alsaplugindir=/usr/lib/alsa-lib >/dev/null
    make -j"$JOBS" -C src >/dev/null; make -C utils/cli -j"$JOBS" >/dev/null
    install -D -m755 src/bluealsa "$ROOT/usr/bin/bluealsa"
    install -D -m755 utils/cli/bluealsa-cli "$ROOT/usr/bin/bluealsa-cli"
    install -D -m644 src/bluealsa.conf "$ROOT/etc/dbus-1/system.d/bluealsa.conf"
    done_ bluealsa; fi

for f in usr/bin/dbus-daemon usr/bin/dbus-send usr/libexec/bluetooth/bluetoothd usr/bin/bluealsa usr/bin/bluealsa-cli; do
    $HOSTT-strip "$ROOT/$f"
done
touch "$OUT/bt-built"
echo "== bt userland: done"
