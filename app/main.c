#include <glib-unix.h>
#include <glib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <syslog.h>
#include <time.h>

#include "audio.h"
#include "axevents.h"
#include "cJSON.h"
#include "device.h"
#include "engine/certs.h"
#include "engine/mqtt_client.h"
#include "files.h"
#include "game.h"
#include "http.h"
#include "lights.h"
#include "settings.h"
#include "sound.h"
#include "vapix.h"

#define APP        "dragon_game"
#define HTTP_PORT  2231
#define STATE_FILE "localdata/state.json"
#define PASS_FILE  "localdata/mqtt_password.json"
#define MAX_CLIPS  64
#define HISTORY    180 /* one point per 20 s: an hour */

/* Everything here runs on the main loop. HTTP requests, which arrive on the
 * server's thread, are handed over with on_main_loop(). */

typedef struct {
    char id[16];
    ClipKind kind;
    int disabled;
    int played; /* in this round */
} Clip;

static GMainLoop* main_loop;
static Game game;
static Clip clips[MAX_CLIPS];
static int clip_count, last_clip[CLIP_KINDS];
static cJSON* clip_list; /* settings/clips.json */
static char version[32] = "";

/* Settings */
static int start_min, end_min, volume, voices, lights, use_motion;
static double pause_hours;
static double moved_at; /* 0 never */
static const char* said; /* the line being said, from clip_list */
static double said_from, said_until;
static int motion; /* what the motion sensor says, used or not */

/* State kept over restarts */
static int on = 1;
static gint64 pause_until; /* wall clock, 0 when not paused */
static struct { char date[16]; int warnings, rewards, surprises; } today;

static unsigned sound_sub, motion_sub;
static double last_sound; /* when a reading last arrived, 0 never */
static double history[HISTORY], bucket_max;
static int history_len, bucket_secs;
static int mqtt_ready;
static char base[64]; /* MQTT topic */

static double mono(void) { return g_get_monotonic_time() / 1e6; }
static gint64 wall(void) { return (gint64)time(NULL); }

/* ---- State file ---- */

static void save_state(void) {
    cJSON* s = cJSON_CreateObject();
    cJSON_AddBoolToObject(s, "on", on);
    cJSON_AddNumberToObject(s, "pause_until", (double)pause_until);
    cJSON_AddStringToObject(s, "date", today.date);
    cJSON_AddNumberToObject(s, "warnings", today.warnings);
    cJSON_AddNumberToObject(s, "rewards", today.rewards);
    cJSON_AddNumberToObject(s, "surprises", today.surprises);
    if (!Files_Write(STATE_FILE, s)) syslog(LOG_WARNING, "could not save the game's state");
    cJSON_Delete(s);
}

static double number(cJSON* object, const char* key, double fallback, double min, double max) {
    cJSON* item = cJSON_GetObjectItem(object, key);
    double v = cJSON_IsNumber(item) ? item->valuedouble : fallback;
    return v < min ? min : v > max ? max : v;
}

static int flag(cJSON* object, const char* key, int fallback) {
    cJSON* item = cJSON_GetObjectItem(object, key);
    return cJSON_IsBool(item) ? cJSON_IsTrue(item) : fallback;
}

static const char* text(cJSON* object, const char* key) {
    const char* s = cJSON_GetStringValue(cJSON_GetObjectItem(object, key));
    return s ? s : "";
}

static void load_state(void) {
    cJSON* s = Files_Exists(STATE_FILE) ? Files_Read(STATE_FILE) : NULL;
    if (!s) return;
    on = flag(s, "on", 1);
    pause_until = (gint64)number(s, "pause_until", 0, 0, 1e12);
    g_strlcpy(today.date, text(s, "date"), sizeof(today.date));
    today.warnings = (int)number(s, "warnings", 0, 0, 1e6);
    today.rewards = (int)number(s, "rewards", 0, 0, 1e6);
    today.surprises = (int)number(s, "surprises", 0, 0, 1e6);
    cJSON_Delete(s);
}

/* ---- Home Assistant ---- */

static void publish(const char* topic, const char* value) {
    if (!mqtt_ready || !MQTT_Is_Connected()) return;
    char full[128];
    g_snprintf(full, sizeof(full), "%s/%s", base, topic);
    MQTT_Publish(full, value, 1, 1);
}

