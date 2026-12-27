/* The device's Sound pressure level analytics, which the game listens to. It
 * needs a reading every 5 s. The app only checks the setting by itself; it
 * changes it when asked to, from the settings page. */
#ifndef SOUND_H
#define SOUND_H

void Sound_Check(void);  /* looks, on a thread of its own */
void Sound_Enable(void); /* looks, and changes the setting if needed */
/* "ok", "off", "slow", "unsupported", "failed" or "unknown" */
const char* Sound_State(void);

#endif
