/*
   MicroDexed-touch

   The Maschine Jam's workflows, see jam_control.h and
   port/MASCHINE_JAM_WORKFLOW_PLAN.md. The views:
    - Scene (SONG): Maschine's project view - scene buttons = 8 song steps,
      columns = tracks, rows = 8 chains; a pad sets the focused song step's
      chain for the track; a scene button focuses a song step (and jumps
      there while playing), two: the loop; DUPLICATE / CLEAR + scene or chain
    - Arrange (SONG again, the song page): 8 song steps (rows) x 8 tracks,
      chain colours, the playing step pulsing, the loop range; SELECT + pad
      + encoder: the cell's chain, CLEAR + pad: empty it; two pads: the loop;
      scene buttons: the song arranger's parts
    - Step (STEP): MDT's APC pattern editor (with APC built)
    - Mute (MUTE / SOLO held, or pinned with + SONG): a column per track,
      pads and group buttons mute / solo it
   The view follows the page opened on the screen. The D-pad and encoder
   work the Jam's views, not MDT's encoders.

   This program is free software; you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation; either version 3 of the License, or
   (at your option) any later version.
*/

#include "config.h"

#ifdef MASCHINE_JAM

#include <Arduino.h>
#include <LCDMenuLib2.h>
#include <stdio.h>
#include "sequencer.h"
#include "UI.h"
#include "ui_mdtracker.h"
#include "virtual_input.h"
#include "seq_ops.h"
#include "jam_control.h"
#if defined APC
#include "apc.h"
extern uint8_t APC_MODE;
#endif

extern sequencer_t seq;
extern LCDMenuLib2 LCDML;
extern void handleStart(void);
extern void handleStop(void);
extern void update_seq_speed(void);

enum { VIEW_ARRANGE, VIEW_STEP, VIEW_MUTE, VIEW_SCENE };
static const char* const VIEW_NAME[] = { "arrange", "step", "mute", "scene" };
static const unsigned NONE = JAM_BUTTONS;

static uint8_t view;            // the view chosen (SONG, STEP, a page)
static unsigned pinned = NONE;  // JAM_MUTE or JAM_SOLO pinned (+ SONG)
static uint8_t page_id;         // the screen's page last seen
static int8_t shown_apc = -1;   // jam_apc() set, -1: not yet
static uint8_t selected_track;
static int8_t dup_source = -1;  // DUPLICATE held: the source pressed (chain, song step), -1: none

// colours of chains (by number) and tracks
static const uint8_t HUES[8] = { JAM_RED, JAM_ORANGE, JAM_YELLOW, JAM_GREEN, JAM_CYAN, JAM_BLUE, JAM_PURPLE, JAM_WHITE };

static bool page_open(LCDML_FuncPtr_pu8 func)
{
  return LCDML.FUNC_getID() == LCDML.OTHER_getIDFromFunction(func);
}

static bool solo_mode(void)
{
  return jam_held(JAM_SOLO) || pinned == JAM_SOLO;
}

// the view on the pads: Mute while MUTE / SOLO is held or pinned
static uint8_t shown_view(void)
{
  if (jam_held(JAM_MUTE) || jam_held(JAM_SOLO) || pinned != NONE)
    return VIEW_MUTE;
  return view;
}

static void set_view(uint8_t v)
{
  view = v;
  pinned = NONE;
}

// the view follows the page opened on the screen
FLASHMEM static void follow_page(void)
{
  const uint8_t id = LCDML.FUNC_getID();
  if (id == page_id)
    return;
  page_id = id;
  if (page_open(UI_func_song))
    set_view(VIEW_ARRANGE);
  else if (page_open(UI_func_mdtracker_pattern_editor))
    set_view(VIEW_STEP);
  else if (page_open(UI_func_seq_mute_matrix))
    set_view(VIEW_MUTE);
}

// ---- transport ----

FLASHMEM static void restart(void)
{
  if (seq.running)
    handleStop();
  handleStart(); // from the loop start
}

// Shift + TEMPO in time: the tempo from the taps (a running average)
FLASHMEM static void tap_tempo(void)
{
  static uint32_t last, average;
  const uint32_t now = millis();
  const uint32_t interval = now - last;
  last = now;
  if (interval >= 2000 || interval < 200) { // a first tap
    average = 0;
    return;
  }
  average = average ? (average * 3 + interval) / 4 : interval;
  seq.bpm = constrain((int)(60000 / average), 50, 240);
  update_seq_speed();
}

