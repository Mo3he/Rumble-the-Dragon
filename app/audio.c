#include "audio.h"

#include <dlfcn.h>
#include <glib.h>
#include <math.h>
#include <stdbool.h>
#include <string.h>
#include <syslog.h>

#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>

#include "wav.h"

#define LOG(fmt, args...)      syslog(LOG_INFO, "audio: " fmt, ##args)
#define LOG_WARN(fmt, args...) syslog(LOG_WARNING, "audio: " fmt, ##args)

/* Loaded at run time, so the rest of the app still works without it. */
#define PW_FUNCTIONS(F)                                                                         \
    F(init) F(deinit) F(thread_loop_new) F(thread_loop_start) F(thread_loop_lock)               \
    F(thread_loop_unlock) F(thread_loop_stop) F(thread_loop_destroy) F(thread_loop_get_loop)    \
    F(context_new) F(context_connect) F(context_destroy) F(core_disconnect) F(proxy_destroy)    \
    F(stream_new) F(stream_add_listener) F(stream_connect) F(stream_destroy)                    \
    F(stream_dequeue_buffer) F(stream_queue_buffer) F(stream_state_as_string) F(properties_new)
static struct {
#define F(name) typeof(pw_##name)* name;
    PW_FUNCTIONS(F)
#undef F
} pw;

static struct pw_thread_loop* loop;
static struct pw_context* context;
static struct pw_core* core;
static struct pw_registry* registry;
static struct spa_hook registry_listener, stream_listener, core_listener;
static struct pw_stream* stream;
static char sink[256];
static int  sink_rank;
static uint32_t sink_id;
static char status_text[320];
static guint stop_timer;
static bool core_lost;

/* The clip being played; changed with the loop locked. */
static int16_t* clip;
static size_t clip_len, clip_at;

