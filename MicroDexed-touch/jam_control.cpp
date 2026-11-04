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
    - Step (STEP, the pattern editor page) on the pattern shown
      (seq.active_pattern): drum patterns - rows 1, 2 the 16 steps, 3, 4 their
      velocities, 5..8 the kit's samples; instrument and chord patterns - a
      piano roll, 8 notes x 8 steps; scene buttons = the patterns of the
      selected track's chain; Shift + STEP: MDT's APC pattern editor (APC built)
    - Pad (PAD MODE): the selected track's instrument played - drum tracks:
      16 samples on the bottom right 4 x 4, other tracks (and Shift + PAD
      MODE): a chromatic keyboard, 8 notes a row; REC while playing writes
      the notes into the pattern shown
    - Live (STEP while the live sequencer has the input, its page): its
      layers - tracks 1..8 rows 1..4, 9..12 rows 5..8 left, song layers
      right; a pad mutes, CLEAR deletes, DUPLICATE merges; groups: the active
      track; REC, Shift + REC count-in, GRID + scene: quantize
    - Live song (SONG there): the grid song - scene buttons steps, pads the
      layers playing at the focused step
    - Mute (MUTE / SOLO held, or pinned with + SONG): a column per track,
      pads and group buttons mute / solo it
    - Synth (the Synth Drums page, LXR_DRUMS): pads 1..7 of row 1 the
      voices (a pad selects and plays it), scene buttons the voice's 8 sub
      pages, the strips its parameters
   BROWSE is a modifier for sounds: + SONG the performances (Shift: save),
   + a group button or a track's pad the track's instrument page, + a drum
   sample (Step, Pad view) its drum page; alone the view's sound (the Synth
   view: the synth kits), again back. The view stays on the pads; on that
   page the encoder is MDT's right one (Shift: left), its push enter (back).
   STEP is a modifier too: + a pad in Scene / Arrange the chain in the Step
   view (its first pattern, the scene buttons its patterns), in Mute the
   track's pattern, in the Live views the layer in the live sequencer's drum
   or melodic pattern editor; + a group button the track's pattern (live:
   its editor); alone (on the release) the Step view.
   The Jam leads: choosing a view opens its page on the screen, and a page
   opened on the screen switches the Jam's view. The D-pad and encoder work
   the Jam's views, not MDT's encoders.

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
#include "drums.h"
#include "livesequencer.h"
#include "ui_livesequencer.h"
#include "jam_control.h"
#include "maschine_jam.h"
#include "MIDI.h"
#ifdef LXR_DRUMS
#include "synthdrums.h"
#include <synth_lxr.h>
extern AudioSynthLXR lxr_drums;
extern void UI_func_synth_kits(uint8_t param);
#endif
#if defined APC
#include "apc.h"
extern uint8_t APC_MODE;
#endif

extern sequencer_t seq;
extern LCDMenuLib2 LCDML;
extern void handleStart(void);
extern void handleStop(void);
extern void update_seq_speed(void);
extern void handleNoteOn(byte inChannel, byte inNumber, byte inVelocity, byte device);
extern void handleNoteOff(byte inChannel, byte inNumber, byte inVelocity, byte device);
extern void handle_generic(byte inChannel, byte inData1, byte inData2, const char* midi_device, midi::MidiType event);
extern void pattern_editor_play_current_step(uint8_t step);
extern drum_config_t drum_config[NUM_DRUMSET_CONFIG];
extern uint8_t activeSample;
extern uint8_t drum_midi_channel;
extern uint8_t selected_instance_id;
extern uint8_t microsynth_selected_instance;
extern uint8_t map_to_dexed_instance(uint8_t input);
extern LiveSequencer liveSeq;

enum { VIEW_ARRANGE, VIEW_STEP, VIEW_MUTE, VIEW_SCENE, VIEW_PAD, VIEW_LIVE, VIEW_LIVE_SONG, VIEW_SYNTH };
static const char* const VIEW_NAME[] = { "arrange", "step", "mute", "scene", "pad", "live", "livesong", "synth" };
static const unsigned NONE = JAM_BUTTONS;

static uint8_t view;            // the view chosen (SONG, STEP, a page)
static unsigned pinned = NONE;  // JAM_MUTE or JAM_SOLO pinned (+ SONG)
static uint8_t page_id;         // the screen's page last seen
static int8_t shown_apc = -1;   // jam_apc() set, -1: not yet
static uint8_t selected_track;
static int8_t edit_chain = -1;  // STEP + a chain's pad: the chain the Step view shows, -1: the track's
static bool step_used;          // STEP held: a button pressed with it
static bool step_shifted;       // STEP pressed with Shift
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
  if (v != VIEW_STEP)
    edit_chain = -1;
}

static LiveSequencer::LiveSeqData& live(void);

// the Jam leads: a view opens its page on the screen (the Pad view keeps the
// page, the live sequencer's views set its pattern / song mode)
FLASHMEM static void open_page(uint8_t v)
{
  LCDML_FuncPtr_pu8 page = nullptr;
  switch (v) {
  case VIEW_LIVE:
  case VIEW_LIVE_SONG:
    if (v == VIEW_LIVE_SONG) // the Jam's song view is the grid song
      live().useGridSongMode = true;
    liveSeq.setSongMode(v == VIEW_LIVE_SONG, true);
    page = UI_func_livesequencer;
    break;
  case VIEW_STEP: page = UI_func_mdtracker_pattern_editor; break;
  case VIEW_SCENE:
  case VIEW_ARRANGE: page = UI_func_song; break;
  case VIEW_MUTE: page = UI_func_seq_mute_matrix; break;
#ifdef LXR_DRUMS
  case VIEW_SYNTH: page = UI_func_synth_drums; break;
#endif
  default: break;
  }
  if (page != nullptr && !page_open(page))
    virtual_input_jump_func(page);
}

// a view chosen on the Jam
FLASHMEM static void go_view(uint8_t v)
{
  set_view(v);
  open_page(v);
}

