#include "credentials.h"
#include <libsecret/secret.h>

static json_object *temporary;
static const SecretSchema schema = {
    .name = "io.github.SerendipityOne.Shiyi",
    .attributes = { { "key-id", SECRET_SCHEMA_ATTRIBUTE_STRING }, { NULL, 0 } }
};

/* 仅接受同一托盘进程交回的内存快照，配置加载不会恢复临时密钥。 */
void credentials_restore(json_object *snapshot)
{
    json_object *keys = json_object_object_get(snapshot, "TemporaryKeys");
    temporary = keys ? json_object_get(keys) : json_object_new_object();
}

/* 管道仅在界面空闲退出时传递，不参与任何文件序列化。 */
void credentials_snapshot(json_object *snapshot)
{
    json_object_object_add(snapshot, "TemporaryKeys", json_object_get(temporary));
}

/* 用稳定的服务标识区分多个同类型的临时账号。 */
void remember_temporary(json_object *service, const char *key)
{
    set_text(temporary, json_text(service, "Id"), key);
}

/* openKylin 的 libsecret 读取默认别名时要求显式传入服务，调用方持有两个引用。 */
static SecretCollection *default_keyring(SecretService **secrets, GError **error)
{
    *secrets = secret_service_get_sync(SECRET_SERVICE_OPEN_SESSION, NULL, error);
    if (!*secrets) return NULL;
    return secret_collection_for_alias_sync(*secrets, SECRET_COLLECTION_DEFAULT,
                                            SECRET_COLLECTION_NONE, NULL, error);
}

/* UKUI 重新登录后查不到锁定集合的条目。只对读取失败的密钥环服务尝试系统解锁。 */
gboolean unlock_keyring(json_object *service)
{
    if (!g_str_equal(json_text(service, "Storage"), "keyring")) return FALSE;
    g_autoptr(GError) error = NULL;
    g_autoptr(SecretService) secrets = NULL;
    g_autoptr(SecretCollection) collection = default_keyring(&secrets, &error);
    if (error) {
        log_event("credential.collection", g_quark_to_string(error->domain));
        return FALSE;
    }
    if (!collection || !secret_collection_get_locked(collection)) return FALSE;
    GList items = { .data = collection };
    if (secret_service_unlock_sync(secrets, &items, NULL, NULL, &error) > 0) return TRUE;
    log_event("credential.unlock", error ? g_quark_to_string(error->domain) : "cancel");
    return FALSE;
}

/* 不使用回退账号。只有主动配置为无需鉴权的自定义服务返回空字符串。 */
char *credential_read(json_object *service)
{
    const char *storage = json_text(service, "Storage");
    if (g_str_equal(storage, "none")) return g_strdup("");
    const char *cached = json_text(temporary, json_text(service, "Id"));
    if (cached) return g_strdup(cached);
    if (g_str_equal(storage, "session")) return NULL;
    if (!g_str_equal(storage, "keyring")) return g_strdup(json_text(service, "ApiKey"));

    g_autoptr(GError) error = NULL;
    char *password = secret_password_lookup_sync(&schema, NULL, &error,
                                                 "key-id", json_text(service, "KeyRef"), NULL);
    if (error) log_event("credential.lookup", g_quark_to_string(error->domain));
    char *key = g_strdup(password);
    secret_password_free(password);
    return key;
}

/* 每次编辑使用新引用，只有配置文件也写入成功后才清理旧条目。 */
static void forget_reference(const char *ref)
{
    if (!ref) return;
    g_autoptr(GError) error = NULL;
    secret_password_clear_sync(&schema, NULL, &error, "key-id", ref, NULL);
    if (error) log_event("credential.clear", g_quark_to_string(error->domain));
}

/* openKylin 新账号可能只有临时集合。只在用户点击创建后由系统设置密码。 */
gboolean create_default_keyring(void)
{
    g_autoptr(GError) error = NULL;
    g_autoptr(SecretCollection) collection = secret_collection_create_sync(
        NULL, "默认密钥环", SECRET_COLLECTION_DEFAULT, SECRET_COLLECTION_CREATE_NONE, NULL, &error);
    if (!collection) log_event("credential.create", error ? g_quark_to_string(error->domain) : "cancel");
    return collection != NULL;
}