static void publish_number(const char* topic, double value) {
    char s[32];
    g_snprintf(s, sizeof(s), "%.0f", value);
    publish(topic, s);
}

static void discover(const char* component, const char* id, const char* name, const char* icon,
                     const char* state, const char* command, const char* unit) {
    const char* serial = Device_Prop("serial");
    char s[200];
    cJSON* c = cJSON_CreateObject();
    g_snprintf(s, sizeof(s), "dragon_game_%s_%s", serial, id);
    cJSON_AddStringToObject(c, "unique_id", s);
    cJSON_AddStringToObject(c, "name", name);
    cJSON_AddStringToObject(c, "icon", icon);
    g_snprintf(s, sizeof(s), "%s/%s", base, state);
    cJSON_AddStringToObject(c, "state_topic", s);
    g_snprintf(s, sizeof(s), "%s/available", base);
    cJSON_AddStringToObject(c, "availability_topic", s);
    if (command) {
        g_snprintf(s, sizeof(s), "%s/%s", base, command);
        cJSON_AddStringToObject(c, "command_topic", s);
        cJSON_AddStringToObject(c, "payload_on", "ON");
        cJSON_AddStringToObject(c, "payload_off", "OFF");
        cJSON_AddStringToObject(c, "state_on", "on");
        cJSON_AddStringToObject(c, "state_off", "off");
    }
    if (unit) {
        cJSON_AddStringToObject(c, "unit_of_measurement", unit);
        cJSON_AddStringToObject(c, "state_class", "measurement");
    }
    cJSON* device = cJSON_AddObjectToObject(c, "device");
    cJSON* ids = cJSON_AddArrayToObject(device, "identifiers");
    g_snprintf(s, sizeof(s), "dragon_game_%s", serial);
    cJSON_AddItemToArray(ids, cJSON_CreateString(s));
    cJSON_AddStringToObject(device, "name", "Rumble the Dragon");
    cJSON_AddStringToObject(device, "manufacturer", "Mo3he");
    cJSON_AddStringToObject(device, "model", "Dragon game");
    cJSON_AddStringToObject(device, "sw_version", version);
    char* json = cJSON_PrintUnformatted(c);
    g_snprintf(s, sizeof(s), "homeassistant/%s/dragon_game_%s/%s/config", component, serial, id);
    MQTT_Publish(s, json, 1, 1);
    free(json);
    cJSON_Delete(c);
}

static void publish_state(void) {
    publish("game/state", on ? "on" : "off");
    publish("pause/state", pause_until ? "on" : "off");
    publish("status", Game_Status_Text(game.status));
    publish_number("stars", today.rewards + today.surprises);
}

static gboolean publish_all(gpointer data) {
    (void)data;
    if (!MQTT_Is_Connected()) return G_SOURCE_REMOVE;
    discover("switch", "game", "Dragon game", "mdi:creation", "game/state", "game/set", NULL);
    discover("switch", "pause", "Pause for music or TV", "mdi:pause-circle", "pause/state", "pause/set", NULL);
    discover("sensor", "status", "Dragon status", "mdi:sleep", "status", NULL, NULL);
    discover("sensor", "noise", "Noise", "mdi:volume-high", "noise", NULL, "dB");
    discover("sensor", "stars", "Stars today", "mdi:star", "stars", NULL, "stars");
    publish("available", "online");
    publish_state();
    return G_SOURCE_REMOVE;
}

/* On the MQTT thread. */
static void on_mqtt_state(int state, void* user) {
    (void)user;
    if (state == MQTT_STATE_PRECONNECT) {
        char topic[96];
        g_snprintf(topic, sizeof(topic), "%s/available", base);
        MQTT_Set_Will(topic, "offline", 7, 1, 1);
    } else if (state == MQTT_STATE_CONNECTED) {
        g_timeout_add(200, publish_all, NULL);
    }
}

/* ---- Running or not ---- */

static int in_hours(void) {
    int m = Device_Seconds_Since_Midnight() / 60;
    if (start_min == end_min) return 1; /* all day */
    return start_min < end_min ? m >= start_min && m < end_min : m >= start_min || m < end_min;
}

static void update_running(void) {
    Game_Set_Running(&game, on, pause_until != 0, in_hours(), mono());
}

