//-------------------------------------------------------------------------------------------------
// Copyright (c) 2026 Marcus Geelnard
//
// Permission is hereby granted, free of charge, to any person obtaining a copy of this software and
// associated documentation files (the "Software"), to deal in the Software without restriction,
// including without limitation the rights to use, copy, modify, merge, publish, distribute,
// sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all copies or
// substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT
// NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
// NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM,
// DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
//-------------------------------------------------------------------------------------------------

#include <widgets/audio_widget.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <base/hash_utils.h>
#include <base/i18n.h>
#include <base/throttle.h>
#include <base/time_utils.h>
#include <base/wake.h>
#include <config/config.h>
#include <gfx/gfx.h>
#include <gfx/icon_makers.h>
#include <gfx/image.h>
#include <gfx/mask.h>
#include <sound/sound_makers.h>
#include <system/audio_mixer.h>
#include <system/sys_utils.h>
#include <text/text_renderer.h>
#include <ui/control.h>
#include <ui/menu_items.h>
#include <ui/widget.h>

#define LOG_MODULE "audio_widget"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

// Icon masks.
#define MASK_WAVES_0 0
#define MASK_WAVES_1 1
#define MASK_WAVES_2 2
#define MASK_WAVES_3 3
#define MASK_MUTED 4
#define NUM_MASKS 5

typedef struct {
  widget_t base;

  audio_mixer_t* mixer;
  bool available;  // True if the audio state is known (the widget is shown).
  audio_mixer_state_t state;

  // After a change that was made here, the volume and mute state of the device are kept as they
  // were set until this time, regardless of what the mixer reports (0 = not held).
  uint64_t hold_until_ms[AUDIO_MIXER_COUNT];

  // The state that the mixer reported last, to detect changes that were made elsewhere (which show
  // the OSD). Changes that the mixer reports until quiet_until_ms after a change that was made here
  // are our own.
  audio_mixer_state_t reported;
  bool have_reported;
  uint64_t quiet_until_ms[AUDIO_MIXER_COUNT];

  sound_t* cue_sound;
  throttle_t sound_throttle;

  mask_t* masks[NUM_MASKS];

  char* click_tool;
  menu_items_t* menu_items;
} audio_widget_t;

//-------------------------------------------------------------------------------------------------
// Configuration.
//-------------------------------------------------------------------------------------------------

#define MASK_HEIGHT_PERC 56       // Height of masks (% of bar height).
#define MASK_WIDTH_PERC 65        // Width of masks (% of bar height).
#define MASK_SPACING_PERC 10      // Spacing between mask and text (% of the image height).
#define SOUND_SAMPLE_RATE 22050   // Sample rate of sounds (Hz).
#define SOUND_MIN_INTERVAL_MS 80  // Minimum time between sound plays (ms).
#define LOCAL_HOLD_MS 300         // Time that a local change wins over the mixer state (ms).
#define LOCAL_QUIET_MS 1500       // Time that mixer changes after a local change are ours (ms).

//-------------------------------------------------------------------------------------------------
// Helpers.
//-------------------------------------------------------------------------------------------------

/// @brief Resolve the click tool command (configured or fallback).
/// @returns A strdup'd command string, or NULL if no tool was found.
static char* resolve_click_tool(const config_t* cfg) {
  // Common volume control tools, in priority order.
  static const char* const candidates[] = {
      "pavucontrol",
      "pwvucontrol",
      "pavucontrol-qt",
      "systemsettings kcm_pulseaudio",
      NULL,
  };
  return sys_find_tool(cfg->audio_tool, candidates);
}

static bool audio_widget_device_held(const audio_widget_t* self,
                                     audio_mixer_device_t device,
                                     uint64_t now_ms) {
  return now_ms < self->hold_until_ms[device];
}

