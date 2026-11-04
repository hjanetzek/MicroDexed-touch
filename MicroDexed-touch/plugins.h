/*
   MicroDexed-touch: synth plugins (SYNTH_PLUGINS, port/PLUGIN_PLAN.md).

   Synths compiled into MDT (the registry, each plugin behind its flag),
   selected at runtime into slots. Each slot is an MDT instrument: sequencer
   instrument MDT_INST_PLUGIN + slot, its MIDI channel, a master mixer
   channel (MASTER_MIX_CH_PLUGIN + slot, the volume on the mixer page),
   reverb and delay sends; plugins.json in the performance holds the plugin
   and its parameters by name. Only a slot's plugin uses RAM (its instance).
   The API for plugins: plugin_api.h, their DSP library: plugin_dsp.h.
*/
#ifndef PLUGINS_H_
#define PLUGINS_H_

#include <Arduino.h>
#include "config.h"

#ifdef SYNTH_PLUGINS
#include <Audio.h>
#include "plugin_api.h"

// the compiled-in plugins
uint8_t plugin_count(void);
const mdt_plugin_desc* plugin_get(uint8_t index);  // NULL: no such plugin
int8_t plugin_find(const char* name);              // -1: none of that name

struct plugin_slot_t {
  const mdt_plugin_desc* desc;  // NULL: empty
  void* inst;                   // what create() returned
  void* mem;                    // its memory (extmem_malloc())
  int8_t index;                 // in the registry, -1: empty
  uint8_t midi_channel;         // 1..16, MIDI_CHANNEL_OMNI, MIDI_CHANNEL_OFF
  uint8_t volume;               // 0..100 (the mixer page)
  uint8_t reverb_send;          // 0..100
  uint8_t delay_send[2];        // 0..100
};
extern plugin_slot_t plugin_slot[NUM_PLUGIN_SLOTS];
extern char plugin_message[40];  // why the last selection failed ("" none)

// a slot's audio: calls the plugin's render(), silence while empty
class AudioPluginSlot : public AudioStream {
public:
  AudioPluginSlot() : AudioStream(0, NULL) {}
  void update(void) override;
  // the left output since the last read (test aid): the peak (0..1) and the
  // brightness (the energy of the sample differences over the signal's)
  void read_stats(float* peak, float* bright);
private:
  float stat_peak = 0, stat_diff = 0, stat_energy = 0;
  int16_t last = 0;
};
extern AudioPluginSlot plugin_audio[NUM_PLUGIN_SLOTS];
extern AudioAnalyzePeak plugin_peak[NUM_PLUGIN_SLOTS][2];  // the mixer page's meters

// the UI thread: switches the slot's plugin (index -1: none) with its
// parameters at their defaults. false: refused (plugin_message says why)
bool plugin_select(uint8_t slot, int8_t index);
void plugin_set_param(uint8_t slot, uint8_t param, int16_t value);  // clamped to the range
int16_t plugin_get_param(uint8_t slot, uint8_t param);
int16_t plugin_find_param(uint8_t slot, const char* name);           // -1: none
// a value as text: its name (values), else the number and unit
void plugin_param_text(uint8_t slot, uint8_t param, int16_t value, char* text, size_t size);

// MIDI to the slots on that channel (handleNoteOn, handleNoteOff, handleControlChange)
void plugin_midi_note_on(uint8_t channel, uint8_t note, uint8_t velocity);
void plugin_midi_note_off(uint8_t channel, uint8_t note);
void plugin_midi_control(uint8_t channel, uint8_t cc, uint8_t value);
void plugin_notes_off(uint8_t slot);
void plugin_note(uint8_t slot, uint8_t note, uint8_t velocity);  // to the slot directly, velocity 0: off

// the mixer and the sends (volume_transform() curve as the synthesized drums)
void plugin_update_volume(void);
void plugin_update_sends(void);
void plugins_reset(void);  // all slots empty, the defaults (a performance without plugins.json)

// test aid of the ports' control command "plugin"
void plugins_command(const char* args, char* reply, size_t size);
#endif

#endif