static void hush(void) {
    Audio_Stop();
    said = NULL;
}

static void set_on(int value) {
    on = value;
    if (!on) hush();
    update_running();
    save_state();
    publish_state();
}

static void set_paused(int value) {
    pause_until = value ? wall() + (gint64)(pause_hours * 3600) : 0;
    if (value) hush();
    update_running();
    save_state();
    publish_state();
}

static void on_mqtt_message(const char* topic, const char* payload, int len, void* user) {
    (void)len;
    (void)user;
    if (!payload) return;
    int yes = strcmp(payload, "ON") == 0, no = strcmp(payload, "OFF") == 0;
    size_t n = strlen(base);
    if (strcmp(topic, "homeassistant/status") == 0) {
        if (strcmp(payload, "online") == 0) publish_all(NULL);
    } else if (strncmp(topic, base, n) == 0 && (yes || no)) {
        if (strcmp(topic + n, "/game/set") == 0) set_on(yes);
        else if (strcmp(topic + n, "/pause/set") == 0) set_paused(yes);
    }
}

/* ---- What the game asks for ---- */

/* Every clip of a kind plays once, in random order, before any repeats. */
static Clip* pick_clip(ClipKind kind) {
    for (int round = 0; round < 2; round++) {
        int choice[MAX_CLIPS], n = 0, usable = 0;
        for (int i = 0; i < clip_count; i++)
            if (clips[i].kind == kind && !clips[i].disabled) usable++;
        for (int i = 0; i < clip_count; i++)
            if (clips[i].kind == kind && !clips[i].disabled && !clips[i].played &&
                (usable == 1 || i != last_clip[kind]))
                choice[n++] = i;
        if (n) {
            int i = choice[g_random_int_range(0, n)];
            clips[i].played = 1;
            last_clip[kind] = i;
            return &clips[i];
        }
        for (int i = 0; i < clip_count; i++)
            if (clips[i].kind == kind) clips[i].played = 0;
    }
    return NULL;
}

static double play_file(const char* id, int loudness) {
    char path[300];
    g_snprintf(path, sizeof(path), "%sclips/%s-elevenlabs.io.wav", Files_AppPath(), id);
    double secs = Audio_Play(path, loudness);
    said = NULL;
    cJSON* item;
    cJSON_ArrayForEach(item, clip_list)
        if (secs > 0 && strcmp(text(item, "id"), id) == 0) said = text(item, "text");
    said_from = mono();
    said_until = said_from + secs;
    return secs;
}

static double on_play(ClipKind kind, void* user) {
    (void)user;
    if (kind == CLIP_REWARD) today.rewards++;
    else if (kind == CLIP_SURPRISE) today.surprises++;
    else today.warnings++;
    save_state();
    Clip* clip = voices ? pick_clip(kind) : NULL;
    /* A reward should not startle a quiet room. */
    int gentle = (kind == CLIP_REWARD || kind == CLIP_SURPRISE) && volume > 20;
    return clip ? play_file(clip->id, gentle ? volume - 10 : volume) : 0;
}

static void on_light(GameLight light, void* user) {
    (void)user;
    if (lights || light == LIGHT_NONE) Lights_Show(light);
}

static void on_status(GameStatus status, void* user) {
    (void)user;
    syslog(LOG_INFO, "Rumble: %s", Game_Status_Text(status));
    publish_state();
}

/* ---- Settings ---- */

static int minutes(const char* hhmm, int fallback) {
    int h, m;
    return sscanf(hhmm, "%d:%d", &h, &m) == 2 && h >= 0 && h < 24 && m >= 0 && m < 60 ? h * 60 + m : fallback;
}

