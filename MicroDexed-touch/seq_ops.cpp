/*
   MicroDexed-touch

   Operations on the sequencer's data, see seq_ops.h.

   This program is free software; you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation; either version 3 of the License, or
   (at your option) any later version.
*/

#include <Arduino.h>
#include <string.h>
#include "config.h"
#include "sequencer.h"
#include "drums.h"
#include "ui_mdtracker.h"
#include "seq_ops.h"

extern sequencer_t seq;
extern drum_config_t drum_config[NUM_DRUMSET_CONFIG];

static bool drum_pattern(uint8_t pattern)
{
  return seq.content_type[pattern] == 0 || seq.content_type[pattern] == 3;
}

// ---- patterns ----

FLASHMEM void seq_pattern_clear(uint8_t pattern)
{
  if (pattern >= NUM_SEQ_PATTERN)
    return;
  memset(seq.note_data[pattern], 0, sizeof(seq.note_data[pattern]));
  memset(seq.vel[pattern], 0, sizeof(seq.vel[pattern]));
  // FX columns: INS = 0xFF (none), CMD = MDT_FX_NONE, PAR = 0
  memset(seq.fx_inst[pattern], 0xFF, sizeof(seq.fx_inst[pattern]));
  memset(seq.fx_cmd[pattern], MDT_FX_NONE, sizeof(seq.fx_cmd[pattern]));
  memset(seq.fx_val[pattern], 0, sizeof(seq.fx_val[pattern]));
}

FLASHMEM void seq_pattern_clear_all(void)
{
  for (uint8_t i = 0; i < NUM_SEQ_PATTERN; i++) {
    seq_pattern_clear(i);
    seq.content_type[i] = 0;
  }
}

FLASHMEM void seq_pattern_copy(uint8_t src, uint8_t dst)
{
  if (src >= NUM_SEQ_PATTERN || dst >= NUM_SEQ_PATTERN || src == dst)
    return;
  memcpy(seq.note_data[dst], seq.note_data[src], sizeof(seq.note_data[0]));
  memcpy(seq.vel[dst], seq.vel[src], sizeof(seq.vel[0]));
  seq.content_type[dst] = seq.content_type[src];
  memcpy(seq.fx_inst[dst], seq.fx_inst[src], sizeof(seq.fx_inst[0]));
  memcpy(seq.fx_cmd[dst], seq.fx_cmd[src], sizeof(seq.fx_cmd[0]));
  memcpy(seq.fx_val[dst], seq.fx_val[src], sizeof(seq.fx_val[0]));
}

template <typename T>
static void swap_rows(T& rows, uint8_t a, uint8_t b)
{
  uint8_t tmp[sizeof(rows[0])];
  memcpy(tmp, rows[a], sizeof tmp);
  memcpy(rows[a], rows[b], sizeof tmp);
  memcpy(rows[b], tmp, sizeof tmp);
}

FLASHMEM void seq_pattern_swap(uint8_t a, uint8_t b)
{
  if (a >= NUM_SEQ_PATTERN || b >= NUM_SEQ_PATTERN || a == b)
    return;
  swap_rows(seq.note_data, a, b);
  swap_rows(seq.vel, a, b);
  swap_rows(seq.fx_inst, a, b);
  swap_rows(seq.fx_cmd, a, b);
  swap_rows(seq.fx_val, a, b);
  const uint8_t ct = seq.content_type[a];
  seq.content_type[a] = seq.content_type[b];
  seq.content_type[b] = ct;
}

FLASHMEM void seq_pattern_fill(uint8_t pattern, uint8_t note, uint8_t grid)
{
  if (pattern >= NUM_SEQ_PATTERN)
    return;
  const uint8_t step = (grid == 0) ? 4 : (grid == 1) ? 2 : 1;
  const bool drums = drum_pattern(pattern);
  for (uint8_t i = 0; i < 16; i += step) {
    if (drums && note < NUM_DRUMSET_CONFIG) {
      seq.note_data[pattern][i] = drum_config[note].midinote;
      seq.vel[pattern][i] = 120;
    } else if (!drums) {
      seq.note_data[pattern][i] = note;
      seq.vel[pattern][i] = 120;
    }
  }
}

