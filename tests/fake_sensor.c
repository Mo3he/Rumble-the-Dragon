/* Stands in for the device so the real program can run on a computer. Sound
 * level and motion are read every second from /t/leq and /t/pir; lights and
 * clips are printed. */
#include <glib.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../app/audio.h"
#include "../app/axevents.h"
#include "../app/device.h"
#include "../app/vapix.h"
#include "../app/wav.h"

__attribute__((constructor)) static void unbuffered(void) { setvbuf(stdout, NULL, _IONBF, 0); }
void syslog(int p, const char* f, ...) { (void)p; va_list a; va_start(a, f); printf("log: "); vprintf(f, a); printf("\n"); va_end(a); }
static AxEvents_Callback cb;
static double read_value(const char* f) { char* s = NULL; double v = 0; if (g_file_get_contents(f, &s, NULL, NULL)) v = atof(s); g_free(s); return v; }
static gboolean feed(gpointer d) {
    (void)d; static double was = -1;
    double leq = read_value("/t/leq"), pir = read_value("/t/pir");
    if (cb && leq > 0) { cJSON* e = cJSON_CreateObject(); cJSON_AddNumberToObject(e, "LEQ", leq); cb(e, 1, NULL); cJSON_Delete(e); }
    if (cb && pir != was) { was = pir; cJSON* e = cJSON_CreateObject(); cJSON_AddBoolToObject(e, "state", pir > 0); cb(e, 2, NULL); cJSON_Delete(e); }
    return TRUE;
}
int AxEvents_Init(const char* a, const char* b) { (void)a; (void)b; g_timeout_add(1000, feed, NULL); return 1; }
void AxEvents_Set_Callback(AxEvents_Callback c) { cb = c; }
void AxEvents_Stopping(void) {}
void AxEvents_Cleanup(void) {}
int AxEvents_Subscribe(cJSON* d, void* u) { (void)u; static int n; char* s = cJSON_PrintUnformatted(d); printf("SUB %s\n", s); free(s); return ++n; }
void Device_Init(const char* p) { (void)p; }
const char* Device_Prop(const char* n) { return strcmp(n, "serial") ? "" : "TEST00000001"; }
static const char* fmt(const char* f) { static char b[4][40]; static int i; i = (i + 1) % 4; time_t t = time(NULL); strftime(b[i], 40, f, localtime(&t)); return b[i]; }
const char* Device_Date(void) { return fmt("%Y-%m-%d"); }
int Device_Seconds_Since_Midnight(void) { double h = read_value("/t/hour"); return h > 0 ? (int)(h * 3600) : 12 * 3600; }
void Vapix_Init(void) {}
/* /t/spl holds "off", "60" or "none"; setting it is remembered here. */
static char* analytics(const char* b) {
    static int set, every = 5; char* mode = NULL; char out[400];
    g_file_get_contents("/t/spl", &mode, NULL, NULL);
    if (strstr(b, "setPluginsSettings")) { printf("SOUND %s\n", b); { const char* e = strstr(b, "Interval\":"); if (e) every = atoi(e + 10); } set = !mode || strncmp(mode, "stuck", 5) != 0; g_free(mode); return strdup("{\"data\":{}}"); }
    int none = mode && strncmp(mode, "none", 4) == 0, slow = mode && strncmp(mode, "60", 2) == 0;
    snprintf(out, sizeof(out), "{\"data\":{\"devices\":[{\"id\":\"0\",\"inputs\":[{\"id\":\"0\",\"plugins\":[{\"id\":\"%s\",\"settings\":{\"enable\":%s,\"summaryEventInterval\":%d}}]}]}]}}", none ? "Other" : "SoundPressureLevel", set || slow ? "true" : "false", set ? every : 60);
    g_free(mode); return strdup(out);
}
char* Vapix_Post(const char* c, const char* b) { if (strstr(c, "audioanalytics")) return analytics(b); const char* m = strstr(b, "\"method\""); if (!strstr(b, "\"stop\"")) printf("LIGHT %s\n", m); return strdup("{\"data\":{}}"); }
/* Light profiles: starts with one of them, and remembers the ones added. */
static char profiles[2000] = "{\"profile\":\"Dragon Ocean\"}";
char* Vapix_Get_Path(const char* p) { (void)p; return g_strdup_printf("{\"data\":[%s]}", profiles); }
char* Vapix_Post_Path(const char* p, const char* b) { cJSON* j = cJSON_Parse(b); printf("CREATE%s %s %s\n", j ? "" : " BAD JSON", p, b); 
    const char* name = cJSON_GetStringValue(cJSON_GetObjectItem(cJSON_GetObjectItem(j, "data"), "profile"));
    if (name) { size_t n = strlen(profiles); snprintf(profiles + n, sizeof(profiles) - n, ",{\"profile\":\"%s\"}", name); }
    cJSON_Delete(j); return strdup("{}"); }
int Audio_Init(void) { return 1; }
void Audio_Cleanup(void) {}
void Audio_Stop(void) { printf("AUDIO stop\n"); }
double Audio_Play(const char* path, int volume) {
    char* d; gsize n; size_t s = 0; int r = 1;
    if (!g_file_get_contents(path, &d, &n, NULL)) { printf("MISSING %s\n", path); return 0; }
    free(Wav_Decode((uint8_t*)d, n, &s, &r)); g_free(d);
    printf("AUDIO play %s vol %d, %.1f s\n", strrchr(path, '/') + 1, volume, (double)s / r);
    return getenv("REAL_LENGTH") ? (double)s / r : 1; /* quick, so tests are too */
}
const char* Audio_Status(int* ok) { *ok = 1; return "fake speaker"; }
