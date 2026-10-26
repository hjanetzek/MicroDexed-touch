// Hooks for the Maschine Jam adapter of the Circle port (MDT_CIRCLE):
// port/app/mdt/mdtjam.cpp drives MDT's APC support with a Maschine Jam.
// (My Kontrol is MDT's own now: mykontrol.cpp.)
#ifdef MDT_CIRCLE

#include "config.h"
#include "sequencer.h"

extern sequencer_t seq;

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
