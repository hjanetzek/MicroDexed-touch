/*
   MicroDexed-touch: synth plugins (SYNTH_PLUGINS), see plugins.h.
*/
#include "config.h"
#ifdef SYNTH_PLUGINS
#include "plugins.h"
#include "plugin_dsp.h"
#include "sequencer.h"
#include "dexed_sd.h"
#include "template_mixer.hpp"
#include <midi_Defs.h>  // MIDI_CHANNEL_OMNI

extern sequencer_t seq;
extern AudioMixer<MASTER_MIX_CH_MAX> master_mixer_r;
extern AudioMixer<MASTER_MIX_CH_MAX> master_mixer_l;
extern AudioMixer<REVERB_MIX_CH_MAX> reverb_mixer_r;
extern AudioMixer<REVERB_MIX_CH_MAX> reverb_mixer_l;
extern AudioMixer<DELAY_MIX_CH_MAX>* global_delay_in_mixer[2];
extern float volume_transform(float amp);
extern void handleNoteOn(byte inChannel, byte inNumber, byte inVelocity, byte device);
extern void handleNoteOff(byte inChannel, byte inNumber, byte inVelocity, byte device);

// the registry: the plugins compiled in (each behind its flag in config.h)
#ifdef PLUGIN_TESTSINE
extern const mdt_plugin_desc plugin_testsine;
#endif
#ifdef PLUGIN_MINISUB
extern const mdt_plugin_desc plugin_minisub;
#endif

static const mdt_plugin_desc* const plugin_registry[] PROGMEM = {
#ifdef PLUGIN_TESTSINE
  &plugin_testsine,
#endif
#ifdef PLUGIN_MINISUB
  &plugin_minisub,
#endif
  NULL
};

FLASHMEM uint8_t plugin_count(void)
{
  return sizeof(plugin_registry) / sizeof(plugin_registry[0]) - 1;
}

FLASHMEM const mdt_plugin_desc* plugin_get(uint8_t index)
{
  return index < plugin_count() ? plugin_registry[index] : NULL;
}

FLASHMEM int8_t plugin_find(const char* name)
{
  for (uint8_t i = 0; i < plugin_count(); i++)
    if (strcmp(plugin_registry[i]->name, name) == 0)
      return i;
  return -1;
}

// what MDT offers the plugins
static float host_tempo(void)
{
  return seq.bpm;
}

FLASHMEM static void host_log(const char* text)
{
  LOG.print(F("plugin: "));
  LOG.println(text);
}

static const mdt_host plugin_host = {
  AUDIO_SAMPLE_RATE_EXACT, AUDIO_BLOCK_SAMPLES, &plugin_dsp, host_tempo, host_log
};

static_assert(AUDIO_BLOCK_SAMPLES <= MDT_PLUGIN_BLOCK, "render() blocks are at most MDT_PLUGIN_BLOCK frames");

plugin_slot_t plugin_slot[NUM_PLUGIN_SLOTS];
char plugin_message[40];

// the plugins' event calls (UI thread, the sequencer's timer) with the audio
// update held off, so render() never runs at the same time. AudioNoInterrupts()
// doesn't count: a caller's (loading a performance) is kept
struct AudioHold {
  bool held;
  AudioHold() : held(NVIC_IS_ENABLED(IRQ_SOFTWARE))
  {
    if (held)
      AudioNoInterrupts();
  }
  ~AudioHold()
  {
    if (held)
      AudioInterrupts();
  }
};

