/* The rules of the dragon game, free of any device code so they can be tested
 * on a computer. Feed it sound readings, motion and a tick every second; it
 * says what to light and which kind of clip to play.
 *
 * Times are seconds on a clock that never jumps (monotonic), except the hours
 * the game runs, which the caller works out. */
#ifndef GAME_H
#define GAME_H

typedef enum {
    CLIP_LEVEL1, /* Rumble stirs: a little too loud */
    CLIP_LEVEL2, /* waking up: much too loud */
    CLIP_LEVEL3, /* awake: way too loud */
    CLIP_REWARD, /* quiet again after a warning */
    CLIP_SURPRISE, /* calm for a long while */
    CLIP_KINDS
} ClipKind;

typedef enum {
    LIGHT_NONE, /* the device's own light, such as a CO2 colour, shows */
    LIGHT_LEVEL1,
    LIGHT_LEVEL2,
    LIGHT_LEVEL3,
    LIGHT_TALKING,
    LIGHT_REWARD
} GameLight;

typedef enum {
    GAME_OFF,
    GAME_PAUSED,
    GAME_RESTING, /* outside the hours it runs */
    GAME_WAITING, /* nobody has moved nearby recently */
    GAME_ASLEEP,
    GAME_STIRRING,
    GAME_WAKING,
    GAME_AWAKE,
    GAME_REWARD_TIME,
    GAME_SURPRISE_TIME
} GameStatus;

typedef struct {
    double level_db[3];     /* where each level starts */
    double hold_secs;       /* loud for this long before Rumble speaks */
    double gap_secs;        /* at least this long between warnings */
    double nag_secs;        /* noise that never stops: warn again after this */
    double reward_db;       /* quiet is below this */
    double reward_secs;     /* for this long after a warning */
    int    surprise;        /* surprise rewards on */
    double surprise_secs;   /* calm time that earns one */
    double reading_secs;    /* what one sound reading covers */
    double activity_db;     /* above this, somebody is there */
    int    need_motion;     /* play only if someone moved nearby recently */
    double motion_secs;     /* how recently; a PIR misses people who stand still */
} GameConfig;

typedef struct {
    /* Plays a clip of this kind. Returns its length in seconds, 0 if none. */
    double (*play)(ClipKind kind, void* user);
    void (*light)(GameLight light, void* user);
    void (*status)(GameStatus status, void* user);
    void* user;
} GameOutput;

#define GAME_READINGS 16

typedef struct {
    GameConfig config;
    GameOutput out;
    int on, paused, in_hours, here;
    double loud_since[3];   /* -1 when below that level */
    double last_warning;
    int    last_level;      /* of the last warning */
    int    dropped;         /* below last_level since then */
    int    awake;           /* a warning still waits for its reward */
    double quiet_since;
    double calm_secs, last_tick, last_activity, last_motion;
    double deaf_until;      /* hears its own voice until then */
    double light_until;     /* a talking or reward light ends then */
    double last_leq;
    /* The last few readings: speech dips between words, so what counts is the
     * average over some seconds, however often readings come. */
    struct { double at, energy; } heard[GAME_READINGS];
    int    heard_count;
    int    motion;
    GameLight  light;
    GameStatus status;
} Game;

void Game_Default_Config(GameConfig* config);
void Game_Init(Game* game, const GameConfig* config, const GameOutput* out, double now);
void Game_Set_Config(Game* game, const GameConfig* config);
/* Whether it is switched on, paused, and within the hours it runs. */
void Game_Set_Running(Game* game, int on, int paused, int in_hours, double now);
void Game_Sound(Game* game, double leq, double now);
void Game_Motion(Game* game, int moving, double now);
void Game_Tick(Game* game, double now);
/* Something else played a clip this long: don't react to it. */
void Game_Talked(Game* game, double secs, double now);
/* Seconds of quiet still needed for the reward, -1 when none is waiting. */
double Game_Reward_In(const Game* game, double now);
const char* Game_Status_Text(GameStatus status);

#endif
