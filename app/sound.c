#include "sound.h"

#include <glib.h>
#include <stdlib.h>
#include <string.h>
#include <syslog.h>

#include "cJSON.h"
#include "vapix.h"

#define CGI      "audioanalytics.cgi"
#define PLUGIN   "SoundPressureLevel"
#define INTERVAL 5

static gint busy;
static const char* volatile state = "unknown";

static cJSON* get(cJSON* object, const char* key) { return cJSON_GetObjectItem(object, key); }

static cJSON* call(const char* body) {
    char* text = Vapix_Post(CGI, body);
    cJSON* reply = text ? cJSON_Parse(text) : NULL;
    free(text);
    return reply;
}

/* The first audio input that can measure; the plugin's settings, or NULL. */
static cJSON* find(cJSON* reply, const char** device_id, const char** input_id) {
    cJSON *device, *input, *plugin;
    cJSON_ArrayForEach(device, get(get(reply, "data"), "devices"))
        cJSON_ArrayForEach(input, get(device, "inputs"))
            cJSON_ArrayForEach(plugin, get(input, "plugins")) {
                const char* id = cJSON_GetStringValue(get(plugin, "id"));
                *device_id = cJSON_GetStringValue(get(device, "id"));
                *input_id = cJSON_GetStringValue(get(input, "id"));
                if (id && strcmp(id, PLUGIN) == 0 && *device_id && *input_id) return get(plugin, "settings");
            }
    return NULL;
}

static const char* judge(cJSON* settings) {
    cJSON* every = get(settings, "summaryEventInterval");
    if (!cJSON_IsTrue(get(settings, "enable"))) return "off";
    return cJSON_IsNumber(every) && every->valuedouble <= INTERVAL ? "ok" : "slow";
}

static const char* look(int change) {
    static const char* read_body = "{\"apiVersion\":\"1.0\",\"method\":\"getPluginsSettings\"}";
    const char *device = NULL, *input = NULL;
    cJSON* reply = call(read_body);
    if (!reply) return "unknown";
    cJSON* settings = find(reply, &device, &input);
    if (!settings) {
        cJSON_Delete(reply);
        return "unsupported";
    }
    const char* now = judge(settings);
    if (!change || strcmp(now, "ok") == 0) {
        cJSON_Delete(reply);
        return now;
    }

    cJSON* set = cJSON_CreateObject();
    cJSON_AddStringToObject(set, "apiVersion", "1.0");
    cJSON_AddStringToObject(set, "method", "setPluginsSettings");
    cJSON *d = cJSON_CreateObject(), *i = cJSON_CreateObject(), *p = cJSON_CreateObject();
    cJSON_AddItemToArray(cJSON_AddArrayToObject(cJSON_AddObjectToObject(set, "params"), "devices"), d);
    cJSON_AddStringToObject(d, "id", device);
    cJSON_AddItemToArray(cJSON_AddArrayToObject(d, "inputs"), i);
    cJSON_AddStringToObject(i, "id", input);
    cJSON_AddItemToArray(cJSON_AddArrayToObject(i, "plugins"), p);
    cJSON_AddStringToObject(p, "id", PLUGIN);
    cJSON* wanted = cJSON_AddObjectToObject(p, "settings");
    cJSON_AddBoolToObject(wanted, "enable", 1);
    cJSON_AddNumberToObject(wanted, "summaryEventInterval", INTERVAL);
    char* body = cJSON_PrintUnformatted(set);
    cJSON_Delete(set);
    cJSON_Delete(reply);
    cJSON_Delete(call(body));
    free(body);

    reply = call(read_body);
    int ok = reply && strcmp(judge(find(reply, &device, &input)), "ok") == 0;
    cJSON_Delete(reply);
    if (!ok) return "failed";
    syslog(LOG_INFO, "sound: turned on noise readings every %d s", INTERVAL);
    return "ok";
}

static gpointer work(gpointer change) {
    const char* result = look(change != NULL);
    if (strcmp(result, state) != 0) syslog(LOG_INFO, "sound: noise readings are %s", result);
    state = result;
    g_atomic_int_set(&busy, 0);
    return NULL;
}

static void start(int change) {
    if (g_atomic_int_compare_and_exchange(&busy, 0, 1))
        g_thread_unref(g_thread_new("sound-setup", work, GINT_TO_POINTER(change)));
}

void Sound_Check(void) { start(0); }
void Sound_Enable(void) { start(1); }
const char* Sound_State(void) { return state; }
