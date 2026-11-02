/*
   MicroDexed-touch: synthesized drums (LXR_DRUMS), see synthdrums.h.
*/
#include "config.h"
#ifdef LXR_DRUMS
#include "synthdrums.h"
#include "dexed_sd.h"
#include <synth_lxr.h>

extern AudioSynthLXR lxr_drums;

uint8_t synthdrums_note_track = LXR_TRACK_DRUM1;
extern void handleNoteOn(byte inChannel, byte inNumber, byte inVelocity, byte device);

// a parameter of a voice page by its sub page's category and its name
// (the LXR's names: Veloc EG Attack / Decay / Dcy Clsd / Dcy Open, Voice Panning)
FLASHMEM static uint16_t find_param(uint8_t page, const char* category, const char* name)
{
  for (uint8_t sub = 0; sub < LXR_ENGINE_SUB_PAGES; sub++)
    for (uint8_t slot = 0; slot < 8; slot++) {
      const uint16_t param = lxr_engine_page_param(page, sub, slot);
      if (param && strcmp(lxr_engine_param_name(param, LXR_NAME_CATEGORY), category) == 0
          && strncmp(lxr_engine_param_name(param, LXR_NAME_LONG), name, strlen(name)) == 0)
        return param;
    }
  return 0;
}

FLASHMEM bool synthdrums_edit_voice(uint8_t track, uint8_t what, uint8_t value)
{
  // the voice pages are in track order (page 6: the open hi-hat)
  if (track >= LXR_ENGINE_PAGES)
    return false;
  uint16_t param = 0;
  switch (what) {
    case SYNTHDRUMS_PAN: param = find_param(track, "Voice", "Panning"); break;
    case SYNTHDRUMS_ATTACK: param = find_param(track, "Veloc EG", "Attack"); break;
    case SYNTHDRUMS_DECAY:
      param = find_param(track, "Veloc EG", track == LXR_TRACK_HIHAT_OPEN ? "Dcy Open"
                                          : track == LXR_TRACK_HIHAT_CLOSED ? "Dcy Clsd" : "Decay");
      break;
  }
  if (!param)
    return false;
  lxr_drums.setParameter(param, value);
  synthdrums_page_refresh();
  return true;
}

FLASHMEM void synthdrums_command(const char* args, char* reply, size_t size)
{
  unsigned a, b, c;
  int slot;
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
  else if (sscanf(args, "engine %u %u", &a, &b) == 2) {  // slot, engine
    lxr_drums.setEngine(a, b);
    snprintf(reply, size, "engine=%s", lxr_engine_engine_name(lxr_drums.getEngine(a)));
  } else if (sscanf(args, "engine %u", &a) == 1)
    snprintf(reply, size, "engine=%s", lxr_engine_engine_name(lxr_drums.getEngine(a)));
  else if (sscanf(args, "voice %u %u %u", &a, &b, &c) == 3)  // track, pan/attack/decay, value
    snprintf(reply, size, "%s", synthdrums_edit_voice(a, b, c) ? "ok" : "error");
  else if (sscanf(args, "saveslot %u", &a) == 1)
    snprintf(reply, size, "%s", save_sd_synthdrums_slot(a) ? "ok" : "error");
  else if (sscanf(args, "loadslot %u", &a) == 1)
    snprintf(reply, size, "%s", load_sd_synthdrums_slot(a) ? "ok" : "error");
  else if (sscanf(args, "slotname %u", &a) == 1) {
    char name[9];
    snprintf(reply, size, "%s", get_sd_synthdrums_slot_name(a, name) ? name : "-");
  } else if (sscanf(args, "name %8s", path) == 1) {
    snprintf(synthdrums_kit_name, sizeof(synthdrums_kit_name), "%.8s", path);
    snprintf(reply, size, "%s", synthdrums_kit_name);
  } else if (sscanf(args, "savesnd %63s", path) == 1)
    snprintf(reply, size, "%s", save_sd_synthdrums_snd(path) ? "ok" : "error");
  else if (sscanf(args, "loadsnd %63s", path) == 1)
    snprintf(reply, size, "%s", load_sd_synthdrums_snd(path) ? "ok" : "error");
  else if (sscanf(args, "midi %u %u %u", &a, &b, &c) == 3) {  // a note-on as from MIDI: channel, note, velocity
    handleNoteOn(a, b, c, 0);
    snprintf(reply, size, "ok");
  } else if (sscanf(args, "notevoice %u", &a) == 1) {
    synthdrums_note_track = min(a, (unsigned)(LXR_ENGINE_TRACKS - 1));
    snprintf(reply, size, "notevoice=%u", synthdrums_note_track);
  } else if (sscanf(args, "morphed %u", &a) == 1)  // the value the voice has (kit morph)
    snprintf(reply, size, "morphed=%u", lxr_engine_get_morphed_parameter(a));
  else if (sscanf(args, "morph %d", &slot) == 1) {  // the morph kit: a kit slot, -1 none
    load_sd_synthdrums_morph_slot(slot);
    snprintf(reply, size, "morph=%d", synthdrums_morph_slot);
  } else if (strcmp(args, "morph") == 0)
    snprintf(reply, size, "morph=%d", synthdrums_morph_slot);
  else if (strcmp(args, "notevoice") == 0)
    snprintf(reply, size, "notevoice=%u", synthdrums_note_track);
  else
    snprintf(reply, size, "error: drums [get P|set P V|cc C V|name [NAME]|save N|load N|engine S [E]|voice T 0-2 V|saveslot N|loadslot N|slotname N|savesnd PATH|loadsnd PATH|midi CH NOTE VEL|notevoice [T]|morph [SLOT]|morphed P]");
}
#endif