static void apply_game_settings(void) {
    cJSON* s = Settings_Copy("game");
    GameConfig c;
    Game_Default_Config(&c);
    c.level_db[0] = number(s, "level1", 70, 40, 110);
    c.level_db[1] = number(s, "level2", 78, c.level_db[0] + 1, 115);
    c.level_db[2] = number(s, "level3", 86, c.level_db[1] + 1, 120);
    c.hold_secs = number(s, "hold_secs", 15, 5, 120);
    c.gap_secs = number(s, "gap_secs", 45, 20, 3600);
    c.nag_secs = MAX(180, c.gap_secs * 2);
    c.reward_db = number(s, "reward_db", 66, 35, c.level_db[0]);
    c.reward_secs = number(s, "reward_secs", 30, 10, 600);
    c.surprise = flag(s, "surprise", 1);
    c.surprise_secs = number(s, "surprise_minutes", 25, 5, 240) * 60;
    c.activity_db = MIN(56, c.level_db[0] - 5);
    start_min = minutes(text(s, "start"), 7 * 60);
    end_min = minutes(text(s, "end"), 20 * 60);
    volume = (int)number(s, "volume", 100, 0, 100);
    voices = flag(s, "voices", 1);
    /* The whole game in about a minute, to show it to someone. */
    if (flag(s, "demo", 0)) {
        c.hold_secs = 4;
        c.gap_secs = 15;
        c.nag_secs = 30;
        c.reward_secs = 8;
        c.surprise_secs = 120;
    }
    c.reading_secs = game.config.reading_secs;
    c.need_motion = flag(s, "need_motion", 0);
    c.motion_secs = number(s, "motion_minutes", 5, 0.5, 120) * 60;
    use_motion = flag(s, "use_motion", 1) || c.need_motion;
    pause_hours = number(s, "pause_hours", 3, 0.25, 24);
    int had_lights = lights;
    lights = flag(s, "lights", 1);
    if (had_lights && !lights) Lights_Show(LIGHT_NONE);
    for (int i = 0; i < clip_count; i++) {
        clips[i].disabled = 0;
        cJSON* item;
        cJSON_ArrayForEach(item, cJSON_GetObjectItem(s, "disabled")) {
            const char* id = cJSON_GetStringValue(item);
            if (id && strcmp(id, clips[i].id) == 0) clips[i].disabled = 1;
        }
    }
    Game_Set_Config(&game, &c);
    Game_Motion(&game, use_motion && motion, mono());
    update_running();
    cJSON_Delete(s);
}

static gboolean apply_later(gpointer data) {
    (void)data;
    apply_game_settings();
    return G_SOURCE_REMOVE;
}

/* The password is kept in a file of its own and never sent to the page. */
static int stored_password(char* out, size_t size) {
    cJSON* p = Files_Exists(PASS_FILE) ? Files_Read(PASS_FILE) : NULL;
    if (out) g_strlcpy(out, text(p, "pw"), size);
    int have = text(p, "pw")[0] != '\0';
    cJSON_Delete(p);
    return have;
}

static void read_mqtt(cJSON* s, MQTT_Config* c) {
    memset(c, 0, sizeof(*c));
    const char* pass = text(s, "password");
    if (pass[0]) {
        cJSON* p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "pw", pass);
        Files_Write(PASS_FILE, p);
        cJSON_Delete(p);
        g_strlcpy(c->password, pass, sizeof(c->password));
        cJSON_SetValuestring(cJSON_GetObjectItem(s, "password"), "");
    } else {
        stored_password(c->password, sizeof(c->password));
    }
    g_strlcpy(c->host, text(s, "host"), sizeof(c->host));
    c->port = (int)number(s, "port", 1883, 1, 65535);
    g_strlcpy(c->servers[0].host, c->host, sizeof(c->servers[0].host));
    c->servers[0].port = c->port;
    c->server_count = c->host[0] ? 1 : 0;
    g_strlcpy(c->username, text(s, "username"), sizeof(c->username));
    const char* id = text(s, "client_id");
    if (id[0]) g_strlcpy(c->client_id, id, sizeof(c->client_id));
    else g_snprintf(c->client_id, sizeof(c->client_id), "dragon_game_%s", Device_Prop("serial"));
    c->keepalive = 30;
    c->use_tls = flag(s, "use_tls", 0);
    c->tls_insecure = flag(s, "tls_insecure", 0);
    c->enabled = flag(s, "enabled", 0) && c->host[0];
}

/* On the HTTP thread, before the settings are saved. */
static void on_settings(const char* key, cJSON* data) {
    if (strcmp(key, "mqtt") == 0) {
        MQTT_Config c;
        read_mqtt(data, &c);
        if (mqtt_ready) MQTT_Reconfigure(&c);
        memset(&c, 0, sizeof(c));
    } else if (mqtt_ready) {
        g_idle_add(apply_later, NULL);
    }
}

