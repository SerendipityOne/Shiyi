#pragma once
#include "settings.h"

void credentials_restore(json_object *snapshot);
void credentials_snapshot(json_object *snapshot);
void remember_temporary(json_object *service, const char *key);
char *credential_read(json_object *service);
gboolean unlock_keyring(json_object *service);
gboolean create_default_keyring(void);
gboolean service_commit(json_object **settings, size_t index, json_object *service,
                        const char *key, GError **error);
void migrate_credentials(json_object **settings);
