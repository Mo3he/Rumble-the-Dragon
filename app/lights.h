/* The device's light, through its siren and light profiles. The game's own
 * profiles have a higher priority than a CO2 light, which shows again as soon
 * as they stop. Requests run in order on a thread of their own. */
#ifndef LIGHTS_H
#define LIGHTS_H

#include "game.h"

void Lights_Init(void);
void Lights_Cleanup(void);
void Lights_Show(GameLight light);
/* Adds the profiles the device lacks. Only done when asked to. */
void Lights_Add_Profiles(void);
/* "ok", "missing" (profiles to add), "failed", "unsupported" or "unknown" */
const char* Lights_State(void);

#endif