/* ---- Sensor events and the clock ---- */

static void on_event(cJSON* event, unsigned sub, void* user) {
    (void)user;
    if (sub == sound_sub) {
        cJSON* leq = cJSON_GetObjectItem(event, "LEQ");
        double db = cJSON_IsNumber(leq) ? leq->valuedouble
                    : cJSON_IsString(leq) ? g_ascii_strtod(leq->valuestring, NULL) : 0;
        if (db <= 0) return;
        last_sound = mono();
        if (db > bucket_max) bucket_max = db;
        Game_Sound(&game, db, last_sound);
    } else if (sub == motion_sub) {
        cJSON* state = cJSON_GetObjectItem(event, "state");
        int moving = cJSON_IsTrue(state) || (cJSON_IsNumber(state) && state->valuedouble != 0) ||
                     (cJSON_IsString(state) && strcmp(state->valuestring, "1") == 0);
        if (moving || motion) moved_at = mono();
        motion = moving;
        Game_Motion(&game, use_motion && moving, mono());
    }
}

static unsigned subscribe(const char* json) {
    cJSON* d = cJSON_Parse(json);
    int id = AxEvents_Subscribe(d, NULL);
    cJSON_Delete(d);
    if (id <= 0) syslog(LOG_WARNING, "could not subscribe to %s", json);
    return id > 0 ? (unsigned)id : 0;
}

static gboolean tick(gpointer data) {
    (void)data;
    double now = mono();
    if (strcmp(today.date, Device_Date()) != 0) {
        memset(&today, 0, sizeof(today));
        g_strlcpy(today.date, Device_Date(), sizeof(today.date));
        save_state();
        publish_state();
    }
    if (pause_until && wall() >= pause_until) {
        syslog(LOG_INFO, "the pause is over");
        set_paused(0);
    }
    if (game.in_hours != in_hours()) update_running();
    /* No readings for a while: nothing to react to. */
    if (last_sound && now - last_sound > 30 && game.light >= LIGHT_LEVEL1 && game.light <= LIGHT_LEVEL3)
        Game_Sound(&game, 1, now);
    /* Readings are missing or rare: someone may have changed the setting. */
    static double checked;
    if (!checked) checked = now;
    if (on && !pause_until && game.in_hours && now - MAX(last_sound, checked) > 30) {
        checked = now + 90;
        Sound_Check();
    }
    if (Sound_Interval() > 0) game.config.reading_secs = MIN(Sound_Interval(), 60);
    Game_Tick(&game, now);
    if (++bucket_secs >= 20) {
        if (history_len == HISTORY) memmove(history, history + 1, sizeof(double) * --history_len);
        history[history_len++] = bucket_max;
        if (bucket_max > 0) publish_number("noise", bucket_max);
        bucket_secs = 0;
        bucket_max = 0;
    }
    return G_SOURCE_CONTINUE;
}

/* ---- The page's requests ---- */

typedef struct {
    void (*run)(cJSON* in, cJSON* out);
    cJSON *in, *out;
    int done, refs;
    GMutex lock;
    GCond cond;
} Job;

static void job_unref(Job* job) {
    if (!g_atomic_int_dec_and_test(&job->refs)) return;
    cJSON_Delete(job->in);
    cJSON_Delete(job->out);
    g_mutex_clear(&job->lock);
    g_cond_clear(&job->cond);
    g_free(job);
}

static gboolean run_job(gpointer data) {
    Job* job = data;
    job->run(job->in, job->out);
    g_mutex_lock(&job->lock);
    job->done = 1;
    g_cond_signal(&job->cond);
    g_mutex_unlock(&job->lock);
    job_unref(job);
    return G_SOURCE_REMOVE;
}