// Copy the cached audio state from the mixer.
//
// The mixer reports the changes that we make ourselves back to us with a delay, so during a series
// of changes (e.g. when dragging a slider) it reports values that are already outdated. A device
// that was recently changed here therefore keeps its local state for a while. The mixer state is
// picked up again when the hold expires, so a change that was made elsewhere is only delayed.
// Ask the bar to show the OSD for a device.
static void audio_widget_request_osd(audio_widget_t* self,
                                     audio_mixer_device_t device,
                                     int volume,
                                     bool muted) {
  self->base.osd_request = (widget_osd_request_t){
      .pending = true,
      .target = device == AUDIO_MIXER_OUTPUT ? CONTROL_TARGET_VOLUME : CONTROL_TARGET_MIC,
      .level = volume,
      .muted = muted,
  };
}

// Show the OSD for changes that were made elsewhere (e.g. in another program, or a new default
// device), but not for our own changes, nor when the state is first reported.
static void audio_widget_detect_changes(audio_widget_t* self,
                                        const audio_mixer_state_t* state,
                                        uint64_t now_ms) {
  const audio_mixer_state_t* old = &self->reported;
  if (self->have_reported) {
    if ((state->out_volume != old->out_volume || state->out_muted != old->out_muted) &&
        now_ms >= self->quiet_until_ms[AUDIO_MIXER_OUTPUT]) {
      audio_widget_request_osd(self, AUDIO_MIXER_OUTPUT, state->out_volume, state->out_muted);
    }
    if (state->in_available && old->in_available &&
        (state->in_volume != old->in_volume || state->in_muted != old->in_muted) &&
        now_ms >= self->quiet_until_ms[AUDIO_MIXER_INPUT]) {
      audio_widget_request_osd(self, AUDIO_MIXER_INPUT, state->in_volume, state->in_muted);
    }
  }
  self->reported = *state;
  self->have_reported = true;
}

static void audio_widget_refresh_state(audio_widget_t* self, uint64_t now_ms) {
  audio_mixer_state_t state;
  self->available = audio_mixer_get_state(self->mixer, &state);
  if (!self->available) {
    self->state = (audio_mixer_state_t){0};
    self->hold_until_ms[AUDIO_MIXER_OUTPUT] = 0;
    self->hold_until_ms[AUDIO_MIXER_INPUT] = 0;
    self->have_reported = false;
    return;
  }
  audio_widget_detect_changes(self, &state, now_ms);

  if (!audio_widget_device_held(self, AUDIO_MIXER_OUTPUT, now_ms)) {
    self->state.out_volume = state.out_volume;
    self->state.out_muted = state.out_muted;
  }
  if (!state.in_available) {
    self->hold_until_ms[AUDIO_MIXER_INPUT] = 0;
  }
  if (!audio_widget_device_held(self, AUDIO_MIXER_INPUT, now_ms)) {
    self->state.in_volume = state.in_volume;
    self->state.in_muted = state.in_muted;
  }
  self->state.in_available = state.in_available;

  // Come back when a hold expires, to pick up the mixer state.
  for (int device = 0; device < AUDIO_MIXER_COUNT; ++device) {
    if (audio_widget_device_held(self, (audio_mixer_device_t)device, now_ms)) {
      wake_at(self->hold_until_ms[device]);
    }
  }
}

// Make the local state of a device win over the mixer state for a while (and treat the changes
// that the mixer reports meanwhile as our own).
static void audio_widget_hold_device(audio_widget_t* self,
                                     audio_mixer_device_t device,
                                     uint64_t now_ms) {
  self->hold_until_ms[device] = now_ms + LOCAL_HOLD_MS;
  self->quiet_until_ms[device] = now_ms + LOCAL_QUIET_MS;
}

static int audio_widget_max_volume(const audio_widget_t* self) {
  int max_volume = self->base.cfg->audio_max_volume;
  return max_volume < 1 ? 1 : max_volume;
}

static int audio_widget_device_volume(const audio_widget_t* self, audio_mixer_device_t device) {
  return device == AUDIO_MIXER_OUTPUT ? self->state.out_volume : self->state.in_volume;
}

