#pragma once
#include <gtk/gtk.h>

typedef void (*CaptureResult)(const char *text, const char *error);
void capture_text(gboolean screenshot, CaptureResult complete);
void cancel_capture(void);
gboolean capturing(void);
