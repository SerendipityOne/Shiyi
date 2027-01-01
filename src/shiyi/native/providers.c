#include "providers.h"
#include <string.h>

/* 自动模式沿用拾译的中英文规则，忽略空白、数字与标点。 */
static gboolean target_english(int direction, const char *text)
{
    if (direction) return direction == 2;
    size_t han = 0, other = 0;
    for (const char *p = text; *p; p = g_utf8_next_char(p)) {
        gunichar c = g_utf8_get_char(p);
        if (g_unichar_get_script(c) == G_UNICODE_SCRIPT_HAN) han++;
        else if (g_unichar_isalpha(c)) other++;
    }
    return han > other;
}

/* 序列化后再签名，摘要与实际送入 libsoup 的字节必须一致。 */
static SoupMessage *post(const char *url, const char *type, const char *data)
{
    SoupMessage *message = soup_message_new("POST", url);
    g_autoptr(GBytes) bytes = g_bytes_new(data, strlen(data));
    soup_message_set_request_body_from_bytes(message, type, bytes);
    return message;
}

/* 百度通用文本翻译按原文计算协议要求的 MD5，百分号转义放在签名之后。 */
static SoupMessage *baidu(const char *id, const char *key, const char *target, const char *text)
{
    g_autofree char *salt = g_uuid_string_random();
    g_autofree char *raw = g_strconcat(id, text, salt, key, NULL);
    g_autofree char *sign = g_compute_checksum_for_string(G_CHECKSUM_MD5, raw, -1);
    g_autofree char *form = soup_form_encode("q", text, "from", "auto", "to", target,
                                             "appid", id, "salt", salt, "sign", sign, NULL);
    return post("https://fanyi-api.baidu.com/api/trans/vip/translate", SOUP_FORM_MIME_TYPE_URLENCODED, form);
}

/* 有道 v3 的长句摘要取首尾各十个字符，不能按 UTF-8 字节截断。 */
static SoupMessage *youdao(const char *id, const char *key, const char *target, const char *text)
{
    g_autofree char *salt = g_uuid_string_random();
    g_autofree char *time = g_strdup_printf("%" G_GINT64_FORMAT, g_get_real_time() / G_USEC_PER_SEC);
    glong length = g_utf8_strlen(text, -1);
    g_autofree char *shortened = NULL;
    if (length > 20) {
        g_autofree char *head = g_utf8_substring(text, 0, 10);
        shortened = g_strdup_printf("%s%ld%s", head, length, g_utf8_offset_to_pointer(text, length - 10));
    }
    g_autofree char *raw = g_strconcat(id, shortened ? shortened : text, salt, time, key, NULL);
    g_autofree char *sign = g_compute_checksum_for_string(G_CHECKSUM_SHA256, raw, -1);
    g_autofree char *form = soup_form_encode("q", text, "from", "auto", "to", target,
        "appKey", id, "salt", salt, "curtime", time, "signType", "v3", "sign", sign, NULL);
    return post("https://openapi.youdao.com/api", SOUP_FORM_MIME_TYPE_URLENCODED, form);
}

/* 阿里云 ACS3 和火山引擎共用 POST 规范串。调用方按小写头名升序传入参与签名的字段。 */
static char *canonical_hash(SoupMessage *message, const char *names, const char *payload_hash)
{
    GUri *uri = soup_message_get_uri(message);
    const char *query = g_uri_get_query(uri);
    SoupMessageHeaders *headers = soup_message_get_request_headers(message);
    g_auto(GStrv) fields = g_strsplit(names, ";", -1);
    g_autoptr(GString) request = g_string_new("POST\n/\n");
    g_string_append_printf(request, "%s\n", query ? query : "");
    for (char **field = fields; *field; field++) {
        const char *value = g_str_equal(*field, "host") ? g_uri_get_host(uri)
            : soup_message_headers_get_one(headers, *field);
        g_string_append_printf(request, "%s:%s\n", *field, value);
    }
    g_string_append_printf(request, "\n%s\n%s", names, payload_hash);
    return g_compute_checksum_for_string(G_CHECKSUM_SHA256, request->str, request->len);
}

