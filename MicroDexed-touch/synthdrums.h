/*
   MicroDexed-touch: synthesized drums (LXR_DRUMS, the LXR V2 drum voices,
   third-party/Synth_LXR): test aid of the ports' control command "drums".
*/
#ifndef SYNTHDRUMS_H_
#define SYNTHDRUMS_H_

#include <Arduino.h>

// "" (the triggers per track), "get PARAM", "set PARAM VALUE",
// "cc CC VALUE", "name [NAME]", "save PERF", "load PERF", "saveslot N",
// "loadslot N", "slotname N", "savesnd PATH", "loadsnd PATH"
void synthdrums_command(const char* args, char* reply, size_t size);

#endif
