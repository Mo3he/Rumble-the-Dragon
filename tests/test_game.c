#include "../app/game.h"

#include <stdio.h>
#include <string.h>

static int fails, checks, plays[CLIP_KINDS], total;
static GameLight light;
static GameStatus status;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d %s\n", __func__, __LINE__, #c); } } while (0)

static double play(ClipKind k, void* u) { (void)u; plays[k]++; total++; return 8; }
static void on_light(GameLight l, void* u) { (void)u; light = l; }
static void on_status(GameStatus s, void* u) { (void)u; status = s; }

static Game g;
static double now;
static void start(void) {
    GameConfig c;
    Game_Default_Config(&c);
    GameOutput o = {play, on_light, on_status, NULL};
    memset(plays, 0, sizeof(plays));
    total = 0; light = LIGHT_NONE; now = 1000;
    Game_Init(&g, &c, &o, now);
    Game_Set_Running(&g, 1, 0, 1, now);
}
/* A reading every 5 s, a tick every second. While a clip plays, its own sound. */
static void sound(double db, int secs) {
    for (int i = 0; i < secs; i++) {
        now++;
        Game_Tick(&g, now);
        if ((int)now % 5 == 0) Game_Sound(&g, now < g.deaf_until ? 88 : db, now);
    }
}

static void quiet_room_stays_silent(void) { start(); sound(45, 7200); CHECK(total == 0); CHECK(light == LIGHT_NONE); CHECK(status == GAME_ASLEEP); }
static void short_shout_only_lights(void) { start(); sound(60, 20); sound(87, 10); CHECK(light == LIGHT_LEVEL3); CHECK(total == 0); sound(60, 10); CHECK(light == LIGHT_NONE); CHECK(total == 0); }
static void each_level_has_its_warning(void) {
    double db[] = {72, 78, 88};
    for (int i = 0; i < 3; i++) { start(); sound(db[i], 22); CHECK(plays[i] == 1); CHECK(total == 1); CHECK(light == LIGHT_TALKING); }
}
static void own_voice_is_ignored(void) { start(); sound(72, 22); sound(55, 25); CHECK(total == 1); CHECK(plays[CLIP_LEVEL3] == 0); }
static void reward_once_after_warning(void) {
    start(); sound(72, 22); sound(55, 60);
    CHECK(plays[CLIP_REWARD] == 1); CHECK(total == 2);
    sound(55, 300); CHECK(total == 2); CHECK(status == GAME_ASLEEP); CHECK(light == LIGHT_NONE);
}
static void no_reward_without_warning(void) { start(); sound(55, 600); CHECK(total == 0); }
static void endless_noise_is_not_nagged(void) { start(); sound(72, 170); CHECK(total == 1); sound(72, 60); CHECK(total == 2); }
static void louder_escalates(void) { start(); sound(72, 22); sound(88, 80); CHECK(plays[CLIP_LEVEL1] == 1); CHECK(plays[CLIP_LEVEL3] == 1); CHECK(total == 2); }
static void loud_again_after_a_drop(void) { start(); sound(72, 22); sound(67, 40); sound(72, 25); CHECK(plays[CLIP_LEVEL1] == 2); CHECK(plays[CLIP_REWARD] == 0); }
static void surprise_when_calm(void) { start(); sound(60, 24 * 60); CHECK(total == 0); sound(60, 120); CHECK(plays[CLIP_SURPRISE] == 1); CHECK(total == 1); sound(60, 20 * 60); CHECK(total == 1); sound(60, 10 * 60); CHECK(plays[CLIP_SURPRISE] == 2); }
static void empty_room_earns_nothing(void) { start(); sound(60, 20 * 60); sound(45, 4 * 3600); CHECK(total == 0); sound(60, 10 * 60); CHECK(total == 0); }
static void warning_restarts_calm(void) { start(); sound(60, 20 * 60); sound(72, 22); sound(60, 15 * 60); CHECK(plays[CLIP_SURPRISE] == 0); }
static void motion_counts_as_present(void) {
    start();
    for (int i = 0; i < 27; i++) { Game_Motion(&g, 1, now); sound(50, 3); Game_Motion(&g, 0, now); sound(50, 57); }
    CHECK(plays[CLIP_SURPRISE] == 1);
}
static void works_without_motion_sensor(void) { start(); sound(58, 27 * 60); CHECK(plays[CLIP_SURPRISE] == 1); }
static void surprise_can_be_off(void) { start(); GameConfig c = g.config; c.surprise = 0; Game_Set_Config(&g, &c); sound(60, 3600); CHECK(total == 0); }
static void pause_is_silent_and_dark(void) {
    start(); sound(88, 10); CHECK(light == LIGHT_LEVEL3);
    Game_Set_Running(&g, 1, 1, 1, now); CHECK(light == LIGHT_NONE); CHECK(status == GAME_PAUSED);
    sound(90, 3600); CHECK(total == 0); CHECK(light == LIGHT_NONE);
    Game_Set_Running(&g, 1, 0, 1, now); CHECK(status == GAME_ASLEEP); CHECK(total == 0);
    sound(88, 22); CHECK(total == 1);
}
static void pause_forgets_the_warning(void) { start(); sound(72, 22); Game_Set_Running(&g, 1, 1, 1, now); sound(50, 100); Game_Set_Running(&g, 1, 0, 1, now); sound(50, 100); CHECK(plays[CLIP_REWARD] == 0); }
static void off_and_night(void) { start(); Game_Set_Running(&g, 0, 0, 1, now); CHECK(status == GAME_OFF); sound(90, 60); Game_Set_Running(&g, 1, 0, 0, now); CHECK(status == GAME_RESTING); sound(90, 60); CHECK(total == 0); }

