#include "game.h"

#include <math.h>
#include <string.h>

/* Decisions use the average over this long. */
#define AVERAGE_SECS 5.0
/* Someone was heard or seen this recently: they are still there. */
#define PRESENT_SECS 300.0
/* Nobody for this long: the calm time was an empty room. */
#define EMPTY_SECS 600.0
/* A surprise needs somebody there to hear it right now. */
#define HERE_NOW_SECS 30.0
#define REWARD_LIGHT_SECS 10.0

void Game_Default_Config(GameConfig* c) {
    memset(c, 0, sizeof(*c));
    c->level_db[0] = 70;
    c->level_db[1] = 76;
    c->level_db[2] = 82;
    c->hold_secs = 15;
    c->gap_secs = 45;
    c->nag_secs = 180;
    c->reward_db = 66;
    c->reward_secs = 30;
    c->surprise = 1;
    c->surprise_secs = 25 * 60;
    c->activity_db = 56;
    c->reading_secs = 5;
    c->motion_secs = 5 * 60;
}

static int running(const Game* g) {
    return g->on && !g->paused && g->in_hours && g->here;
}

static void set_light(Game* g, GameLight light) {
    if (light == g->light) return;
    g->light = light;
    if (g->out.light) g->out.light(light, g->out.user);
}

static void set_status(Game* g, GameStatus status) {
    if (status == g->status) return;
    g->status = status;
    if (g->out.status) g->out.status(status, g->out.user);
}

static void forget_loud(Game* g) {
    for (int i = 0; i < 3; i++) g->loud_since[i] = -1;
    g->heard_count = 0;
}

static void reset(Game* g) {
    forget_loud(g);
    g->awake = 0;
    g->quiet_since = -1;
    g->calm_secs = 0;
    g->last_level = 0;
    g->dropped = 1;
    g->light_until = 0;
}

static GameStatus idle_status(const Game* g) {
    if (!g->on) return GAME_OFF;
    if (g->paused) return GAME_PAUSED;
    if (!g->in_hours) return GAME_RESTING;
    if (!g->here) return GAME_WAITING;
    return GAME_ASLEEP;
}

void Game_Init(Game* g, const GameConfig* config, const GameOutput* out, double now) {
    memset(g, 0, sizeof(*g));
    g->config = *config;
    g->out = *out;
    g->last_warning = now - 1e9;
    g->last_activity = now - 1e9;
    g->last_motion = now - 1e9;
    g->here = 1;
    g->last_tick = now;
    g->deaf_until = now;
    reset(g);
    g->status = GAME_OFF;
}

void Game_Set_Config(Game* g, const GameConfig* config) {
    g->config = *config;
}

static void set_running(Game* g, int on, int paused, int in_hours, int here) {
    int was = running(g);
    g->on = on;
    g->paused = paused;
    g->in_hours = in_hours;
    g->here = here;
    if (running(g) != was) {
        reset(g);
        set_light(g, LIGHT_NONE);
    }
    if (!running(g) || !was) set_status(g, idle_status(g));
}

/* Whoever is there may stand still for a while, and Rumble finishes what he
 * was saying when they leave. */
static int someone_here(const Game* g, double now) {
    if (!g->config.need_motion || g->motion) return 1;
    return now - g->last_motion < g->config.motion_secs || (g->here && now < g->deaf_until);
}

static void update_here(Game* g, double now) {
    int here = someone_here(g, now);
    if (here != g->here) set_running(g, g->on, g->paused, g->in_hours, here);
}

void Game_Set_Running(Game* g, int on, int paused, int in_hours, double now) {
    g->last_tick = now;
    set_running(g, on, paused, in_hours, someone_here(g, now));
}

void Game_Talked(Game* g, double secs, double now) {
    /* The next reading still covers the end of the clip, and arrives late: on
     * a D6310, up to 2 s after the clip's length plus one reading. */
    double until = now + secs + g->config.reading_secs + 3;
    if (until > g->deaf_until) g->deaf_until = until;
    forget_loud(g);
    g->quiet_since = -1;
}

/* Returns 0 when there was no clip to play. */
static int talk(Game* g, ClipKind kind, GameLight light, double light_min, double now) {
    double secs = g->out.play ? g->out.play(kind, g->out.user) : 0;
    double shine = secs + 1 > light_min ? secs + 1 : light_min;
    Game_Talked(g, secs, now);
    g->light_until = now + shine;
    set_light(g, light);
    return secs > 0;
}

static int level_of(const Game* g, double leq) {
    int level = 0;
    for (int i = 0; i < 3; i++)
        if (leq >= g->config.level_db[i]) level = i + 1;
    return level;
}

