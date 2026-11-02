/*
   MicroDexed-touch: the synthesized drums' page (LXR_DRUMS, the LXR V2 drum
   voices, third-party/Synth_LXR). Included by UI.cpp (UI and Editor).

   A voice at a time (slots 1..6, each running a drum, snare, cymbal or
   hi-hat engine, ENGINE; 7: slot 6's second trigger, the open hi-hat),
   laid out as the LXR's voice pages of its engine: 8 sub pages (oscillator,
   amp EG, modulation, FM / noise, transient, filter, LFO, mix), 4 of them on
   screen. Long push: play the voice. Kits: the slots in /SYNTHKITS (load
   by turning KIT, SAVE opens UI_func_save_synth_kit: slot and name).
*/
#ifndef UI_SYNTHDRUMS_IMPL_H_
#define UI_SYNTHDRUMS_IMPL_H_

#ifdef LXR_DRUMS
#include <synth_lxr.h>
#include "dexed_sd.h"
#include "synthdrums.h"

extern AudioSynthLXR lxr_drums;

static uint8_t sd_voice = 0;  // the LXR's voice page: 0..5, 6 the open hi-hat
static uint8_t sd_half = 0;   // sub pages 0..3 or 4..7, 2: the global settings
static uint8_t sd_sub = 0;    // the sub page controllers edit (its half is shown)
static uint8_t sd_slot = 0;   // the kit slot shown, loaded or saved last
static char sd_slot_name[9];  // its kit name, "" if empty
static bool sd_slot_read = false;

FLASHMEM static void sd_read_slot_name(void)
{
  if (!get_sd_synthdrums_slot_name(sd_slot, sd_slot_name))
    sd_slot_name[0] = '\0';
  sd_slot_read = true;
}

// the track each voice page plays (the open hi-hat page: the open hi-hat)
static const uint8_t sd_voice_tracks[LXR_ENGINE_PAGES] = {
  LXR_TRACK_DRUM1, LXR_TRACK_DRUM2, LXR_TRACK_DRUM3, LXR_TRACK_SNARE,
  LXR_TRACK_CYMBAL, LXR_TRACK_HIHAT_CLOSED, LXR_TRACK_HIHAT_OPEN
};

static void sd_build_page(void);

// the parameter editors: the LXR parameter number is the editor's value
FLASHMEM static int16_t sd_param_get(Editor* e)
{
  return lxr_drums.getParameter((uint16_t)(uintptr_t)e->value);
}

FLASHMEM static void sd_param_set(Editor* e, int16_t value)
{
  const uint16_t param = (uint16_t)(uintptr_t)e->value;
  lxr_drums.setParameter(param, value);
  if (param == lxr_engine_fx_param(0))
    sd_build_page();  // the FX type's parameters
}

FLASHMEM static void sd_label(Editor* e, bool refresh)
{
  if (!refresh) {
    display.setTextSize(1);
    setCursor_textGrid_small(e->x + 10, e->y);
    display.setTextColor(GREY1, COLOR_BACKGROUND);
    display.print(e->name);
  }
}

FLASHMEM static void sd_param_render(Editor* e, bool refresh)
{
  const uint16_t param = (uint16_t)(uintptr_t)e->value;
  const int16_t value = e->get();
  switch (lxr_engine_param_kind(param)) {
    case LXR_KIND_TEXT:
      {
        prepare_multi_options(e, refresh);
        char text[16], field[12];
        lxr_engine_param_text(param, value, text, sizeof text);
        snprintf(field, sizeof field, "[%-6.6s]", text);
        display.print(field);
      }
      break;

    case LXR_KIND_SIGNED:
      {
        const int16_t center = lxr_engine_param_center(param);
        sd_label(e, refresh);
        print_small_scaled_bar(e->x, e->y, value - center, -center, 127 - center, e->select_id, 1, NULL);
      }
      break;

    default:
      sd_label(e, refresh);
      print_small_scaled_bar(e->x, e->y, value, e->limit_min, e->limit_max, e->select_id, 1, NULL);
      break;
  }
}

// one sub page: its category as heading, then its parameters
FLASHMEM static void sd_add_sub_page(uint8_t sub, uint8_t x, uint8_t y)
{
  uint16_t first = 0;
  for (uint8_t slot = 0; slot < 8 && !first; slot++)
    first = lxr_engine_page_param(sd_voice, sub, slot);
  if (!first)
    return;

  ui.setCursor(x, y);
  // the sub page controllers edit: white heading
  ui.printLn(lxr_engine_param_name(first, LXR_NAME_CATEGORY), sub == sd_sub ? COLOR_SYSTEXT : RED);
  for (uint8_t slot = 0; slot < 8; slot++) {
    const uint16_t param = lxr_engine_page_param(sd_voice, sub, slot);
    if (!param)
      continue;
    uint8_t min, max;
    lxr_engine_param_range(param, &min, &max);
    ui.addCustomEditor(lxr_engine_param_name(param, LXR_NAME_LONG), min, max, (void*)(uintptr_t)param,
                       sd_param_get, sd_param_set, sd_param_render);
  }
}

