/*
   MicroDexed-touch

   A Native Instruments Maschine Jam (17cc:1500) as MDT's AKAI APC mini mk2:
   MDT's APC support (apc.cpp) runs unchanged. Build flag MASCHINE_JAM
   (needs APC=2); the Jam then takes the APC's place.
    - pads           -> APC grid notes 0..63 (note 0 = bottom left), ch 1
    - scene 1..8     -> APC right buttons 112..119 (top to bottom)
    - group A..H     -> APC track buttons 100..107 (below the grid)
    - Shift          -> 122
    - strips 1..8    -> faders, CC 48..55; the bars show what the faders edit
      (step velocities, sample volume, pan, ...), one colour per kind
    - LEDs: apc(note, colour, channel) -> Jam palette (port/tools/apc2jam.py),
      channel = brightness, pulse or blink
   The Jam's own controls (not on the APC):
    - Play: sequencer start / stop, Rec: recording on / off
    - < > (bottom row): pattern down / up (the pattern editor mode)
    - Step, Song, Mute: the APC's pattern editor, song, mute matrix mode
    - main encoder: MDT's right encoder (push: enter, Shift + push: long
      push); Tempo held + encoder: tempo
    - D-pad: up / down = left encoder, left = back, right = enter (as a My
      Kontrol keyboard's 4D encoder); Browse: voice select
    - level meters: the master output

   The Jam has no MIDI interface, only HID. The platform's USB host driver
   claims its HID interface and connects it here: input reports to
   maschine_jam_report(), output reports through the send function.
   Report layout and LED order from ni-usb/cabl (C) 2015 Vincenzo Pacella,
   MIT license; checked on the device.

   This program is free software; you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation; either version 3 of the License, or
   (at your option) any later version.
*/

#ifndef MASCHINE_JAM_H
#define MASCHINE_JAM_H

#include <stdint.h>
#include <stddef.h>

#ifdef MASCHINE_JAM

#define MIDI_BY_APC "APC" // the Jam's controls as APC messages (handle_generic())

// ---- for the platform's USB host driver (loop context) ----

// an output report (report[0] = report ID 0x80..0x82, up to 89 bytes);
// false if not sent (it is sent again with the next change)
typedef bool maschine_jam_send_t(const uint8_t* report, unsigned length);

// a Jam was attached (send) or detached (nullptr)
void maschine_jam_attach(maschine_jam_send_t* send);
// an input report (report[0] = report ID 1 or 2)
void maschine_jam_report(const uint8_t* report, unsigned length);

// ---- MDT ----

void maschine_jam_loop(void);  // from check_midi_devices(): LEDs, blinking, strips
bool maschine_jam_attached(void);
// from apc(): an APC LED (note, colour, Arduino MIDI channel)
void maschine_jam_led(uint8_t note, uint8_t colour, uint8_t channel);

// test aid, e.g. for a control port: "" status, "state" (APC mode, pattern,
// tempo, transport, song step, loop), "test" (palette on the pads), "clear", "pad <0..63> <colour>"
void maschine_jam_command(const char* args, char* reply, size_t size);

#endif

#endif
