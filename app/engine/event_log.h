/* What the modules shared with Event Engine log through. Here it is syslog. */
#ifndef EVENT_LOG_H
#define EVENT_LOG_H
void EventLog_System(const char* source, const char* level, const char* fmt, ...)
    __attribute__((format(__printf__, 3, 4)));
void EventLog_Syslog(int priority, const char* source, const char* fmt, ...)
    __attribute__((format(__printf__, 3, 4)));
#endif
