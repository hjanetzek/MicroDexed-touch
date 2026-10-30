/*
   MicroDexed-touch

   The Maschine Jam's driver, see maschine_jam.h: its HID reports, the LEDs
   (blinking, pulsing), the strips and the level meters. What the controls do
   is in jam_control.cpp. With APC built, the Jam can also act as MDT's APC
   mini mk2 (jam_apc()).

   This program is free software; you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation; either version 3 of the License, or
   (at your option) any later version.
*/

#include "config.h"

#ifdef MASCHINE_JAM

#include <Arduino.h>
#include <Audio.h>
#include <string.h>
#include <stdio.h>
#include "MIDI.h"
#include "sequencer.h"
#include "drums.h"
#include "maschine_jam.h"
#include "jam_control.h"
#if defined APC
#include "apc.h"
#endif

extern sequencer_t seq;
extern AudioAnalyzePeak master_peak_l;
extern AudioAnalyzePeak master_peak_r;

static const unsigned BUTTON_BYTES = 15;
static const unsigned STRIPS = 8;
static const unsigned STRIP_LEDS = 11;
static const int STRIP_MAX = 0x3FF;
static const unsigned PADS = 64;
// RGB LEDs in report 0x81: 0..7 scene buttons, 8..71 pads, 72..79 groups
static const unsigned RGB_LEDS = 80;
static const unsigned RGB_PAD1 = 8, RGB_GROUP1 = 72;

static const uint32_t UPDATE_MS = 10; // at most 100 LED updates/s
static const uint32_t BLINK_MS = 250; // 2 Hz
static const uint32_t STRIPS_MS = 50;

// ---- state ----

static maschine_jam_send_t* jam_send; // nullptr: no Jam

// input
static uint8_t buttons[BUTTON_BYTES];
static int encoder_position; // 4 bit counter, -1: unknown
static int strip_position[STRIPS];
static unsigned events;

// output: what the Jam shows
static uint8_t mono[JAM_MONO_LEDS];
static uint8_t rgb[RGB_LEDS];
static uint8_t strip_led[STRIPS * STRIP_LEDS];
static bool mono_changed, rgb_changed, strips_changed;

// the RGB LEDs as the control set them, and as the APC set them (Jam
// palette, JAM_SOLID / PULSE / BLINK); rgb[] shows one of the two
struct layer_t
{
  uint8_t colour[RGB_LEDS];
  uint8_t mode[RGB_LEDS];
};
static layer_t control_layer, apc_layer;
static bool apc_on;
static bool blink_on = true;

static uint8_t level_leds[2]; // the level meters, 0..8 LEDs lit

static uint32_t next_update_ms, next_blink_ms, next_strips_ms;

static void set_mono(unsigned led, uint8_t brightness)
{
  if (led < JAM_MONO_LEDS && mono[led] != brightness) {
    mono[led] = brightness;
    mono_changed = true;
  }
}

static void set_rgb(unsigned index, uint8_t value)
{
  if (index < RGB_LEDS && rgb[index] != value) {
    rgb[index] = value;
    rgb_changed = true;
  }
}

// what a layer's LED shows now: pulsing full / dim, blinking on / off
static uint8_t shown(const layer_t& layer, unsigned index)
{
  const uint8_t c = layer.colour[index];
  if (blink_on || layer.mode[index] == JAM_SOLID)
    return c;
  return layer.mode[index] == JAM_PULSE && c >= 4 ? c & ~3 : 0;
}

static void set_layer(layer_t& layer, unsigned index, uint8_t colour, uint8_t mode)
{
  if (index >= RGB_LEDS)
    return;
  layer.colour[index] = colour;
  layer.mode[index] = mode;
  if (&layer == (apc_on ? &apc_layer : &control_layer))
    set_rgb(index, shown(layer, index));
}

// strip as a bar of leds (0..11) from the bottom
static void set_strip_bar(unsigned strip, unsigned leds, uint8_t value)
{
  for (unsigned i = 0; i < STRIP_LEDS; i++) {
    uint8_t& led = strip_led[strip * STRIP_LEDS + i];
    const uint8_t v = i < leds ? value : 0;
    if (led != v) {
      led = v;
      strips_changed = true;
    }
  }
}