/* 只在服务正常响应且没有默认集合时允许创建。锁定、未运行和配置迁移都不弹系统窗口。 */
static gboolean store_verified(json_object *service, const char *key, GError **failure)
{
    g_autoptr(GError) error = NULL;
    g_autoptr(SecretService) secrets = NULL;
    g_autoptr(SecretCollection) collection = default_keyring(&secrets, &error);
    if (!collection || secret_collection_get_locked(collection)) {
        if (secrets && !collection && !error)
            g_set_error_literal(failure, G_IO_ERROR, G_IO_ERROR_NOT_INITIALIZED, "尚未创建系统默认密钥环。");
        log_event("credential.collection", error ? g_quark_to_string(error->domain) : "locked or missing");
        return FALSE;
    }
    g_autofree char *ref = g_uuid_string_random();
    g_autofree char *label = g_strconcat("拾译 · ", json_text(service, "Name"), NULL);
    if (!secret_password_store_sync(&schema, SECRET_COLLECTION_DEFAULT, label, key, NULL, &error,
                                    "key-id", ref, NULL)) {
        log_event("credential.store", g_quark_to_string(error->domain));
        return FALSE;
    }
    char *saved = secret_password_lookup_sync(&schema, NULL, &error, "key-id", ref, NULL);
    gboolean verified = g_strcmp0(key, saved) == 0;
    secret_password_free(saved);
    if (!verified) {
        log_event("credential.verify", "failed");
        forget_reference(ref);
        return FALSE;
    }
    set_text(service, "KeyRef", ref);
    return TRUE;
}

/* 新增时 index 为数组长度，删除时 service 为空。未提交的凭据不改变当前选择。 */
gboolean service_commit(json_object **settings, size_t index, json_object *service,
                        const char *key, GError **error)
{
    g_autoptr(json_object) next = NULL;
    json_object_deep_copy(*settings, &next, NULL);
    json_object *list = json_object_object_get(next, "Services");
    size_t count = json_object_array_length(list);
    json_object *old = json_object_array_get_idx(json_object_object_get(*settings, "Services"), index);
    const char *storage = json_text(service, "Storage");
    if (service) {
        if (g_str_equal(storage, "keyring") && !store_verified(service, key, error)) {
            if (error && !*error)
                g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_CONNECTED, "系统密钥环不可用或已锁定。");
            return FALSE;
        }
        if (g_str_equal(storage, "local")) set_text(service, "ApiKey", key);
        json_object_array_put_idx(list, index, json_object_get(service));
        if (!count) set_text(next, "ActiveService", json_text(service, "Id"));
    } else {
        if (old == active_service(*settings)) set_text(next, "ActiveService", "");
        json_object_array_del_idx(list, index, 1);
    }
    if (!settings_save(next, error)) {
        forget_reference(json_text(service, "KeyRef"));
        log_event("service.save", "write failed");
        return FALSE;
    }
    if (old) {
        json_object_object_del(temporary, json_text(old, "Id"));
        forget_reference(json_text(old, "KeyRef"));
    }
    if (service && g_str_equal(storage, "session")) remember_temporary(service, key);
    json_object_put(*settings);
    *settings = g_steal_pointer(&next);
    return TRUE;
}

/* 旧版只有一组明文密钥。密钥环不可用或文件写入失败时保留原值以便稍后迁移。 */
void migrate_credentials(json_object **settings)
{
    json_object *service = json_object_array_get_idx(json_object_object_get(*settings, "Services"), 0);
    if (g_strcmp0(json_text(service, "Storage"), "legacy")) return;
    g_autoptr(json_object) migrated = NULL;
    json_object_deep_copy(service, &migrated, NULL);
    json_object_object_del(migrated, "ApiKey");
    set_text(migrated, "Storage", "keyring");
    g_autoptr(GError) error = NULL;
    if (!service_commit(settings, 0, migrated, json_text(service, "ApiKey"), &error))
        log_event("credential.migration", "retained original");
}
