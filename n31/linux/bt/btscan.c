// SPDX-License-Identifier: GPL-2.0
/*
 * btscan SECONDS: looks for Bluetooth devices through bluetoothd for that
 * long. bluetoothd stops a discovery as soon as the D-Bus client that
 * started it goes away, so dbus-send cannot do this: StartDiscovery and
 * StopDiscovery go out on one connection, held for the whole time.
 */
#include <dbus/dbus.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static int call(DBusConnection *c, const char *method)
{
	DBusMessage *m, *r;
	DBusError e;

	dbus_error_init(&e);
	m = dbus_message_new_method_call("org.bluez", "/org/bluez/hci0", "org.bluez.Adapter1", method);
	if (!m)
		return -1;
	r = dbus_connection_send_with_reply_and_block(c, m, 10000, &e);
	dbus_message_unref(m);
	if (!r) {
		fprintf(stderr, "btscan: %s: %s\n", method, e.message);
		dbus_error_free(&e);
		return -1;
	}
	dbus_message_unref(r);
	return 0;
}

int main(int argc, char **argv)
{
	int secs = argc > 1 ? atoi(argv[1]) : 8;
	DBusConnection *c;
	DBusError e;
	struct timespec t0, t;

	dbus_error_init(&e);
	c = dbus_bus_get(DBUS_BUS_SYSTEM, &e);
	if (!c) {
		fprintf(stderr, "btscan: no system bus: %s\n", e.message);
		return 1;
	}
	if (call(c, "StartDiscovery"))
		return 1;
	clock_gettime(CLOCK_MONOTONIC, &t0);
	do {
		/* keep the connection serviced while bluetoothd reports devices */
		dbus_connection_read_write_dispatch(c, 200);
		clock_gettime(CLOCK_MONOTONIC, &t);
	} while (t.tv_sec - t0.tv_sec < secs);
	call(c, "StopDiscovery");
	return 0;
}