// the slot a voice page edits (7: slot 6)
static uint8_t sd_slot_of_voice(void)
{
  return sd_voice < LXR_ENGINE_SLOTS ? sd_voice : LXR_ENGINE_SLOTS - 1;
}

FLASHMEM static void sd_build_page(void)
{
  ui.clear();
  helptext_r(F("LONG PUSH: PLAY"));

  display.setTextSize(1);
  display.setTextColor(RED, COLOR_BACKGROUND);
  setCursor_textGrid_small(1, 0);
  display.print(F("SYNTH DRUMS"));
  display.setTextColor(COLOR_SYSTEXT, COLOR_BACKGROUND);
  setCursor_textGrid_small(13, 0);
  display.print(synthdrums_kit_name);

  // the kit slots: turning loads the slot (if not empty)
  if (!sd_slot_read)
    sd_read_slot_name();
  ui.setCursor(27, 0);
  ui.addEditor("", 0, SYNTHDRUMS_KIT_SLOTS - 1,
    [](Editor* e) -> int16_t { return sd_slot; },
    [](Editor* e, int16_t value) {
      sd_slot = value;
      sd_read_slot_name();
      if (sd_slot_name[0] && load_sd_synthdrums_slot(sd_slot))
        sd_build_page();
    },
    [](Editor* e, bool refresh) {
      prepare_multi_options(e, refresh);
      char field[16];
      snprintf(field, sizeof field, "[%02u %-8.8s]", sd_slot, sd_slot_name[0] ? sd_slot_name : "-EMPTY-");
      display.setTextColor(GREY1, COLOR_BACKGROUND);
      display.print(F("KIT "));
      setModeColor(e->select_id);
      display.print(field);
    });

  // the voice, its slot's engine and the half of its sub pages: the page is
  // rebuilt
  ui.setCursor(1, 1);
  ui.addEditor("VOICE", 0, LXR_ENGINE_PAGES - 1,
    [](Editor* e) -> int16_t { return sd_voice; },
    [](Editor* e, int16_t value) { sd_voice = value; sd_build_page(); },
    [](Editor* e, bool refresh) {
      prepare_multi_options(e, refresh);
      char field[12];
      snprintf(field, sizeof field, "[%u %-5.5s]", sd_voice + 1,
               sd_voice == LXR_ENGINE_PAGES - 1 ? "OPEN" : "");  // 7: slot 6's second trigger
      display.print(field);
    });
  ui.setCursor(18, 1);
  ui.addEditor("ENGINE", 0, LXR_ENGINE_ENGINES - 1,
    [](Editor* e) -> int16_t { return lxr_drums.getEngine(sd_slot_of_voice()); },
    [](Editor* e, int16_t value) { lxr_drums.setEngine(sd_slot_of_voice(), value); sd_build_page(); },
    [](Editor* e, bool refresh) {
      prepare_multi_options(e, refresh);
      char field[12];
      snprintf(field, sizeof field, "[%-6.6s]", lxr_engine_engine_name(lxr_drums.getEngine(sd_slot_of_voice())));
      display.print(field);
    });
  ui.setCursor(36, 1);
  ui.addEditor("PAGE", 0, 3,
    [](Editor* e) -> int16_t { return sd_half; },
    [](Editor* e, int16_t value) {
      sd_half = value;
      if (sd_half < 2)
        sd_sub = sd_half * 4 + sd_sub % 4;
      sd_build_page();
    },
    [](Editor* e, bool refresh) {
      prepare_multi_options(e, refresh);
      display.print(sd_half == 3 ? F("[FX BUS ]") : sd_half == 2 ? F("[GLOBAL ]") : sd_half ? F("[TRN-MIX]") : F("[OSC-FM ]"));
    });

  // play the voice: turned or long push (enableButtonLongEditor)
  ui.setCursor(11, 20);
  ui.addEditor("PLAY", 0, 1,
    [](Editor* e) -> int16_t { return 0; },
    [](Editor* e, int16_t value) { lxr_drums.noteOn(sd_voice_tracks[sd_voice], 100); },
    [](Editor* e, bool refresh) {
      prepare_multi_options(e, refresh);
      display.print(F("[  >>  ]"));
    });
  ui.enableButtonLongEditor();

  ui.setCursor(27, 20);
  ui.addEditor("SAVE KIT", 0, 1,
    [](Editor* e) -> int16_t { return 0; },
    [](Editor* e, int16_t value) { LCDML.OTHER_jumpToFunc(UI_func_save_synth_kit); },
    [](Editor* e, bool refresh) {
      prepare_multi_options(e, refresh);
      display.print(F("[ SAVE ]"));
    });

  if (sd_half == 3) {
    // the FX bus (the voices whose audio output is FX go through it)
    ui.setCursor(1, 2);
    ui.printLn("FX Bus");
    for (uint8_t slot = 0; slot < 8; slot++) {
      const uint16_t param = lxr_engine_fx_param(slot);
      if (!param)
        continue;
      uint8_t min, max;
      lxr_engine_param_range(param, &min, &max);
      ui.addCustomEditor(lxr_engine_param_name(param, LXR_NAME_LONG), min, max, (void*)(uintptr_t)param,
                         sd_param_get, sd_param_set, sd_param_render);
    }
    return;
  }

  if (sd_half == 2) {
    // the settings of all voices (not in kits), under their LXR categories
    ui.setCursor(1, 2);
    // kit morph: the kit's sound moves towards the morph kit (a kit slot)
    // with the morph amount (the first global)
    ui.printLn("Morph");
    ui.addEditor("", -1, SYNTHDRUMS_KIT_SLOTS - 1,
      [](Editor* e) -> int16_t { return synthdrums_morph_slot; },
      [](Editor* e, int16_t value) {
        // empty slots are skipped
        const int8_t dir = value > synthdrums_morph_slot ? 1 : -1;
        while (value >= 0 && value < SYNTHDRUMS_KIT_SLOTS && !load_sd_synthdrums_morph_slot(value))
          value += dir;
        if (value < 0 || value >= SYNTHDRUMS_KIT_SLOTS)
          load_sd_synthdrums_morph_slot(-1);
      },
      [](Editor* e, bool refresh) {
        prepare_multi_options(e, refresh);
        char field[16];
        if (synthdrums_morph_slot < 0)
          snprintf(field, sizeof field, "[-- %-8.8s]", "NONE");
        else
          snprintf(field, sizeof field, "[%02d %-8.8s]", synthdrums_morph_slot, synthdrums_morph_name);
        display.print(field);
        display.setTextColor(COLOR_SYSTEXT, COLOR_BACKGROUND);
        display.print(F(" MORPH KIT"));  // the field is wider than the label column
      });
    const char* category = lxr_engine_param_name(lxr_engine_globals[0], LXR_NAME_CATEGORY);
    for (uint8_t i = 0; i < LXR_ENGINE_GLOBALS; i++) {
      const uint16_t param = lxr_engine_globals[i];
      if (strcmp(category, lxr_engine_param_name(param, LXR_NAME_CATEGORY)) != 0) {
        category = lxr_engine_param_name(param, LXR_NAME_CATEGORY);
        ui.printLn(category);
      }
      uint8_t min, max;
      lxr_engine_param_range(param, &min, &max);
      ui.addCustomEditor(lxr_engine_param_name(param, LXR_NAME_LONG), min, max, (void*)(uintptr_t)param,
                         sd_param_get, sd_param_set, sd_param_render);
    }
    // the sends of all voices to MDT's reverb and delays
    ui.printLn("Sends");
    auto send_set = [](Editor* e, int16_t value) { *(uint8_t*)e->value = value; synthdrums_update_sends(); };
    ui.addEditor("REVERB", 0, 100, &synthdrums_reverb_send, NULL, send_set);
    ui.addEditor("DELAY 1", 0, 100, &synthdrums_delay_send[0], NULL, send_set);
    ui.addEditor("DELAY 2", 0, 100, &synthdrums_delay_send[1], NULL, send_set);
    // the voice the instrument "SYN" (sequencer, MIDI channel 14) plays
    ui.printLn("Instrument");
    ui.addEditor("NOTE VOICE", 0, LXR_ENGINE_TRACKS - 1,
      [](Editor* e) -> int16_t { return synthdrums_note_track; },
      [](Editor* e, int16_t value) { synthdrums_note_track = value; },
      [](Editor* e, bool refresh) {
        prepare_multi_options(e, refresh);
        char field[12];
        snprintf(field, sizeof field, "[%u %-5.5s]", synthdrums_note_track + 1,
                 synthdrums_note_track == LXR_ENGINE_TRACKS - 1 ? "OPEN" : "");
        display.print(field);
      });
    return;
  }

  // 4 sub pages: left and right column, top and bottom
  const uint8_t sub = sd_half * 4;
  sd_add_sub_page(sub + 0, 1, 2);
  sd_add_sub_page(sub + 1, 27, 2);
  sd_add_sub_page(sub + 2, 1, 11);
  sd_add_sub_page(sub + 3, 27, 11);
}