static void on_main_loop(HttpResponse* response, cJSON* in, void (*run)(cJSON*, cJSON*)) {
    Job* job = g_new0(Job, 1);
    job->run = run;
    job->in = in;
    job->out = cJSON_CreateObject();
    job->refs = 2;
    g_mutex_init(&job->lock);
    g_cond_init(&job->cond);
    g_idle_add_full(G_PRIORITY_DEFAULT, run_job, job, NULL);
    gint64 deadline = g_get_monotonic_time() + 5 * G_TIME_SPAN_SECOND;
    g_mutex_lock(&job->lock);
    while (!job->done && g_cond_wait_until(&job->cond, &job->lock, deadline)) {}
    int done = job->done;
    g_mutex_unlock(&job->lock);
    cJSON* error = done ? cJSON_GetObjectItem(job->out, "error") : NULL;
    if (!done) Http_Respond_Error(response, 503, "Busy, try again");
    else if (error) Http_Respond_Error(response, 400, error->valuestring);
    else Http_Respond_JSON(response, job->out);
    job_unref(job);
}

static void get_status(cJSON* in, cJSON* out) {
    (void)in;
    double now = mono();
    cJSON_AddStringToObject(out, "version", version);
    cJSON_AddBoolToObject(out, "on", on);
    cJSON_AddBoolToObject(out, "paused", pause_until != 0);
    cJSON_AddNumberToObject(out, "pause_left_min", pause_until ? (double)(pause_until - wall() + 59) / 60 : 0);
    cJSON_AddBoolToObject(out, "in_hours", game.in_hours);
    cJSON_AddNumberToObject(out, "state", game.status);
    cJSON_AddStringToObject(out, "status", Game_Status_Text(game.status));
    cJSON_AddBoolToObject(out, "listening", last_sound && now - last_sound < 90);
    cJSON_AddNumberToObject(out, "leq", last_sound ? game.last_leq : 0);
    cJSON_AddBoolToObject(out, "motion", motion);
    cJSON_AddBoolToObject(out, "talking", now < game.deaf_until);
    cJSON_AddNumberToObject(out, "calm", CLAMP(game.calm_secs / game.config.surprise_secs, 0, 1));
    cJSON_AddNumberToObject(out, "warnings", today.warnings);
    cJSON_AddNumberToObject(out, "rewards", today.rewards);
    cJSON_AddNumberToObject(out, "surprises", today.surprises);
    cJSON_AddStringToObject(out, "sound_setup", Sound_State());
    cJSON_AddNumberToObject(out, "reading_secs", Sound_Interval());
    cJSON_AddStringToObject(out, "light_setup", Lights_State());
    int ok;
    const char* speaker = Audio_Status(&ok);
    cJSON_AddBoolToObject(out, "speaker_ok", ok);
    cJSON_AddStringToObject(out, "speaker", speaker);
    cJSON_AddBoolToObject(out, "mqtt_connected", MQTT_Is_Connected());
    cJSON_AddBoolToObject(out, "mqtt_password_set", stored_password(NULL, 0));
    cJSON_AddItemToObject(out, "history", cJSON_CreateDoubleArray(history, history_len));
}

static void http_status(HttpResponse* response, const HttpRequest* request) {
    (void)request;
    on_main_loop(response, NULL, get_status);
}

static void do_control(cJSON* in, cJSON* out) {
    const char* action = text(in, "action");
    if (strcmp(action, "on") == 0) set_on(1);
    else if (strcmp(action, "off") == 0) set_on(0);
    else if (strcmp(action, "pause") == 0) set_paused(1);
    else if (strcmp(action, "resume") == 0) set_paused(0);
    else if (strcmp(action, "stop") == 0) hush();
    else if (strcmp(action, "setup_sound") == 0) Sound_Enable(5);
    else if (strcmp(action, "setup_fast") == 0) Sound_Enable(1);
    else if (strcmp(action, "setup_lights") == 0) Lights_Add_Profiles();
    else if (strcmp(action, "play") == 0) {
        const char* id = text(in, "id");
        double secs = 0;
        for (int i = 0; i < clip_count; i++)
            if (strcmp(clips[i].id, id) == 0) secs = play_file(id, volume);
        if (secs <= 0) {
            cJSON_AddStringToObject(out, "error", "That line could not be played on the sensor");
            return;
        }
        Game_Talked(&game, secs, mono());
    } else {
        cJSON_AddStringToObject(out, "error", "Unknown action");
        return;
    }
    get_status(NULL, out);
}