void AudioPluginSlot::update(void)
{
  const plugin_slot_t& s = plugin_slot[this - plugin_audio];
  if (!s.inst)
    return;  // silence
  audio_block_t* left = allocate();
  if (!left)
    return;
  audio_block_t* right = allocate();
  if (!right) {
    release(left);
    return;
  }
  s.desc->render(s.inst, left->data, right->data, AUDIO_BLOCK_SAMPLES);

  // the statistics of the left output (test aid)
  float peak = stat_peak, diff = stat_diff, energy = stat_energy;
  int16_t prev = last;
  for (uint16_t i = 0; i < AUDIO_BLOCK_SAMPLES; i++) {
    const float x = left->data[i] * (1.0f / 32768.0f), d = (left->data[i] - prev) * (1.0f / 32768.0f);
    prev = left->data[i];
    peak = fabsf(x) > peak ? fabsf(x) : peak;
    diff += d * d;
    energy += x * x;
  }
  last = prev;
  stat_peak = peak;
  stat_diff = diff;
  stat_energy = energy;

  transmit(left, 0);
  transmit(right, 1);
  release(left);
  release(right);
}

FLASHMEM void AudioPluginSlot::read_stats(float* peak, float* bright)
{
  AudioHold hold;
  *peak = stat_peak;
  *bright = stat_energy > 1e-9f ? stat_diff / stat_energy : 0;
  stat_peak = stat_diff = stat_energy = 0;
}

FLASHMEM void plugin_notes_off(uint8_t slot)
{
  plugin_slot_t& s = plugin_slot[slot];
  if (!s.inst)
    return;
  AudioHold hold;
  s.desc->control(s.inst, 123, 0);  // all notes off
}

FLASHMEM bool plugin_select(uint8_t slot, int8_t index)
{
  if (slot >= NUM_PLUGIN_SLOTS)
    return false;
  plugin_slot_t& s = plugin_slot[slot];
  const mdt_plugin_desc* desc = index >= 0 ? plugin_get(index) : NULL;
  plugin_message[0] = '\0';
  if (index >= 0 && !desc) {
    snprintf(plugin_message, sizeof plugin_message, "NO PLUGIN %d", index);
    return false;
  }
  if (desc && desc->api != MDT_PLUGIN_API) {
    snprintf(plugin_message, sizeof plugin_message, "%s: API %u, NOT %u", desc->name, desc->api, MDT_PLUGIN_API);
    return false;
  }

  // the new instance first: when it doesn't fit, the old plugin stays
  void* mem = NULL;
  void* inst = NULL;
  if (desc) {
    const size_t size = desc->instance_size();
    mem = extmem_malloc(size);  // PSRAM if there is any, else the heap
    if (!mem) {
      snprintf(plugin_message, sizeof plugin_message, "%s: %u BYTES DON'T FIT", desc->name, (unsigned)size);
      host_log(plugin_message);
      return false;
    }
    memset(mem, 0, size);
    inst = desc->create(&plugin_host, mem);
    if (!inst) {
      extmem_free(mem);
      snprintf(plugin_message, sizeof plugin_message, "%s: CREATE FAILED", desc->name);
      host_log(plugin_message);
      return false;
    }
  }

  // notes off, then the swap with the audio update held off
  plugin_notes_off(slot);
  const mdt_plugin_desc* old_desc = s.desc;
  void* old_inst = s.inst;
  void* old_mem = s.mem;
  {
    AudioHold hold;
    s.desc = desc;
    s.inst = inst;
    s.mem = mem;
    s.index = desc ? index : -1;
  }
  float peak, bright;
  plugin_audio[slot].read_stats(&peak, &bright);  // the new plugin's from here
  if (old_inst) {
    old_desc->destroy(old_inst);
    extmem_free(old_mem);
  }
  return true;
}

FLASHMEM void plugin_set_param(uint8_t slot, uint8_t param, int16_t value)
{
  plugin_slot_t& s = plugin_slot[slot];
  AudioHold hold;
  if (!s.inst || param >= s.desc->num_params)
    return;
  const mdt_param* p = s.desc->param(param);
  s.desc->set_param(s.inst, param, constrain(value, p->min, p->max));
}

FLASHMEM int16_t plugin_get_param(uint8_t slot, uint8_t param)
{
  const plugin_slot_t& s = plugin_slot[slot];
  if (!s.inst || param >= s.desc->num_params)
    return 0;
  return s.desc->get_param(s.inst, param);
}