static void need_motion(void) { GameConfig c = g.config; c.need_motion = 1; c.motion_secs = 60; Game_Set_Config(&g, &c); Game_Tick(&g, now); }
static void nobody_near_means_silent(void) { start(); need_motion(); CHECK(status == GAME_WAITING); sound(90, 600); CHECK(total == 0); CHECK(light == LIGHT_NONE); }
static void visitor_starts_the_game(void) {
    start(); need_motion(); sound(88, 60); Game_Motion(&g, 1, now); CHECK(status == GAME_ASLEEP); sound(88, 10); CHECK(total == 0);
    sound(88, 12); CHECK(plays[CLIP_LEVEL3] == 1);
}
static void visitor_may_stand_still(void) { start(); need_motion(); Game_Motion(&g, 1, now); sound(50, 5); Game_Motion(&g, 0, now); sound(50, 50); CHECK(status == GAME_ASLEEP); sound(50, 15); CHECK(status == GAME_WAITING); }
static void long_motion_counts_until_its_end(void) { start(); need_motion(); Game_Motion(&g, 1, now); sound(50, 900); Game_Motion(&g, 0, now); sound(50, 30); CHECK(status == GAME_ASLEEP); }
static void leaving_does_not_cut_him_off(void) {
    start(); need_motion(); Game_Motion(&g, 1, now); sound(50, 5); Game_Motion(&g, 0, now); sound(50, 35); sound(88, 22);
    CHECK(total == 1); while (now < g.deaf_until - 1) { sound(50, 1); CHECK(status == GAME_AWAKE); }
    sound(50, 5); CHECK(status == GAME_WAITING); sound(50, 120); CHECK(total == 1);
}
static void reward_counts_down(void) {
    start(); CHECK(Game_Reward_In(&g, now) == -1); sound(72, 22); CHECK(Game_Reward_In(&g, now) == 30);
    while (g.quiet_since < 0) sound(55, 1);
    sound(55, 10); CHECK(Game_Reward_In(&g, now) == 20); sound(72, 5); CHECK(Game_Reward_In(&g, now) == 30);
    sound(55, 60); CHECK(plays[CLIP_REWARD] == 1); CHECK(Game_Reward_In(&g, now) == -1);
}
static void five_minutes_by_default(void) { GameConfig c; Game_Default_Config(&c); CHECK(c.need_motion == 0); CHECK(c.motion_secs == 300); }
static void need_motion_respects_pause(void) { start(); need_motion(); Game_Set_Running(&g, 1, 1, 1, now); Game_Motion(&g, 1, now); CHECK(status == GAME_PAUSED); sound(90, 60); CHECK(total == 0); }