FLASHMEM void seq_pattern_transpose(uint8_t pattern, int8_t semitones)
{
  if (pattern >= NUM_SEQ_PATTERN)
    return;
  const bool drums = drum_pattern(pattern);
  for (uint8_t i = 0; i < 16; i++) {
    const uint8_t note = seq.note_data[pattern][i];
    if (note == 0 || note == 130) // empty, latch
      continue;
    if (drums && seq.vel[pattern][i] < 210) // not a pitched sample
      continue;
    const int16_t n = (int16_t)note + semitones;
    if (n >= (drums ? 0 : 1) && n < 254)
      seq.note_data[pattern][i] = (uint8_t)n;
  }
}

FLASHMEM void seq_pattern_clear_columns(uint8_t pattern, uint8_t mode)
{
  if (pattern >= NUM_SEQ_PATTERN)
    return;
  for (uint8_t s = 0; s < 16; s++) {
    if (mode == 0) {
      seq.fx_inst[pattern][s] = 0xFF;
      seq.fx_cmd[pattern][s] = MDT_FX_NONE;
      seq.fx_val[pattern][s] = 0;
    } else {
      seq.note_data[pattern][s] = 0;
      seq.vel[pattern][s] = 0;
    }
  }
}

static bool in_scale(uint16_t mask, uint8_t root, uint8_t note)
{
  return (mask >> ((note % 12 + 12 - root) % 12)) & 1;
}

FLASHMEM void seq_pattern_quantize(uint8_t pattern, uint8_t root, uint16_t scale_mask)
{
  if (pattern >= NUM_SEQ_PATTERN || scale_mask == 0)
    return;
  for (uint8_t s = 0; s < 16; s++) {
    const uint8_t n = seq.note_data[pattern][s];
    if (n == 0 || n > 127)
      continue;
    for (uint8_t d = 0; d <= 6; d++) { // ties move down
      if (n > d && in_scale(scale_mask, root, n - d)) { seq.note_data[pattern][s] = n - d; break; }
      if (n + d <= 127 && in_scale(scale_mask, root, n + d)) { seq.note_data[pattern][s] = n + d; break; }
    }
  }
}

FLASHMEM bool seq_pattern_empty(uint8_t pattern)
{
  if (pattern >= NUM_SEQ_PATTERN)
    return false;
  for (uint8_t s = 0; s < 16; s++)
    if (seq.note_data[pattern][s] != 0 || seq.fx_cmd[pattern][s] != MDT_FX_NONE)
      return false;
  return true;
}

FLASHMEM int seq_pattern_next_empty(uint8_t after)
{
  for (uint8_t i = 1; i < NUM_SEQ_PATTERN; i++) {
    const uint8_t p = (after + i) % NUM_SEQ_PATTERN;
    if (seq_pattern_empty(p))
      return p;
  }
  return -1;
}

// ---- chains and song steps ----

FLASHMEM bool seq_chain_empty(uint8_t chain)
{
  return chain >= NUM_CHAINS || seq.chain[chain][0] >= NUM_SEQ_PATTERN;
}

FLASHMEM void seq_chain_clear(uint8_t chain)
{
  if (chain >= NUM_CHAINS)
    return;
  memset(seq.chain[chain], 99, sizeof(seq.chain[chain]));
  memset(seq.chain_transpose[chain], 99, sizeof(seq.chain_transpose[chain]));
}

FLASHMEM void seq_chain_copy(uint8_t src, uint8_t dst)
{
  if (src >= NUM_CHAINS || dst >= NUM_CHAINS || src == dst)
    return;
  memcpy(seq.chain[dst], seq.chain[src], sizeof(seq.chain[0]));
  memcpy(seq.chain_transpose[dst], seq.chain_transpose[src], sizeof(seq.chain_transpose[0]));
}

FLASHMEM int seq_chain_next_empty(uint8_t after)
{
  for (uint8_t i = 1; i < NUM_CHAINS; i++) {
    const uint8_t c = (after + i) % NUM_CHAINS;
    if (seq_chain_empty(c))
      return c;
  }
  return -1;
}

FLASHMEM void seq_song_clear_step(uint8_t step)
{
  if (step < SONG_LENGTH)
    for (uint8_t t = 0; t < NUM_SEQ_TRACKS; t++)
      seq.song[t][step] = 99;
}

