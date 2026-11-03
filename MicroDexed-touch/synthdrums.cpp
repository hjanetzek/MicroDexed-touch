/*
   MicroDexed-touch: synthesized drums (LXR_DRUMS), see synthdrums.h.
*/
#include "config.h"
#ifdef LXR_DRUMS
#include "synthdrums.h"
#include "dexed_sd.h"
#include <synth_lxr.h>
#include <Audio.h>
#include "template_mixer.hpp"

extern AudioSynthLXR lxr_drums;

uint8_t synthdrums_note_track = LXR_TRACK_DRUM1;
uint8_t synthdrums_reverb_send = 0;
uint8_t synthdrums_delay_send[2] = { 0, 0 };

extern AudioMixer<REVERB_MIX_CH_MAX> reverb_mixer_r;
extern AudioMixer<REVERB_MIX_CH_MAX> reverb_mixer_l;
extern AudioMixer<DELAY_MIX_CH_MAX>* global_delay_in_mixer[2];
extern AudioAnalyzePeak reverb_return_peak_l;
extern AudioAnalyzePeak lxr_drums_peak[4];

uint8_t synthdrums_volume[2] = { 100, 100 };
uint8_t synthdrums_split = LXR_SPLIT_ENGINE;
uint8_t synthdrums_fx_mix = 0;

extern AudioMixer<MASTER_MIX_CH_MAX> master_mixer_r;
extern AudioMixer<MASTER_MIX_CH_MAX> master_mixer_l;
extern float volume_transform(float amp);

// the curve of the mixer page's drums
FLASHMEM void synthdrums_update_volume(void)
{
  for (uint8_t m = 0; m < 2; m++) {
    const float gain = volume_transform(mapfloat(min(synthdrums_volume[m], (uint8_t)100), 0, 100, 0.0, VOL_MAX_FLOAT));
    master_mixer_r.gain(MASTER_MIX_CH_LXR + m, gain);
    master_mixer_l.gain(MASTER_MIX_CH_LXR + m, gain);
  }
}

FLASHMEM void synthdrums_update_split(void)
{
  lxr_drums.setSplit(synthdrums_split, synthdrums_fx_mix);
}

// the curves of TRIO and ANALOG; the delay's input is mono: half of each side
FLASHMEM void synthdrums_update_sends(void)
{
  const float reverb = mapfloat(synthdrums_reverb_send, 0, 100, 0.0, 1.0);
  reverb_mixer_r.gain(REVERB_MIX_CH_LXR, reverb);
  reverb_mixer_l.gain(REVERB_MIX_CH_LXR, reverb);
#if DELAY_MIX_CH_MAX > LXR_DELAY_SLOT + 1
  for (uint8_t d = 0; d < 2; d++) {
    if (!global_delay_in_mixer[d])
      continue;
    const float delay = mapfloat(synthdrums_delay_send[d], 0, 100, 0.0, 0.9) / 2;
    global_delay_in_mixer[d]->gain(LXR_DELAY_SLOT, delay);
    global_delay_in_mixer[d]->gain(LXR_DELAY_SLOT + 1, delay);
  }
#endif
}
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
  else if (strcmp(args, "banks") == 0) {  // the kit banks (kit = bank * 100 + slot)
    scan_sd_synthdrums_banks();
    size_t n = 0;
    reply[0] = '\0';
    for (uint8_t bank = 0; bank < get_sd_synthdrums_bank_count() && n < size; bank++)
      n += snprintf(reply + n, size - n, "%s%s", bank ? " " : "", get_sd_synthdrums_bank_name(bank));
  } else if (sscanf(args, "saveslot %u", &a) == 1)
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
  else if (sscanf(args, "sends %u %u %u", &a, &b, &c) == 3) {  // reverb, delay 1, delay 2 (0..100)
    synthdrums_reverb_send = min(a, 100u);
    synthdrums_delay_send[0] = min(b, 100u);
    synthdrums_delay_send[1] = min(c, 100u);
    synthdrums_update_sends();
    snprintf(reply, size, "ok");
  } else if (strcmp(args, "sends") == 0)  // and the reverb return's peak since the last read (0..100)
    snprintf(reply, size, "reverb=%u delay1=%u delay2=%u revpeak=%d", synthdrums_reverb_send,
             synthdrums_delay_send[0], synthdrums_delay_send[1], (int)(reverb_return_peak_l.read() * 100));
  else if (sscanf(args, "mix %u %u", &a, &b) == 2) {  // split (0 engine, 1 kit, 2 all LO), FX bus mix (0 LO, 1 HI)
    synthdrums_split = min(a, (unsigned)(LXR_SPLIT_MODES - 1));
    synthdrums_fx_mix = b ? 1 : 0;
    synthdrums_update_split();
    snprintf(reply, size, "ok");
  } else if (sscanf(args, "volume %u %u", &a, &b) == 2) {  // LO, HI (0..100)
    synthdrums_volume[0] = min(a, 100u);
    synthdrums_volume[1] = min(b, 100u);
    synthdrums_update_volume();
    snprintf(reply, size, "ok");
  } else if (strcmp(args, "mix") == 0) {  // and the mixes' peaks since the last read (0..100)
    int peak[2];
    for (uint8_t m = 0; m < 2; m++)
      peak[m] = (int)(max(lxr_drums_peak[2 * m].read(), lxr_drums_peak[2 * m + 1].read()) * 100);
    snprintf(reply, size, "split=%u fx=%u volume=%u,%u lo=%d hi=%d", synthdrums_split, synthdrums_fx_mix,
             synthdrums_volume[0], synthdrums_volume[1], peak[0], peak[1]);
  } else if (strcmp(args, "notevoice") == 0)
    snprintf(reply, size, "notevoice=%u", synthdrums_note_track);
  else
    snprintf(reply, size, "error: drums [get P|set P V|cc C V|name [NAME]|save N|load N|engine S [E]|voice T 0-2 V|banks|saveslot K|loadslot K|slotname K|savesnd PATH|loadsnd PATH|midi CH NOTE VEL|notevoice [T]|morph [SLOT]|morphed P|sends [R D1 D2]|mix [SPLIT FX]|volume LO HI]");
}
#endif