static void http_control(HttpResponse* response, const HttpRequest* request) {
    const char* type = Http_Content_Type(request);
    if (strcmp(Http_Method(request), "POST") != 0) {
        Http_Respond_Error(response, 405, "Use POST");
    } else if (!type || strncmp(type, "application/json", 16) != 0) {
        /* Also keeps other web sites from pressing the buttons. */
        Http_Respond_Error(response, 415, "Use application/json");
    } else {
        cJSON* in = Http_Body(request) ? cJSON_Parse(Http_Body(request)) : NULL;
        if (in) on_main_loop(response, in, do_control);
        else Http_Respond_Error(response, 400, "Invalid JSON");
    }
}

/* What the live page shows. Unlike the rest, viewers may read it, so it holds
 * only the game: nothing about the device, its network or MQTT. */
static void get_mood(cJSON* in, cJSON* out) {
    (void)in;
    double now = mono();
    int talking = said && now < said_until;
    cJSON_AddNumberToObject(out, "state", game.status);
    cJSON_AddNumberToObject(out, "light", game.light);
    cJSON_AddNumberToObject(out, "leq", last_sound && now - last_sound < 30 ? game.last_leq : 0);
    cJSON_AddNumberToObject(out, "reading_secs", game.config.reading_secs);
    cJSON_AddItemToObject(out, "levels", cJSON_CreateDoubleArray(game.config.level_db, 3));
    double loud = 0, since = now - game.last_warning, gap = game.config.gap_secs - since;
    for (int i = 0; i < 3; i++)
        if (game.loud_since[i] >= 0) loud = MAX(loud, now - game.loud_since[i]);
    if (gap <= 0 && !game.dropped) gap = game.config.nag_secs - since;
    cJSON_AddNumberToObject(out, "loud", loud);
    cJSON_AddNumberToObject(out, "hold_secs", game.config.hold_secs);
    cJSON_AddNumberToObject(out, "next_in", gap > 0 ? gap : 0);
    cJSON_AddNumberToObject(out, "deaf", game.deaf_until > now ? game.deaf_until - now : 0);
    cJSON_AddNumberToObject(out, "reward_db", game.config.reward_db);
    cJSON_AddNumberToObject(out, "calm", game.config.surprise ? CLAMP(game.calm_secs / game.config.surprise_secs, 0, 1) : -1);
    cJSON_AddNumberToObject(out, "calm_min", game.config.surprise_secs / 60);
    cJSON_AddNumberToObject(out, "moved", motion ? 0 : moved_at ? now - moved_at : -1);
    cJSON_AddBoolToObject(out, "need_motion", game.config.need_motion);
    cJSON_AddNumberToObject(out, "motion_min", game.config.motion_secs / 60);
    cJSON_AddBoolToObject(out, "lights", lights && strcmp(Lights_State(), "ok") == 0);
    cJSON_AddNumberToObject(out, "volume", voices ? volume : 0);
    cJSON_AddNumberToObject(out, "warnings", today.warnings);
    cJSON_AddNumberToObject(out, "reward_in", Game_Reward_In(&game, now));
    cJSON_AddNumberToObject(out, "reward_secs", game.config.reward_secs);
    cJSON_AddStringToObject(out, "line", talking ? said : "");
    cJSON_AddNumberToObject(out, "said", talking ? (now - said_from) / (said_until - said_from) : 0);
    cJSON_AddNumberToObject(out, "stars", today.rewards + today.surprises);
}

static void http_mood(HttpResponse* response, const HttpRequest* request) {
    (void)request;
    on_main_loop(response, NULL, get_mood);
}

static void send_page(HttpResponse* response, const char* file, const char* content_type) {
    char path[300];
    gchar* page = NULL;
    g_snprintf(path, sizeof(path), "%shtml/%s", Files_AppPath(), file);
    if (g_file_get_contents(path, &page, NULL, NULL)) Http_Respond_Page(response, content_type, page);
    else Http_Respond_Error(response, 500, "The live page is missing");
    g_free(page);
}

static void http_live(HttpResponse* response, const HttpRequest* request) {
    (void)request;
    send_page(response, "live.html", "text/html; charset=utf-8");
}

static void http_livescript(HttpResponse* response, const HttpRequest* request) {
    (void)request;
    send_page(response, "live.js", "text/javascript; charset=utf-8");
}

static void http_lines(HttpResponse* response, const HttpRequest* request) {
    (void)request;
    Http_Respond_JSON(response, clip_list);
}