// a page opened on the screen: the Jam's view, if it does not show that page
// already (the Pad view stays)
FLASHMEM static void follow_page(void)
{
  // the live sequencer's mode button switches the Jam too
  if (page_open(UI_func_livesequencer) && (view == VIEW_LIVE || view == VIEW_LIVE_SONG))
    view = live().isSongMode ? VIEW_LIVE_SONG : VIEW_LIVE;

  const uint8_t id = LCDML.FUNC_getID();
  if (id == page_id)
    return;
  page_id = id;
  if (view == VIEW_PAD)
    return;
  if (page_open(UI_func_song)) {
    if (view != VIEW_SCENE && view != VIEW_ARRANGE)
      set_view(VIEW_ARRANGE);
  } else if (page_open(UI_func_mdtracker_pattern_editor))
    set_view(VIEW_STEP);
  else if (page_open(UI_func_seq_mute_matrix)) {
    if (pinned == NONE)
      set_view(VIEW_MUTE);
  } else if (page_open(UI_func_livesequencer)) {
    if (view != VIEW_LIVE && view != VIEW_LIVE_SONG)
      set_view(live().isSongMode ? VIEW_LIVE_SONG : VIEW_LIVE);
  }
#ifdef LXR_DRUMS
  else if (page_open(UI_func_synth_drums))
    set_view(VIEW_SYNTH);
#endif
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

// ---- Step view ----

static bool step_apc;               // Shift + STEP: MDT's APC pattern editor (APC built)
static bool pattern_follow;         // Shift + A: show the pattern the track plays
static bool accent;                 // Shift + SELECT: new steps at the accent velocity
static uint8_t sample_first;        // drums: the sample on row 5's left
static uint8_t roll_low = 48;       // piano roll: the note on the bottom row
static uint8_t roll_first;          // piano roll: the first step shown, 0 or 8
static const uint8_t VELOCITY = 120, ACCENT_VELOCITY = 127;

static bool drum_pattern(uint8_t pattern)
{
  return seq.content_type[pattern] == 0 || seq.content_type[pattern] == 3;
}

// the step playing now if a track plays the pattern, else -1
static int8_t playhead(uint8_t pattern)
{
  if (!seq.running)
    return -1;
  for (uint8_t t = 0; t < NUM_SEQ_TRACKS; t++)
    if (seq.current_pattern[t] == pattern && seq.current_chain[t] < NUM_CHAINS)
      return seq.step > 0 ? seq.step - 1 : 15 - seq.pattern_len_dec; // seq.step: the next step
  return -1;
}

// the drum sample of a MIDI note (drum_config[].midinote), -1: none
static int drum_sample(uint8_t note)
{
  for (int n = 0; n < NUM_DRUMSET_CONFIG; n++)
    if (drum_config[n].midinote == note)
      return n;
  return -1;
}

// the sample on a step of a drum pattern (pitched samples: in the velocity)
static int step_sample(uint8_t pattern, uint8_t step)
{
  const uint8_t note = seq.note_data[pattern][step];
  if (note == 0 || seq.content_type[pattern] != 0)
    return -1;
  return drum_sample(seq.vel[pattern][step] >= 210 ? seq.vel[pattern][step] : note);
}

static uint8_t sample_colour(int n, unsigned level = 2)
{
  return n < 0 ? jam_colour(JAM_WHITE, 0) : jam_colour(HUES[n % 7], level == 2 && n / 7 % 2 ? 3 : level);
}

FLASHMEM static void show_pattern(uint8_t pattern)
{
  if (pattern < NUM_SEQ_PATTERN && pattern != seq.active_pattern) {
    seq.active_pattern = pattern;
    ui_seq_data_changed(SEQ_CHANGED_PATTERN);
  }
}

// the selected track's chain: the one opened with STEP + pad, the playing
// one, else the one at the Scene view's focused step
static int8_t track_chain(void)
{
  if (edit_chain >= 0)
    return edit_chain;
  if (seq.running && seq.current_chain[selected_track] < NUM_CHAINS)
    return seq.current_chain[selected_track];
  const uint8_t chain = seq.song[selected_track][scene_focus];
  return chain < NUM_CHAINS ? chain : -1;
}

FLASHMEM static void select_track(uint8_t track)
{
  selected_track = track;
  edit_chain = -1;
  const int8_t chain = track_chain();
  if (chain >= 0)
    show_pattern(seq.running && seq.current_pattern[track] < NUM_SEQ_PATTERN ? seq.current_pattern[track] : seq.chain[chain][0]);
}

// scene buttons: the chain's patterns (white: shown, pulsing: playing)
FLASHMEM static void step_draw_scenes(void)
{
  const int8_t chain = track_chain();
  for (uint8_t i = 0; i < 8; i++) {
    const uint8_t pattern = chain >= 0 ? seq.chain[chain][i] : 99;
    if (pattern >= NUM_SEQ_PATTERN) {
      jam_scene(i, 0);
      continue;
    }
    const bool playing = seq.running && seq.current_chain[selected_track] == chain && seq.chain_counter[selected_track] == i;
    const uint8_t c = pattern == seq.active_pattern ? jam_colour(JAM_WHITE) : playing ? jam_colour(JAM_GREEN) : jam_colour(HUES[pattern % 7], 0);
    jam_scene(i, c, playing ? JAM_PULSE : JAM_SOLID);
  }
}

// the strips: the velocities of steps 1..8 (Shift: 9..16)
FLASHMEM static void step_draw_strips(void)
{
  const uint8_t pattern = seq.active_pattern, first = jam_held(JAM_SHIFT) ? 8 : 0;
  for (uint8_t i = 0; i < 8; i++) {
    const uint8_t s = first + i;
    const uint8_t vel = seq.vel[pattern][s];
    const bool has = seq.note_data[pattern][s] != 0 && seq.note_data[pattern][s] != 130 && vel < 128;
    jam_strip(i, has ? (vel * 11 + 63) / 127 : 0, jam_colour(JAM_BLUE, 1));
  }
}

FLASHMEM static void drum_draw(void)
{
  const uint8_t pattern = seq.active_pattern;
  const int8_t head = playhead(pattern);
  const uint8_t length = 16 - seq.pattern_len_dec;
  for (uint8_t s = 0; s < 16; s++) {
    const uint8_t x = s % 8, y = s / 8;
    const uint8_t note = seq.note_data[pattern][s], vel = seq.vel[pattern][s];
    uint8_t c = note == 0 ? 0 : sample_colour(step_sample(pattern, s));
    if (s >= length && c)
      c &= ~3; // beyond the pattern's length: dim
    jam_pad(x, y, s == head ? jam_colour(JAM_WHITE) : c);
    uint8_t v = 0; // velocity: 3 levels, pitched samples cyan
    if (note != 0)
      v = vel >= 210 ? jam_colour(JAM_CYAN, 1) : jam_colour(JAM_BLUE, vel >= 96 ? 2 : vel >= 48 ? 1 : 0);
    jam_pad(x, y + 2, v);
  }
  for (uint8_t i = 0; i < 32; i++) {
    const int n = sample_first + i;
    const bool active = n == activeSample;
    jam_pad(i % 8, 4 + i / 8, n < NUM_DRUMSET_CONFIG ? sample_colour(n, active ? 2 : 0) : 0, active ? JAM_PULSE : JAM_SOLID);
  }
}

FLASHMEM static void roll_draw(void)
{
  const uint8_t pattern = seq.active_pattern;
  const int8_t head = playhead(pattern);
  const uint8_t hue = seq.content_type[pattern] == 2 ? JAM_PURPLE : JAM_GREEN; // chords
  for (uint8_t x = 0; x < 8; x++) {
    const uint8_t s = roll_first + x;
    const uint8_t note = seq.note_data[pattern][s];
    const bool has = note != 0 && note != 130;
    for (uint8_t y = 0; y < 8; y++) {
      const uint8_t row_note = roll_low + 7 - y;
      uint8_t c = 0;
      if (has && note == row_note)
        c = jam_colour(hue);
      else if (has && ((y == 0 && note > row_note) || (y == 7 && note < row_note)))
        c = jam_colour(JAM_ORANGE, 0); // above / below the rows shown
      else if (s == head)
        c = jam_colour(JAM_WHITE, 0);
      else if (row_note % 12 == 0)
        c = jam_colour(JAM_BLUE, 0); // C
      jam_pad(x, y, c);
    }
  }
}

FLASHMEM static void step_draw(void)
{
  if (pattern_follow && seq.running && seq.current_chain[selected_track] < NUM_CHAINS)
    show_pattern(seq.current_pattern[selected_track]);
  if (drum_pattern(seq.active_pattern))
    drum_draw();
  else
    roll_draw();
  step_draw_scenes();
  step_draw_strips();
  for (uint8_t i = 0; i < 8; i++) {
    if (jam_held(JAM_SHIFT) && i == 0) // Shift + A: follow
      jam_group(i, jam_colour(JAM_GREEN, pattern_follow ? 2 : 0));
    else if (jam_held(JAM_SHIFT) && i == 4) // Shift + E: generate
      jam_group(i, drum_pattern(seq.active_pattern) ? 0 : jam_colour(JAM_PURPLE, 0));
    else
      jam_group(i, i == selected_track ? jam_colour(JAM_WHITE) : 0);
  }
}

FLASHMEM static void step_clear(uint8_t pattern, uint8_t step)
{
  seq_undo_save_pattern(pattern);
  seq.note_data[pattern][step] = 0;
  seq.vel[pattern][step] = 0;
  ui_seq_step_changed(step);
}

static void record_note(uint8_t note);

FLASHMEM static void drum_pad(uint8_t x, uint8_t y)
{
  const uint8_t pattern = seq.active_pattern;
  if (y >= 4) { // a sample: active (and heard)
    const int n = sample_first + (y - 4) * 8 + x;
    if (n >= NUM_DRUMSET_CONFIG)
      return;
    activeSample = n;
    if (!jam_held(JAM_SELECT) && drum_config[n].midinote < 128) {
      handleNoteOn(drum_midi_channel, drum_config[n].midinote, VELOCITY, 0);
      record_note(drum_config[n].midinote);
    }
    return;
  }

  const uint8_t s = (y % 2) * 8 + x;
  uint8_t& note = seq.note_data[pattern][s];
  uint8_t& vel = seq.vel[pattern][s];
  if (y >= 2) { // a velocity: 127, 96, 64, 32
    if (note != 0 && vel < 128) {
      seq_undo_save_pattern(pattern);
      vel = vel >= 127 ? 96 : vel >= 96 ? 64 : vel >= 64 ? 32 : 127;
      ui_seq_step_changed(s);
    }
    return;
  }

  if (jam_held(JAM_CLEAR))
    step_clear(pattern, s);
  else if (jam_held(JAM_SELECT)) { // the step's sample active
    const int n = step_sample(pattern, s);
    if (n >= 0)
      activeSample = n;
  } else if (seq.content_type[pattern] == 0 && activeSample < NUM_DRUMSET_CONFIG) {
    // as MDT's pattern editors: the same sample again clears the step
    seq_undo_save_pattern(pattern);
    const uint8_t midinote = drum_config[activeSample].midinote;
    if (midinote > 209) { // a pitched sample: the sample in the velocity
      if (note == 0)
        note = 72;
      vel = midinote;
    } else if (note == midinote) {
      note = 0;
      vel = 0;
    } else {
      note = midinote;
      vel = accent ? ACCENT_VELOCITY : VELOCITY;
    }
    ui_seq_step_changed(s);
    pattern_editor_play_current_step(s);
  }
}

FLASHMEM static void roll_pad(uint8_t x, uint8_t y)
{
  const uint8_t pattern = seq.active_pattern, s = roll_first + x;
  const uint8_t row_note = roll_low + 7 - y;
  uint8_t& note = seq.note_data[pattern][s];
  uint8_t& vel = seq.vel[pattern][s];
  if (jam_held(JAM_CLEAR) || note == row_note) {
    step_clear(pattern, s);
    return;
  }
  seq_undo_save_pattern(pattern);
  const bool chord = seq.content_type[pattern] == 2;
  if (note == 0 || note == 130 || (!chord && (vel == 0 || vel > 127)))
    vel = chord ? 200 : accent ? ACCENT_VELOCITY : VELOCITY; // chords: the chord type
  note = row_note; // one note per step: the step's note moves
  ui_seq_step_changed(s);
  pattern_editor_play_current_step(s);
}

// Shift + scene: 1 undo, 2 redo, 5..8 transpose -1, +1, -12, +12;
// scene: show that pattern of the chain
FLASHMEM static void step_scene(uint8_t n)
{
  if (jam_held(JAM_SHIFT)) {
    static const int8_t TRANSPOSE[4] = { -1, 1, -12, 12 };
    if (n < 2)
      undo_redo(n == 1);
    else if (n >= 4) {
      seq_undo_save_pattern(seq.active_pattern);
      seq_pattern_transpose(seq.active_pattern, TRANSPOSE[n - 4]);
      ui_seq_data_changed(SEQ_CHANGED_PATTERN);
    }
    return;
  }
  const int8_t chain = track_chain();
  if (chain >= 0 && seq.chain[chain][n] < NUM_SEQ_PATTERN) {
    pattern_follow = false;
    show_pattern(seq.chain[chain][n]);
  }
}

// < >: the pattern before / after; DUPLICATE + < >: copied there first
FLASHMEM static void step_page(int direction)
{
  const uint8_t to = (seq.active_pattern + NUM_SEQ_PATTERN + direction) % NUM_SEQ_PATTERN;
  if (jam_held(JAM_DUPLICATE)) {
    seq_undo_save_pattern(to);
    seq_pattern_copy(seq.active_pattern, to);
  }
  pattern_follow = false;
  show_pattern(to);
}

FLASHMEM static void step_strip(unsigned strip, int position)
{
  if (position < 0)
    return;
  const uint8_t pattern = seq.active_pattern, s = (jam_held(JAM_SHIFT) ? 8 : 0) + strip;
  if (seq.note_data[pattern][s] == 0 || seq.note_data[pattern][s] == 130 || seq.vel[pattern][s] > 127)
    return;
  const uint8_t vel = max(1, position * 127 / 1023);
  if (vel != seq.vel[pattern][s]) {
    seq.vel[pattern][s] = vel;
    ui_seq_step_changed(s);
  }
}

// ---- Live views (the live sequencer) ----

static uint8_t grid_first;          // grid song: the first step on the scene buttons
static uint8_t grid_focus;          // grid song: the step the pads edit
static int8_t grid_held = -1;       // grid song: the scene button held for the range, -1: none
// GRID + scene 1..8: the active track's quantize
static const uint8_t QUANTIZE[8] = { 4, 8, 12, 16, 24, 32, 64, 1 }; // 1/4, 1/8, 1/8T, 1/16, 1/16T, 1/32, 1/64, off

static LiveSequencer::LiveSeqData& live(void)
{
  return *liveSeq.getData();
}

// the live sequencer has MIDI input (its page, or a page opened from it)
static bool live_context(void)
{
  return live().processMidiIn;
}

static bool live_view(uint8_t v)
{
  return v == VIEW_LIVE || v == VIEW_LIVE_SONG;
}

// a pad's track and layer: tracks 1..8 on rows 1..4, 9..12 on rows 5..8
// left; false: the song layers (rows 5..8 right, a column each)
static bool live_pad(uint8_t x, uint8_t y, uint8_t* track, uint8_t* layer)
{
  if (y < 4) {
    *track = x;
    *layer = y;
  } else if (x < 4) {
    *track = 8 + x;
    *layer = y - 4;
  } else
    return false;
  return true;
}

FLASHMEM static void live_changed(void)
{
  liveSeq.notifyControllerChanged();
}

// group buttons: the active track (white; 9..12: A..D blinking)
FLASHMEM static void live_draw_groups(void)
{
  const uint8_t active = live().activeTrack;
  for (uint8_t i = 0; i < 8; i++) {
    if (i == active)
      jam_group(i, jam_colour(JAM_WHITE));
    else if (active >= 8 && i == active - 8)
      jam_group(i, jam_colour(JAM_WHITE), JAM_BLINK);
    else
      jam_group(i, jam_colour(HUES[i], 0));
  }
}

FLASHMEM static void live_select_track(uint8_t n)
{
  const uint8_t track = jam_held(JAM_SHIFT) && n < 4 ? 8 + n : n; // Shift + A..D: 9..12
  if (track < LiveSequencer::LIVESEQUENCER_NUM_TRACKS) {
    liveSeq.setActiveTrack(track);
    live_changed();
  }
}

// layers: off empty, dim muted, bright playing; red: the layer recorded next
FLASHMEM static void live_draw(void)
{
  LiveSequencer::LiveSeqData& d = live();
  for (uint8_t y = 0; y < 8; y++)
    for (uint8_t x = 0; x < 8; x++) {
      uint8_t track, layer, c = 0, mode = JAM_SOLID;
      if (live_pad(x, y, &track, &layer)) {
        if (layer < d.trackSettings[track].layerCount)
          c = jam_colour(HUES[track % 8], d.tracks[track].layerMutes & (1 << layer) ? 0 : 2);
        else if (d.isRecording && track == d.activeTrack && layer == d.trackSettings[track].layerCount) {
          c = jam_colour(JAM_RED);
          mode = d.isRunning ? JAM_PULSE : JAM_BLINK;
        }
      } else if (x - 4 < d.songLayerCount)
        c = jam_colour(JAM_WHITE, y == 4 ? 2 : 0);
      jam_pad(x, y, c, mode);
    }

  const uint8_t denom = d.trackSettings[d.activeTrack].quantizeDenom;
  for (uint8_t i = 0; i < 8; i++) // GRID held: the quantize
    jam_scene(i, jam_held(JAM_GRID) ? jam_colour(JAM_YELLOW, QUANTIZE[i] == denom ? 2 : 0) : 0);
  live_draw_groups();
}

// a pad: mute / unmute the layer (recorded to the song while song-recording);
// CLEAR: delete, Shift + CLEAR: its CC and pitch bend cleared, DUPLICATE:
// merged into the layer above; song layers: CLEAR, Shift + CLEAR, DUPLICATE
FLASHMEM static void live_layer_pad(uint8_t x, uint8_t y)
{
  LiveSequencer::LiveSeqData& d = live();
  const bool clear = jam_held(JAM_CLEAR), merge = jam_held(JAM_DUPLICATE), shift = jam_held(JAM_SHIFT);
  uint8_t track, layer;
  if (!live_pad(x, y, &track, &layer)) {
    const uint8_t song_layer = x - 4;
    if (song_layer >= d.songLayerCount || d.useGridSongMode || !(clear || merge))
      return;
    if (clear && shift) {
      liveSeq.songLayerAction(song_layer, LiveSequencer::LAYER_CLEAR_CC);
      liveSeq.songLayerAction(song_layer, LiveSequencer::LAYER_CLEAR_PB);
    } else
      liveSeq.songLayerAction(song_layer, clear ? LiveSequencer::LAYER_DELETE : LiveSequencer::LAYER_MERGE);
    live_changed();
    return;
  }
  if (layer >= d.trackSettings[track].layerCount)
    return;
  bool cleared;
  if (clear && shift) {
    liveSeq.trackLayerAction(track, layer, LiveSequencer::LAYER_CLEAR_CC, cleared);
    liveSeq.trackLayerAction(track, layer, LiveSequencer::LAYER_CLEAR_PB, cleared);
  } else if (clear || merge)
    liveSeq.trackLayerAction(track, layer, clear ? LiveSequencer::LAYER_DELETE : LiveSequencer::LAYER_MERGE, cleared);
  else {
    const bool muted = d.tracks[track].layerMutes & (1 << layer);
    liveSeq.setLayerMuted(track, layer, !muted, d.isSongMode && d.isRecording && d.isRunning);
  }
  live_changed();
}

// GRID + scene: the active track's quantize
FLASHMEM static void live_quantize(uint8_t n)
{
  LiveSequencer::LiveSeqData& d = live();
  d.trackSettings[d.activeTrack].quantizeDenom = QUANTIZE[n];
  d.trackSettings[d.activeTrack].quantizeGrid = LiveSequencer::mapQuantizeDenom(QUANTIZE[n]);
  live_changed();
}

static bool grid_step_used(uint8_t step)
{
  for (uint8_t t = 0; t < LiveSequencer::LIVESEQUENCER_NUM_TRACKS; t++)
    for (uint8_t l = 0; l < LiveSequencer::LIVESEQUENCER_NUM_LAYERS; l++)
      if (live().gridStep(step, t, l))
        return true;
  return false;
}

FLASHMEM static void grid_changed(void)
{
  live().redraw_grid_buttons = true;
  live().redraw_grid_header = true;
  live_changed();
}

// grid song: scene buttons = steps (white: focused, pulsing: playing, dim
// green: the playback range), pads = the layers playing at the focused step
FLASHMEM static void live_song_draw(void)
{
  LiveSequencer::LiveSeqData& d = live();
  const uint8_t length = LiveSequencer::LiveSeqData::GRIDSONGLEN;
  if (d.gridSongSteps == nullptr)
    return;
  const bool playing_grid = d.isRunning && d.useGridSongMode;
  if (arr_follow && playing_grid)
    grid_first = min(d.currentGridStep / 8 * 8, length - 8);

  for (uint8_t i = 0; i < 8; i++) {
    const uint8_t step = grid_first + i;
    const bool playing = playing_grid && step == d.currentGridStep;
    uint8_t c;
    if (step == grid_focus)
      c = jam_colour(JAM_WHITE);
    else if (playing)
      c = jam_colour(JAM_GREEN);
    else if (step >= d.gridPlaybackStartStep && step <= d.gridPlaybackEndStep)
      c = jam_colour(JAM_GREEN, 0);
    else
      c = grid_step_used(step) ? jam_colour(JAM_WHITE, 0) : 0;
    jam_scene(i, c, playing ? JAM_PULSE : JAM_SOLID);
  }

  for (uint8_t y = 0; y < 8; y++)
    for (uint8_t x = 0; x < 8; x++) {
      uint8_t track, layer, c = 0;
      if (live_pad(x, y, &track, &layer)) {
        const bool on = d.gridStep(grid_focus, track, layer);
        if (layer < d.trackSettings[track].layerCount)
          c = jam_colour(HUES[track % 8], on ? 2 : 0);
        else if (on)
          c = jam_colour(JAM_WHITE, 0); // on, but the layer is empty
      }
      jam_pad(x, y, c);
    }
  live_draw_groups();
}

FLASHMEM static void live_song_pad(uint8_t x, uint8_t y)
{
  uint8_t track, layer;
  if (live().gridSongSteps == nullptr || !live_pad(x, y, &track, &layer))
    return;
  uint8_t& cell = live().gridStep(grid_focus, track, layer);
  cell = !cell;
  grid_changed();
}

// a scene button: focus the step; held + another: the playback range;
// CLEAR: the step empty, DUPLICATE + scene, then targets: copied
FLASHMEM static void live_song_scene(uint8_t n, bool on)
{
  LiveSequencer::LiveSeqData& d = live();
  const uint8_t step = grid_first + n;
  if (!on) {
    if (step == grid_held)
      grid_held = -1;
    return;
  }
  if (d.gridSongSteps == nullptr || step >= LiveSequencer::LiveSeqData::GRIDSONGLEN)
    return;
  if (jam_held(JAM_CLEAR) || (jam_held(JAM_DUPLICATE) && dup_source >= 0 && step != dup_source)) {
    const bool copy = !jam_held(JAM_CLEAR);
    for (uint8_t t = 0; t < LiveSequencer::LIVESEQUENCER_NUM_TRACKS; t++)
      for (uint8_t l = 0; l < LiveSequencer::LIVESEQUENCER_NUM_LAYERS; l++)
        d.gridStep(step, t, l) = copy ? d.gridStep(dup_source, t, l) : 0;
    grid_changed();
  } else if (jam_held(JAM_DUPLICATE))
    dup_source = step;
  else if (grid_held >= 0 && step != grid_held) {
    d.gridPlaybackStartStep = min((uint8_t)grid_held, step);
    d.gridPlaybackEndStep = max((uint8_t)grid_held, step);
    grid_changed();
  } else {
    grid_held = step;
    grid_focus = step;
    d.selectedGridStep = step;
    grid_changed();
  }
}

// ---- Pad view ----

static bool force_keyboard;         // Shift + PAD MODE: the keyboard on a drum track too
static uint8_t drum_first;          // drum pads: the sample on pad 1 (bottom left of the 4 x 4)
static uint8_t key_low = 36;        // keyboard: the note on the bottom left pad (C1)
static uint8_t pad_note[64];        // the note a pad held plays, 0xFF: none
static bool jam_record;             // REC: notes from the pads into the pattern shown

static bool keyboard_layout(void)
{
  if (live_context())
    return force_keyboard || live().trackSettings[live().activeTrack].instrument != LiveSequencer::INSTR_DRUM;
  return force_keyboard || seq.track_type[selected_track] != 0;
}

// a note on the selected track's instrument, through MDT's MIDI input (the
// live sequencer gets it as from a keyboard); to external outputs directly
FLASHMEM static void play_note(uint8_t note, bool on)
{
  uint8_t channel = 1, device = 0; // the live sequencer: its active track, any channel
  if (note > 127 || (!live_context() && !seq_track_output(selected_track, &channel, &device)))
    return;
  const uint8_t velocity = on ? (accent ? ACCENT_VELOCITY : VELOCITY) : 0;
  if (device == 0 || device == 4)
    handle_generic(channel, note, velocity, MIDI_BY_JAM, on ? midi::NoteOn : midi::NoteOff);
  else if (on)
    handleNoteOn(channel, note, velocity, device);
  else
    handleNoteOff(channel, note, 0, device);
}

// REC while playing: the note at the nearest step of the pattern shown, if a
// track plays it (MDT's own live recording is off, seq_live_recording())
FLASHMEM static void record_note(uint8_t note)
{
  const uint8_t pattern = seq.active_pattern;
  const int8_t head = playhead(pattern);
  if (!jam_record || head < 0 || note > 127 || live_context()) // the live sequencer records itself
    return;
  const uint8_t length = 16 - seq.pattern_len_dec;
  const uint8_t s = seq.ticks > seq.ticks_max / 2 ? (head + 1) % length : head; // the step later half
  uint8_t& vel = seq.vel[pattern][s];
  if (seq.content_type[pattern] == 2) // chords: the root, the chord type stays
    vel = vel >= 200 ? vel : 200;
  else
    vel = accent ? ACCENT_VELOCITY : VELOCITY;
  seq.note_data[pattern][s] = note;
  ui_seq_step_changed(s);
}

FLASHMEM static void pad_draw(void)
{
  const bool keyboard = keyboard_layout();
  for (uint8_t y = 0; y < 8; y++)
    for (uint8_t x = 0; x < 8; x++) {
      const bool held = pad_note[y * 8 + x] != 0xFF;
      uint8_t c = 0;
      if (keyboard) { // chromatic, 8 notes a row; C white
        const unsigned note = key_low + (7 - y) * 8 + x;
        if (note <= 127)
          c = held ? jam_colour(HUES[selected_track]) : note % 12 == 0 ? jam_colour(JAM_WHITE, 0) : jam_colour(HUES[selected_track], 0);
      } else if (x >= 4 && y >= 4) { // 16 samples, pad 1 bottom left
        const int n = drum_first + (7 - y) * 4 + (x - 4);
        if (n < NUM_DRUMSET_CONFIG && drum_config[n].midinote <= 127)
          c = sample_colour(n, held ? 2 : 0);
      }
      jam_pad(x, y, c);
    }
  for (uint8_t i = 0; i < 8; i++) {
    jam_scene(i, 0);
    jam_group(i, i == selected_track ? jam_colour(JAM_WHITE) : 0);
  }
  if (live_context())
    live_draw_groups();
}

FLASHMEM static void pad_press(uint8_t x, uint8_t y)
{
  uint8_t note;
  if (keyboard_layout())
    note = key_low + (7 - y) * 8 + x;
  else {
    if (x < 4 || y < 4)
      return;
    const int n = drum_first + (7 - y) * 4 + (x - 4);
    if (n >= NUM_DRUMSET_CONFIG)
      return;
    activeSample = n;
    note = drum_config[n].midinote;
  }
  if (note > 127)
    return;
  pad_note[y * 8 + x] = note;
  play_note(note, true);
  record_note(note);
}

// a pad released: its note off, whatever the view is now
FLASHMEM static bool pad_release(uint8_t pad)
{
  if (pad_note[pad] == 0xFF)
    return false;
  play_note(pad_note[pad], false);
  pad_note[pad] = 0xFF;
  return true;
}

// ---- Synth view (the Synth Drums page) ----

#ifdef LXR_DRUMS
static const uint8_t SYNTH_HUES[LXR_ENGINE_PAGES] = { JAM_RED, JAM_ORANGE, JAM_YELLOW, JAM_GREEN, JAM_CYAN, JAM_BLUE, JAM_PURPLE };

// the parameter of the selected sub page on a strip (0: none)
static uint16_t synth_strip_param(unsigned strip)
{
  return lxr_engine_page_param(synthdrums_page_voice(), synthdrums_page_sub(), strip);
}

FLASHMEM static void synth_draw(void)
{
  const uint8_t voice = synthdrums_page_voice(), sub = synthdrums_page_sub();
  for (uint8_t y = 0; y < 8; y++)
    for (uint8_t x = 0; x < 8; x++)
      jam_pad(x, y, y == 0 && x < LXR_ENGINE_PAGES ? jam_colour(SYNTH_HUES[x], x == voice ? 2 : 0) : 0);
  for (uint8_t i = 0; i < 8; i++) {
    bool used = false;
    for (uint8_t slot = 0; slot < 8 && !used; slot++)
      used = lxr_engine_page_param(voice, i, slot) != 0;
    jam_scene(i, i == sub ? jam_colour(JAM_WHITE) : used ? jam_colour(JAM_WHITE, 0) : 0);
    jam_group(i, 0);

    const uint16_t param = synth_strip_param(i);
    uint8_t min, max;
    lxr_engine_param_range(param, &min, &max);
    const unsigned leds = param && max > min ? 1 + (lxr_drums.getParameter(param) - min) * 10 / (max - min) : 0;
    jam_strip(i, leds, jam_colour(SYNTH_HUES[voice], 1));
  }
}

FLASHMEM static void synth_pad(uint8_t x, uint8_t y)
{
  if (y != 0 || x >= LXR_ENGINE_PAGES)
    return;
  synthdrums_page_select(x, synthdrums_page_sub());
  lxr_drums.noteOn(synthdrums_voice_track(x), 100);
}

FLASHMEM static void synth_strip(unsigned strip, int position)
{
  const uint16_t param = synth_strip_param(strip);
  if (position < 0 || !param)
    return;
  uint8_t min, max;
  lxr_engine_param_range(param, &min, &max);
  const uint8_t value = min + (position * (max - min) + 511) / 1023;
  if (value != lxr_drums.getParameter(param)) {
    lxr_drums.setParameter(param, value);
    synthdrums_page_refresh();
  }
}
#endif

// ---- LEDs ----

// ---- Browse: held, BROWSE + a button opens a sound's page; alone: the
// sound of the view's track; on that page the encoder is MDT's ----

static LCDML_FuncPtr_pu8 browse_page; // the page BROWSE opened
static uint8_t browse_return;         // the page shown before (the Pad view's BROWSE again: back)
static bool browse_used;              // BROWSE held: a button pressed with it

static bool browse_shown(void)
{
  return browse_page != nullptr && page_open(browse_page);
}

FLASHMEM static void browse_open(LCDML_FuncPtr_pu8 page)
{
  if (page == nullptr)
    return;
  if (!browse_shown())
    browse_return = LCDML.FUNC_getID();
  browse_page = page;
  if (page_open(page))
    return;
  if (page_open(UI_func_livesequencer)) // as its track buttons: it keeps the MIDI input
    UI_LiveSequencer::openScreen(page);
  else
    virtual_input_jump_func(page);
}

// a drum sample's page
FLASHMEM static void browse_sample(int n)
{
  if (n >= 0 && n < NUM_DRUMSET_CONFIG)
    selectSample(n); // redraws the page if shown
  browse_open(UI_func_drums);
}

// a classic track's instrument page, its instance selected; nullptr: none (external)
FLASHMEM static LCDML_FuncPtr_pu8 track_page(uint8_t track)
{
  const uint8_t i = seq.instrument[track];
  if (seq.track_type[track] == 0)
    return UI_func_drums;
  if (seq.track_type[track] == 4)
    return UI_func_slice_editor;
  if (i < 2 || i == 70 || i == 71) {
    selected_instance_id = map_to_dexed_instance(i);
    return UI_func_voice_select;
  }
  if (i == 2)
    return UI_func_epiano;
  if (i == 3 || i == 4) {
    microsynth_selected_instance = i - 3;
    return UI_func_microsynth;
  }
  if (i == 5)
    return UI_func_braids;
  if (i == MDT_INST_TRIO || i == MDT_INST_ANALOG)
    return UI_func_analog_synths;
#ifdef LXR_DRUMS
  if (i == MDT_INST_SYNTHDRUMS)
    return UI_func_synth_drums;
#endif
#ifdef SYNTH_PLUGINS
  if (i >= MDT_INST_PLUGIN && i < MDT_INST_PLUGIN + NUM_PLUGIN_SLOTS)
    return UI_func_plugins;
#endif
#ifdef GRANULAR
  if (i == 72)
    return UI_func_granular;
#endif
  if (i >= 6 && i < 6 + NUM_MULTISAMPLES) {
    seq.active_multisample = i - 6;
    return UI_func_MultiSamplePlay;
  }
  return nullptr;
}

// a live sequencer track's instrument page, as its track button opens it
FLASHMEM static void browse_live_track(uint8_t track)
{
  LiveSequencer::Track& t = live().tracks[track];
  if (t.screen == nullptr)
    return;
  if (t.screenSetupFn != nullptr)
    t.screenSetupFn(0);
  browse_open(t.screen);
}

// the track's sound: the live sequencer's or the classic one's
FLASHMEM static void browse_track(uint8_t track)
{
  if (live_context())
    browse_live_track(track);
  else
    browse_open(track_page(track));
}

// BROWSE alone: the sound of the view's track, BROWSE again: back
FLASHMEM static void browse_view(uint8_t shown)
{
  if (browse_shown()) { // back: the view's page, the Pad view's the one before
    browse_page = nullptr;
    if (view == VIEW_PAD && pinned == NONE)
      virtual_input_jump_id(browse_return);
    else
      open_page(pinned != NONE ? VIEW_MUTE : view);
    return;
  }
#ifdef LXR_DRUMS
  if (shown == VIEW_SYNTH) {
    browse_open(UI_func_synth_kits);
    return;
  }
#endif
  if (live_context())
    browse_live_track(live().activeTrack);
  else if (shown == VIEW_STEP && drum_pattern(seq.active_pattern))
    browse_sample(activeSample);
  else
    browse_track(selected_track);
}

// BROWSE + a pad: the sample or track under it
FLASHMEM static void browse_pad(uint8_t shown, uint8_t x, uint8_t y)
{
  uint8_t track, layer;
  switch (shown) {
  case VIEW_STEP:
    if (step_apc || !drum_pattern(seq.active_pattern))
      browse_track(selected_track);
    else if (y >= 4) // a sample
      browse_sample(sample_first + (y - 4) * 8 + x);
    else { // a step: its sample, else the active one
      const int n = step_sample(seq.active_pattern, (y % 2) * 8 + x);
      browse_sample(n >= 0 ? n : activeSample);
    }
    break;
  case VIEW_PAD:
    if (keyboard_layout())
      browse_track(live_context() ? live().activeTrack : selected_track);
    else if (x >= 4 && y >= 4)
      browse_sample(drum_first + (7 - y) * 4 + (x - 4));
    break;
  case VIEW_LIVE:
  case VIEW_LIVE_SONG:
    if (live_pad(x, y, &track, &layer))
      browse_live_track(track);
    break;
  case VIEW_ARRANGE:
  case VIEW_SCENE:
  case VIEW_MUTE: // a column: the track
    selected_track = x;
    browse_track(x);
    break;
  default: break;
  }
}

// a button pressed while BROWSE is held; true: taken
FLASHMEM static bool browse_button(uint8_t shown, unsigned button)
{
  browse_used = true;
  if (button >= JAM_PAD1 && button < JAM_PAD1 + 64)
    browse_pad(shown, (button - JAM_PAD1) % 8, (button - JAM_PAD1) / 8);
  else if (button >= JAM_GROUP_A && button < JAM_GROUP_A + 8) { // a track: its sound
    const uint8_t n = button - JAM_GROUP_A;
    if (live_context()) {
      live_select_track(n);
      browse_live_track(live().activeTrack);
    } else {
      if (shown == VIEW_STEP || shown == VIEW_PAD)
        select_track(n);
      else
        selected_track = n;
      browse_track(n);
    }
  } else if (button == JAM_SONG) // performances: load, Shift: save
    browse_open(jam_held(JAM_SHIFT) ? UI_func_save_performance : UI_func_load_performance);
  else
    return false;
  return true;
}

// ---- STEP held: + a pattern in the song views opens it ----

// a classic chain on a track: the Step view on its first pattern, the scene
// buttons its patterns (an empty chain: the track's pattern shown)
FLASHMEM static void step_open_chain(uint8_t track, uint8_t chain)
{
  select_track(track);
  if (chain < NUM_CHAINS && !seq_chain_empty(chain)) {
    edit_chain = chain;
    pattern_follow = false;
    show_pattern(seq.chain[chain][0]);
  }
  go_view(VIEW_STEP);
}

// a live sequencer track's layer: its pattern editor (drums or melodic) on
// that layer, as the page's editor button opens it
FLASHMEM static void step_open_layer(uint8_t track, uint8_t layer)
{
  liveSeq.setActiveTrack(track);
  live_changed();
  LCDML_FuncPtr_pu8 page = live().trackSettings[track].instrument == LiveSequencer::INSTR_DRUM ? UI_func_drum_pattern_editor : UI_func_melodic_pattern_editor;
  if (page_open(UI_func_livesequencer))
    UI_LiveSequencer::openScreen(page, layer);
  else
    virtual_input_jump_func(page); // on layer 1
}

// a button pressed while STEP is held; true: taken
FLASHMEM static bool step_button(uint8_t shown, unsigned button)
{
  step_used = true;
  if (button >= JAM_GROUP_A && button < JAM_GROUP_A + 8) { // a track: its pattern
    const uint8_t n = button - JAM_GROUP_A;
    if (live_context()) {
      const uint8_t track = jam_held(JAM_SHIFT) && n < 4 ? 8 + n : n;
      if (track < LiveSequencer::LIVESEQUENCER_NUM_TRACKS)
        step_open_layer(track, 0);
    } else {
      select_track(n);
      go_view(VIEW_STEP);
    }
    return true;
  }
  if (button < JAM_PAD1 || button >= JAM_PAD1 + 64)
    return false;
  const uint8_t x = (button - JAM_PAD1) % 8, y = (button - JAM_PAD1) / 8;
  uint8_t track, layer;
  switch (shown) {
  case VIEW_SCENE: step_open_chain(x, chain_first + y); return true;
  case VIEW_ARRANGE: step_open_chain(x, seq.song[x][arr_first + y]); return true;
  case VIEW_MUTE: step_open_chain(x, NUM_CHAINS); return true; // the track's pattern
  case VIEW_LIVE:
  case VIEW_LIVE_SONG:
    if (live_pad(x, y, &track, &layer))
      step_open_layer(track, layer);
    return true;
  default: return false;
  }
}

// STEP alone (on the release): the Step view; Shift: MDT's APC pattern editor
FLASHMEM static void step_alone(void)
{
#if defined APC
  if (step_shifted)
    step_apc = !step_apc;
#endif
  go_view(VIEW_STEP);
}

FLASHMEM static void update_lights(uint8_t shown)
{
  jam_light(JAM_LED_PLAY, seq.running ? JAM_ON : JAM_DIM);
  jam_light(JAM_LED_REC, (live_context() ? live().isRecording : jam_record) ? JAM_ON : JAM_DIM);
  jam_light(JAM_LED_GRID, jam_held(JAM_GRID) ? JAM_ON : shown == VIEW_LIVE ? JAM_DIM : 0);
  jam_light(JAM_LED_PAD_MODE, shown == VIEW_PAD ? JAM_ON : JAM_DIM);
  jam_light(JAM_LED_SONG, shown == VIEW_ARRANGE || shown == VIEW_SCENE || shown == VIEW_LIVE_SONG ? JAM_ON : JAM_DIM);
  jam_light(JAM_LED_STEP, shown == VIEW_STEP || shown == VIEW_LIVE || jam_held(JAM_STEP) ? JAM_ON : JAM_DIM);
  jam_light(JAM_LED_MUTE, shown == VIEW_MUTE && !solo_mode() ? JAM_ON : JAM_DIM);
  jam_light(JAM_LED_SOLO, solo_mode() || seq.solo_track < NUM_SEQ_TRACKS ? JAM_ON : JAM_DIM);

  // usable: dim, held: on
  const bool step = shown == VIEW_STEP, arrange = shown == VIEW_ARRANGE, scene = shown == VIEW_SCENE;
  const bool native_step = step && !step_apc;
  const struct { unsigned button, led; bool usable; } BUTTONS[] = {
    { JAM_PAGE_LEFT, JAM_LED_PAGE_LEFT, step },
    { JAM_PAGE_RIGHT, JAM_LED_PAGE_RIGHT, step || jam_held(JAM_SHIFT) },
    { JAM_UP, JAM_LED_UP, arrange || scene || native_step || shown == VIEW_PAD },
    { JAM_DOWN, JAM_LED_DOWN, arrange || scene || native_step || shown == VIEW_PAD },
    { JAM_LEFT, JAM_LED_LEFT, scene || native_step || shown == VIEW_LIVE_SONG },
    { JAM_RIGHT, JAM_LED_RIGHT, scene || native_step || shown == VIEW_LIVE_SONG },
    { JAM_SELECT, JAM_LED_SELECT, arrange || scene || native_step },
    { JAM_CLEAR, JAM_LED_CLEAR, arrange || scene || native_step || live_view(shown) },
    { JAM_DUPLICATE, JAM_LED_DUPLICATE, scene || native_step || live_view(shown) },
    { JAM_TEMPO, JAM_LED_TEMPO, true },
    { JAM_BROWSE, JAM_LED_BROWSE, true },
    { JAM_SHIFT, JAM_LED_SHIFT, false },
  };
  for (const auto& b : BUTTONS)
    jam_light(b.led, jam_held(b.button) ? JAM_ON : b.usable ? JAM_DIM : 0);
  if (native_step && accent) // Shift + SELECT
    jam_light(JAM_LED_SELECT, JAM_ON);
  if (browse_shown()) // the page BROWSE opened
    jam_light(JAM_LED_BROWSE, JAM_ON);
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
  memset(pad_note, 0xFF, sizeof pad_note);
  drum_first = 0; // the first sample played by a note (the pitched ones are not)
  while (drum_first < NUM_DRUMSET_CONFIG - 1 && drum_config[drum_first].midinote > 127)
    drum_first++;
  dup_source = -1;
}

void jam_control_loop(void)
{
  follow_page();
  const uint8_t shown = shown_view();

#if defined APC
  const bool apc = shown == VIEW_STEP && step_apc; // MDT's APC pattern editor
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
  case VIEW_STEP: if (!apc) step_draw(); break;
  case VIEW_PAD: pad_draw(); break;
  case VIEW_LIVE: live_draw(); break;
  case VIEW_LIVE_SONG: live_song_draw(); break;
#ifdef LXR_DRUMS
  case VIEW_SYNTH: synth_draw(); break;
#endif
  default: break;
  }
  if (!apc && shown != VIEW_STEP && shown != VIEW_SYNTH)
    for (uint8_t i = 0; i < 8; i++)
      jam_strip(i, 0, 0);
  update_lights(shown);
}

