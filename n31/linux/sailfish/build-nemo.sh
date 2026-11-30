#!/bin/sh
# SPDX-License-Identifier: MIT
# Builds the from-source part of the Sailfish (Nemo) image for the iPod
# nano, nemo-nano.tar.xz, on Linux (x86_64 with qemu-user-static binfmt for
# armhf, or an ARM machine). Run as root:
#
#   sh build-nemo.sh WORKDIR
#
# 1. a Debian trixie armhf build chroot (debootstrap), with Qt 5.15 and the
#    build tools from Debian;
# 2. the open Sailfish OS libraries from github.com/sailfishos and Nemo
#    Mobile's lipstick 1.0 (Sailfish's compositor library on upstream Qt
#    5.15's QtWaylandCompositor), at the commits below, built natively in
#    the chroot (Debian armhf: ARMv7 + VFPv3-D16, no NEON, which the
#    nano's Cortex-A5 runs);
# 3. nano-home and nano-qmlrun (home/, MIT);
# 4. assemble-nemo.py: the runtime files, the image's /init and settings,
#    the apps, into WORKDIR/nemo-nano.tar.xz (sorted, fixed times).
# mksfos.py then puts that and the Debian packages in debs.lock together.
# No Jolla closed software is fetched or used.
set -eu
W=$(mkdir -p "$1" && cd "$1" && pwd)
HERE=$(cd "$(dirname "$0")" && pwd)
C=$W/bchroot
[ -x $C/bin/sh ] || debootstrap --arch=armhf --variant=minbase trixie $C http://deb.debian.org/debian
mkdir -p $C/src $C/stage
grep -q " $C/proc " /proc/mounts || mount -t proc proc $C/proc
chroot $C apt-get install -y -q --no-install-recommends build-essential cmake pkg-config git ca-certificates \
  qtbase5-dev qtbase5-private-dev qtdeclarative5-dev qtdeclarative5-private-dev qtwayland5-dev-tools \
  qtwayland5-private-dev libqt5waylandcompositor5-dev qtwayland5 qml-module-qtwayland-compositor \
  qml-module-qtquick2 qml-module-qtquick-window2 libqt5sensors5-dev libqt5sql5-sqlite qttools5-dev-tools \
  libsystemd-dev libglib2.0-dev libdbus-1-dev libwayland-dev libkf5bluezqt-dev extra-cmake-modules \
  libdconf-dev check autoconf automake libtool libexpat1-dev bison flex libcrypt-dev

# name url commit (tag)
while read -r n u c; do
	[ -d $C/src/$n ] || git clone -q "$u" $C/src/$n
	git -C $C/src/$n checkout -q "$c"
done <<'LIST'
libdsme https://github.com/sailfishos/libdsme 67e57c5e90e3
mce-dev https://github.com/sailfishos/mce-dev 5973d5d6d0fd
libiphb https://github.com/sailfishos/libiphb 69f059da35fd
mlite https://github.com/sailfishos/mlite 42c3b2102dad
libmce-qt https://github.com/sailfishos/libmce-qt a8bbbdc63a70
nemo-keepalive https://github.com/sailfishos/nemo-keepalive c38d05b5ebc8
libresource https://github.com/sailfishos/libresource 52746ef8216a
libresourceqt https://github.com/sailfishos/libresourceqt 142b512f9de8
libngf-qt https://github.com/sailfishos/libngf-qt 94caafdbc313
nemo-qml-plugin-dbus https://github.com/sailfishos/nemo-qml-plugin-dbus df6e2415fe70
nemo-qml-plugin-devicelock https://github.com/sailfishos/nemo-qml-plugin-devicelock 4dd7de072e0c
usb-moded https://github.com/sailfishos/usb-moded 5c97987c1938
libusb-moded-qt https://github.com/sailfishos/libusb-moded-qt 10f2bcb86e9c
libiodata https://github.com/sailfishos/libiodata 85517a9f2103
timed https://github.com/sailfishos/timed 80ea5e63cf58
lipstick-1.0 https://github.com/nemomobile-ux/lipstick 79b7f50e6c8d
qtdoc https://github.com/qt/qtdoc v5.15.15-lts-lgpl
LIST
git -C $C/src/libiphb submodule update -q --init
# lipstick without nemo-qml-plugin-systemsettings (needs ssu, connman-qt,
# packagekit, ofono and Jolla's key provider) and connman's VPN agent
git -C $C/src/lipstick-1.0 apply "$HERE/patches/lipstick-1.0-nano.patch"
rm -rf $C/src/nano-home && cp -R "$HERE/home" $C/src/nano-home

cat > $C/build.sh <<'IN'
set -e
Q=/usr/lib/qt5/bin/qmake
ML=/usr/lib/arm-linux-gnueabihf
qb() { d=$1; shift; echo "== $d"; cd /src/$d && $Q "$@" && make -j"$(nproc)" && make install && make install INSTALL_ROOT=/stage; }
cd /src/libdsme && make && make install DESTDIR=/ && make install DESTDIR=/stage
cd /src/mce-dev && make install DESTDIR=/
cd /src/libiphb && autoreconf -fi && ./configure --prefix=/usr --libdir=$ML && make && make install && make install DESTDIR=/stage
qb mlite
qb libmce-qt
qb nemo-keepalive
cd /src/libresource && autoreconf -fi && ./configure --prefix=/usr --libdir=$ML && make -j1 && make install && make install DESTDIR=/stage
qb libresourceqt
qb libngf-qt PREFIX=/usr -after "SUBDIRS=src declarative"
qb nemo-qml-plugin-dbus
qb nemo-qml-plugin-devicelock
mkdir -p /usr/include/usb-moded /usr/lib/pkgconfig
cp /src/usb-moded/src/usb_moded-dbus.h /src/usb-moded/src/usb_moded-modes.h /src/usb-moded/src/usb_moded-appsync-dbus.h /usr/include/usb-moded/
cp "$(find /src/usb-moded -name com.meego.usb_moded.xml | head -n 1)" /usr/include/usb-moded/
sed 's/@VERSION@/0.86.0/' /src/usb-moded/usb_moded.pc.in > /usr/lib/pkgconfig/usb_moded.pc
qb libusb-moded-qt PREFIX=/usr
qb libiodata
TIMED_VERSION=0 qb timed/src/lib
qb lipstick-1.0
qb nano-home
IN
chroot $C sh /build.sh
STRIP=${STRIP:-arm-none-eabi-strip} python3 "$HERE/assemble-nemo.py" $C/stage $C/src/qtdoc $W/nemo-nano.tar.xz
sha256sum $W/nemo-nano.tar.xz