/* ---- Start and stop ---- */

static void load_clips(void) {
    clip_list = Files_Read("settings/clips.json");
    if (!clip_list) clip_list = cJSON_CreateArray();
    cJSON* item;
    cJSON_ArrayForEach(item, clip_list) {
        int kind = (int)number(item, "kind", -1, -1, CLIP_KINDS);
        if (clip_count == MAX_CLIPS || kind < 0 || kind >= CLIP_KINDS) continue;
        g_strlcpy(clips[clip_count].id, text(item, "id"), sizeof(clips[0].id));
        clips[clip_count++].kind = (ClipKind)kind;
    }
    for (int i = 0; i < CLIP_KINDS; i++) last_clip[i] = -1;
}

static gboolean on_term(gpointer data) {
    (void)data;
    g_main_loop_quit(main_loop);
    return G_SOURCE_CONTINUE;
}

int main(void) {
    openlog(APP, LOG_PID, LOG_USER);
    main_loop = g_main_loop_new(NULL, FALSE);
    g_unix_signal_add(SIGTERM, on_term, NULL);
    g_unix_signal_add(SIGINT, on_term, NULL);

    Files_Init(APP);
    cJSON* manifest = Files_Read("manifest.json");
    cJSON* setup = cJSON_GetObjectItem(cJSON_GetObjectItem(manifest, "acapPackageConf"), "setup");
    g_strlcpy(version, text(setup, "version"), sizeof(version));
    cJSON_Delete(manifest);
    syslog(LOG_INFO, "Rumble the Dragon %s", version);

    Vapix_Init();
    Device_Init(APP);
    if (!Device_Prop("serial")) syslog(LOG_WARNING, "no serial number");
    g_snprintf(base, sizeof(base), "dragon_game/%s", Device_Prop("serial"));
    syslog(LOG_INFO, "MQTT topics start with %s", base);
    char dir[300];
    g_snprintf(dir, sizeof(dir), "%slocaldata/tls", Files_AppPath());
    Certs_Init(dir);

    load_clips();
    load_state();
    GameConfig config;
    Game_Default_Config(&config);
    GameOutput out = {on_play, on_light, on_status, NULL};
    Game_Init(&game, &config, &out, mono());

    Lights_Init();
    Sound_Check();
    Audio_Init();
    Settings_Init(on_settings);
    cJSON* m = Settings_Copy("mqtt");
    MQTT_Config mqtt;
    read_mqtt(m, &mqtt);
    cJSON_Delete(m);
    MQTT_Set_State_Callback(on_mqtt_state, NULL);
    char topic[96];
    g_snprintf(topic, sizeof(topic), "%s/+/set", base);
    MQTT_Subscribe(topic);
    MQTT_Subscribe("homeassistant/status");
    MQTT_Init(&mqtt, on_mqtt_message, NULL);
    memset(&mqtt, 0, sizeof(mqtt));
    mqtt_ready = 1;
    apply_game_settings();

    AxEvents_Init(APP, "Rumble the Dragon");
    AxEvents_Set_Callback(on_event);
    sound_sub = subscribe("{\"name\":\"sound\",\"topic0\":{\"tnsaxis\":\"SoundPressureLevel\"},\"topic1\":{\"\":\"Summary\"}}");
    motion_sub = subscribe("{\"name\":\"motion\",\"topic0\":{\"tns1\":\"Device\"},\"topic1\":{\"tnsaxis\":\"Sensor\"},\"topic2\":{\"\":\"PIR\"}}");

    Http_Node("status", http_status);
    Http_Node("control", http_control);
    Http_Node("lines", http_lines);
    Http_Node("mood", http_mood);
    Http_Node("live", http_live);
    Http_Node("livescript", http_livescript);
    Http_Start(APP, HTTP_PORT);
    g_timeout_add_seconds(1, tick, NULL);

    g_main_loop_run(main_loop);

    syslog(LOG_INFO, "stopping");
    AxEvents_Stopping();
    Http_Stop();
    publish("available", "offline");
    save_state();
    Audio_Cleanup();
    Lights_Cleanup();
    MQTT_Cleanup();
    Certs_Cleanup();
    AxEvents_Cleanup();
    cJSON_Delete(clip_list);
    closelog();
    return 0;
}
