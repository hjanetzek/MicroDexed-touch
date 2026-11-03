/*
   MicroDexed-touch: synthesized drums (LXR_DRUMS, the LXR V2 drum voices,
   third-party/Synth_LXR): test aid of the ports' control command "drums".
*/
#ifndef SYNTHDRUMS_H_
#define SYNTHDRUMS_H_

#include <Arduino.h>

// "" (the triggers per track), "get PARAM", "set PARAM VALUE",
// "cc CC VALUE", "engine SLOT [ENGINE]", "voice TRACK WHAT VALUE",
// "name [NAME]", "save PERF", "load PERF", "saveslot N",
// "loadslot N", "slotname N", "savesnd PATH", "loadsnd PATH"
void synthdrums_command(const char* args, char* reply, size_t size);

// the Synth Drums page (ui_synthdrums_impl.h), for controllers: the voice
// page shown (0..5, 6 the open hi-hat) and the sub page selected (0..7; the
// screen shows its half), and the track a voice page plays
uint8_t synthdrums_page_voice(void);
uint8_t synthdrums_page_sub(void);
uint8_t synthdrums_voice_track(uint8_t voice);
void synthdrums_page_select(uint8_t voice, uint8_t sub);  // redraws the page if open
void synthdrums_page_refresh(void);                       // values changed elsewhere
bool synthdrums_page_open(void);

// the track (voice) instrument MDT_INST_SYNTHDRUMS plays chromatically
// (LXR_SYNTH_MIDI_CHANNEL); saved with the kit in the performance
extern uint8_t synthdrums_note_track;

// the reverb and delay 1/2 sends of all voices (0..100), saved with the kit
// in the performance; synthdrums_update_sends() sets the mixers
extern uint8_t synthdrums_reverb_send;
extern uint8_t synthdrums_delay_send[2];
void synthdrums_update_sends(void);

// the mixer: the LO and HI mixes' volumes (0..100, MASTER_MIX_CH_LXR, _LXR2),
// which voices play in which (LXR_SPLIT_*) and the FX bus' mix (0 LO, 1 HI);
// saved with the kit in the performance
extern uint8_t synthdrums_volume[2];
extern uint8_t synthdrums_split;
extern uint8_t synthdrums_fx_mix;
void synthdrums_update_volume(void);
void synthdrums_update_split(void);

// a voice's pan, amp attack or decay (the hi-hats: closed / open decay), for the
// APC's per-sample faders; value 0..127. false: no such parameter
enum { SYNTHDRUMS_PAN, SYNTHDRUMS_ATTACK, SYNTHDRUMS_DECAY };
bool synthdrums_edit_voice(uint8_t track, uint8_t what, uint8_t value);

#endif