static bool load_pipewire(void) {
    void* lib = dlopen("libpipewire-0.3.so.0", RTLD_NOW | RTLD_GLOBAL);
    if (!lib) {
        LOG_WARN("no PipeWire: %s", dlerror());
        return false;
    }
#define F(name)                                                      \
    *(void**)&pw.name = dlsym(lib, "pw_" #name);                     \
    if (!pw.name) { LOG_WARN("PipeWire lacks pw_" #name); return false; }
    PW_FUNCTIONS(F)
#undef F
    return true;
}

static void on_process(void* data) {
    (void)data;
    struct pw_buffer* b = pw.stream_dequeue_buffer(stream);
    if (!b) return;
    struct spa_data* d = &b->buffer->datas[0];
    if (d->data) {
        size_t room = d->maxsize / sizeof(int16_t);
        if (b->requested && b->requested < room) room = b->requested;
        size_t left = clip_len - clip_at, n = left < room ? left : room;
        int16_t* out = d->data;
        if (n) memcpy(out, clip + clip_at, n * sizeof(int16_t));
        memset(out + n, 0, (room - n) * sizeof(int16_t));
        clip_at += n;
        d->chunk->offset = 0;
        d->chunk->stride = sizeof(int16_t);
        d->chunk->size = (uint32_t)(room * sizeof(int16_t));
    }
    pw.stream_queue_buffer(stream, b);
}

static void on_state(void* data, enum pw_stream_state old, enum pw_stream_state state,
                     const char* error) {
    (void)data;
    (void)old;
    if (error) LOG_WARN("stream %s: %s", pw.stream_state_as_string(state), error);
}

static const struct pw_stream_events stream_events = {
    PW_VERSION_STREAM_EVENTS, .process = on_process, .state_changed = on_state};

/* The plain speaker output is best, then a variant of it, then a dummy. */
static int rank_of(const char* name) {
    if (strstr(name, "dummy") || strstr(name, "null")) return 1;
    return strchr(name, '.') ? 2 : 3;
}

static void on_global(void* data, uint32_t id, uint32_t permissions, const char* type,
                      uint32_t version, const struct spa_dict* props) {
    (void)data;
    (void)permissions;
    (void)version;
    if (!props || !spa_streq(type, PW_TYPE_INTERFACE_Node)) return;
    const char* class = spa_dict_lookup(props, PW_KEY_MEDIA_CLASS);
    const char* name = spa_dict_lookup(props, PW_KEY_NODE_NAME);
    if (!class || !name || strncmp(class, "Audio/Sink", 10) != 0) return;
    LOG("speaker output available: '%s'", name);
    int rank = rank_of(name);
    if (rank > sink_rank) {
        sink_rank = rank;
        sink_id = id;
        g_strlcpy(sink, name, sizeof(sink));
    }
}

static void on_global_remove(void* data, uint32_t id) {
    (void)data;
    if (sink_rank && id == sink_id) {
        sink_rank = 0;
        sink[0] = '\0';
    }
}

static const struct pw_registry_events registry_events = {
    PW_VERSION_REGISTRY_EVENTS, .global = on_global, .global_remove = on_global_remove};

static void on_core_error(void* data, uint32_t id, int seq, int res, const char* message) {
    (void)data;
    (void)seq;
    LOG_WARN("PipeWire: %s", message);
    if (id == PW_ID_CORE && res == -EPIPE) core_lost = true;
}

static const struct pw_core_events core_events = {PW_VERSION_CORE_EVENTS, .error = on_core_error};

static bool connect_core(void) {
    pw.thread_loop_lock(loop);
    core_lost = false;
    sink_rank = 0;
    sink[0] = '\0';
    core = pw.context_connect(context, NULL, 0);
    if (core) {
        pw_core_add_listener(core, &core_listener, &core_events, NULL);
        registry = pw_core_get_registry(core, PW_VERSION_REGISTRY, 0);
        if (registry) pw_registry_add_listener(registry, &registry_listener, &registry_events, NULL);
    }
    pw.thread_loop_unlock(loop);
    return core != NULL;
}

static void drop_stream(void) {
    if (stream && clip_len) {
        if (clip_at >= clip_len) LOG("played to the end");
        else LOG_WARN("stopped after %d%% of the clip", (int)(100 * clip_at / clip_len));
    }
    if (stream) {
        spa_hook_remove(&stream_listener);
        pw.stream_destroy(stream);
        stream = NULL;
    }
    free(clip);
    clip = NULL;
    clip_len = clip_at = 0;
}

static void disconnect_core(void) {
    drop_stream();
    if (registry) {
        spa_hook_remove(&registry_listener);
        pw.proxy_destroy((struct pw_proxy*)registry);
        registry = NULL;
    }
    if (core) {
        spa_hook_remove(&core_listener);
        pw.core_disconnect(core);
        core = NULL;
    }
}

int Audio_Init(void) {
    if (!load_pipewire()) return 0;
    pw.init(NULL, NULL);
    loop = pw.thread_loop_new("dragon-audio", NULL);
    if (!loop || pw.thread_loop_start(loop) != 0) {
        LOG_WARN("could not start the audio loop");
        return 0;
    }
    pw.thread_loop_lock(loop);
    context = pw.context_new(pw.thread_loop_get_loop(loop), NULL, 0);
    pw.thread_loop_unlock(loop);
    if (!context || !connect_core()) {
        LOG_WARN("could not connect to PipeWire");
        return 0;
    }
    return 1;
}

static gboolean stop_later(gpointer data) {
    (void)data;
    stop_timer = 0;
    pw.thread_loop_lock(loop);
    drop_stream();
    pw.thread_loop_unlock(loop);
    return G_SOURCE_REMOVE;
}

void Audio_Stop(void) {
    if (stop_timer) g_source_remove(stop_timer);
    if (loop) stop_later(NULL);
    stop_timer = 0;
}

double Audio_Play(const char* path, int volume) {
    if (!context) return 0;
    Audio_Stop();
    if (core_lost || !core) {
        pw.thread_loop_lock(loop);
        disconnect_core();
        pw.thread_loop_unlock(loop);
        if (!connect_core()) return 0;
        g_usleep(300000); /* for the list of speakers */
    }

    gchar* file = NULL;
    gsize size = 0;
    if (!g_file_get_contents(path, &file, &size, NULL)) {
        LOG_WARN("cannot read %s", path);
        return 0;
    }
    size_t samples = 0;
    int rate = 0;
    int16_t* pcm = Wav_Decode((const uint8_t*)file, size, &samples, &rate);
    g_free(file);
    if (!pcm || !samples) {
        LOG_WARN("%s is not a clip", path);
        free(pcm);
        return 0;
    }
    /* 100 is as recorded, and each 10 less is 3 dB quieter. */
    double gain = volume <= 0 ? 0 : pow(10, (MIN(volume, 100) - 100) * 0.3 / 20);
    for (size_t i = 0; i < samples; i++) pcm[i] = (int16_t)(pcm[i] * gain);

    pw.thread_loop_lock(loop);
    int res = -1;
    if (sink[0]) {
        clip = pcm;
        clip_len = samples;
        clip_at = 0;
        stream = pw.stream_new(core, "dragon-game",
                               pw.properties_new(PW_KEY_MEDIA_TYPE, "Audio", PW_KEY_MEDIA_CATEGORY,
                                                 "Playback", PW_KEY_TARGET_OBJECT, sink, NULL));
        if (stream) {
            pw.stream_add_listener(stream, &stream_listener, &stream_events, NULL);
            uint8_t buf[1024];
            struct spa_pod_builder builder = SPA_POD_BUILDER_INIT(buf, sizeof(buf));
            const struct spa_pod* params[1] = {spa_format_audio_raw_build(
                &builder, SPA_PARAM_EnumFormat,
                &SPA_AUDIO_INFO_RAW_INIT(.format = SPA_AUDIO_FORMAT_S16, .rate = (uint32_t)rate,
                                         .channels = 1))};
            res = pw.stream_connect(stream, PW_DIRECTION_OUTPUT, PW_ID_ANY,
                                    PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS, params, 1);
        }
        if (res < 0) drop_stream();
    } else {
        free(pcm);
        LOG_WARN("no speaker found");
    }
    pw.thread_loop_unlock(loop);
    if (res < 0) return 0;

    double secs = (double)samples / rate;
    stop_timer = g_timeout_add((guint)(secs * 1000) + 800, stop_later, NULL);
    LOG("playing %s (%.1f s)", path, secs);
    return secs;
}

const char* Audio_Status(int* ok) {
    *ok = 0;
    if (!context || !core || core_lost) return "The sensor's audio system is not available";
    pw.thread_loop_lock(loop);
    *ok = sink_rank > 1;
    g_strlcpy(status_text, sink[0] ? sink : "No speaker found", sizeof(status_text));
    pw.thread_loop_unlock(loop);
    return status_text;
}

void Audio_Cleanup(void) {
    if (!loop) return;
    Audio_Stop();
    pw.thread_loop_lock(loop);
    disconnect_core();
    pw.thread_loop_unlock(loop);
    pw.thread_loop_stop(loop);
    if (context) pw.context_destroy(context);
    pw.thread_loop_destroy(loop);
    pw.deinit();
    loop = NULL;
    context = NULL;
}