static bool loop_set(void)
{
  return seq.loop_start < SONG_LENGTH && seq.loop_end < SONG_LENGTH;
}

FLASHMEM static void set_loop(uint8_t start, uint8_t end)
{
  seq.loop_start = start;
  seq.loop_end = end;
  ui_seq_data_changed(SEQ_CHANGED_LOOP);
}

// Shift + >: the loop off, or the last one on again
FLASHMEM static void toggle_loop(void)
{
  static uint8_t saved[2] = { 99, 99 };
  if (loop_set()) {
    saved[0] = seq.loop_start;
    saved[1] = seq.loop_end;
    set_loop(99, 99);
  } else if (saved[0] < SONG_LENGTH && saved[1] < SONG_LENGTH)
    set_loop(saved[0], saved[1]);
}

// Shift + scene 1 / 2: undo / redo the last edit from the Jam
FLASHMEM static void undo_redo(bool redo)
{
  if (redo ? seq_redo() : seq_undo())
    ui_seq_data_changed(SEQ_CHANGED_SONG | SEQ_CHANGED_PATTERN);
}

// ---- Arrange view ----

static void draw_groups(void);

static uint8_t arr_first;         // the first song step shown (top row)
static bool arr_follow = true;    // the page follows the playing step / the song page's cursor
static int8_t arr_held = -1;      // the song step of the pad held for a loop, -1: none
static uint32_t arr_held_since;
static bool arr_range_set;        // a second pad set the loop
static int8_t arr_focus_track = -1; // SELECT + pad: the cell the encoder edits
static uint8_t arr_focus_step;

FLASHMEM static void arrange_scroll(int steps)
{
  arr_follow = false;
  arr_first = constrain((int)arr_first + steps, 0, SONG_LENGTH - 8);
}

FLASHMEM static void arrange_draw(void)
{
  if (arr_follow) {
    if (seq.running)
      arr_first = seq.current_song_step / 8 * 8;
    else if (page_open(UI_func_song))
      arr_first = (seq.scrollpos + seq.cursor_scroll) / 8 * 8;
    arr_first = constrain((int)arr_first, 0, SONG_LENGTH - 8);
  }
  if (!jam_held(JAM_SELECT))
    arr_focus_track = -1;

  const bool loop = loop_set();
  for (uint8_t y = 0; y < 8; y++) {
    const uint8_t step = arr_first + y;
    const bool playing = seq.running && step == seq.current_song_step;
    const bool inside = loop && song_step_in_loop(step);
    for (uint8_t x = 0; x < NUM_SEQ_TRACKS; x++) {
      const uint8_t chain = seq.song[x][step];
      uint8_t c;
      if (chain < NUM_CHAINS) // chains 7..13, 21..27 pale
        c = jam_colour(HUES[chain % 7], loop && !inside ? 0 : chain / 7 % 2 ? 3 : 2);
      else if (playing)
        c = jam_colour(JAM_WHITE, 1);
      else
        c = inside ? jam_colour(JAM_WHITE, 0) : 0;
      const bool focus = arr_focus_track == x && arr_focus_step == step;
      jam_pad(x, y, c, focus ? JAM_BLINK : playing ? JAM_PULSE : JAM_SOLID);
    }
  }

  draw_groups();

  // the song arranger's parts: dim if defined, full playing, blinking queued
  for (uint8_t i = 0; i < 8; i++) {
    const song_arranger_part_t& part = seq.song_arranger_parts[i];
    if (!seq.song_arranger_active || !part.active)
      jam_scene(i, 0);
    else if (seq.song_arranger_part_change_pending && seq.song_arranger_requested_part == i)
      jam_scene(i, jam_colour(HUES[i]), JAM_BLINK);
    else
      jam_scene(i, jam_colour(HUES[i], seq.song_arranger_playing && seq.song_arranger_current_part == i ? 2 : 0));
  }
}

