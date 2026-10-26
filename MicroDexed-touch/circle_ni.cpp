// Hooks for external controllers in the Circle port (MDT_CIRCLE):
// port/app/mdt/mdtnicontrol.cpp asks which instrument the current page
// edits, starts/stops the sequencer and looks up pages to jump to.
#ifdef MDT_CIRCLE

#include "config.h"
#include "UI.h"
#include "sequencer.h"
#include "livesequencer.h"
#include "LCDMenuLib2.h"
#include "microsynth.h"
#include "braids.h"
#include <SD.h>

extern LCDMenuLib2 LCDML;
extern sequencer_t seq;
extern config_t configuration;
extern uint8_t selected_instance_id;
extern uint8_t microsynth_selected_instance;
extern microsynth_t microsynth[NUM_MICROSYNTH];
extern braids_t braids_osc;
extern uint8_t drum_midi_channel;
extern void handleStart(void);
extern void handleStop(void);
extern void reset_live_modifiers();
extern bool load_sd_voice(uint8_t p, uint8_t b, uint8_t v, uint8_t instance_id);
extern char g_voice_name[NUM_DEXED][VOICE_NAME_LEN];
extern bool load_sd_microsynth_json(uint8_t ms, uint8_t instance_id);
extern bool load_sd_braids_json(uint8_t number, uint8_t braidsmode);
extern bool get_sd_braids_name(uint8_t number, uint8_t mode);
extern bool check_sd_braids_patch_exists(uint8_t number);
extern void get_sd_performance_name_json(uint8_t number);
extern void update_selective_values_microsynth();
extern void update_selective_values_braids();
extern bool generic_full_draw_required;
extern uint8_t braids_presetno;
extern bool load_sd_epiano_json(uint8_t number);
extern bool load_sd_drumsettings_json(uint8_t number);
extern bool load_sd_drummappings_json(uint8_t number);
extern bool load_sd_samples_json(uint8_t number);
extern void update_selective_values_epiano();
extern void UI_update_instance_icons();
extern uint8_t activeSample;

// the kind of instrument circle_follow_target() found last
enum { TargetDexed, TargetMicrosynth, TargetBraids, TargetEPiano, TargetDrums, TargetOther };
static int target_kind = TargetDexed;

static bool isPage(LCDML_FuncPtr_pu8 func)
{
  return LCDML.FUNC_getID() == LCDML.OTHER_getIDFromFunction(func);
}

// The instrument the current page edits, like the on-screen keyboard's
// preselection (virtual_keyboard_smart_preselect_mode): its MIDI channel
// (0 = omni, 17 = off) and a short name; -1 if the page edits none.
extern "C" int circle_follow_target(const char** name)
{
  const int last_kind = target_kind;
  target_kind = TargetOther;
  if (isPage(UI_func_voice_select)) {
    target_kind = TargetDexed;
    static const char* const names[] = { "DX1", "DX2", "DX3", "DX4" };
    *name = names[selected_instance_id & 3];
    return configuration.dexed[selected_instance_id].midi_channel;
  }
  if (isPage(UI_func_microsynth)) {
    target_kind = TargetMicrosynth;
    *name = microsynth_selected_instance ? "MS2" : "MS1";
    return microsynth[microsynth_selected_instance].midi_channel;
  }
  if (isPage(UI_func_braids)) {
    target_kind = TargetBraids;
    *name = "BRAIDS";
    return braids_osc.midi_channel;
  }
  if (isPage(UI_func_epiano)) {
    target_kind = TargetEPiano;
    *name = "EPIANO";
    return configuration.epiano.midi_channel;
  }
  if (isPage(UI_func_drums)) {
    target_kind = TargetDrums;
    *name = "DRUMS";
    return drum_midi_channel;
  }
  if (isPage(UI_func_seq_pattern_editor) || isPage(UI_func_seq_vel_editor)) {
    if (seq.content_type[seq.active_pattern] == 0) {
      target_kind = TargetDrums;
      *name = "DRUMS";
      return drum_midi_channel;
    }
    target_kind = TargetDexed;
    *name = "DX1";
    return configuration.dexed[0].midi_channel;
  }
  target_kind = last_kind;
  return -1;
}

// the target before any instrument page was shown: Dexed instance 1, as
// circle_follow_target() reports it on the voice select page
extern "C" int circle_default_target(const char** name)
{
  target_kind = TargetDexed;
  *name = "DX1";
  return configuration.dexed[0].midi_channel;
}