static bool audio_widget_device_muted(const audio_widget_t* self, audio_mixer_device_t device) {
  return device == AUDIO_MIXER_OUTPUT ? self->state.out_muted : self->state.in_muted;
}

static void audio_widget_play_cue(audio_widget_t* self) {
  if (self->cue_sound == NULL || !self->base.cfg->audio_cue) {
    return;
  }
  if (!throttle_ready(&self->sound_throttle, time_now_ms())) {
    return;
  }
  (void)audio_mixer_play_sound(self->mixer, self->cue_sound);
}

// Prepare the playback path so that the next cue starts with minimal delay.
static void audio_widget_prewarm(audio_widget_t* self) {
  if (self->cue_sound == NULL || !self->base.cfg->audio_cue) {
    return;
  }
  (void)audio_mixer_prewarm(self->mixer, SOUND_SAMPLE_RATE);
}

// Change the volume of a device by delta percent (clamped to the allowed range).
static void audio_widget_adjust_volume(audio_widget_t* self,
                                       audio_mixer_device_t device,
                                       int delta) {
  const int current = audio_widget_device_volume(self, device);
  int volume = current + delta;
  int max_volume = audio_widget_max_volume(self);
  if (volume < 0) {
    volume = 0;
  } else if (volume > max_volume) {
    volume = max_volume;
  }
  if (volume != current && audio_mixer_set_volume(self->mixer, device, volume)) {
    if (device == AUDIO_MIXER_OUTPUT) {
      self->state.out_volume = volume;
      audio_widget_play_cue(self);
    } else {
      self->state.in_volume = volume;
    }
    audio_widget_hold_device(self, device, time_now_ms());
  }
}

// Toggle the mute state of a device.
static void audio_widget_toggle_muted(audio_widget_t* self, audio_mixer_device_t device) {
  const bool muted = !audio_widget_device_muted(self, device);
  if (audio_mixer_set_muted(self->mixer, device, muted)) {
    if (device == AUDIO_MIXER_OUTPUT) {
      self->state.out_muted = muted;
    } else {
      self->state.in_muted = muted;
    }
    audio_widget_hold_device(self, device, time_now_ms());
  }
}

//-------------------------------------------------------------------------------------------------
// Menu actions.
//-------------------------------------------------------------------------------------------------

static void audio_widget_action_toggle_audio_output(widget_t* base, void* user_data) {
  (void)user_data;
  audio_widget_t* self = (audio_widget_t*)base;
  if (self == NULL) {
    return;
  }

  audio_widget_toggle_muted(self, AUDIO_MIXER_OUTPUT);
}

static void audio_widget_action_set_output_volume(widget_t* base, void* user_data, int volume) {
  (void)user_data;
  audio_widget_t* self = (audio_widget_t*)base;
  if (self == NULL) {
    return;
  }

  audio_widget_adjust_volume(self, AUDIO_MIXER_OUTPUT, volume - self->state.out_volume);
}

static void audio_widget_action_select_output_volume(widget_t* base, void* user_data) {
  (void)user_data;
  audio_widget_t* self = (audio_widget_t*)base;
  if (self == NULL) {
    return;
  }

  audio_widget_prewarm(self);
}

static void audio_widget_action_toggle_audio_input(widget_t* base, void* user_data) {
  (void)user_data;
  audio_widget_t* self = (audio_widget_t*)base;
  if (self == NULL || !self->state.in_available) {
    return;
  }

  audio_widget_toggle_muted(self, AUDIO_MIXER_INPUT);
}

static void audio_widget_action_set_input_volume(widget_t* base, void* user_data, int volume) {
  (void)user_data;
  audio_widget_t* self = (audio_widget_t*)base;
  if (self == NULL || !self->state.in_available) {
    return;
  }

  audio_widget_adjust_volume(self, AUDIO_MIXER_INPUT, volume - self->state.in_volume);
}

static void audio_widget_action_open_settings(widget_t* base, void* user_data) {
  (void)user_data;
  audio_widget_t* self = (audio_widget_t*)base;
  if (self == NULL || self->click_tool == NULL) {
    return;
  }

  sys_launch_program(self->click_tool, NULL, false);
}

