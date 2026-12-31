#pragma once
#include "settings.h"

typedef void (*HotkeyAction)(const char *command);
extern const char *const hotkey_actions[4];
gboolean hotkeys_open(HotkeyAction action, GError **error);
gboolean hotkeys_apply(json_object *settings, GError **error);
void hotkeys_release(void);
