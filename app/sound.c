#include "sound.h"

#include <glib.h>
#include <stdlib.h>
#include <string.h>
#include <syslog.h>

#include "cJSON.h"
#include "vapix.h"

#define CGI      "audioanalytics.cgi"
#define PLUGIN   "SoundPressureLevel"
#define SLOWEST  5

static gint busy;
static const char* volatile state = "unknown";
static volatile double interval;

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
    return cJSON_IsNumber(every) && every->valuedouble <= SLOWEST ? "ok" : "slow";
}

static double interval_of(cJSON* settings) {
    cJSON* every = get(settings, "summaryEventInterval");
    return cJSON_IsNumber(every) ? every->valuedouble : 0;
}

/* want: seconds between readings, 0 to change nothing. */
static const char* look(int want) {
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
    interval = interval_of(settings);
    if (!want || (strcmp(now, "ok") == 0 && interval == want)) {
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
    cJSON_AddNumberToObject(wanted, "summaryEventInterval", want);
    char* body = cJSON_PrintUnformatted(set);
    cJSON_Delete(set);
    cJSON_Delete(reply);
    cJSON_Delete(call(body));
    free(body);

    reply = call(read_body);
    settings = reply ? find(reply, &device, &input) : NULL;
    int ok = settings && strcmp(judge(settings), "ok") == 0 && interval_of(settings) == want;
    if (settings) interval = interval_of(settings);
    cJSON_Delete(reply);
    if (!ok) return "failed";
    syslog(LOG_INFO, "sound: turned on noise readings every %d s", want);
    return "ok";
}

static gpointer work(gpointer want) {
    const char* result = look(GPOINTER_TO_INT(want));
    if (strcmp(result, state) != 0) syslog(LOG_INFO, "sound: noise readings are %s", result);
    state = result;
    g_atomic_int_set(&busy, 0);
    return NULL;
}

static void start(int want) {
    if (g_atomic_int_compare_and_exchange(&busy, 0, 1))
        g_thread_unref(g_thread_new("sound-setup", work, GINT_TO_POINTER(want)));
}

void Sound_Check(void) { start(0); }
void Sound_Enable(int every) { start(every); }
double Sound_Interval(void) { return interval; }
const char* Sound_State(void) { return state; }
