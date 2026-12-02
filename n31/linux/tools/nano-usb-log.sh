#!/bin/sh
# nano-usb-log.sh: on the Mac, save the kernel log of Linux on the iPod
# nano 7G, sent over the normal dock cable by the USB serial console
# (an empty file iOS/usblog on the iPod turns it on at every Linux start;
# the old Linux home screen had a switch in Settings), to a file.
#
#   sh nano-usb-log.sh            waits for the iPod's port, then saves
#   sh nano-usb-log.sh PORT       uses that port (/dev/cu.usbmodem...)
#
# The log is shown and saved to ~/nano7-tests/usb-logs/ipod-linux-<date>.txt;
# Ctrl-C stops. Nothing is installed and nothing is sent to the iPod but
# the word "log" (which asks for the log again from the start). For a shell
# on the iPod instead: screen /dev/cu.usbmodem... then type shell and press
# Return (Ctrl-A then K then y leaves screen).
set -u
dir="$HOME/nano7-tests/usb-logs"
port="${1:-}"

if [ -z "$port" ]; then
    echo "Waiting for the iPod's serial port (/dev/cu.usbmodem...)."
    echo "On the iPod: an empty file iOS/usblog (touch /Volumes/IPOD/iOS/usblog), then start a tile; dock cable to this Mac."
    echo "Ctrl-C gives up."
    while [ -z "$port" ]; do
        n=0
        for p in /dev/cu.usbmodem*; do
            [ -e "$p" ] || continue
            n=$((n + 1))
            port=$p
        done
        if [ "$n" -gt 1 ]; then
            echo "More than one port; give the iPod's one, for example:"
            ls /dev/cu.usbmodem*
            echo "  sh $0 $port"
            exit 1
        fi
        [ -n "$port" ] || sleep 1
    done
fi
if [ ! -e "$port" ]; then
    echo "No such port: $port"
    exit 1
fi

mkdir -p "$dir"
out="$dir/ipod-linux-$(date +%Y%m%d-%H%M%S).txt"
echo "Port: $port"
echo "Saving to: $out"
echo "Ctrl-C stops."
echo

# keep the port open on fd 3, with no echo (an echo would send every line
# back to the iPod), no line editing, and the iPod's carriage returns
# dropped (igncr), so the file has plain lines
exec 3<>"$port" || exit 1
stty raw -echo igncr <&3 || exit 1
trap 'echo; echo "Saved: $out"; exit 0' INT TERM
# a Return first ends any half line, then ask for the log from the start
printf '\rlog\r' >&3
cat <&3 | tee "$out"
echo
echo "The port closed (iPod restarted, cable out, or USB turned off)."
echo "Saved: $out"
