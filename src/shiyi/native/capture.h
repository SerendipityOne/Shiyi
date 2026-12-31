#pragma once
#include <gtk/gtk.h>

typedef void (*CaptureResult)(const char *text, const char *error);
typedef enum { CAPTURE_SELECTION, CAPTURE_SCREEN, CAPTURE_AFTER_HIDE } CaptureSource;
void capture_text(CaptureSource source, GdkMonitor *monitor, CaptureResult complete);
void cancel_capture(void);
gboolean capturing(void);
