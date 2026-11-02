/*
   MicroDexed-touch: synthesized drums (LXR_DRUMS), see synthdrums.h.
*/
#include "config.h"
#ifdef LXR_DRUMS
#include "synthdrums.h"
#include "dexed_sd.h"
#include <synth_lxr.h>

extern AudioSynthLXR lxr_drums;

FLASHMEM void synthdrums_command(const char* args, char* reply, size_t size)
{
  unsigned a, b;
  char path[64];
  while (*args == ' ')
    args++;

  if (*args == '\0')
    lxr_engine_status(reply, size);
  else if (sscanf(args, "get %u", &a) == 1) {
    char text[24];
    lxr_engine_param_text(a, lxr_drums.getParameter(a), text, sizeof text);
    snprintf(reply, size, "%u %s=%s", lxr_drums.getParameter(a), lxr_engine_param_name(a, LXR_NAME_LONG), text);
  } else if (sscanf(args, "set %u %u", &a, &b) == 2) {
    lxr_drums.setParameter(a, b);
    snprintf(reply, size, "%u", lxr_drums.getParameter(a));
  } else if (sscanf(args, "cc %u %u", &a, &b) == 2) {
    lxr_drums.midiCC(a, b);
    snprintf(reply, size, "ok");
  } else if (strcmp(args, "name") == 0)
    snprintf(reply, size, "%s", synthdrums_kit_name);
  else if (sscanf(args, "save %u", &a) == 1)
    snprintf(reply, size, "%s", save_sd_synthdrums_json(a) ? "ok" : "error");
  else if (sscanf(args, "load %u", &a) == 1)
    snprintf(reply, size, "%s", load_sd_synthdrums_json(a) ? "ok" : "init kit");
  else if (sscanf(args, "saveslot %u", &a) == 1)
    snprintf(reply, size, "%s", save_sd_synthdrums_slot(a) ? "ok" : "error");
  else if (sscanf(args, "loadslot %u", &a) == 1)
    snprintf(reply, size, "%s", load_sd_synthdrums_slot(a) ? "ok" : "error");
  else if (sscanf(args, "slotname %u", &a) == 1) {
    char name[9];
    snprintf(reply, size, "%s", get_sd_synthdrums_slot_name(a, name) ? name : "-");
  } else if (sscanf(args, "name %8s", path) == 1) {
    snprintf(synthdrums_kit_name, sizeof(synthdrums_kit_name), "%s", path);
    snprintf(reply, size, "%s", synthdrums_kit_name);
  } else if (sscanf(args, "savesnd %63s", path) == 1)
    snprintf(reply, size, "%s", save_sd_synthdrums_snd(path) ? "ok" : "error");
  else if (sscanf(args, "loadsnd %63s", path) == 1)
    snprintf(reply, size, "%s", load_sd_synthdrums_snd(path) ? "ok" : "error");
  else
    snprintf(reply, size, "error: drums [get P|set P V|cc C V|name [NAME]|save N|load N|saveslot N|loadslot N|slotname N|savesnd PATH|loadsnd PATH]");
}
#endif