/* Readings every second of speech, which dips between words. */
static void speech(double loud, double dip, int secs) {
    for (int i = 0; i < secs; i++) { now++; Game_Tick(&g, now); Game_Sound(&g, now < g.deaf_until - 1 ? 88 : i % 3 ? loud : dip, now); }
}
static void every_second(void) { start(); GameConfig c = g.config; c.reading_secs = 1; Game_Set_Config(&g, &c); }
static void dips_do_not_reset_the_hold(void) { every_second(); speech(82, 55, 20); CHECK(total == 1); CHECK(plays[CLIP_LEVEL2] == 1); }
static void light_answers_within_a_second(void) { every_second(); speech(55, 55, 10); CHECK(light == LIGHT_NONE); speech(88, 88, 1); CHECK(light == LIGHT_LEVEL3); CHECK(total == 0); }
static void one_bang_is_not_a_warning(void) { every_second(); speech(50, 50, 10); speech(95, 95, 1); speech(50, 50, 30); CHECK(total == 0); CHECK(light == LIGHT_NONE); }
static void own_voice_ignored_every_second(void) { every_second(); speech(80, 80, 20); speech(50, 50, 60); CHECK(total == 2); CHECK(plays[CLIP_REWARD] == 1); }
static void demo_fits_in_a_minute(void) {
    every_second(); GameConfig c = g.config; c.hold_secs = 4; c.gap_secs = 15; c.reward_secs = 8; Game_Set_Config(&g, &c); double from = now;
    while (total < 1) speech(88, 88, 1);
    while (total < 2) speech(50, 50, 1);
    CHECK(plays[CLIP_LEVEL3] == 1); CHECK(plays[CLIP_REWARD] == 1); CHECK(now - from < 45);
}

/* As measured on a D6310: the last reading with his voice in it comes up to 2 s
 * after the clip (8 s here) plus one reading (5 s). */
static void end_of_own_voice_is_not_noise(void) {
    start();
    while (total < 1) { now += 5; Game_Tick(&g, now); Game_Sound(&g, 73, now); }
    double said = now;
    double at[] = {5, 10, 15};
    for (int i = 0; i < 3; i++) { now = said + at[i]; Game_Tick(&g, now); Game_Sound(&g, 82, now); }
    CHECK(light == LIGHT_NONE);
    CHECK(g.loud_since[0] < 0);
}

static void one_loud_spell_is_one_level(void) { start(); for (int i = 0; i < 12; i++) sound(i % 2 ? 76 : 71, 5); CHECK(plays[CLIP_LEVEL1] == 1); CHECK(plays[CLIP_LEVEL2] == 0); CHECK(plays[CLIP_LEVEL3] == 0); }

int main(void) {
    one_loud_spell_is_one_level();
    end_of_own_voice_is_not_noise();
    dips_do_not_reset_the_hold(); light_answers_within_a_second(); one_bang_is_not_a_warning(); own_voice_ignored_every_second(); demo_fits_in_a_minute();
    nobody_near_means_silent(); visitor_starts_the_game(); visitor_may_stand_still(); long_motion_counts_until_its_end();
    leaving_does_not_cut_him_off(); need_motion_respects_pause(); five_minutes_by_default(); reward_counts_down();
    quiet_room_stays_silent(); short_shout_only_lights(); each_level_has_its_warning(); own_voice_is_ignored();
    reward_once_after_warning(); no_reward_without_warning(); endless_noise_is_not_nagged(); louder_escalates();
    loud_again_after_a_drop(); surprise_when_calm(); empty_room_earns_nothing(); warning_restarts_calm();
    motion_counts_as_present(); works_without_motion_sensor(); surprise_can_be_off(); pause_is_silent_and_dark();
    pause_forgets_the_warning(); off_and_night();
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