// group buttons: the track selected; Shift held: A = follow
FLASHMEM static void draw_groups(void)
{
  for (uint8_t i = 0; i < 8; i++) {
    if (i == 0 && jam_held(JAM_SHIFT)) // Shift + A: follow
      jam_group(i, arr_follow ? jam_colour(JAM_GREEN) : jam_colour(JAM_GREEN, 0));
    else
      jam_group(i, i == selected_track ? jam_colour(JAM_WHITE, 0) : 0);
  }
}

// ---- Scene view ----

static uint8_t scene_first;       // the first song step on the scene buttons
static uint8_t scene_focus;       // the song step the pads edit
static uint8_t chain_first;       // the chain on the top row
static int8_t scene_held = -1;    // the scene button held for a loop, -1: none

static bool song_step_used(uint8_t step)
{
  for (uint8_t t = 0; t < NUM_SEQ_TRACKS; t++)
    if (seq.song[t][step] < NUM_CHAINS)
      return true;
  return false;
}

FLASHMEM static void scene_focus_step(int step)
{
  scene_focus = constrain(step, 0, SONG_LENGTH - 1);
  scene_first = scene_focus / 8 * 8;
}

FLASHMEM static void scene_draw(void)
{
  if (arr_follow && seq.running)
    scene_first = seq.current_song_step / 8 * 8;

  const bool loop = loop_set();
  for (uint8_t i = 0; i < 8; i++) {
    const uint8_t step = scene_first + i;
    const bool playing = seq.running && step == seq.current_song_step;
    const bool requested = step == seq.requested_song_step;
    uint8_t c;
    if (step == scene_focus)
      c = jam_colour(JAM_WHITE);
    else if (playing || requested)
      c = jam_colour(JAM_GREEN);
    else if (loop && song_step_in_loop(step))
      c = jam_colour(JAM_GREEN, 0);
    else
      c = song_step_used(step) ? jam_colour(JAM_WHITE, 0) : 0;
    const bool source = jam_held(JAM_DUPLICATE) && dup_source == step;
    jam_scene(i, c, source || requested ? JAM_BLINK : playing ? JAM_PULSE : JAM_SOLID);
  }

  for (uint8_t y = 0; y < 8; y++) {
    const uint8_t chain = chain_first + y;
    const bool used = !seq_chain_empty(chain);
    for (uint8_t x = 0; x < NUM_SEQ_TRACKS; x++) {
      uint8_t c = 0;
      if (seq.song[x][scene_focus] == chain)
        c = jam_colour(HUES[chain % 7], chain / 7 % 2 ? 3 : 2);
      else if (used)
        c = jam_colour(HUES[chain % 7], 0);
      const bool source = jam_held(JAM_DUPLICATE) && dup_source == chain;
      jam_pad(x, y, c, source ? JAM_BLINK : JAM_SOLID);
    }
  }
  draw_groups();
}

// a pad: the track plays that chain at the focused song step (again: none);
// an empty chain first gets the pattern shown in the pattern editor
FLASHMEM static void scene_pad(uint8_t x, uint8_t y)
{
  const uint8_t chain = chain_first + y;
  if (jam_held(JAM_DUPLICATE)) {
    if (dup_source < 0)
      dup_source = chain;
    else if (chain != dup_source) {
      seq_undo_save_chain(chain);
      seq_chain_copy(dup_source, chain);
    }
  } else if (jam_held(JAM_CLEAR)) {
    seq_undo_save_chain(chain);
    seq_chain_clear(chain);
  } else {
    seq_undo_save_song();
    uint8_t& cell = seq.song[x][scene_focus];
    if (cell == chain)
      cell = 99;
    else {
      if (seq_chain_empty(chain)) {
        seq_chain_clear(chain);
        seq.chain[chain][0] = seq.active_pattern;
      }
      cell = chain;
    }
  }
  ui_seq_data_changed(SEQ_CHANGED_SONG);
}