// true: taken; false: for the APC (pads, scenes, groups, Shift in the Step view)
FLASHMEM bool jam_control_button(unsigned button, bool on)
{
  const uint8_t shown = shown_view();
  const bool shift = jam_held(JAM_SHIFT);
  const bool apc = shown == VIEW_STEP && step_apc;

  if (on && button != JAM_BROWSE && jam_held(JAM_BROWSE) && browse_button(shown, button))
    return true;
  if (on && button != JAM_STEP && jam_held(JAM_STEP) && !apc && step_button(shown, button))
    return true;

  if (button >= JAM_PAD1 && button < JAM_PAD1 + 64) {
    const uint8_t x = (button - JAM_PAD1) % 8, y = (button - JAM_PAD1) / 8;
    if (!on && pad_release(button - JAM_PAD1))
      return true;
    switch (shown) {
    case VIEW_PAD: if (on) pad_press(x, y); return true;
    case VIEW_LIVE: if (on) live_layer_pad(x, y); return true;
    case VIEW_LIVE_SONG: if (on) live_song_pad(x, y); return true;
    case VIEW_ARRANGE: arrange_pad(x, y, on); return true;
    case VIEW_SCENE: if (on) scene_pad(x, y); return true;
    case VIEW_MUTE: if (on) mute_toggle(x); return true;
#ifdef LXR_DRUMS
    case VIEW_SYNTH: if (on) synth_pad(x, y); return true;
#endif
    case VIEW_STEP:
      if (apc)
        return false;
      if (on) {
        if (drum_pattern(seq.active_pattern))
          drum_pad(x, y);
        else
          roll_pad(x, y);
      }
      return true;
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
    if (apc)
      return false; // the APC's track buttons
    if (on && (live_view(shown) || (shown == VIEW_PAD && live_context()))) {
      live_select_track(n);
      return true;
    }
    if (on) {
      if (shift && n == 0) {
        if (shown == VIEW_STEP)
          pattern_follow = !pattern_follow;
        else
          arr_follow = !arr_follow;
      } else if (shift && n == 4 && shown == VIEW_STEP) { // Shift + E: generate (instrument patterns)
        seq_undo_save_pattern(seq.active_pattern);
        if (mdtracker_generate_next())
          ui_seq_data_changed(SEQ_CHANGED_PATTERN);
      } else if (shown == VIEW_STEP || shown == VIEW_PAD)
        select_track(n);
      else
        selected_track = n;
    }
    return true;
  }

  if (button >= JAM_SCENE1 && button < JAM_SCENE1 + 8) {
    const uint8_t n = button - JAM_SCENE1;
    if (apc)
      return false; // the APC's right buttons
    if (shown == VIEW_LIVE) {
      if (on && jam_held(JAM_GRID))
        live_quantize(n);
    } else if (shown == VIEW_LIVE_SONG)
      live_song_scene(n, on);
#ifdef LXR_DRUMS
    else if (shown == VIEW_SYNTH) {
      if (on)
        synthdrums_page_select(synthdrums_page_voice(), n);
    }
#endif
    else if (shown == VIEW_STEP) {
      if (on)
        step_scene(n);
    } else if (on && shift) {
      if (n < 2)
        undo_redo(n == 1);
    } else if (shown == VIEW_SCENE)
      scene_scene(n, on);
    else if (on && shown == VIEW_ARRANGE)
      song_arranger_request_part(n);
    return true;
  }
  if (button == JAM_SHIFT)
    return !apc; // the APC's Shift

  if (!on) {
    if (button == JAM_DUPLICATE)
      dup_source = -1;
    else if (button == JAM_BROWSE && !browse_used)
      browse_view(shown);
    else if (button == JAM_STEP && !step_used)
      step_alone();
    return true;
  }

  switch (button) {
  case JAM_SONG:
    if (jam_held(JAM_MUTE) || jam_held(JAM_SOLO)) { // pin (or unpin) the mode held: the mute matrix page
      const unsigned held = jam_held(JAM_SOLO) ? JAM_SOLO : JAM_MUTE;
      pinned = pinned == held ? NONE : held;
      open_page(pinned != NONE ? VIEW_MUTE : view);
    } else if (shift) // the live sequencer's song mode
      go_view(VIEW_LIVE_SONG);
    else { // the live sequencer's loops, then the song (scenes, arrange); first the loops
      // if the screen does not show the view's page (e.g. just attached)
      const bool song_page = page_open(UI_func_song), live_page = page_open(UI_func_livesequencer);
      if (view == VIEW_LIVE && live_page)
        go_view(VIEW_SCENE);
      else if (view == VIEW_SCENE && song_page)
        go_view(VIEW_ARRANGE);
      else
        go_view(VIEW_LIVE);
    }
    break;
  case JAM_STEP: // a modifier, alone: on the release
    step_used = false;
    step_shifted = shift;
    if (jam_held(JAM_CLEAR) && shown == VIEW_STEP && !apc) { // CLEAR + STEP: the pattern
      step_used = true;
      seq_undo_save_pattern(seq.active_pattern);
      seq_pattern_clear(seq.active_pattern);
      ui_seq_data_changed(SEQ_CHANGED_PATTERN);
    }
    break;
  case JAM_CLEAR:
    if (shift && shown == VIEW_STEP && !apc) { // Shift + CLEAR: the FX columns
      seq_undo_save_pattern(seq.active_pattern);
      seq_pattern_clear_columns(seq.active_pattern, 0);
      ui_seq_data_changed(SEQ_CHANGED_PATTERN);
    }
    break;
  case JAM_DUPLICATE:
    if (shift && shown == VIEW_STEP && !apc) { // Shift + DUPLICATE: copied to the next empty pattern
      const int to = seq_pattern_next_empty(seq.active_pattern);
      if (to >= 0) {
        seq_pattern_copy(seq.active_pattern, to);
        pattern_follow = false;
        show_pattern(to);
      }
    }
    break;
  case JAM_SELECT:
    if (shift && shown == VIEW_STEP) // Shift + SELECT: accent
      accent = !accent;
    break;
  case JAM_MUTE:
  case JAM_SOLO:
    if (pinned == button) { // unpinned: back to the view's page
      pinned = NONE;
      open_page(view);
    }
    break;

  case JAM_PLAY:
    if (live_context() && !seq.running) { // as the live sequencer's start: with REC a count-in
      live().seq_started_from_pattern_mode = !live().isSongMode;
      if (live().isRecording)
        liveSeq.startCountIn();
      else
        liveSeq.start();
      live_changed();
    } else if (shift)
      restart();
    else if (!seq.running)
      handleStart();
    else
      handleStop();
    break;
  case JAM_REC:
    if (live_context()) { // the live sequencer's REC; Shift + REC: start with a count-in
      live().isRecording = shift || !live().isRecording;
      if (shift && !seq.running) {
        live().seq_started_from_pattern_mode = !live().isSongMode;
        liveSeq.startCountIn();
      }
      live_changed();
      break;
    }
    jam_record = !jam_record;
    if (jam_record)
      seq_undo_save_pattern(seq.active_pattern);
    break;
  case JAM_PAD_MODE:
    if (shift) // Shift + PAD MODE: the keyboard (on drum tracks too), or back
      force_keyboard = !force_keyboard;
    set_view(VIEW_PAD);
    break;
  case JAM_TEMPO:
    if (shift)
      tap_tempo();
    break; // held: the encoder sets the tempo

  case JAM_PAGE_LEFT:
  case JAM_PAGE_RIGHT:
    if (shift && live_context()) {
      if (button == JAM_PAGE_RIGHT) // the grid song's loop
        live().gridLoopEnabled = !live().gridLoopEnabled;
      else // Shift + <: a metronome track
        liveSeq.AddMetronome();
      live_changed();
    } else if (shift) {
      if (button == JAM_PAGE_RIGHT)
        toggle_loop();
    } else if (apc)
      jam_apc_pattern(button == JAM_PAGE_LEFT ? -1 : 1);
    else if (shown == VIEW_STEP)
      step_page(button == JAM_PAGE_LEFT ? -1 : 1);
    break;

  case JAM_UP:
  case JAM_DOWN:
    if (shown == VIEW_ARRANGE)
      arrange_scroll(button == JAM_UP ? -8 : 8);
    else if (shown == VIEW_SCENE)
      chain_first = constrain((int)chain_first + (button == JAM_UP ? -8 : 8), 0, NUM_CHAINS - 8);
    else if (shown == VIEW_PAD) {
      const int direction = button == JAM_UP ? 1 : -1;
      if (keyboard_layout()) // an octave, Shift: a note
        key_low = constrain((int)key_low + direction * (shift ? 1 : 12), 0, 120);
      else // 16 samples, Shift: 4
        drum_first = constrain((int)drum_first + direction * (shift ? 4 : 16), 0, NUM_DRUMSET_CONFIG - 1);
    } else if (shown == VIEW_STEP && !apc) {
      if (drum_pattern(seq.active_pattern)) // the samples by a row
        sample_first = constrain((int)sample_first + (button == JAM_UP ? -8 : 8), 0, (NUM_DRUMSET_CONFIG - 1) / 8 * 8);
      else // the notes by 8, Shift: by 1
        roll_low = constrain((int)roll_low + (button == JAM_UP ? 1 : -1) * (shift ? 1 : 8), 0, 120);
    }
    break;
  case JAM_LEFT:
  case JAM_RIGHT:
    if (shown == VIEW_SCENE) { // the song steps before / after
      arr_follow = false;
      scene_first = constrain((int)scene_first + (button == JAM_LEFT ? -8 : 8), 0, SONG_LENGTH - 8);
    } else if (shown == VIEW_STEP && !apc) // piano roll: steps 1..8 / 9..16
      roll_first = button == JAM_LEFT ? 0 : 8;
    else if (shown == VIEW_LIVE_SONG) {
      arr_follow = false;
      grid_first = constrain((int)grid_first + (button == JAM_LEFT ? -8 : 8), 0, LiveSequencer::LiveSeqData::GRIDSONGLEN - 8);
    }
    break;

  case JAM_BROWSE: // a modifier, alone: on the release
    browse_used = false;
    break;
  case JAM_ENCODER_PUSH: // on the page BROWSE opened: MDT's encoder, Shift: the left one (back)
    if (browse_shown())
      virtual_input_push(shift ? ENC_L : ENC_R);
    break;
  default: break;
  }
  return true;
}

void jam_control_encoder(int steps)
{
  if (jam_held(JAM_TEMPO)) {
    seq.bpm = constrain(seq.bpm + steps, 50, 240);
    update_seq_speed();
  } else if (browse_shown()) // the page BROWSE opened: MDT's encoder, Shift: the left one
    virtual_input_turn(jam_held(JAM_SHIFT) ? ENC_L : ENC_R, steps); else if (shown_view() == VIEW_ARRANGE && !arrange_encoder(steps))
    arrange_scroll(steps);
  else if (shown_view() == VIEW_SCENE) { // the focused song step
    arr_follow = false;
    scene_focus_step(scene_focus + steps);
  }
}

void jam_control_strip(unsigned strip, int position)
{
  if (shown_view() == VIEW_STEP && !step_apc)
    step_strip(strip, position);
#ifdef LXR_DRUMS
  else if (shown_view() == VIEW_SYNTH)
    synth_strip(strip, position);
#endif
}

FLASHMEM void jam_control_state(char* reply, size_t size)
{
  char mutes[NUM_SEQ_TRACKS + 1];
  for (uint8_t i = 0; i < NUM_SEQ_TRACKS; i++)
    mutes[i] = seq.track_mute[i] ? '1' : '0';
  mutes[NUM_SEQ_TRACKS] = '\0';
  unsigned notes = 0; // in the pattern shown
  for (uint8_t i = 0; i < 16; i++)
    notes += seq.note_data[seq.active_pattern][i] != 0;
#if defined APC
  const int mode = APC_MODE;
#else
  const int mode = -1;
#endif
  const LiveSequencer::LiveSeqData& d = live();
  char layers[LiveSequencer::LIVESEQUENCER_NUM_LAYERS + 1]; // the active track's: 0 none, m muted, p playing
  for (uint8_t l = 0; l < LiveSequencer::LIVESEQUENCER_NUM_LAYERS; l++)
    layers[l] = l >= d.trackSettings[d.activeTrack].layerCount ? '0' : d.tracks[d.activeTrack].layerMutes & (1 << l) ? 'm' : 'p';
  layers[LiveSequencer::LIVESEQUENCER_NUM_LAYERS] = '\0';
  const int length = snprintf(reply, size,
           "view=%s pinned=%s mode=%d pattern=%u bpm=%u running=%u recording=%u play_mode=%u "
           "song_step=%d loop_start=%u loop_end=%u first=%u follow=%u track=%u mutes=%s solo=%u "
           "focus=%u scenes=%u chains=%u requested=%u apc=%u sample=%u samples=%u roll_low=%u roll_first=%u "
           "pattern_follow=%u accent=%u keyboard=%u key_low=%u drum_first=%u notes=%u",
           VIEW_NAME[shown_view()], pinned == JAM_MUTE ? "mute" : pinned == JAM_SOLO ? "solo" : "none",
           mode, seq.active_pattern, seq.bpm, seq.running, jam_record, seq.play_mode,
           seq.current_song_step, seq.loop_start, seq.loop_end, arr_first, arr_follow,
           selected_track, mutes, seq.solo_track,
           scene_focus, scene_first, chain_first, seq.requested_song_step, step_apc, activeSample,
           sample_first, roll_low, roll_first, pattern_follow, accent, keyboard_layout(), key_low, drum_first, notes);
  if (length > 0 && (size_t)length < size)
    snprintf(reply + length, size - length,
             " live=%u live_track=%u live_layers=%s live_rec=%u quantize=%u grid_focus=%u grid_first=%u "
             "grid_start=%u grid_end=%u grid_loop=%u grid_cell=%u browse=%u edit_chain=%d",
             live_context(), d.activeTrack, layers, d.isRecording, d.trackSettings[d.activeTrack].quantizeDenom,
             grid_focus, grid_first, d.gridPlaybackStartStep, d.gridPlaybackEndStep, d.gridLoopEnabled,
             d.gridSongSteps ? d.gridStep(grid_focus, d.activeTrack, 0) : 0, browse_shown(), edit_chain);
}

#endif