uint8_t synthdrums_page_voice(void) { return sd_voice; }
uint8_t synthdrums_page_sub(void) { return sd_sub; }
uint8_t synthdrums_voice_track(uint8_t voice) { return voice < LXR_ENGINE_PAGES ? sd_voice_tracks[voice] : 0; }

bool synthdrums_page_open(void)
{
  return LCDML.FUNC_getID() == LCDML.OTHER_getIDFromFunction(UI_func_synth_drums);
}

FLASHMEM void synthdrums_page_select(uint8_t voice, uint8_t sub)
{
  if (voice >= LXR_ENGINE_PAGES || sub >= LXR_ENGINE_SUB_PAGES || (voice == sd_voice && sub == sd_sub))
    return;
  sd_voice = voice;
  sd_sub = sub;
  sd_half = sub / 4;
  if (synthdrums_page_open())
    sd_build_page();
}

FLASHMEM void synthdrums_page_refresh(void)
{
  if (synthdrums_page_open())
    ui.draw_editors(true);
}

FLASHMEM void UI_func_synth_drums(uint8_t param)
{
  if (LCDML.FUNC_setup()) {
    encoderDir[ENC_R].reset();
    ui.reset();
    sd_build_page();
  }
  if (LCDML.FUNC_loop()) {
    ui.handle_input();
  }
  if (LCDML.FUNC_close()) {
    ui.clear();
  }
}