FLASHMEM static void clear(void)
{
  memset(rgb, 0, sizeof rgb);
  memset(mono, 0, sizeof mono);
  memset(strip_led, 0, sizeof strip_led);
  mono_changed = rgb_changed = strips_changed = true;

  memset(&control_layer, 0, sizeof control_layer);
  memset(&apc_layer, 0, sizeof apc_layer);
  apc_on = false;
  memset(level_leds, 0, sizeof level_leds);
}

static void send_report(uint8_t id, const uint8_t* data, unsigned length, bool* changed)
{
  uint8_t report[1 + STRIPS * STRIP_LEDS];
  report[0] = id;
  memcpy(report + 1, data, length);
  *changed = !(*jam_send)(report, 1 + length);
}

static void update(void)
{
  if (mono_changed)
    send_report(0x80, mono, sizeof mono, &mono_changed);
  if (rgb_changed)
    send_report(0x81, rgb, sizeof rgb, &rgb_changed);
  if (strips_changed)
    send_report(0x82, strip_led, sizeof strip_led, &strips_changed);
}

// ---- for the control (jam_control.h) ----

bool jam_held(unsigned button)
{
  return button < JAM_BUTTONS && ((buttons[button / 8] >> (button % 8)) & 1);
}

void jam_pad(unsigned x, unsigned y, uint8_t colour, uint8_t mode)
{
  if (x < 8 && y < 8)
    set_layer(control_layer, RGB_PAD1 + y * 8 + x, colour, mode);
}

void jam_scene(unsigned n, uint8_t colour, uint8_t mode)
{
  if (n < 8)
    set_layer(control_layer, n, colour, mode);
}

void jam_group(unsigned n, uint8_t colour, uint8_t mode)
{
  if (n < 8)
    set_layer(control_layer, RGB_GROUP1 + n, colour, mode);
}

void jam_light(unsigned led, uint8_t brightness)
{
  if (led < JAM_LED_LEVEL_LEFT1) // the level meters are the driver's
    set_mono(led, brightness);
}

void jam_strip(unsigned strip, unsigned leds, uint8_t colour)
{
  if (strip < STRIPS && !apc_on)
    set_strip_bar(strip, leds < STRIP_LEDS ? leds : STRIP_LEDS, colour);
}

FLASHMEM void jam_clear_grid(void)
{
  for (unsigned i = 0; i < RGB_LEDS; i++)
    set_layer(control_layer, i, 0, JAM_SOLID);
}

// ---- APC mini mk2 ----

#if defined APC

extern void handle_generic(byte inChannel, byte inData1, byte inData2, const char* midi_device, midi::MidiType event);
extern enum_apcmixmod_t apc_mixmod;
extern drum_config_t drum_config[NUM_DRUMSET_CONFIG];
extern bool APC_BUTTONS_RIGHT[8];
extern uint8_t APC_SAMPLE_SCROLL_OFFSET;
extern uint8_t APC_MODE;

static const uint8_t APC_TRACK1 = 100; // .. 107, below the grid
static const uint8_t APC_SCENE1 = 112; // .. 119, right of the grid
static const uint8_t APC_SHIFT = 122;
static const uint8_t APC_FADER1 = 48;  // CC .. 55

// APC colours -> Jam palette, generated by port/tools/apc2jam.py
static const uint8_t APC_TO_JAM[128] PROGMEM = {
  0, 68, 69, 70, 67, 6, 5, 4, 15, 14, 9, 8, 18, 18, 17, 8,
  19, 22, 29, 20, 27, 30, 29, 28, 27, 34, 29, 28, 27, 34, 29, 32,
  39, 38, 33, 32, 43, 43, 41, 40, 43, 42, 40, 44, 55, 46, 45, 44,
  55, 54, 49, 48, 59, 58, 57, 60, 59, 62, 61, 60, 10, 65, 17, 17,
  28, 33, 41, 46, 41, 50, 69, 68, 6, 19, 19, 22, 33, 34, 43, 46,
  50, 54, 63, 9, 14, 22, 22, 30, 35, 23, 39, 43, 51, 55, 59, 62,
  14, 21, 22, 17, 16, 16, 33, 40, 40, 13, 65, 11, 14, 18, 19, 21,
  68, 19, 71, 55, 55, 68, 69, 70, 65, 5, 30, 28, 21, 13, 14, 9,
};

static uint8_t fader[STRIPS]; // last CC value
static bool touched[STRIPS];

static void apc_input(midi::MidiType type, uint8_t data1, uint8_t data2)
{
  handle_generic(1, data1, data2, MIDI_BY_APC, type);
}