/* Adds a reading and returns the average in dB. */
static double average(Game* g, double leq, double now) {
    int kept = 0;
    for (int i = g->heard_count == GAME_READINGS; i < g->heard_count; i++)
        if (now - g->heard[i].at < AVERAGE_SECS - 0.1) g->heard[kept++] = g->heard[i];
    g->heard[kept].at = now;
    g->heard[kept++].energy = pow(10, leq / 10);
    g->heard_count = kept;
    double sum = 0;
    for (int i = 0; i < kept; i++) sum += g->heard[i].energy;
    return kept == 1 ? leq : 10 * log10(sum / kept);
}

static void warn(Game* g, int level, double now) {
    static const GameStatus status[] = {GAME_STIRRING, GAME_WAKING, GAME_AWAKE};
    g->last_warning = now;
    g->last_level = level;
    g->dropped = 0;
    g->awake = 1;
    g->calm_secs = 0;
    set_status(g, status[level - 1]);
    talk(g, (ClipKind)(CLIP_LEVEL1 + level - 1), LIGHT_TALKING, 3, now);
}

void Game_Sound(Game* g, double leq, double now) {
    g->last_leq = leq;
    if (!running(g) || now < g->deaf_until) return;

    /* The light answers a loud moment at once. */
    int sudden = level_of(g, leq);
    leq = average(g, leq, now);
    int level = level_of(g, leq);
    for (int i = 0; i < 3; i++) {
        if (level <= i) g->loud_since[i] = -1;
        else if (g->loud_since[i] < 0) g->loud_since[i] = now;
    }
    if (level < g->last_level) g->dropped = 1;
    if (leq >= g->config.activity_db) g->last_activity = now;

    if (now >= g->light_until) set_light(g, (GameLight)(LIGHT_NONE + (sudden > level ? sudden : level)));

    /* The loudest level that lasted long enough. */
    int lasted = 0;
    for (int i = 0; i < 3; i++)
        if (g->loud_since[i] >= 0 && now - g->loud_since[i] >= g->config.hold_secs) lasted = i + 1;
    if (lasted) {
        double since = now - g->last_warning;
        int fresh = g->dropped || lasted > g->last_level;
        if (since >= g->config.gap_secs && (fresh || since >= g->config.nag_secs)) {
            warn(g, lasted, now);
            return;
        }
    }

    if (leq >= g->config.reward_db) {
        g->quiet_since = -1;
    } else if (g->quiet_since < 0) {
        g->quiet_since = now;
    } else if (g->awake && now - g->quiet_since >= g->config.reward_secs) {
        g->awake = 0;
        g->last_level = 0;
        g->dropped = 1;
        g->calm_secs = 0;
        set_status(g, GAME_REWARD_TIME);
        talk(g, CLIP_REWARD, LIGHT_REWARD, REWARD_LIGHT_SECS, now);
    }
}

void Game_Motion(Game* g, int moving, double now) {
    if (moving || g->motion) g->last_motion = now;
    g->motion = moving;
    if (moving) g->last_activity = now;
    update_here(g, now);
}

void Game_Tick(Game* g, double now) {
    double passed = now - g->last_tick;
    g->last_tick = now;
    update_here(g, now);
    if (!running(g)) return;
    if (g->motion) g->last_activity = now;

    if (g->light_until > 0 && now >= g->light_until) {
        g->light_until = 0;
        set_light(g, LIGHT_NONE);
        if (g->status == GAME_REWARD_TIME || g->status == GAME_SURPRISE_TIME)
            set_status(g, GAME_ASLEEP);
    }

    double alone = now - g->last_activity;
    if (alone >= EMPTY_SECS) g->calm_secs = 0;
    else if (!g->awake && alone < PRESENT_SECS && passed > 0 && passed < 10) g->calm_secs += passed;

    if (g->config.surprise && g->calm_secs >= g->config.surprise_secs && alone < HERE_NOW_SECS &&
        now >= g->deaf_until && !g->awake && g->last_leq < g->config.level_db[0]) {
        g->calm_secs = 0;
        set_status(g, GAME_SURPRISE_TIME);
        talk(g, CLIP_SURPRISE, LIGHT_REWARD, REWARD_LIGHT_SECS, now);
    }
}

double Game_Reward_In(const Game* g, double now) {
    if (!running(g) || !g->awake) return -1;
    double left = g->config.reward_secs - (g->quiet_since < 0 ? 0 : now - g->quiet_since);
    return left > 0 ? left : 0;
}

const char* Game_Status_Text(GameStatus status) {
    switch (status) {
        case GAME_OFF: return "Switched off";
        case GAME_PAUSED: return "Paused";
        case GAME_RESTING: return "Resting until morning";
        case GAME_WAITING: return "Waiting for visitors";
        case GAME_ASLEEP: return "Fast asleep";
        case GAME_STIRRING: return "Stirring";
        case GAME_WAKING: return "Waking up";
        case GAME_AWAKE: return "Awake!";
        case GAME_REWARD_TIME: return "Rainbow time!";
        case GAME_SURPRISE_TIME: return "Surprise rainbow!";
    }
    return "";
}