// saving the kit: the slot (encoder), then its name (encoder or touch
// typewriter), as the other name pages (UI_func_set_braids_name)
FLASHMEM void UI_func_save_synth_kit(uint8_t param)
{
  static uint8_t mode;  // 0: slot, 2: name, 0xff: saved
  if (LCDML.FUNC_setup()) {
    encoderDir[ENC_R].reset();
    registerTouchHandler(handle_generic_virtual_typewriter_touch);
    display.fillScreen(COLOR_BACKGROUND);
    display.setTextSize(2);
    display.setTextColor(COLOR_SYSTEXT, COLOR_BACKGROUND);
    mode = 0;
    setCursor_textGrid(1, 1);
    display.print(F("Save Synth Kit"));
    helptext_r(F("SELECT KIT SLOT WITH ENC[R]"));
    sd_read_slot_name();
  }
  if (LCDML.FUNC_loop()) {
    display.setTextSize(2);
    display.setTextColor(COLOR_SYSTEXT, COLOR_BACKGROUND);
    const EncoderEvents e = getEncoderEvents(ENC_R);
    if (e.turned) {
      if (mode == 0) {
        sd_slot = constrain(sd_slot + e.dir, 0, SYNTHDRUMS_KIT_SLOTS - 1);
        sd_read_slot_name();
      }
      else if (mode == 2)
        UI_select_name(2, 4, 8, false);
    }
    else if (e.pressed) {
      if (mode == 2) {
        if (UI_select_name(2, 4, 8, false)) {
          mode = 0xff;
          strncpy(synthdrums_kit_name, edit_string_global, sizeof(synthdrums_kit_name) - 1);
          synthdrums_kit_name[sizeof(synthdrums_kit_name) - 1] = '\0';
          for (int i = strlen(synthdrums_kit_name) - 1; i >= 0 && synthdrums_kit_name[i] == ' '; i--)
            synthdrums_kit_name[i] = '\0';  // the name editor pads with spaces
          const bool ok = save_sd_synthdrums_slot(sd_slot);
          sd_read_slot_name();
          if (ok)
            print_OK();
          delay(MESSAGE_WAIT_TIME);
          LCDML.OTHER_jumpToFunc(UI_func_synth_drums);
          return;
        }
      }
      else if (mode == 0) {
        // the name to edit: the kit's
        mode = 2;
        strcpy(edit_string_global, synthdrums_kit_name);
        helptext_r(F("USE ENC[R] OR TOUCH TO EDIT"));
        UI_select_name(2, 4, 8, true);
        virtual_typewriter_init(0);
        virtual_typewriter_active = true;
      }
    }

    if (mode == 0) {
      setCursor_textGrid(1, 2);
      display.setTextColor(COLOR_PITCHSMP, COLOR_BACKGROUND);
      print_formatted_number(sd_slot, 2);
      display.setTextColor(COLOR_SYSTEXT, COLOR_BACKGROUND);
      show(2, 4, 8, sd_slot_name[0] ? sd_slot_name : "-EMPTY-");
    }
  }
  if (LCDML.FUNC_close()) {
    encoderDir[ENC_R].reset();
    unregisterTouchHandler();
    virtual_typewriter_active = false;
    display.fillScreen(COLOR_BACKGROUND);
  }
}

#else

// without LXR_DRUMS the menu entries are hidden (COND_synth_drums, COND_hide)
FLASHMEM void UI_func_synth_drums(uint8_t param)
{
}

FLASHMEM void UI_func_save_synth_kit(uint8_t param)
{
}

#endif

#endif