static void apc_press(uint8_t note)
{
  apc_input(midi::NoteOn, note, 127);
  apc_input(midi::NoteOff, note, 0);
}

// Shift + APC right button 1..3: the pattern editor, song or mute matrix
// mode (the APC may not have seen Shift held: it was the control's then)
FLASHMEM static void apc_set_mode(uint8_t right_button)
{
  apc_input(midi::NoteOn, APC_SHIFT, 127);
  apc_press(APC_SCENE1 + right_button);
  apc_input(midi::NoteOff, APC_SHIFT, 0);
  if (jam_held(JAM_SHIFT))
    apc_input(midi::NoteOn, APC_SHIFT, 127);
}

FLASHMEM void jam_apc(bool on)
{
  if (on == apc_on)
    return;
  apc_on = on;
  const layer_t& layer = on ? apc_layer : control_layer;
  for (unsigned i = 0; i < RGB_LEDS; i++)
    set_rgb(i, shown(layer, i));
  memset(touched, 0, sizeof touched);
  if (on) {
    // the pattern editor, drawn again (APC_OFF: handle_generic() would play
    // the APC notes instead)
    if (APC_MODE == APC_OFF)
      APC_MODE = APC_PATTERN_EDITOR;
    apc_set_mode(0);
  }
}

void jam_apc_pattern(int direction)
{
  apc_press(APC_SCENE1 + (direction < 0 ? 1 : 0)); // right buttons 1, 2: up, down
}

// APC grid note (0 = bottom left) <-> Jam pad (0 = top left), rgb[] index
static unsigned pad_index(unsigned note)
{
  return RGB_PAD1 + (7 - note / 8) * 8 + note % 8;
}

// pads, scenes, groups and Shift as APC notes
static void apc_button(unsigned button, bool on)
{
  int note = -1;
  if (button >= JAM_PAD1 && button < JAM_PAD1 + PADS) {
    const unsigned pad = button - JAM_PAD1;
    note = (7 - pad / 8) * 8 + pad % 8; // APC: row 0 at the bottom
  } else if (button >= JAM_SCENE1 && button < JAM_SCENE1 + 8)
    note = APC_SCENE1 + button - JAM_SCENE1;
  else if (button >= JAM_GROUP_A && button < JAM_GROUP_A + 8)
    note = APC_TRACK1 + button - JAM_GROUP_A;
  else if (button == JAM_SHIFT)
    note = APC_SHIFT;

  if (note >= 0)
    apc_input(on ? midi::NoteOn : midi::NoteOff, note, on ? 127 : 0);
}

// touched: the position is the fader value, the bar follows the finger
static void apc_strip(unsigned strip, int position)
{
  touched[strip] = position >= 0;
  if (position < 0)
    return;

  const uint8_t value = position >> 3; // 0x3FF -> 127
  if (value == fader[strip])
    return;
  fader[strip] = value;

  apc_input(midi::ControlChange, APC_FADER1 + strip, value);
  set_strip_bar(strip, 1 + value * (STRIP_LEDS - 1) / 127, jam_colour(JAM_WHITE, 1));
}