//-------------------------------------------------------------------------------------------------
// Drawing.
//-------------------------------------------------------------------------------------------------

static void audio_widget_refresh_masks(audio_widget_t* self, int img_height) {
  // Mask size, in pixels. The masks are slightly wider than high to make room for the sound waves.
  int mask_height = ((img_height * MASK_HEIGHT_PERC) + 50) / 100;
  int mask_width = ((img_height * MASK_WIDTH_PERC) + 50) / 100;

  // Re-generate masks if necessary.
  for (int n = 0; n < NUM_MASKS; ++n) {
    if (self->masks[n] != NULL &&
        (self->masks[n]->height != mask_height || self->masks[n]->width != mask_width)) {
      mask_destroy(self->masks[n]);
      self->masks[n] = NULL;
    }
  }
  for (int n = MASK_WAVES_0; n <= MASK_WAVES_3; ++n) {
    if (self->masks[n] == NULL) {
      self->masks[n] =
          make_speaker_icon(mask_width, mask_height, n - MASK_WAVES_0, ICON_STYLE_ACTIVE);
    }
  }
  if (self->masks[MASK_MUTED] == NULL) {
    self->masks[MASK_MUTED] = make_speaker_icon(mask_width, mask_height, 0, ICON_STYLE_OFF);
  }
}

// Map a volume to one of the four speaker icon levels (0-3).
static int audio_widget_volume_level(int volume) {
  if (volume <= 0) {
    return 0;
  }
  if (volume <= 33) {
    return 1;
  }
  if (volume <= 66) {
    return 2;
  }
  return 3;
}

static const mask_t* audio_widget_pick_mask(const audio_widget_t* self) {
  if (self->state.out_muted) {
    return self->masks[MASK_MUTED];
  }
  switch (audio_widget_volume_level(self->state.out_volume)) {
    case 0:
      return self->masks[MASK_WAVES_0];
    case 1:
      return self->masks[MASK_WAVES_1];
    case 2:
      return self->masks[MASK_WAVES_2];
    default:
      return self->masks[MASK_WAVES_3];
  }
}

static uint64_t audio_widget_visual_hash(widget_t* base) {
  audio_widget_t* self = (audio_widget_t*)base;
  uint64_t h = hash_combine_bool(0, self->available);
  if (!self->available) {
    return h;
  }
  h = hash_combine_bool(h, self->state.out_muted);
  h = hash_combine_int(h, audio_widget_volume_level(self->state.out_volume));
  if (self->base.cfg->audio_show_percent) {
    h = hash_combine_int(h, self->state.out_volume);
  }
  return h;
}

//-------------------------------------------------------------------------------------------------
// Interface implementation.
//-------------------------------------------------------------------------------------------------

static void audio_widget_destroy(widget_t* base) {
  audio_widget_t* self = (audio_widget_t*)base;
  if (self == NULL) {
    return;
  }

  for (int n = 0; n < NUM_MASKS; ++n) {
    mask_destroy(self->masks[n]);
  }
  menu_items_destroy(self->menu_items);
  free(self->click_tool);
  sound_destroy(self->cue_sound);
  audio_mixer_destroy(self->mixer);
  free(self);

  LOG_INFO("audio widget destroyed");
}

static void audio_widget_update(widget_t* base, uint64_t now_ms) {
  audio_widget_t* self = (audio_widget_t*)base;
  if (self == NULL) {
    return;
  }

  const int old_volume = self->state.out_volume;

  // Let the mixer process backend events, and pick up the (possibly changed) state.
  (void)audio_mixer_update(self->mixer, now_ms);
  audio_widget_refresh_state(self, now_ms);

  // If the volume changed (i.e. it was changed elsewhere), play a sound.
  if (self->state.out_volume != old_volume && old_volume > 0) {
    audio_widget_play_cue(self);
  }
}

