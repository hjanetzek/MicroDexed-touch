/*
   MicroDexed-touch: the Synth Plugins page (SYNTH_PLUGINS, plugins.h).
   Included by UI.cpp (UI and Editor).

   The slot, its plugin (turning switches, as KIT on the Synth Drums page;
   a plugin that doesn't fit is refused with a message), the slot's MIDI
   channel and sends, then an editor per plugin parameter, built from the
   plugin's param() descriptions. Long push: play a note (C4).
*/
#ifndef UI_PLUGINS_IMPL_H_
#define UI_PLUGINS_IMPL_H_

#ifdef SYNTH_PLUGINS
#include "plugins.h"

static uint8_t pl_slot = 0;  // the slot shown
static uint8_t pl_playing;   // the note of PLAY (0: none)

static void pl_build_page(void);

// the parameter editors: the parameter's index is the editor's value
FLASHMEM static int16_t pl_param_get(Editor* e)
{
  return plugin_get_param(pl_slot, (uint8_t)(uintptr_t)e->value);
}

FLASHMEM static void pl_param_set(Editor* e, int16_t value)
{
  plugin_set_param(pl_slot, (uint8_t)(uintptr_t)e->value, value);
}

FLASHMEM static void pl_param_render(Editor* e, bool refresh)
{
  const uint8_t index = (uint8_t)(uintptr_t)e->value;
  const plugin_slot_t& s = plugin_slot[pl_slot];
  if (!s.desc)
    return;
  const mdt_param* p = s.desc->param(index);
  const int16_t value = e->get();
  if (p->values) {
    // named values: a field as the Synth Drums page's
    prepare_multi_options(e, refresh);
    char text[16], field[12];
    plugin_param_text(pl_slot, index, value, text, sizeof text);
    snprintf(field, sizeof field, "[%-6.6s]", text);
    display.print(field);
    return;
  }
  if (!refresh) {
    display.setTextSize(1);
    setCursor_textGrid_small(e->x + 10, e->y);
    display.setTextColor(GREY1, COLOR_BACKGROUND);
    display.print(e->name);
  }
  print_small_scaled_bar(e->x, e->y, value, e->limit_min, e->limit_max, e->select_id, 1, NULL);
}

FLASHMEM static void pl_channel_text(char* field, size_t size, uint8_t channel)
{
  if (channel == MIDI_CHANNEL_OMNI)
    snprintf(field, size, "[OMNI]");
  else if (channel >= MIDI_CHANNEL_OFF)
    snprintf(field, size, "[OFF ]");
  else
    snprintf(field, size, "[ %2u ]", channel);
}