// redraw an instrument page that is open, after its settings or selected
// instance changed (jumping to the open page does nothing)
static void redraw_page(void)
{
  if (isPage(UI_func_voice_select)) {
    print_voice_settings_in_dexed_voice_select(true, true);
    UI_update_instance_icons();
    printLiveModButtons();
    drawVoiceNameButton();
  } else if (isPage(UI_func_microsynth) || isPage(UI_func_braids) || isPage(UI_func_epiano)) {
    generic_full_draw_required = true;
    if (isPage(UI_func_microsynth))
      update_selective_values_microsynth();
    else if (isPage(UI_func_braids))
      update_selective_values_braids();
    else
      update_selective_values_epiano();
    generic_full_draw_required = false;
  } else if (isPage(UI_func_drums)) {
    const uint8_t sample = activeSample;
    activeSample = sample ? 0 : 1;       // selectSample() redraws on a change
    selectSample(sample);
  }
}

// does /PERFORMANCE/n/<name>.json exist
static bool performance_file_exists(int n, const char* name)
{
  char filename[64];
  snprintf(filename, sizeof(filename), "/%s/%d/%s.json", PERFORMANCE_CONFIG_PATH, n, name);
  AudioNoInterrupts();
  const bool exists = SD.exists(filename);
  AudioInterrupts();
  return exists;
}

// next performance slot from *slot in direction dir that has the file, -1 if none
static int next_performance_with(int* slot, int dir, const char* name)
{
  int n = *slot < 0 ? (dir > 0 ? -1 : 0) : *slot;
  for (int i = 0; i < 100; i++) {
    n = (n + dir + 100) % 100;
    if (performance_file_exists(n, name)) {
      *slot = n;
      return n;
    }
  }
  return -1;
}

static const char* performance_label(int n)
{
  static char label[48];
  get_sd_performance_name_json(n);
  snprintf(label, sizeof(label), "P%02d %s", n, seq.name_temp);
  return label;
}

// next (dir 1) or previous (-1) voice of the selected Dexed instance, across
// banks like the voice select page
static int dexed_step(int dir, const char** name)
{
  auto& dexed = configuration.dexed[selected_instance_id];
  int voice = dexed.voice + dir;
  int bank = dexed.bank;
  if (voice < 0) {
    if (bank == 0)
      return 0;
    bank--;
    voice = MAX_VOICES - 1;
  } else if (voice >= MAX_VOICES) {
    if (bank + 1 >= MAX_BANKS)
      return 0;
    bank++;
    voice = 0;
  }
  dexed.bank = bank;
  dexed.voice = voice;
  load_sd_voice(dexed.pool, dexed.bank, dexed.voice, selected_instance_id);
  reset_live_modifiers();
  redraw_page();
  *name = g_voice_name[selected_instance_id];
  return 1;
}

// the next existing braids preset (/BRAIDS/pbNN.json)
static int braids_step(int dir, const char** name)
{
  int n = braids_presetno;
  for (int i = 0; i < 100; i++) {
    n = (n + dir + 100) % 100;
    if (check_sd_braids_patch_exists(n)) {
      braids_presetno = n;
      load_sd_braids_json(n, 1);
      get_sd_braids_name(n, 0);
      redraw_page();
      *name = braids_osc.name;
      return 1;
    }
  }
  return 0;
}

// microsynth has no presets of its own: its settings from the next
// performance that has them (/PERFORMANCE/N/msynthI.json); the MIDI channel
// stays
static int microsynth_step(int dir, const char** name)
{
  static int slot[NUM_MICROSYNTH] = { -1, -1 };
  const uint8_t instance = microsynth_selected_instance;
  char file[16];
  snprintf(file, sizeof(file), "%s%d", MICROSYNTH_CONFIG_NAME, instance + 1);
  const int n = next_performance_with(&slot[instance], dir, file);
  if (n < 0)
    return 0;
  const uint8_t channel = microsynth[instance].midi_channel;
  load_sd_microsynth_json(n, instance);
  microsynth[instance].midi_channel = channel;
  redraw_page();
  *name = performance_label(n);
  return 1;
}

// epiano: its settings from the next performance that has them; the MIDI
// channel stays
static int epiano_step(int dir, const char** name)
{
  static int slot = -1;
  const int n = next_performance_with(&slot, dir, EPIANO_CONFIG_NAME);
  if (n < 0)
    return 0;
  const uint8_t channel = configuration.epiano.midi_channel;
  load_sd_epiano_json(n);
  configuration.epiano.midi_channel = channel;
  redraw_page();
  *name = performance_label(n);
  return 1;
}

// drum kit: custom samples, drum settings and note mapping of the next
// performance that has drum settings (loading samples takes a moment)
static int drums_step(int dir, const char** name)
{
  static int slot = -1;
  const int n = next_performance_with(&slot, dir, DRUMS_CONFIG_NAME);
  if (n < 0)
    return 0;
  if (performance_file_exists(n, SAMPLES_CONFIG_NAME))
    load_sd_samples_json(n);
  load_sd_drumsettings_json(n);
  if (performance_file_exists(n, DRUMS_MAPPING_NAME))
    load_sd_drummappings_json(n);
  redraw_page();
  *name = performance_label(n);
  return 1;
}

