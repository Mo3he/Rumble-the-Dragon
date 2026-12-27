#include "lights.h"

#include <glib.h>
#include <stdlib.h>
#include <string.h>
#include <syslog.h>

#include "cJSON.h"
#include "vapix.h"

#define REST "/config/rest/siren-and-light/v2beta/profiles"

typedef struct {
    const char* name;
    const char* pattern;
    const char* colors; /* JSON */
    int intensity, speed, priority, seconds; /* seconds 0: until stopped */
} Profile;

static const Profile profiles[] = {
    {"Dragon 1 Stirring", "Pulse", "[\"blue\"]", 3, 2, 6, 0},
    {"Dragon 2 Waking", "Alternate", "[\"purple\",\"turquoise\"]", 4, 2, 6, 0},
    {"Dragon 3 Awake", "Alternate", "[\"purple\",\"blue\",\"white\"]", 5, 3, 6, 0},
    {"Dragon Speaking", "Pulse", "[\"purple\"]", 5, 3, 7, 12},
    {"Dragon Rainbow", "Alternate", "[\"red\",\"yellow\",\"green\",\"turquoise\",\"blue\",\"purple\"]", 5, 2, 7, 10},
    {"Dragon Sparkle", "Alternate", "[\"white\",\"purple\",\"turquoise\",\"yellow\"]", 5, 3, 7, 10},
    {"Dragon Sunrise", "Alternate", "[\"red\",\"yellow\",\"white\"]", 5, 2, 7, 10},
    {"Dragon Ocean", "Alternate", "[\"blue\",\"turquoise\",\"white\"]", 5, 2, 7, 10},
};
#define FIRST_REWARD 4

static GThreadPool* worker;
static int showing = -1;
static const char* volatile state = "unknown";

static int control(const char* method, const char* profile) {
    char body[200];
    g_snprintf(body, sizeof(body),
               "{\"apiVersion\":\"1.0\",\"method\":\"%s\",\"params\":{\"profile\":\"%s\"}}", method, profile);
    char* reply = Vapix_Post("siren_and_light.cgi", body);
    int ok = reply && !strstr(reply, "\"error\"");
    free(reply);
    return ok;
}

/* Counts the profiles the device lacks, and adds them if asked to. Ones that
 * exist stay as they are, so they can be changed in the device's own pages.
 * Returns -1 when the device has no such light. */
static int missing_profiles(int add) {
    int missing = 0;
    char* text = Vapix_Get_Path(REST);
    cJSON* reply = text ? cJSON_Parse(text) : NULL;
    free(text);
    cJSON* list = cJSON_GetObjectItem(reply, "data");
    if (!cJSON_IsArray(list)) {
        syslog(LOG_WARNING, "lights: this device lists no light profiles");
        cJSON_Delete(reply);
        return -1;
    }
    for (size_t i = 0; i < G_N_ELEMENTS(profiles); i++) {
        const Profile* p = &profiles[i];
        cJSON* item;
        int found = 0;
        cJSON_ArrayForEach(item, list) {
            const char* name = cJSON_GetStringValue(cJSON_GetObjectItem(item, "profile"));
            if (name && strcmp(name, p->name) == 0) found = 1;
        }
        if (found) continue;
        missing++;
        if (!add) continue;
        char body[600], path[200], length[80] = "";
        g_snprintf(body, sizeof(body),
                   "{\"data\":{\"profile\":\"%s\",\"description\":\"Rumble the Dragon\"}}", p->name);
        free(Vapix_Post_Path(REST, body));
        if (p->seconds)
            g_snprintf(length, sizeof(length), ",\"duration\":{\"unit\":\"SECONDS\",\"value\":%d}", p->seconds);
        g_snprintf(body, sizeof(body),
                   "{\"data\":{\"function\":\"SignalingLED\",\"functionClass\":\"LIGHT\",\"pattern\":\"%s\","
                   "\"colors\":%s,\"intensity\":%d,\"speed\":%d,\"priority\":%d%s}}",
                   p->pattern, p->colors, p->intensity, p->speed, p->priority, length);
        char* name = g_uri_escape_string(p->name, NULL, FALSE);
        g_snprintf(path, sizeof(path), REST "/%s/functions", name);
        g_free(name);
        char* made = Vapix_Post_Path(path, body);
        syslog(made ? LOG_INFO : LOG_WARNING, "lights: profile '%s' %s", p->name, made ? "added" : "could not be added");
        free(made);
    }
    cJSON_Delete(reply);
    return missing;
}

/* Jobs; a thread pool cannot carry 0. */
enum { JOB_CHECK = 1, JOB_ADD, JOB_DARK, JOB_PROFILE };

static void work(gpointer data, gpointer user) {
    (void)user;
    int job = GPOINTER_TO_INT(data);
    if (job == JOB_CHECK || job == JOB_ADD) {
        if (job == JOB_ADD) missing_profiles(1);
        int missing = missing_profiles(0);
        state = missing < 0 ? "unsupported" : !missing ? "ok" : job == JOB_ADD ? "failed" : "missing";
        if (missing) return;
        /* Left on if the app was killed. */
        for (size_t i = 0; i < G_N_ELEMENTS(profiles); i++) control("stop", profiles[i].name);
        return;
    }
    if (showing >= 0) control("stop", profiles[showing].name);
    showing = strcmp(state, "ok") == 0 ? job - JOB_PROFILE : -1;
    if (showing >= 0 && !control("start", profiles[showing].name))
        syslog(LOG_WARNING, "lights: could not show '%s'", profiles[showing].name);
}

static void add_job(int job) {
    if (worker) g_thread_pool_push(worker, GINT_TO_POINTER(job), NULL);
}

void Lights_Init(void) {
    worker = g_thread_pool_new(work, NULL, 1, TRUE, NULL);
    add_job(JOB_CHECK);
}

void Lights_Add_Profiles(void) { add_job(JOB_ADD); }
const char* Lights_State(void) { return state; }

void Lights_Show(GameLight light) {
    static int last_reward = -1;
    switch (light) {
        case LIGHT_NONE: add_job(JOB_DARK); break;
        case LIGHT_LEVEL1: add_job(JOB_PROFILE); break;
        case LIGHT_LEVEL2: add_job(JOB_PROFILE + 1); break;
        case LIGHT_LEVEL3: add_job(JOB_PROFILE + 2); break;
        case LIGHT_TALKING: add_job(JOB_PROFILE + 3); break;
        case LIGHT_REWARD: {
            int count = (int)G_N_ELEMENTS(profiles) - FIRST_REWARD, pick;
            do pick = g_random_int_range(0, count);
            while (pick == last_reward);
            last_reward = pick;
            add_job(JOB_PROFILE + FIRST_REWARD + pick);
            break;
        }
    }
}

void Lights_Cleanup(void) {
    if (!worker) return;
    add_job(JOB_DARK);
    g_thread_pool_free(worker, FALSE, TRUE);
    worker = NULL;
}