// a scene button: focus that song step and, while playing, go there when the
// playing one ends; held + another: the loop
FLASHMEM static void scene_scene(uint8_t n, bool on)
{
  const uint8_t step = scene_first + n;
  if (!on) {
    if (step == scene_held)
      scene_held = -1;
    return;
  }
  if (jam_held(JAM_DUPLICATE)) {
    if (dup_source < 0)
      dup_source = step;
    else if (step != dup_source) {
      seq_undo_save_song();
      seq_song_copy_step(dup_source, step);
      ui_seq_data_changed(SEQ_CHANGED_SONG);
    }
  } else if (jam_held(JAM_CLEAR)) {
    seq_undo_save_song();
    seq_song_clear_step(step);
    ui_seq_data_changed(SEQ_CHANGED_SONG);
  } else if (scene_held >= 0 && step != scene_held)
    set_loop(min((uint8_t)scene_held, step), max((uint8_t)scene_held, step));
  else {
    scene_held = step;
    scene_focus = step;
    if (!jam_held(JAM_SELECT))
      seq_request_song_step(step);
  }
}

FLASHMEM static void arrange_pad(uint8_t x, uint8_t y, bool on)
{
  const uint8_t step = arr_first + y;
  if (on) {
    if (jam_held(JAM_SELECT)) {
      arr_focus_track = x;
      arr_focus_step = step;
      seq_undo_save_song();
    } else if (jam_held(JAM_CLEAR)) {
      seq_undo_save_song();
      seq.song[x][step] = 99;
      ui_seq_data_changed(SEQ_CHANGED_SONG);
    } else if (jam_held(JAM_SHIFT))
      set_loop(99, 99);
    else if (arr_held < 0) {
      arr_held = step;
      arr_held_since = millis();
      arr_range_set = false;
    } else if (step != arr_held) {
      set_loop(min((uint8_t)arr_held, step), max((uint8_t)arr_held, step));
      arr_range_set = true;
    }
  } else if (step == arr_held) {
    // held alone: that step only
    if (!arr_range_set && millis() - arr_held_since >= LONG_BUTTON_PRESS)
      set_loop(step, step);
    arr_held = -1;
  }
}

// SELECT + pad held: the encoder changes the cell's chain (99: none)
FLASHMEM static bool arrange_encoder(int steps)
{
  if (arr_focus_track < 0 || !jam_held(JAM_SELECT))
    return false;
  uint8_t& cell = seq.song[arr_focus_track][arr_focus_step];
  const int chain = constrain((cell < NUM_CHAINS ? (int)cell : -1) + steps, -1, NUM_CHAINS - 1);
  cell = chain < 0 ? 99 : chain;
  ui_seq_data_changed(SEQ_CHANGED_SONG);
  return true;
}

// ---- Mute view ----

// a note on the track's step now
static bool track_playing(uint8_t track)
{
  const int8_t pattern = seq.current_pattern[track];
  if (!seq.running || pattern < 0 || pattern >= NUM_SEQ_PATTERN || seq.current_chain[track] == 99)
    return false;
  const uint8_t note = seq.note_data[pattern][seq.step];
  return note > 0 && note < 128 && note != 99;
}

FLASHMEM static void mute_draw(void)
{
  for (uint8_t x = 0; x < NUM_SEQ_TRACKS; x++) {
    const bool audible = seq_track_audible(x);
    const uint8_t c = jam_colour(HUES[x], seq.solo_track == x ? 3 : audible ? 2 : 0);
    jam_pad(x, 0, track_playing(x) ? jam_colour(JAM_WHITE, audible ? 2 : 0) : 0);
    for (uint8_t y = 1; y < 8; y++)
      jam_pad(x, y, c);
    jam_group(x, c);
    jam_scene(x, 0);
  }
}

FLASHMEM static void mute_toggle(uint8_t track)
{
  if (track >= NUM_SEQ_TRACKS)
    return;
  if (solo_mode())
    seq_toggle_solo(track);
  else
    seq.track_mute[track] = !seq.track_mute[track];
  ui_seq_data_changed(SEQ_CHANGED_MUTES);
}

// ---- LEDs ----