FLASHMEM int16_t plugin_find_param(uint8_t slot, const char* name)
{
  const plugin_slot_t& s = plugin_slot[slot];
  if (!s.inst)
    return -1;
  for (uint8_t i = 0; i < s.desc->num_params; i++)
    if (strcmp(s.desc->param(i)->name, name) == 0)
      return i;
  return -1;
}

FLASHMEM void plugin_param_text(uint8_t slot, uint8_t param, int16_t value, char* text, size_t size)
{
  const plugin_slot_t& s = plugin_slot[slot];
  if (!s.inst || param >= s.desc->num_params) {
    snprintf(text, size, "-");
    return;
  }
  const mdt_param* p = s.desc->param(param);
  if (p->values && value >= p->min && value <= p->max)
    snprintf(text, size, "%s", p->values[value - p->min]);
  else
    snprintf(text, size, "%d%s", value, p->unit ? p->unit : "");
}

FLASHMEM void plugin_note(uint8_t slot, uint8_t note, uint8_t velocity)
{
  plugin_slot_t& s = plugin_slot[slot];
  if (!s.inst)
    return;
  AudioHold hold;
  if (velocity)
    s.desc->note_on(s.inst, note & 0x7f, velocity & 0x7f);
  else
    s.desc->note_off(s.inst, note & 0x7f);
}

static inline bool plugin_on_channel(const plugin_slot_t& s, uint8_t channel)
{
  return s.inst && s.midi_channel != MIDI_CHANNEL_OFF && (s.midi_channel == MIDI_CHANNEL_OMNI || s.midi_channel == channel);
}

FLASHMEM void plugin_midi_note_on(uint8_t channel, uint8_t note, uint8_t velocity)
{
  for (uint8_t i = 0; i < NUM_PLUGIN_SLOTS; i++)
    if (plugin_on_channel(plugin_slot[i], channel))
      plugin_note(i, note, velocity);
}

FLASHMEM void plugin_midi_note_off(uint8_t channel, uint8_t note)
{
  for (uint8_t i = 0; i < NUM_PLUGIN_SLOTS; i++)
    if (plugin_on_channel(plugin_slot[i], channel))
      plugin_note(i, note, 0);
}

FLASHMEM void plugin_midi_control(uint8_t channel, uint8_t cc, uint8_t value)
{
  for (uint8_t i = 0; i < NUM_PLUGIN_SLOTS; i++) {
    plugin_slot_t& s = plugin_slot[i];
    if (plugin_on_channel(s, channel)) {
      AudioHold hold;
      s.desc->control(s.inst, cc & 0x7f, value & 0x7f);
    }
  }
}

// the curve of the mixer page's synthesized drums
FLASHMEM void plugin_update_volume(void)
{
  for (uint8_t i = 0; i < NUM_PLUGIN_SLOTS; i++) {
    const float gain = volume_transform(mapfloat(min(plugin_slot[i].volume, (uint8_t)100), 0, 100, 0.0, VOL_MAX_FLOAT));
    master_mixer_r.gain(MASTER_MIX_CH_PLUGIN + i, gain);
    master_mixer_l.gain(MASTER_MIX_CH_PLUGIN + i, gain);
  }
}

// the curves of TRIO and ANALOG; the delay's input is mono: half of each side
FLASHMEM void plugin_update_sends(void)
{
  for (uint8_t i = 0; i < NUM_PLUGIN_SLOTS; i++) {
    const plugin_slot_t& s = plugin_slot[i];
    const float reverb = mapfloat(s.reverb_send, 0, 100, 0.0, 1.0);
    reverb_mixer_r.gain(REVERB_MIX_CH_PLUGIN + i, reverb);
    reverb_mixer_l.gain(REVERB_MIX_CH_PLUGIN + i, reverb);
#if DELAY_MIX_CH_MAX > PLUGIN_DELAY_SLOT + 2 * NUM_PLUGIN_SLOTS - 1
    for (uint8_t d = 0; d < 2; d++) {
      if (!global_delay_in_mixer[d])
        continue;
      const float delay = mapfloat(s.delay_send[d], 0, 100, 0.0, 0.9) / 2;
      global_delay_in_mixer[d]->gain(PLUGIN_DELAY_SLOT + 2 * i, delay);
      global_delay_in_mixer[d]->gain(PLUGIN_DELAY_SLOT + 2 * i + 1, delay);
    }
#endif
  }
}