static void audio_widget_on_selected(widget_t* base, bool selected) {
  audio_widget_t* self = (audio_widget_t*)base;
  if (self == NULL || !selected) {
    return;
  }

  audio_widget_prewarm(self);
}

static bool audio_widget_draw(widget_t* base, image_t* img, int x_pos) {
  audio_widget_t* self = (audio_widget_t*)base;

  self->base.x1 = self->base.x2 = -1;
  self->base.has_menu = false;

  if (self == NULL || img == NULL) {
    return false;
  }

  // Don't draw the widget if there is no audio backend.
  if (!self->available) {
    return false;
  }

  audio_widget_refresh_masks(self, img->height);

  const uint32_t color = self->base.cfg->bar_color_fg;

  // Update the visual rightmost position of the widget.
  self->base.x2 = x_pos;

  // Draw the volume text right-aligned at the provided x position.
  if (self->base.cfg->audio_show_percent) {
    char vol_str[16];
    snprintf(vol_str, sizeof(vol_str), "%d%%", self->state.out_volume);
    int y_pos = widget_text_base_y_pos((widget_t*)self, img);
    int left;
    text_renderer_draw_string(
        self->base.txt, img, vol_str, x_pos, y_pos, color, TEXT_ANCHOR_RIGHT, &left, NULL);

    x_pos = left - ((MASK_SPACING_PERC * img->height + 50) / 100);
  }

  // Draw the speaker icon to the left of the text.
  const mask_t* mask = audio_widget_pick_mask(self);
  if (mask != NULL) {
    x_pos -= mask->width;
    int y_pos = (img->height - mask->height) / 2;
    gfx_draw_mask(img, x_pos, y_pos, mask, color);
  }

  // Update the visual leftmost position of the widget.
  self->base.x1 = x_pos;
  self->base.has_menu = true;

  return true;
}

static void audio_widget_on_scroll(widget_t* base, int steps) {
  audio_widget_t* self = (audio_widget_t*)base;
  if (self == NULL || !self->available) {
    return;
  }

  audio_widget_adjust_volume(self, AUDIO_MIXER_OUTPUT, steps * self->base.cfg->audio_step);
}

static void audio_widget_reconfigure(widget_t* base) {
  audio_widget_t* self = (audio_widget_t*)base;
  if (self == NULL) {
    return;
  }

  // Re-create the mixer (the backend may have changed) and re-resolve the configured tool.
  audio_mixer_destroy(self->mixer);
  self->mixer = audio_mixer_create();
  free(self->click_tool);
  self->click_tool = resolve_click_tool(self->base.cfg);
  menu_items_destroy(self->menu_items);
  self->menu_items = NULL;
}