// next (dir 1) or previous (-1) preset of the instrument circle_follow_target()
// found last; its name in *name. 0 if not possible.
extern "C" int circle_preset_step(int dir, const char** name)
{
  switch (target_kind) {
  case TargetDexed:      return dexed_step(dir, name);
  case TargetMicrosynth: return microsynth_step(dir, name);
  case TargetBraids:     return braids_step(dir, name);
  case TargetEPiano:     return epiano_step(dir, name);
  case TargetDrums:      return drums_step(dir, name);
  default:               return 0;
  }
}

// The page of an instrument on MIDI channel 1..16 (exact match, omni
// instruments only if none matches); repeated calls for the same channel
// cycle through all of them. Selects the instance (Dexed, microsynth) and
// returns the page's LCDML id and the instrument's name; -2 if the page is
// open already (it is redrawn), -1 if there is no instrument.
extern "C" int circle_instrument_page(int channel, const char** name)
{
  struct Instrument { uint8_t channel; LCDML_FuncPtr_pu8 page; int instance; const char* name; };
  static const char* const dexed_names[] = { "DX1", "DX2", "DX3", "DX4" };
  Instrument list[NUM_DEXED + NUM_MICROSYNTH + 3];
  int count = 0;
  for (int i = 0; i < NUM_DEXED; i++)
    list[count++] = { configuration.dexed[i].midi_channel, UI_func_voice_select, i, dexed_names[i & 3] };
  for (int i = 0; i < NUM_MICROSYNTH; i++)
    list[count++] = { microsynth[i].midi_channel, UI_func_microsynth, i, i ? "MS2" : "MS1" };
  list[count++] = { braids_osc.midi_channel, UI_func_braids, 0, "BRAIDS" };
  list[count++] = { configuration.epiano.midi_channel, UI_func_epiano, 0, "EPIANO" };
  list[count++] = { drum_midi_channel, UI_func_drums, 0, "DRUMS" };

  int matches[sizeof list / sizeof list[0]];
  int nmatches = 0;
  for (int pass = 0; pass < 2 && nmatches == 0; pass++)
    for (int i = 0; i < count; i++)
      if (list[i].channel == (pass == 0 ? channel : MIDI_CHANNEL_OMNI))
        matches[nmatches++] = i;
  if (nmatches == 0)
    return -1;

  static int last_channel = -1;
  static int next = 0;
  if (channel != last_channel)
    next = 0;
  last_channel = channel;
  const Instrument& found = list[matches[next++ % nmatches]];

  if (found.page == UI_func_voice_select)
    selected_instance_id = found.instance;
  else if (found.page == UI_func_microsynth)
    microsynth_selected_instance = found.instance;
  *name = found.name;
  if (isPage(found.page)) {
    redraw_page();     // already open: show the selected instance
    return -2;
  }
  return LCDML.OTHER_getIDFromFunction(found.page);
}

// 0: start/stop, 1: stop
extern "C" void circle_transport(int command)
{
  if (command == 0 && !seq.running)
    handleStart();
  else if (seq.running)
    handleStop();
}

extern "C" int circle_is_running(void)
{
  return seq.running;
}

extern "C" int circle_tempo(void)
{
  return seq.bpm;
}

extern "C" int circle_is_recording(void)
{
  return seq.recording || seq.step_recording;
}

// LCDML id of a page by name, -1 if unknown
extern "C" int circle_page_id(const char* page)
{
  static const struct { const char* name; LCDML_FuncPtr_pu8 func; } pages[] = {
    { "arp", UI_func_arpeggio },
    { "livesequencer", UI_func_livesequencer },
    { "mixer", UI_func_mixer },
    { "mutematrix", UI_func_seq_mute_matrix },
    { "drums", UI_func_drums },
    { "epiano", UI_func_epiano },
    { "microsynth", UI_func_microsynth },
    { "braids", UI_func_braids },
    { "patterneditor", UI_func_seq_pattern_editor },
  };
  for (const auto& p : pages)
    if (strcmp(p.name, page) == 0)
      return LCDML.OTHER_getIDFromFunction(p.func);
  return -1;
}

// ---- a Maschine Jam as AKAI APC mini mk2 (port/MASCHINE_JAM_PLAN.md) ----
// The port's adapter registers the LED handler (apc() -> circle_apc_led())
// and feeds the Jam's controls as APC MIDI messages (circle_apc_input()).

typedef void TCircleAPCLEDHandler(uint8_t note, uint8_t colour, uint8_t channel, void* param);
static TCircleAPCLEDHandler* apc_led_handler;
static void* apc_led_param;

