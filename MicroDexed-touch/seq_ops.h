/*
   MicroDexed-touch

   Operations on the sequencer's data for the editors and controllers (the
   pattern editor, the Maschine Jam, ...): patterns, chains, song steps, a
   jump to a song step while playing, one level of undo. Data only: the
   caller redraws (ui_seq_data_changed()).

   This program is free software; you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation; either version 3 of the License, or
   (at your option) any later version.
*/

#ifndef SEQ_OPS_H
#define SEQ_OPS_H

#include <stdint.h>

// ---- patterns: notes, velocities, FX columns (INS, CMD, PAR), content type ----

void seq_pattern_clear(uint8_t pattern); // the content type stays
void seq_pattern_clear_all(void);        // all patterns, their content types too
void seq_pattern_copy(uint8_t src, uint8_t dst);
void seq_pattern_swap(uint8_t a, uint8_t b);
// the note (drum patterns: the drum sample number) every 4, 2 or 1 steps
// (grid 0, 1, 2), velocity 120; the other steps stay
void seq_pattern_fill(uint8_t pattern, uint8_t note, uint8_t grid);
// pitched notes; on drum patterns only the pitched samples
void seq_pattern_transpose(uint8_t pattern, int8_t semitones);
void seq_pattern_clear_columns(uint8_t pattern, uint8_t mode); // 0: FX only, 1: notes and velocities only
// every note to the nearest note of the scale (bit n: root + n semitones)
void seq_pattern_quantize(uint8_t pattern, uint8_t root, uint16_t scale_mask);
bool seq_pattern_empty(uint8_t pattern); // no notes, no FX
int seq_pattern_next_empty(uint8_t after); // -1: none

// ---- chains (patterns and transposes) and song steps ----

bool seq_chain_empty(uint8_t chain);
void seq_chain_clear(uint8_t chain);
void seq_chain_copy(uint8_t src, uint8_t dst);
int seq_chain_next_empty(uint8_t after); // -1: none
void seq_song_clear_step(uint8_t step);  // all tracks
void seq_song_copy_step(uint8_t src, uint8_t dst);

// while playing: go to the song step when the playing one ends (a loop
// that does not hold it is turned off); false if stopped
bool seq_request_song_step(uint8_t step);

// ---- the pages showing the data (UI.cpp) ----

enum { SEQ_CHANGED_SONG = 1, SEQ_CHANGED_LOOP = 2, SEQ_CHANGED_PATTERN = 4, SEQ_CHANGED_MUTES = 8 };
void ui_seq_data_changed(uint8_t what); // redraws the open page if it shows it
void ui_seq_step_changed(uint8_t step);  // a step of the shown pattern

// ---- one level of undo: save before an edit, undo / redo it ----

void seq_undo_save_pattern(uint8_t pattern);
void seq_undo_save_chain(uint8_t chain);
void seq_undo_save_song(void);
bool seq_undo(void); // false: nothing to undo
bool seq_redo(void); // false: nothing undone

#endif