static const menu_items_t* audio_widget_get_menu_items(widget_t* base) {
  audio_widget_t* self = (audio_widget_t*)base;
  if (self == NULL || !self->available) {
    return NULL;
  }

  // (Re)build the menu items on each call so that the mute symbols, the volume sliders and the
  // presence of the input reflect the current state.
  if (self->menu_items == NULL) {
    self->menu_items = menu_items_create(7);
  } else {
    menu_items_clear(self->menu_items);
  }

  menu_items_append(self->menu_items,
                    _("Audio Output"),
                    audio_widget_action_toggle_audio_output,
                    NULL,
                    self->state.out_muted ? MENU_SYMBOL_OFF : MENU_SYMBOL_ON);
  menu_items_set_behavior(
      self->menu_items, self->menu_items->size - 1, MENU_ITEM_BEHAVIOR_STAY_OPEN);
  menu_items_append_slider(self->menu_items,
                           audio_widget_action_set_output_volume,
                           NULL,
                           self->state.out_volume,
                           0,
                           audio_widget_max_volume(self),
                           self->base.cfg->audio_step);
  menu_items_set_select_action(
      self->menu_items, self->menu_items->size - 1, audio_widget_action_select_output_volume);

  // The input (e.g. a microphone) is only shown when there is one.
  if (self->state.in_available) {
    menu_items_append(self->menu_items, "-", NULL, NULL, MENU_SYMBOL_NONE);
    menu_items_append(self->menu_items,
                      _("Audio Input"),
                      audio_widget_action_toggle_audio_input,
                      NULL,
                      self->state.in_muted ? MENU_SYMBOL_OFF : MENU_SYMBOL_ON);
    menu_items_set_behavior(
        self->menu_items, self->menu_items->size - 1, MENU_ITEM_BEHAVIOR_STAY_OPEN);
    menu_items_append_slider(self->menu_items,
                             audio_widget_action_set_input_volume,
                             NULL,
                             self->state.in_volume,
                             0,
                             audio_widget_max_volume(self),
                             self->base.cfg->audio_step);
  }

  if (self->click_tool != NULL) {
    menu_items_append(self->menu_items, "-", NULL, NULL, MENU_SYMBOL_NONE);
    menu_items_append(self->menu_items,
                      _("Sound Settings..."),
                      audio_widget_action_open_settings,
                      NULL,
                      MENU_SYMBOL_NONE);
  }

  return self->menu_items;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

widget_t* audio_widget_create(const config_t* cfg,
                              text_renderer_t* txt,
                              enum widget_cluster_t cluster) {
  audio_widget_t* self = (audio_widget_t*)calloc(1, sizeof(audio_widget_t));
  if (self == NULL) {
    return NULL;
  }
  self->base = (widget_t){
      .destroy = audio_widget_destroy,
      .update = audio_widget_update,
      .draw = audio_widget_draw,
      .visual_hash = audio_widget_visual_hash,
      .get_menu_items = audio_widget_get_menu_items,
      .reconfigure = audio_widget_reconfigure,
      .on_selected = audio_widget_on_selected,
      .on_scroll = audio_widget_on_scroll,
      .cfg = cfg,
      .txt = txt,
      .cluster = cluster,
  };

  self->mixer = audio_mixer_create();
  if (self->mixer == NULL) {
    free(self);
    return NULL;
  }
  self->cue_sound = sound_make_volume_cue(SOUND_SAMPLE_RATE);
  if (self->cue_sound == NULL) {
    LOG_WARN("failed to create the volume cue sound");
  }
  throttle_init(&self->sound_throttle, SOUND_MIN_INTERVAL_MS);
  self->click_tool = resolve_click_tool(cfg);

  LOG_INFO("audio widget created");

  return (widget_t*)self;
}

bool audio_widget_control(widget_t* widget, const control_t* control) {
  audio_widget_t* self = (audio_widget_t*)widget;
  if (self == NULL || control == NULL || !self->available) {
    return false;
  }
  audio_mixer_device_t device = AUDIO_MIXER_OUTPUT;
  if (control->target == CONTROL_TARGET_MIC) {
    if (!self->state.in_available) {
      return false;
    }
    device = AUDIO_MIXER_INPUT;
  } else if (control->target != CONTROL_TARGET_VOLUME) {
    return false;
  }

  // All changes go through the same paths as the changes made in the menu, which keep the volume
  // within the allowed range.
  const int step = self->base.cfg->audio_step < 1 ? 1 : self->base.cfg->audio_step;
  switch (control->op) {
    case CONTROL_OP_UP:
      audio_widget_adjust_volume(self, device, step);
      break;
    case CONTROL_OP_DOWN:
      audio_widget_adjust_volume(self, device, -step);
      break;
    case CONTROL_OP_ADJUST:
      audio_widget_adjust_volume(self, device, control->value);
      break;
    case CONTROL_OP_SET:
      audio_widget_adjust_volume(
          self, device, control->value - audio_widget_device_volume(self, device));
      break;
    case CONTROL_OP_TOGGLE_MUTE:
      audio_widget_toggle_muted(self, device);
      break;
  }

  // Show the result (also when nothing changed, e.g. at the highest volume).
  audio_widget_request_osd(self,
                           device,
                           audio_widget_device_volume(self, device),
                           audio_widget_device_muted(self, device));
  return true;
}