extern "C" void circle_apc_set_led_handler(TCircleAPCLEDHandler* handler, void* param)
{
  apc_led_param = param;
  apc_led_handler = handler;
}

// from apc(): note, colour (velocity) and Arduino MIDI channel (1..16:
// brightness / pulse / blink on the APC)
extern "C" void circle_apc_led(uint8_t note, uint8_t colour, uint8_t channel)
{
  if (apc_led_handler)
    apc_led_handler(note, colour, channel, apc_led_param);
}

#if defined APC
#include "midi_devices.h"
#include "apc.h"
#include "drums.h"
extern void handle_generic(byte inChannel, byte inData1, byte inData2, const char* midi_device, midi::MidiType event);
extern enum_apcmixmod_t apc_mixmod;
extern drum_config_t drum_config[NUM_DRUMSET_CONFIG];
extern uint8_t APC_SAMPLE_SCROLL_OFFSET;
extern uint8_t APC_MODE;
extern uint8_t apc_scroll_message;
extern bool apc_welcome_message;
extern int apc_scroll_counter;
#endif

// an APC MIDI message (status 0x90, 0x80 or 0xB0, channel 1) from the loop context
extern "C" void circle_apc_input(uint8_t status, uint8_t data1, uint8_t data2)
{
#if defined APC
  handle_generic(1, data1, data2, "APC", (midi::MidiType)status);
#endif
}

// what the 8 APC faders edit now (as apc_fader_control()) and the current
// values, 0..127 (255: nothing); returns 0: nothing, 1: step velocities,
// 2: sample volume, 3: pan, 4: sends, 5: pitch / filter, 6: envelope
extern "C" int circle_apc_faders(uint8_t value[8])
{
  memset(value, 255, 8);
#if defined APC
  if (APC_MODE != APC_PATTERN_EDITOR)
    return 0;

  bool drums = seq.content_type[seq.active_pattern] == 0 || seq.content_type[seq.active_pattern] == 3;
  if (APC_BUTTONS_RIGHT[6] && drums) // sample select mode
  {
    int kind = 0;
    for (uint8_t i = 0; i < 8; i++)
    {
      int n = APC_SAMPLE_SCROLL_OFFSET + i - 10;
      if (n < 0 || n >= NUM_DRUMSET_CONFIG)
        continue;
      const drum_config_t& d = drum_config[n];
      int v; // 0..100
      switch (apc_mixmod)
      {
      case APC_EDIT_VOLUME:     v = d.vol_max; kind = 2; break;
      case APC_EDIT_PAN:        v = (d.pan + 99) * 100 / 198; kind = 3; break;
      case APC_EDIT_SEND_REV:   v = d.reverb_send; kind = 4; break;
      case APC_EDIT_SEND_DLAY1: v = d.delay1; kind = 4; break;
      case APC_EDIT_SEND_DLAY2: v = d.delay2; kind = 4; break;
      case APC_EDIT_DEV_PITCH:  v = d.pitch / 2; kind = 5; break;
      case APC_EDIT_DEV_CUTOFF: v = d.filter_freq; kind = 5; break;
      case APC_EDIT_DEV_RESO:   v = d.filter_q; kind = 5; break;
      case APC_EDIT_P8_ENVATT:  v = d.env_attack; kind = 6; break;
      case APC_EDIT_M8_ENVHOLD: v = d.env_hold; kind = 6; break;
      case APC_EDIT_M8_ENVDEC:  v = d.env_decay; kind = 6; break;
      case APC_EDIT_M1_ENVSUS:  v = d.env_sustain; kind = 6; break;
      case APC_EDIT_P1_ENVREL:  v = d.env_release; kind = 6; break;
      default:                  return 0;
      }
      value[i] = constrain(v, 0, 100) * 127 / 100;
    }
    return kind;
  }

  if (APC_BUTTONS_RIGHT[3] || APC_BUTTONS_RIGHT[4]) // step velocities 1..8 / 9..16
  {
    uint8_t first = APC_BUTTONS_RIGHT[3] ? 0 : 8;
    for (uint8_t i = 0; i < 8; i++)
    {
      uint8_t vel = seq.vel[seq.active_pattern][first + i];
      if (vel < 210) // not a pitched sample
        value[i] = vel > 127 ? 127 : vel;
    }
    return 1;
  }
#endif
  return 0;
}

// the controller is connected: start in the pattern editor mode (without an
// APC page opened, its buttons would do nothing) and show the welcome text,
// which redraws the mode at its end
extern "C" void circle_apc_attached(void)
{
#if defined APC
  if (APC_MODE == APC_OFF)
    APC_MODE = APC_PATTERN_EDITOR;
  apc_scroll_counter = 0;
  apc_welcome_message = true;
  apc_scroll_message = true;
#endif
}

#endif
