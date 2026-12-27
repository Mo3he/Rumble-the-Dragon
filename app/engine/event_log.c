#include "event_log.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <syslog.h>

static void put(int priority, const char* source, const char* fmt, va_list ap) {
    char msg[512];
    vsnprintf(msg, sizeof(msg), fmt, ap);
    syslog(priority, "%s: %s", source, msg);
}

void EventLog_System(const char* source, const char* level, const char* fmt, ...) {
    int priority = strcmp(level, "error") == 0     ? LOG_ERR
                   : strcmp(level, "warning") == 0 ? LOG_WARNING
                                                   : LOG_INFO;
    va_list ap;
    va_start(ap, fmt);
    put(priority, source, fmt, ap);
    va_end(ap);
}

void EventLog_Syslog(int priority, const char* source, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    put(priority, source, fmt, ap);
    va_end(ap);
}
