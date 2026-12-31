#pragma once
#include <gtk/gtk.h>
#include "settings.h"

GtkWidget *settings_dialog(GtkWindow *owner, json_object **settings);
void report_autostart(void);
void show_status(const char *message);