FLASHMEM void seq_song_copy_step(uint8_t src, uint8_t dst)
{
  if (src < SONG_LENGTH && dst < SONG_LENGTH && src != dst)
    for (uint8_t t = 0; t < NUM_SEQ_TRACKS; t++)
      seq.song[t][dst] = seq.song[t][src];
}

FLASHMEM bool seq_request_song_step(uint8_t step)
{
  if (!seq.running || step >= SONG_LENGTH)
    return false;
  seq.requested_song_step = step;
  return true;
}

// ---- undo ----

enum { UNDO_NONE, UNDO_PATTERN, UNDO_CHAIN, UNDO_SONG };

static struct
{
  uint8_t kind;
  uint8_t index; // pattern, chain
  bool undone;   // seq_redo() can redo
  union {
    struct {
      uint8_t notes[16], vel[16], fx_inst[16], fx_cmd[16], fx_val[16], content_type;
    } pattern;
    struct {
      uint8_t patterns[16], transposes[16];
    } chain;
    uint8_t song[NUM_SEQ_TRACKS][SONG_LENGTH];
  };
} undo;

// exchange the buffer and the data: undo and redo alike
static void undo_swap(void)
{
  uint8_t tmp[sizeof(undo.song)];
  switch (undo.kind) {
  case UNDO_PATTERN: {
    const uint8_t p = undo.index;
#define SWAP(data, saved) memcpy(tmp, data, 16); memcpy(data, saved, 16); memcpy(saved, tmp, 16)
    SWAP(seq.note_data[p], undo.pattern.notes);
    SWAP(seq.vel[p], undo.pattern.vel);
    SWAP(seq.fx_inst[p], undo.pattern.fx_inst);
    SWAP(seq.fx_cmd[p], undo.pattern.fx_cmd);
    SWAP(seq.fx_val[p], undo.pattern.fx_val);
    const uint8_t ct = seq.content_type[p];
    seq.content_type[p] = undo.pattern.content_type;
    undo.pattern.content_type = ct;
    break;
  }
  case UNDO_CHAIN:
    SWAP(seq.chain[undo.index], undo.chain.patterns);
    SWAP(seq.chain_transpose[undo.index], undo.chain.transposes);
#undef SWAP
    break;
  case UNDO_SONG:
    memcpy(tmp, seq.song, sizeof tmp);
    memcpy(seq.song, undo.song, sizeof tmp);
    memcpy(undo.song, tmp, sizeof tmp);
    break;
  default:
    break;
  }
}

FLASHMEM void seq_undo_save_pattern(uint8_t pattern)
{
  if (pattern >= NUM_SEQ_PATTERN)
    return;
  undo.kind = UNDO_PATTERN;
  undo.index = pattern;
  undo.undone = false;
  memcpy(undo.pattern.notes, seq.note_data[pattern], 16);
  memcpy(undo.pattern.vel, seq.vel[pattern], 16);
  memcpy(undo.pattern.fx_inst, seq.fx_inst[pattern], 16);
  memcpy(undo.pattern.fx_cmd, seq.fx_cmd[pattern], 16);
  memcpy(undo.pattern.fx_val, seq.fx_val[pattern], 16);
  undo.pattern.content_type = seq.content_type[pattern];
}

FLASHMEM void seq_undo_save_chain(uint8_t chain)
{
  if (chain >= NUM_CHAINS)
    return;
  undo.kind = UNDO_CHAIN;
  undo.index = chain;
  undo.undone = false;
  memcpy(undo.chain.patterns, seq.chain[chain], 16);
  memcpy(undo.chain.transposes, seq.chain_transpose[chain], 16);
}

FLASHMEM void seq_undo_save_song(void)
{
  undo.kind = UNDO_SONG;
  undo.undone = false;
  memcpy(undo.song, seq.song, sizeof(undo.song));
}

FLASHMEM bool seq_undo(void)
{
  if (undo.kind == UNDO_NONE || undo.undone)
    return false;
  undo_swap();
  undo.undone = true;
  return true;
}

FLASHMEM bool seq_redo(void)
{
  if (!undo.undone)
    return false;
  undo_swap();
  undo.undone = false;
  return true;
}
