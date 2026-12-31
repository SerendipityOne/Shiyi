#pragma once

#include <gio/gio.h>

typedef void (*TrayAction)(const char *command);

void tray_start(GDBusConnection *bus, const char *executable, gboolean autostart, TrayAction action);
void tray_set_autostart(gboolean enabled);