// what the 8 APC faders edit now (as apc_fader_control()) and the current
// values, 0..127 (255: nothing); returns 0: nothing, 1: step velocities,
// 2: sample volume, 3: pan, 4: sends, 5: pitch / filter, 6: envelope
FLASHMEM static int apc_faders(uint8_t value[8])
{
  memset(value, 255, 8);
  if (APC_MODE != APC_PATTERN_EDITOR)
    return 0;

  bool drums = seq.content_type[seq.active_pattern] == 0 || seq.content_type[seq.active_pattern] == 3;
  if (APC_BUTTONS_RIGHT[6] && drums) // sample select mode
  {
    int kind = 0;
    for (uint8_t i = 0; i < 8; i++) {
      int n = APC_SAMPLE_SCROLL_OFFSET + i - 10;
      if (n < 0 || n >= NUM_DRUMSET_CONFIG)
        continue;
      const drum_config_t& d = drum_config[n];
      int v; // 0..100
      switch (apc_mixmod) {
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
    for (uint8_t i = 0; i < 8; i++) {
      uint8_t vel = seq.vel[seq.active_pattern][first + i];
      if (vel < 210) // not a pitched sample
        value[i] = vel > 127 ? 127 : vel;
    }
    return 1;
  }
  return 0;
}

// the bars of the strips not touched: the values the faders edit now
static void apc_update_strips(void)
{
  // colour per kind: nothing, velocities, volume, pan, sends, pitch / filter, envelope
  static const uint8_t HUE[] = { 0, JAM_BLUE, JAM_RED, JAM_YELLOW, JAM_CYAN, JAM_ORANGE, JAM_PURPLE };

  uint8_t value[STRIPS];
  int kind = apc_faders(value);
  if (kind < 0 || kind >= (int)sizeof HUE)
    kind = 0;

  for (unsigned i = 0; i < STRIPS; i++) {
    if (touched[i])
      continue;
    unsigned leds = 0;
    if (kind != 0 && value[i] <= 127)
      leds = (value[i] * STRIP_LEDS + 63) / 127;
    set_strip_bar(i, leds, jam_colour(HUE[kind], 1));
  }
}

// from apc() (MDT): grid notes 0..63 with an APC colour and the Arduino MIDI
// channel (APC channel + 1: 0..6 = 10..100 % brightness, 7..10 pulsing, 11..15
// blinking); right and track buttons: 0 off, 1 on, 2 blinking. Kept while the
// Jam shows its own views, shown with jam_apc().
void maschine_jam_led(uint8_t note, uint8_t apc_col, uint8_t channel)
{
  if (jam_send == nullptr)
    return;

  unsigned index;
  uint8_t jam;
  uint8_t mode = JAM_SOLID;

  if (note < 64) {
    index = pad_index(note);
    jam = pgm_read_byte(&APC_TO_JAM[apc_col & 0x7F]);

    const unsigned apc_channel = (channel - 1) & 0x0F;
    if (apc_channel >= 11)
      mode = JAM_BLINK;
    else if (apc_channel >= 7)
      mode = JAM_PULSE;
    else if (jam >= 4) {
      // brightness: 10, 25 % dim, 50, 65 % medium, 75..100 % as is
      const unsigned max_level = apc_channel <= 1 ? 0 : apc_channel <= 3 ? 1 : 3;
      if ((jam & 3) > max_level)
        jam = (jam & ~3) | max_level;
    }
  } else if (note >= APC_SCENE1 && note < APC_SCENE1 + 8) {
    index = note - APC_SCENE1;
    jam = apc_col ? jam_colour(JAM_GREEN) : 0;
    mode = apc_col == 2 ? JAM_BLINK : JAM_SOLID;
  } else if (note >= APC_TRACK1 && note < APC_TRACK1 + 8) {
    index = RGB_GROUP1 + note - APC_TRACK1;
    jam = apc_col ? jam_colour(JAM_RED) : 0;
    mode = apc_col == 2 ? JAM_BLINK : JAM_SOLID;
  } else
    return;

  set_layer(apc_layer, index, jam, mode);
}

#else

void jam_apc(bool) {}
void jam_apc_pattern(int) {}

#endif

// ---- input ----

static void handle_button(unsigned button, bool on)
{
  events++;
  if (jam_control_button(button, on))
    return;
#if defined APC
  if (apc_on)
    apc_button(button, on);
#endif
}

static void handle_strip(unsigned strip, int position)
{
  events++;
#if defined APC
  if (apc_on) {
    apc_strip(strip, position);
    return;
  }
#endif
  jam_control_strip(strip, position);
}

// report 1: [0] ID, [1] encoder (low nibble), [2..16] button bits (LSB first)
static void decode_buttons(const uint8_t* report, unsigned length)
{
  if (length < 2 + BUTTON_BYTES)
    return;

  // all changes of the report, not just the first one
  for (unsigned i = 0; i < BUTTON_BYTES; i++) {
    uint8_t changed = report[2 + i] ^ buttons[i];
    buttons[i] = report[2 + i];
    for (unsigned bit = 0; changed; bit++, changed >>= 1)
      if ((changed & 1) && i * 8 + bit < JAM_BUTTONS)
        handle_button(i * 8 + bit, (report[2 + i] >> bit) & 1);
  }

  const int position = report[1] & 0x0F;
  if (encoder_position >= 0 && position != encoder_position) {
    int steps = (position - encoder_position) & 0x0F;
    if (steps >= 8)
      steps -= 16;
    events++;
    jam_control_encoder(steps);
  }
  encoder_position = position;
}

// report 2: [0] ID, then per strip: time, finger 1, finger 2 (u16 LE)
static void decode_strips(const uint8_t* report, unsigned length)
{
  if (length < 1 + STRIPS * 6)
    return;

  for (unsigned i = 0; i < STRIPS; i++) {
    const uint8_t* p = report + 1 + i * 6;
    const int position = p[2] | (p[3] << 8);
    if (position != strip_position[i]) {
      strip_position[i] = position;
      handle_strip(i, position != 0 ? (position > STRIP_MAX ? STRIP_MAX : position) : -1);
    }
  }
}

void maschine_jam_report(const uint8_t* report, unsigned length)
{
  if (jam_send == nullptr || length == 0)
    return;

  switch (report[0]) {
  case 1: decode_buttons(report, length); break;
  case 2: decode_strips(report, length); break;
  default: break;
  }
}

FLASHMEM void maschine_jam_attach(maschine_jam_send_t* send)
{
  jam_send = send;
  memset(buttons, 0, sizeof buttons);
  memset(strip_position, 0, sizeof strip_position);
  encoder_position = -1;
  if (send) {
    clear();
    jam_control_attached();
  }
#ifdef DEBUG
  LOG.println(send ? F("Maschine Jam attached") : F("Maschine Jam detached"));
#endif
}

bool maschine_jam_attached(void)
{
  return jam_send != nullptr;
}

// ---- output ----

static void blink(void)
{
  const layer_t& layer = apc_on ? apc_layer : control_layer;
  for (unsigned i = 0; i < RGB_LEDS; i++)
    if (layer.mode[i] != JAM_SOLID)
      set_rgb(i, shown(layer, i));
}

// a level meter from a peak 0..1: 8 LEDs, -42 .. -0.5 dB, falling one LED per update
static void update_level(unsigned meter, float peak)
{
  static const float THRESHOLD[8] = { 0.008f, 0.032f, 0.063f, 0.126f, 0.251f, 0.5f, 0.708f, 0.944f };
  uint8_t leds = 0;
  while (leds < 8 && peak >= THRESHOLD[leds])
    leds++;
  if (leds < level_leds[meter] && level_leds[meter] > 0)
    leds = level_leds[meter] - 1;
  level_leds[meter] = leds;

  const unsigned first = meter == 0 ? JAM_LED_LEVEL_LEFT1 : JAM_LED_LEVEL_RIGHT1;
  for (unsigned i = 0; i < 8; i++)
    set_mono(first + i, i < leds ? JAM_ON : 0);
}

void maschine_jam_loop(void)
{
  if (jam_send == nullptr)
    return;

  const uint32_t now = millis();

  if ((int32_t)(now - next_blink_ms) >= 0) {
    next_blink_ms = now + BLINK_MS;
    blink_on = !blink_on;
    blink();
  }

  if ((int32_t)(now - next_strips_ms) >= 0) {
    next_strips_ms = now + STRIPS_MS;
    jam_control_loop();
#if defined APC
    if (apc_on)
      apc_update_strips();
#endif
    // the master level (shares master_peak_l/r with the mixer page's meters)
    update_level(0, master_peak_l.read());
    update_level(1, master_peak_r.read());
  }

  if ((int32_t)(now - next_update_ms) >= 0) {
    next_update_ms = now + UPDATE_MS;
    update();
  }
}

FLASHMEM void maschine_jam_command(const char* args, char* reply, size_t size)
{
  unsigned pad, value;
  while (*args == ' ')
    args++;

  if (*args == '\0')
    snprintf(reply, size, "jam=%s events=%u", jam_send ? "connected" : "none", events);
  else if (strcmp(args, "state") == 0) // test aid
    jam_control_state(reply, size);
  else if (jam_send == nullptr)
    snprintf(reply, size, "no Jam");
  else if (strcmp(args, "test") == 0) {
    for (unsigned i = 0; i < PADS; i++)
      set_rgb(RGB_PAD1 + i, i);
    snprintf(reply, size, "ok");
  } else if (strcmp(args, "clear") == 0) {
    clear();
    snprintf(reply, size, "ok");
  } else if (sscanf(args, "pad %u %u", &pad, &value) == 2 && pad < PADS) {
    set_rgb(RGB_PAD1 + pad, value);
    snprintf(reply, size, "ok");
  } else
    snprintf(reply, size, "usage: jam [state|test|clear|pad <0..63> <colour>]");
}

#endif