FLASHMEM void plugins_reset(void)
{
  for (uint8_t i = 0; i < NUM_PLUGIN_SLOTS; i++) {
    plugin_select(i, -1);
    plugin_slot_t& s = plugin_slot[i];
    s.midi_channel = DEFAULT_PLUGIN_MIDI_CHANNEL + i;
    s.volume = 100;
    s.reverb_send = s.delay_send[0] = s.delay_send[1] = 0;
  }
  plugin_message[0] = '\0';
  plugin_update_volume();
  plugin_update_sends();
}

// the slot's status: "plugin=NAME midi=CH volume=V reverb=R delay1=D delay2=D"
FLASHMEM static void slot_status(uint8_t slot, char* reply, size_t size)
{
  const plugin_slot_t& s = plugin_slot[slot];
  snprintf(reply, size, "slot=%u plugin=%s params=%u midi=%u volume=%u reverb=%u delay1=%u delay2=%u", slot,
           s.desc ? s.desc->name : "none", s.desc ? s.desc->num_params : 0, s.midi_channel, s.volume,
           s.reverb_send, s.delay_send[0], s.delay_send[1]);
}

FLASHMEM void plugins_command(const char* args, char* reply, size_t size)
{
  unsigned a, b, c, d;
  int v;
  char name[24];
  while (*args == ' ')
    args++;

  if (strcmp(args, "list") == 0) {  // the registry
    size_t n = snprintf(reply, size, "count=%u", plugin_count());
    for (uint8_t i = 0; i < plugin_count() && n < size; i++)
      n += snprintf(reply + n, size - n, " %u=%s", i, plugin_get(i)->name);
  } else if (sscanf(args, "select %u %23s", &a, name) == 2 && a < NUM_PLUGIN_SLOTS) {  // a plugin by name, "none"
    const int8_t index = strcmp(name, "none") == 0 ? -1 : plugin_find(name);
    if (index < 0 && strcmp(name, "none") != 0)
      snprintf(reply, size, "error=unknown");
    else if (!plugin_select(a, index))
      snprintf(reply, size, "error=refused %s", plugin_message);
    else
      slot_status(a, reply, size);
  } else if (sscanf(args, "get %u %u", &a, &b) == 2 && a < NUM_PLUGIN_SLOTS) {  // NAME=VALUE text=TEXT
    const plugin_slot_t& s = plugin_slot[a];
    if (!s.inst || b >= s.desc->num_params)
      snprintf(reply, size, "error=no parameter");
    else {
      char text[16];
      const int16_t value = plugin_get_param(a, b);
      plugin_param_text(a, b, value, text, sizeof text);
      snprintf(reply, size, "%s=%d text=%s", s.desc->param(b)->name, value, text);
    }
  } else if (sscanf(args, "set %u %u %d", &a, &b, &v) == 3 && a < NUM_PLUGIN_SLOTS) {
    plugin_set_param(a, b, v);
    snprintf(reply, size, "value=%d", plugin_get_param(a, b));
  } else if (sscanf(args, "param %u %23s %d", &a, name, &v) == 3 && a < NUM_PLUGIN_SLOTS) {  // by name
    const int16_t p = plugin_find_param(a, name);
    if (p < 0)
      snprintf(reply, size, "error=no parameter");
    else {
      plugin_set_param(a, p, v);
      snprintf(reply, size, "%s=%d", name, plugin_get_param(a, p));
    }
  } else if (sscanf(args, "params %u", &a) == 1 && a < NUM_PLUGIN_SLOTS) {  // all: NAME=VALUE ...
    const plugin_slot_t& s = plugin_slot[a];
    size_t n = snprintf(reply, size, "count=%u", s.desc ? s.desc->num_params : 0);
    for (uint8_t i = 0; s.desc && i < s.desc->num_params && n < size; i++)
      n += snprintf(reply + n, size - n, " %s=%d", s.desc->param(i)->name, plugin_get_param(a, i));
  } else if (sscanf(args, "note %u %u %u", &a, &b, &c) == 3 && a < NUM_PLUGIN_SLOTS) {  // slot, note, velocity (0: off)
    plugin_note(a, b, c);
    snprintf(reply, size, "ok");
  } else if (sscanf(args, "midi %u %u %u", &a, &b, &c) == 3) {  // as from MIDI: channel, note, velocity (0: off)
    if (c)
      handleNoteOn(a, b, c, 0);
    else
      handleNoteOff(a, b, 0, 0);
    snprintf(reply, size, "ok");
  } else if (sscanf(args, "peak %u", &a) == 1 && a < NUM_PLUGIN_SLOTS) {  // since the last read: 0..100, 1/10000
    float peak, bright;
    plugin_audio[a].read_stats(&peak, &bright);
    snprintf(reply, size, "peak=%d bright=%d", (int)(peak * 100 + 0.5f), (int)(bright * 10000 + 0.5f));
  } else if (sscanf(args, "meter %u", &a) == 1 && a < NUM_PLUGIN_SLOTS)  // the mixer page's meter (after the slot)
    snprintf(reply, size, "meter=%d", (int)(max(plugin_peak[a][0].read(), plugin_peak[a][1].read()) * 100 + 0.5f));
  else if (sscanf(args, "channel %u %u", &a, &b) == 2 && a < NUM_PLUGIN_SLOTS) {
    plugin_slot[a].midi_channel = min(b, (unsigned)MIDI_CHANNEL_OFF);
    slot_status(a, reply, size);
  } else if (sscanf(args, "volume %u %u", &a, &b) == 2 && a < NUM_PLUGIN_SLOTS) {
    plugin_slot[a].volume = min(b, 100u);
    plugin_update_volume();
    slot_status(a, reply, size);
  } else if (sscanf(args, "sends %u %u %u %u", &a, &b, &c, &d) == 4 && a < NUM_PLUGIN_SLOTS) {  // reverb, delay 1, 2
    plugin_slot[a].reverb_send = min(b, 100u);
    plugin_slot[a].delay_send[0] = min(c, 100u);
    plugin_slot[a].delay_send[1] = min(d, 100u);
    plugin_update_sends();
    slot_status(a, reply, size);
  } else if (sscanf(args, "save %u", &a) == 1)
    snprintf(reply, size, "saved=%u", save_sd_plugins_json(a) ? 1 : 0);
  else if (sscanf(args, "load %u", &a) == 1)  // 0: no plugins.json (the slots empty)
    snprintf(reply, size, "loaded=%u", load_sd_plugins_json(a) ? 1 : 0);
  else if (sscanf(args, "track %u %u", &a, &b) == 2 && a < NUM_SEQ_TRACKS && b < NUM_PLUGIN_SLOTS) {
    seq.instrument[a] = MDT_INST_PLUGIN + b;  // a sequencer track plays the slot
    snprintf(reply, size, "track=%u type=%u instrument=%u", a, seq.track_type[a], seq.instrument[a]);
  } else if (sscanf(args, "track %u", &a) == 1 && a < NUM_SEQ_TRACKS)
    snprintf(reply, size, "track=%u type=%u instrument=%u", a, seq.track_type[a], seq.instrument[a]);
  else if (strcmp(args, "message") == 0)
    snprintf(reply, size, "message=%s", plugin_message[0] ? plugin_message : "-");
  else if (sscanf(args, "%u", &a) == 1 && a < NUM_PLUGIN_SLOTS)
    slot_status(a, reply, size);
  else
    snprintf(reply, size, "error: plugin [list|S|select S NAME|none|get S P|set S P V|param S NAME V|params S|note S N V|midi CH N V|peak S|meter S|channel S CH|volume S V|sends S R D1 D2|save N|load N|track T [S]|message]");
}
#endif