/* TranslateGeneral 使用表单正文，签名覆盖 Content-Type 与全部 x-acs 请求头。 */
static SoupMessage *aliyun(const char *id, const char *key, const char *target, const char *text)
{
    g_autofree char *form = soup_form_encode("FormatType", "text", "Scene", "general",
        "SourceLanguage", "auto", "SourceText", text, "TargetLanguage", target, NULL);
    SoupMessage *message = post("https://mt.aliyuncs.com/", SOUP_FORM_MIME_TYPE_URLENCODED, form);
    SoupMessageHeaders *headers = soup_message_get_request_headers(message);
    g_autoptr(GDateTime) now = g_date_time_new_now_utc();
    g_autofree char *date = g_date_time_format(now, "%Y-%m-%dT%H:%M:%SZ");
    g_autofree char *nonce = g_uuid_string_random();
    g_autofree char *hash = g_compute_checksum_for_string(G_CHECKSUM_SHA256, form, -1);
    soup_message_headers_replace(headers, "x-acs-action", "TranslateGeneral");
    soup_message_headers_replace(headers, "x-acs-version", "2018-10-12");
    soup_message_headers_replace(headers, "x-acs-date", date);
    soup_message_headers_replace(headers, "x-acs-signature-nonce", nonce);
    soup_message_headers_replace(headers, "x-acs-content-sha256", hash);
    const char *names = "content-type;host;x-acs-action;x-acs-content-sha256;x-acs-date;x-acs-signature-nonce;x-acs-version";
    g_autofree char *canonical = canonical_hash(message, names, hash);
    g_autofree char *input = g_strconcat("ACS3-HMAC-SHA256\n", canonical, NULL);
    g_autofree char *sign = g_compute_hmac_for_string(G_CHECKSUM_SHA256, (const guchar *)key, strlen(key), input, -1);
    g_autofree char *auth = g_strdup_printf("ACS3-HMAC-SHA256 Credential=%s,SignedHeaders=%s,Signature=%s", id, names, sign);
    soup_message_headers_replace(headers, "Authorization", auth);
    return message;
}

/* 火山引擎的日期、区域、服务、请求四步派生依次使用上一步的二进制结果。 */
static char *volc_signature(const char *secret, const char *day, const char *input)
{
    const char *parts[] = { day, "cn-north-1", "translate", "request" };
    const guchar *key = (const guchar *)secret;
    gsize length = strlen(secret);
    guchar digest[32];
    for (size_t i = 0; i < G_N_ELEMENTS(parts); ++i) {
        g_autoptr(GHmac) hmac = g_hmac_new(G_CHECKSUM_SHA256, key, length);
        g_hmac_update(hmac, (const guchar *)parts[i], -1);
        length = sizeof digest;
        g_hmac_get_digest(hmac, digest, &length);
        key = digest;
    }
    return g_compute_hmac_for_string(G_CHECKSUM_SHA256, key, length, input, -1);
}

/* TranslateText 省略源语言以便自动检测，每次仅提交用户本次选中的文本。 */
static SoupMessage *volcengine(const char *id, const char *key, const char *target, const char *text)
{
    g_autoptr(json_object) body = json_object_new_object();
    set_text(body, "TargetLanguage", target);
    json_object *texts = json_object_new_array();
    json_object_array_add(texts, json_object_new_string(text));
    json_object_object_add(body, "TextList", texts);
    const char *data = json_object_to_json_string_ext(body, JSON_C_TO_STRING_PLAIN);
    SoupMessage *message = post("https://translate.volcengineapi.com/?Action=TranslateText&Version=2020-06-01",
                                "application/json", data);
    SoupMessageHeaders *headers = soup_message_get_request_headers(message);
    g_autoptr(GDateTime) now = g_date_time_new_now_utc();
    g_autofree char *date = g_date_time_format(now, "%Y%m%dT%H%M%SZ");
    g_autofree char *day = g_strndup(date, 8);
    g_autofree char *hash = g_compute_checksum_for_string(G_CHECKSUM_SHA256, data, -1);
    soup_message_headers_replace(headers, "X-Date", date);
    soup_message_headers_replace(headers, "X-Content-Sha256", hash);
    const char *names = "content-type;host;x-content-sha256;x-date";
    g_autofree char *canonical = canonical_hash(message, names, hash);
    g_autofree char *scope = g_strconcat(day, "/cn-north-1/translate/request", NULL);
    g_autofree char *input = g_strconcat("HMAC-SHA256\n", date, "\n", scope, "\n", canonical, NULL);
    g_autofree char *sign = volc_signature(key, day, input);
    g_autofree char *auth = g_strdup_printf("HMAC-SHA256 Credential=%s/%s, SignedHeaders=%s, Signature=%s", id, scope, names, sign);
    soup_message_headers_replace(headers, "Authorization", auth);
    return message;
}

/* 内置引擎只能访问对应的固定 HTTPS 服务。 */
SoupMessage *provider_request(json_object *service, const char *key, int direction, const char *text)
{
    const char *id = json_text(service, "AppId");
    gboolean english = target_english(direction, text);
    const char *target = english ? "en" : "zh";
    switch (service_provider(service)) {
    case BAIDU: return baidu(id, key, target, text);
    case YOUDAO: return youdao(id, key, english ? "en" : "zh-CHS", text);
    case ALIYUN: return aliyun(id, key, target, text);
    case VOLCENGINE: return volcengine(id, key, target, text);
    default: g_assert_not_reached();
    }
}