FLASHMEM static void pl_build_page(void)
{
  ui.clear();
  helptext_r(F("LONG PUSH: PLAY"));
  plugin_slot_t& s = plugin_slot[pl_slot];

  display.setTextSize(1);
  display.setTextColor(RED, COLOR_BACKGROUND);
  setCursor_textGrid_small(1, 0);
  display.print(F("SYNTH PLUGINS"));
  if (plugin_message[0]) {
    // why the last selection failed (memory, ...)
    display.setTextColor(RED, COLOR_BACKGROUND);
    setCursor_textGrid_small(15, 0);
    display.print(plugin_message);
  }

  ui.setCursor(1, 1);
  ui.addEditor("SLOT", 0, NUM_PLUGIN_SLOTS - 1,
    [](Editor* e) -> int16_t { return pl_slot; },
    [](Editor* e, int16_t value) { pl_slot = value; pl_build_page(); },
    [](Editor* e, bool refresh) {
      prepare_multi_options(e, refresh);
      char field[8];
      snprintf(field, sizeof field, "[ %u ]", pl_slot + 1);
      display.print(field);
    });
  // the plugin: -1 none, then the registry; turning switches (the page is rebuilt)
  ui.setCursor(27, 1);
  ui.addEditor("PLUGIN", -1, plugin_count() - 1,
    [](Editor* e) -> int16_t { return plugin_slot[pl_slot].index; },
    [](Editor* e, int16_t value) {
      pl_playing = 0;
      plugin_select(pl_slot, value);
      pl_build_page();
    },
    [](Editor* e, bool refresh) {
      prepare_multi_options(e, refresh);
      const plugin_slot_t& s = plugin_slot[pl_slot];
      char field[12];
      snprintf(field, sizeof field, "[%-8.8s]", s.desc ? s.desc->name : "NONE");
      display.print(field);
    });

  ui.setCursor(1, 2);
  ui.addEditor("MIDI CH", 0, MIDI_CHANNEL_OFF,
    [](Editor* e) -> int16_t { return plugin_slot[pl_slot].midi_channel; },
    [](Editor* e, int16_t value) { plugin_notes_off(pl_slot); plugin_slot[pl_slot].midi_channel = value; },
    [](Editor* e, bool refresh) {
      prepare_multi_options(e, refresh);
      char field[8];
      pl_channel_text(field, sizeof field, plugin_slot[pl_slot].midi_channel);
      display.print(field);
    });
  ui.setCursor(27, 2);
  ui.addEditor("PLAY", 0, 1,
    [](Editor* e) -> int16_t { return pl_playing ? 1 : 0; },
    [](Editor* e, int16_t value) {
      // a note on, the next turn (or long push) its note off
      if (pl_playing) {
        plugin_note(pl_slot, pl_playing, 0);
        pl_playing = 0;
      } else {
        pl_playing = 60;
        plugin_note(pl_slot, pl_playing, 100);
      }
    },
    [](Editor* e, bool refresh) {
      prepare_multi_options(e, refresh);
      display.print(pl_playing ? F("[ STOP ]") : F("[  >>  ]"));
    });
  ui.enableButtonLongEditor();

  // the sends to MDT's reverb and delays
  auto send_set = [](Editor* e, int16_t value) { *(uint8_t*)e->value = value; plugin_update_sends(); };
  ui.setCursor(1, 3);
  ui.addEditor("REVERB", 0, 100, &s.reverb_send, NULL, send_set);
  ui.setCursor(27, 3);
  ui.addEditor("DELAY 1", 0, 100, &s.delay_send[0], NULL, send_set);
  ui.setCursor(1, 4);
  ui.addEditor("VOLUME", 0, 100, &s.volume, NULL,
    [](Editor* e, int16_t value) { *(uint8_t*)e->value = value; plugin_update_volume(); });
  ui.setCursor(27, 4);
  ui.addEditor("DELAY 2", 0, 100, &s.delay_send[1], NULL, send_set);

  if (!s.desc)
    return;
  // the plugin's parameters, from its descriptions: two columns from row 6
  // (UI_MAX_EDITORS: 64 editors, 9 above)
  ui.setCursor(1, 5);
  ui.printLn(s.desc->name);
  const uint8_t count = min((uint8_t)s.desc->num_params, (uint8_t)(UI_MAX_EDITORS - 9));
  const uint8_t rows = (count + 1) / 2;
  for (uint8_t i = 0; i < count; i++) {
    const mdt_param* p = s.desc->param(i);
    if (i == rows)
      ui.setCursor(27, 6);
    ui.addCustomEditor(p->name, p->min, p->max, (void*)(uintptr_t)i, pl_param_get, pl_param_set, pl_param_render);
  }
}

FLASHMEM void UI_func_plugins(uint8_t param)
{
  if (LCDML.FUNC_setup()) {
    encoderDir[ENC_R].reset();
    ui.reset();
    pl_playing = 0;
    pl_build_page();
  }
  if (LCDML.FUNC_loop()) {
    ui.handle_input();
  }
  if (LCDML.FUNC_close()) {
    if (pl_playing)
      plugin_note(pl_slot, pl_playing, 0);
    pl_playing = 0;
    ui.clear();
  }
}

#else

// without SYNTH_PLUGINS the menu entry is hidden (COND_synth_plugins)
FLASHMEM void UI_func_plugins(uint8_t param)
{
}

#endif

#endif