FLASHMEM static void update_lights(uint8_t shown)
{
  jam_light(JAM_LED_PLAY, seq.running ? JAM_ON : JAM_DIM);
  jam_light(JAM_LED_REC, seq.recording ? JAM_ON : JAM_DIM);
  jam_light(JAM_LED_SONG, shown == VIEW_ARRANGE || shown == VIEW_SCENE ? JAM_ON : JAM_DIM);
  jam_light(JAM_LED_STEP, shown == VIEW_STEP ? JAM_ON : JAM_DIM);
  jam_light(JAM_LED_MUTE, shown == VIEW_MUTE && !solo_mode() ? JAM_ON : JAM_DIM);
  jam_light(JAM_LED_SOLO, solo_mode() || seq.solo_track < NUM_SEQ_TRACKS ? JAM_ON : JAM_DIM);

  // usable: dim, held: on
  const bool step = shown == VIEW_STEP, arrange = shown == VIEW_ARRANGE, scene = shown == VIEW_SCENE;
  const struct { unsigned button, led; bool usable; } BUTTONS[] = {
    { JAM_PAGE_LEFT, JAM_LED_PAGE_LEFT, step },
    { JAM_PAGE_RIGHT, JAM_LED_PAGE_RIGHT, step || jam_held(JAM_SHIFT) },
    { JAM_UP, JAM_LED_UP, arrange || scene },
    { JAM_DOWN, JAM_LED_DOWN, arrange || scene },
    { JAM_LEFT, JAM_LED_LEFT, scene },
    { JAM_RIGHT, JAM_LED_RIGHT, scene },
    { JAM_SELECT, JAM_LED_SELECT, arrange || scene },
    { JAM_CLEAR, JAM_LED_CLEAR, arrange || scene },
    { JAM_DUPLICATE, JAM_LED_DUPLICATE, scene },
    { JAM_TEMPO, JAM_LED_TEMPO, true },
    { JAM_BROWSE, JAM_LED_BROWSE, true },
    { JAM_SHIFT, JAM_LED_SHIFT, false },
  };
  for (const auto& b : BUTTONS)
    jam_light(b.led, jam_held(b.button) ? JAM_ON : b.usable ? JAM_DIM : 0);
}

// ---- for the driver ----

FLASHMEM void jam_control_attached(void)
{
  set_view(VIEW_SCENE);
  scene_focus_step(seq.current_song_step);
  page_id = 0xFE; // look at the page again
  shown_apc = -1;
  arr_follow = true;
  arr_held = -1;
  scene_held = -1;
  dup_source = -1;
}

void jam_control_loop(void)
{
  follow_page();
  const uint8_t shown = shown_view();

#if defined APC
  const bool apc = shown == VIEW_STEP; // MDT's APC pattern editor
#else
  const bool apc = false;
#endif
  if (apc != shown_apc) {
    shown_apc = apc;
    jam_apc(apc);
    if (!apc)
      jam_clear_grid();
  }

  switch (shown) {
  case VIEW_ARRANGE: arrange_draw(); break;
  case VIEW_SCENE: scene_draw(); break;
  case VIEW_MUTE: mute_draw(); break;
  default: break;
  }
  update_lights(shown);
}