/* 部分平台在 HTTP 200 内返回业务错误。只展示本地提示，不回显请求及服务端正文。 */
static const char *provider_error(Provider provider, const char *code, guint status)
{
    g_autofree char *lower = g_ascii_strdown(code ? code : "", -1);
    if (status == 402 || status == 429 || strstr(lower, "limit") || strstr(lower, "throttl") ||
        strstr(lower, "quota") || strstr(lower, "balance") || strstr(lower, "arrear") ||
        g_str_equal(lower, "-429") || g_str_equal(lower, "10013") ||
        (provider == BAIDU && (g_str_equal(lower, "54003") || g_str_equal(lower, "54004") || g_str_equal(lower, "54005"))) ||
        (provider == YOUDAO && (g_str_equal(lower, "401") || g_str_equal(lower, "411") || g_str_equal(lower, "412"))))
        return "请检查服务开通状态、剩余额度或请求频率。";
    if (status == 413 || g_str_equal(lower, "10008") || (provider == YOUDAO && g_str_equal(lower, "103")))
        return "待译文字过长，请分段翻译。";
    if (status == 401 || status == 403 || strstr(lower, "access") || strstr(lower, "auth") ||
        strstr(lower, "signature") || g_str_equal(lower, "10009") || g_str_equal(lower, "10010") ||
        (provider == BAIDU && (g_str_equal(lower, "52003") || g_str_equal(lower, "54001") || g_str_equal(lower, "58000"))) ||
        (provider == YOUDAO && (g_str_equal(lower, "108") || g_str_equal(lower, "110") || g_str_equal(lower, "202"))))
        return "鉴权失败，请检查账号、密钥和服务权限。";
    if (SOUP_STATUS_IS_REDIRECTION(status)) return "服务请求已重定向，拾译未转发文字。";
    return "服务未返回有效译文，请检查配置或稍后重试。";
}

/* 百度按段返回 dst，有道返回字符串数组，火山引擎每个输入对应一条 Translation。 */
char *provider_translation(Provider provider, GBytes *body, guint status, const char **failure)
{
    gsize size;
    const char *data = g_bytes_get_data(body, &size);
    struct json_tokener *parser = json_tokener_new();
    json_tokener_set_flags(parser, JSON_TOKENER_STRICT | JSON_TOKENER_VALIDATE_UTF8);
    g_autoptr(json_object) response = size ? json_tokener_parse_ex(parser, data, size) : NULL;
    json_tokener_free(parser);
    json_object *items = NULL;
    const char *field = NULL;
    json_object *code = NULL;
    g_autoptr(GString) result = g_string_new(NULL);
    switch (provider) {
    case BAIDU:
        code = json_object_object_get(response, "error_code");
        items = json_object_object_get(response, "trans_result");
        field = "dst";
        break;
    case YOUDAO:
        code = json_object_object_get(response, "errorCode");
        if (g_strcmp0(json_object_get_string(code), "0") == 0) code = NULL;
        items = json_object_object_get(response, "translation");
        break;
    case ALIYUN:
        code = json_object_object_get(response, "Code");
        if (g_strcmp0(json_object_get_string(code), "200") == 0) {
            code = NULL;
            const char *translated = json_text(json_object_object_get(response, "Data"), "Translated");
            if (translated) g_string_append(result, translated);
        }
        break;
    case VOLCENGINE: {
        json_object *meta = json_object_object_get(response, "ResponseMetadata");
        code = json_object_object_get(json_object_object_get(meta, "Error"), "Code");
        items = json_object_object_get(response, "TranslationList");
        field = "Translation";
        break;
    }
    default: g_assert_not_reached();
    }
    if (json_object_is_type(items, json_type_array)) {
        for (size_t i = 0; i < json_object_array_length(items); i++) {
            json_object *item = json_object_array_get_idx(items, i);
            const char *part = field ? json_text(item, field) :
                (json_object_is_type(item, json_type_string) ? json_object_get_string(item) : NULL);
            if (!part) {
                g_string_truncate(result, 0);
                break;
            }
            if (i) g_string_append_c(result, '\n');
            g_string_append(result, part);
        }
    }
    if (!SOUP_STATUS_IS_SUCCESSFUL(status) || code || !result->str[strspn(result->str, " \t\r\n")]) {
        *failure = provider_error(provider, json_object_get_string(code), status);
        return NULL;
    }
    *failure = NULL;
    return g_string_free(g_steal_pointer(&result), FALSE);
}