// true: taken; false: for the APC (pads, scenes, groups, Shift in the Step view)
FLASHMEM bool jam_control_button(unsigned button, bool on)
{
  const uint8_t shown = shown_view();
  const bool shift = jam_held(JAM_SHIFT);

  if (button >= JAM_PAD1 && button < JAM_PAD1 + 64) {
    const uint8_t x = (button - JAM_PAD1) % 8, y = (button - JAM_PAD1) / 8;
    switch (shown) {
    case VIEW_ARRANGE: arrange_pad(x, y, on); return true;
    case VIEW_SCENE: if (on) scene_pad(x, y); return true;
    case VIEW_MUTE: if (on) mute_toggle(x); return true;
    default: return false;
    }
  }

  if (button >= JAM_GROUP_A && button < JAM_GROUP_A + 8) {
    const uint8_t n = button - JAM_GROUP_A;
    if (shown == VIEW_MUTE) {
      if (on)
        mute_toggle(n);
      return true;
    }
    if (shown == VIEW_STEP)
      return false; // the APC's track buttons
    if (on) {
      if (shift && n == 0)
        arr_follow = !arr_follow;
      else
        selected_track = n;
    }
    return true;
  }

  if (button >= JAM_SCENE1 && button < JAM_SCENE1 + 8) {
    const uint8_t n = button - JAM_SCENE1;
    if (shown == VIEW_STEP)
      return false; // the APC's right buttons
    if (on && shift) {
      if (n < 2)
        undo_redo(n == 1);
    } else if (shown == VIEW_SCENE)
      scene_scene(n, on);
    else if (on && shown == VIEW_ARRANGE)
      song_arranger_request_part(n);
    return true;
  }
  if (button == JAM_SHIFT)
    return shown != VIEW_STEP; // the APC's Shift

  if (!on) {
    if (button == JAM_DUPLICATE)
      dup_source = -1;
    return true;
  }

  switch (button) {
  case JAM_SONG:
    if (jam_held(JAM_MUTE) || jam_held(JAM_SOLO)) { // pin (or unpin) the mode held
      const unsigned held = jam_held(JAM_SOLO) ? JAM_SOLO : JAM_MUTE;
      pinned = pinned == held ? NONE : held;
    } else if (shift)
      seq.play_mode = !seq.play_mode; // song / the pattern looped
    else
      set_view(view == VIEW_SCENE ? VIEW_ARRANGE : VIEW_SCENE);
    break;
  case JAM_STEP: set_view(VIEW_STEP); break;
  case JAM_MUTE:
  case JAM_SOLO:
    if (pinned == button)
      pinned = NONE;
    break;

  case JAM_PLAY:
    if (shift)
      restart();
    else if (!seq.running)
      handleStart();
    else
      handleStop();
    break;
  case JAM_REC:
    seq.recording = !seq.recording;
    seq.note_in = 0;
    break;
  case JAM_TEMPO:
    if (shift)
      tap_tempo();
    break; // held: the encoder sets the tempo

  case JAM_PAGE_LEFT:
  case JAM_PAGE_RIGHT:
    if (shift) {
      if (button == JAM_PAGE_RIGHT)
        toggle_loop();
    } else if (shown == VIEW_STEP)
      jam_apc_pattern(button == JAM_PAGE_LEFT ? -1 : 1);
    break;

  case JAM_UP:
  case JAM_DOWN:
    if (shown == VIEW_ARRANGE)
      arrange_scroll(button == JAM_UP ? -8 : 8);
    else if (shown == VIEW_SCENE)
      chain_first = constrain((int)chain_first + (button == JAM_UP ? -8 : 8), 0, NUM_CHAINS - 8);
    break;
  case JAM_LEFT:
  case JAM_RIGHT:
    if (shown == VIEW_SCENE) { // the song steps before / after
      arr_follow = false;
      scene_first = constrain((int)scene_first + (button == JAM_LEFT ? -8 : 8), 0, SONG_LENGTH - 8);
    }
    break;

  case JAM_BROWSE: virtual_input_shortcut(2); break; // voice select
  default: break;
  }
  return true;
}

void jam_control_encoder(int steps)
{
  if (jam_held(JAM_TEMPO)) {
    seq.bpm = constrain(seq.bpm + steps, 50, 240);
    update_seq_speed();
  } else if (shown_view() == VIEW_ARRANGE && !arrange_encoder(steps))
    arrange_scroll(steps);
  else if (shown_view() == VIEW_SCENE) { // the focused song step
    arr_follow = false;
    scene_focus_step(scene_focus + steps);
  }
}

FLASHMEM void jam_control_state(char* reply, size_t size)
{
  char mutes[NUM_SEQ_TRACKS + 1];
  for (uint8_t i = 0; i < NUM_SEQ_TRACKS; i++)
    mutes[i] = seq.track_mute[i] ? '1' : '0';
  mutes[NUM_SEQ_TRACKS] = '\0';
#if defined APC
  const int mode = APC_MODE;
#else
  const int mode = -1;
#endif
  snprintf(reply, size,
           "view=%s pinned=%s mode=%d pattern=%u bpm=%u running=%u recording=%u play_mode=%u "
           "song_step=%d loop_start=%u loop_end=%u first=%u follow=%u track=%u mutes=%s solo=%u "
           "focus=%u scenes=%u chains=%u requested=%u",
           VIEW_NAME[shown_view()], pinned == JAM_MUTE ? "mute" : pinned == JAM_SOLO ? "solo" : "none",
           mode, seq.active_pattern, seq.bpm, seq.running, seq.recording, seq.play_mode,
           seq.current_song_step, seq.loop_start, seq.loop_end, arr_first, arr_follow,
           selected_track, mutes, seq.solo_track,
           scene_focus, scene_first, chain_first, seq.requested_song_step);
}

#endif
