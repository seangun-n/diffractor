// This file is part of the Diffractor photo and video organizer
// Copyright 2026  Zac Walker
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Purpose: Fullscreen media viewing and playback, and the secondary-screen presentation view.

#include "view_media.h"

#include "app.h"
#include "app_command_ids.h"
#include "app_commands.h"
#include "app_icons.h"
#include "app_settings.h"
#include "app_sidebar.h"
#include "app_text.h"
#include "app_text_ids.h"
#include "av_player.h"
#include "df_base.h"
#include "files.h"
#include "libdesktop/draw/list.h"
#include "libdesktop/platform/window.h"
#include "libdesktop/ui/bind.h"
#include "libdesktop/ui/controls.h"
#include "libdesktop/ui/def.h"
#include "libdesktop/ui/event.h"
#include "model_display.h"
#include "model_index.h"
#include "model_property.h"
#include "ui_media_monitor.h"
#include "ui_tag_chips.h"

#include <math.h>

#include <stdio.h>
#include <string.h>

/* ---- Control IDs --------------------------------------------------------------------------------------------- */

enum
{
	ID_MEDIA_ROOT_SWITCH = 1,
	/* Mode 0: Picture fullscreen with floating overlay */
	ID_PIC_DOCK,
	ID_PIC_SWITCH,
	ID_PIC_VIEWER,
	ID_PIC_VIDEO,
	ID_PIC_C64,
	ID_PIC_OVERLAY_ROW,
	ID_PIC_LEFT_ARROW,
	ID_PIC_OVERLAY_PROPS,
	ID_PIC_OVERLAY_DESC,
	ID_PIC_RIGHT_ARROW,
	ID_PIC_TRANSPORT,
	ID_PIC_PLAY_PAUSE,
	ID_PIC_OPTIONS,
	ID_PIC_TIME,
	ID_PIC_SCRUBBER,
	ID_PIC_LOOK_MARK,
	ID_PIC_SLIDESHOW_PROGRESS,
	ID_OVERLAY_BAR,
	ID_OVERLAY_TAGS_ABOVE,
	ID_OVERLAY_PLAY_PAUSE,
	ID_OVERLAY_TIME,
	ID_OVERLAY_LOOK_MARK,
	ID_OVERLAY_SCRUBBER,
	ID_OVERLAY_NAME,
	ID_OVERLAY_TAGS,
	ID_OVERLAY_ZOOM,
	ID_OVERLAY_OPTIONS,
	ID_OVERLAY_TO_CLIPS,
	ID_OVERLAY_EXIT,

	/* Mode 1: Centred stack of panels */
	ID_STACK_ROW,
	ID_STACK_LEFT_ARROW,
	ID_STACK_COL,
	ID_STACK_MONITOR,
	ID_STACK_ARCHIVE,
	ID_STACK_PROPS,
	ID_STACK_DESC,
	ID_STACK_RIGHT_ARROW,
	ID_PIC_C64_FRAME,

	/* Secondary-screen presentation view */
	ID_PRES_SWITCH = 100,
	ID_PRES_VIEWER,
	ID_PRES_VIDEO,
	ID_PRES_MONITOR,
	ID_PRES_CAPTION,
	ID_PRES_CLOSE
};

enum
{
	DF_MEDIA_TIMER_TICK = 1,
	DF_PRES_TIMER_TICK = 2,
	DF_MEDIA_TIMER_REST = 3,
	DF_MEDIA_OVERLAY_FADE_MS = 160,
	DF_MEDIA_OVERLAY_REST_MS = 3000
};

enum
{
	DF_STACK_CONTENT_HEIGHT = 320,
	DF_STACK_MONITOR_HEIGHT = 480,
	DF_STACK_MONITOR_MIN_HEIGHT = 160
};

static const double DF_CLOSE_REST_SECONDS = 3.0;

/* The bar over the bottom of a full screen picture, in dips. */
enum
{
	OVERLAY_PAD = 10,
	OVERLAY_GAP = 10,
	OVERLAY_BUTTON = 28,
	OVERLAY_NAME_MIN = 60,
	OVERLAY_SEEK_MIN = 120,
	OVERLAY_TIME_FROM = 480 /* a bar narrower than this shows no time */
};

/* ---- Property record for UI_PROPERTIES ----------------------------------------------------------------------- */

typedef struct df_media_prop_record
{
	uint64_t key;
	dd_string label;
	dd_string value;
	uint32_t icon;
	uint32_t command;
	uint32_t group;
	uint8_t ui_state;
	uint8_t important;
	uint8_t has_link;
	uint8_t reserved;
	df_search link;
} df_media_prop_record;

static const ui_field media_prop_fields[] =
	{{.use = UI_USE_KEY, .type = UI_TYPE_U64, .at = offsetof(df_media_prop_record, key)},
     {.use = UI_USE_TITLE, .type = UI_TYPE_STRING, .at = offsetof(df_media_prop_record, label)},
     {.use = UI_USE_COLUMN, .type = UI_TYPE_STRING, .at = offsetof(df_media_prop_record, value)},
     {.use = UI_USE_ICON, .type = UI_TYPE_U32, .at = offsetof(df_media_prop_record, icon)},
     {.use = UI_USE_GROUP, .type = UI_TYPE_U32, .at = offsetof(df_media_prop_record, group), .flags = UI_FIELD_HIDDEN},
     {.use = UI_USE_LINK, .type = UI_TYPE_BOOL, .at = offsetof(df_media_prop_record, has_link)},
     {.use = UI_USE_STATE, .type = UI_TYPE_U8, .at = offsetof(df_media_prop_record, ui_state)}};

/* ---- Media view block & state -------------------------------------------------------------------------------- */

typedef struct df_media_view_block
{
	ui_view view;
	ui_box_state root_dock;
	ui_switch_state root_switch;

	/* Picture mode */
	ui_box_state pic_dock;
	ui_switch_state pic_switch;
	ui_viewer_state pic_viewer;
	ui_video_state pic_video;
	ui_framebuffer_state pic_c64_frame;
	ui_canvas_state pic_c64;

	ui_box_state pic_overlay_row;
	ui_button_state pic_left_arrow;
	ui_properties_state pic_overlay_props;
	ui_label_state pic_overlay_desc;
	char pic_overlay_desc_buf[DF_MESSAGE_CAP];
	ui_button_state pic_right_arrow;

	ui_box_state pic_transport;
	ui_button_state pic_play_pause;
	ui_button_state pic_options;
	ui_label_state pic_time;
	char pic_time_buf[64];
	ui_slider_state pic_scrubber;
	ui_canvas_state pic_look_mark;
	ui_progress_state pic_slideshow_progress;

	ui_canvas_state overlay_bar;
	ui_canvas_state overlay_tags_above;
	ui_button_state overlay_play_pause;
	ui_label_state overlay_time;
	ui_canvas_state overlay_look_mark;
	ui_slider_state overlay_scrubber;
	ui_label_state overlay_name;
	char overlay_name_buf[DF_PATH_CAP];
	ui_canvas_state overlay_tags;
	ui_button_state overlay_zoom;
	ui_button_state overlay_options;
	ui_button_state overlay_to_clips;
	ui_button_state overlay_exit;

	/* Stack mode */
	ui_box_state stack_row;
	ui_button_state stack_left_arrow;
	ui_box_state stack_col;
	ui_canvas_state stack_monitor;
	ui_list_state stack_archive;
	ui_properties_state stack_props;
	ui_label_state stack_desc;
	char stack_desc_buf[DF_MESSAGE_CAP];
	ui_button_state stack_right_arrow;
} df_media_view_block;

typedef struct df_media_view_state
{
	df_media_view_block block;
	df_view_state* model;
	df_array props; /* df_media_prop_record */
	uint32_t props_generation;
	uint32_t active_kind; /* df_media_presentation_kind */
	uint32_t props_target;
	uint32_t scrub_display_generation;
	uint32_t scrub_av_generation;
	uint32_t scrubber_id;
	bool scrub_target_set;
	bool overlay_active;
	bool overlay_visible;
	bool overlay_can_play;
	bool overlay_tags_inline; /* the tags fit in the line with the name */
	bool pointer_known;       /* pointer is where the cursor was when it last counted as moved */
	ld_pointf pointer;        /* in the view, in dips */
	ld_pointf pointer_now;    /* where it is */
	dd_string overlay_file;   /* the file's whole name, interned; the bar's label is it without the extension */
	df_array overlay_tags;    /* dd_string, interned */
	df_tag_chips overlay_chips;
	ld_sizef port;        /* the photo viewer's pixels the picture was last laid out in */
	float wheel;          /* notches turned towards the next item, less those taken */
	df_zoom_nav zoom_nav; /* over the photo viewer */
	df_media_monitor_state monitor;
	df_c64_picture_state c64_picture;
} df_media_view_state;

/* ---- Secondary-screen presentation view block & state -------------------------------------------------------- */

typedef struct df_presentation_view_block
{
	ui_view view;
	ui_switch_state pres_switch;
	ui_viewer_state pres_viewer;
	ui_video_state pres_video;
	ui_canvas_state pres_monitor;
	ui_label_state pres_caption;
	char pres_caption_buf[DF_LINE_CAP];
	ui_button_state pres_close;
} df_presentation_view_block;

typedef struct df_presentation_view_state
{
	df_presentation_view_block block;
	df_view_state* model;
	uint32_t active_kind;
	double pointer_moved_at;
	bool close_shown;
	ld_size extent;       /* the other screen's client area, in dips */
	ld_sizef port;        /* the viewer's pixels the picture was last laid out in */
	df_zoom_nav zoom_nav; /* over the viewer: the other screen's scale */
	df_media_monitor_state monitor;
} df_presentation_view_state;

/* ---- View definitions ---------------------------------------------------------------------------------------- */

/* Not constant: the bar's name and tags are given their widths as it is fitted. */
static ui_def media_def[] = {
	{.kind = UI_DOCK, .children = 2, .flags = UI_POINTER, .state = offsetof(df_media_view_block, root_dock)},
     {.kind = UI_ROW,
      .children = 5,
      .id = ID_PIC_TRANSPORT,
      .dock = UI_BOTTOM,
      .pad = 8,
      .gap = 8,
      .align = UI_ALIGN_CENTRE,
      .flags = UI_PANEL | UI_HIDDEN,
      .state = offsetof(df_media_view_block, pic_transport)},
     {.kind = UI_BUTTON,
      .id = ID_PIC_PLAY_PAUSE,
      .width = 32,
      .style = UI_BUTTON_ICON,
      .icon = DF_ICON_PLAY,
      .state = offsetof(df_media_view_block, pic_play_pause)},
     {.kind = UI_LABEL,
      .id = ID_PIC_TIME,
      .style = UI_TEXT_SMALL,
      .state = offsetof(df_media_view_block, pic_time),
      .buffer = offsetof(df_media_view_block, pic_time_buf),
      .capacity = sizeof(((df_media_view_block*)0)->pic_time_buf)},
	{.kind = UI_DOCK, .children = 2, .grow = 1},
	{.kind = UI_CANVAS, .id = ID_PIC_LOOK_MARK, .dock = UI_OVER, .state = offsetof(df_media_view_block, pic_look_mark)},
     {.kind = UI_SLIDER,
      .id = ID_PIC_SCRUBBER,
      .style = UI_SLIDER_TIMELINE,
     .dock = UI_FILL,
      .flags = UI_TOOLTIP,
      .min = 0.0,
      .max = 1000.0,
      .step = 1.0,
      .state = offsetof(df_media_view_block, pic_scrubber)},
     {.kind = UI_BUTTON,
      .id = ID_PIC_OPTIONS,
      .label = DF_T_COMMAND_PLAYBACK_MENU,
      .style = UI_BUTTON_MENU,
      .icon = DF_ICON_MEDIA_OPTIONS,
      .group = DF_MENU_PLAYBACK,
      .state = offsetof(df_media_view_block, pic_options)},
     {.kind = UI_PROGRESS,
      .id = ID_PIC_SLIDESHOW_PROGRESS,
      .width = 64,
      .max = 1000.0,
      .flags = UI_HIDDEN,
      .state = offsetof(df_media_view_block, pic_slideshow_progress)},

     {.kind = UI_SWITCH,
      .children = 2,
      .id = ID_MEDIA_ROOT_SWITCH,
      .dock = UI_FILL,
      .flags = UI_FOCUSABLE,
      .state = offsetof(df_media_view_block, root_switch)},

     /* Child 0: Picture fullscreen */
     {.kind = UI_DOCK, .children = 3, .id = ID_PIC_DOCK, .state = offsetof(df_media_view_block, pic_dock)},
     {.kind = UI_ROW,
      .children = 4,
      .id = ID_PIC_OVERLAY_ROW,
      .dock = UI_BOTTOM,
      .pad = 12,
      .gap = 12,
      .align = UI_ALIGN_END | UI_JUSTIFY_BETWEEN,
      .state = offsetof(df_media_view_block, pic_overlay_row)},
     {.kind = UI_BUTTON,
      .id = ID_PIC_LEFT_ARROW,
      .width = 44,
      .height = 64,
      .style = UI_BUTTON_ICON,
      .icon = DF_ICON_LEFT,
      .command = DF_CMD_BROWSE_PREVIOUS_ITEM,
      .state = offsetof(df_media_view_block, pic_left_arrow)},
     {.kind = UI_PROPERTIES,
      .id = ID_PIC_OVERLAY_PROPS,
      .min_width = 360,
      .max_width = 560,
      .max_height = 240,
      .flags = UI_PANEL,
      .state = offsetof(df_media_view_block, pic_overlay_props)},
     {.kind = UI_LABEL,
      .id = ID_PIC_OVERLAY_DESC,
      .min_width = 220,
      .max_width = 420,
      .max_height = 220,
      .pad = 8,
      .flags = UI_PANEL | UI_WRAP | UI_SELECTABLE | UI_HIDDEN,
      .state = offsetof(df_media_view_block, pic_overlay_desc),
      .buffer = offsetof(df_media_view_block, pic_overlay_desc_buf),
      .capacity = sizeof(((df_media_view_block*)0)->pic_overlay_desc_buf)},
     {.kind = UI_BUTTON,
      .id = ID_PIC_RIGHT_ARROW,
      .width = 44,
      .height = 64,
      .style = UI_BUTTON_ICON,
      .icon = DF_ICON_RIGHT,
      .command = DF_CMD_BROWSE_NEXT_ITEM,
      .state = offsetof(df_media_view_block, pic_right_arrow)},

     {.kind = UI_SWITCH,
      .children = 3,
      .id = ID_PIC_SWITCH,
      .dock = UI_FILL,
      .state = offsetof(df_media_view_block, pic_switch)},
     {.kind = UI_VIEWER,
      .id = ID_PIC_VIEWER,
      .style = UI_VIEWER_CLICK_ZOOM | UI_VIEWER_WHEEL_PASS,
      .flags = UI_FOCUSABLE,
      .state = offsetof(df_media_view_block, pic_viewer)},
     {.kind = UI_VIDEO, .id = ID_PIC_VIDEO, .state = offsetof(df_media_view_block, pic_video)},
     {.kind = UI_DOCK, .children = 2, .gap = 4},
     {.kind = UI_CANVAS,
      .id = ID_PIC_C64,
      .dock = UI_BOTTOM,
      .height = 36,
      .flags = UI_FOCUSABLE,
      .state = offsetof(df_media_view_block, pic_c64)},
     {.kind = UI_FRAMEBUFFER,
      .id = ID_PIC_C64_FRAME,
      .dock = UI_FILL,
      .state = offsetof(df_media_view_block, pic_c64_frame)},

     /* The bar lies over the picture and takes no space from it; what has no state here takes no pointer either. */
     {.kind = UI_DOCK, .children = 1, .dock = UI_OVER},
     {.kind = UI_DOCK, .children = 2, .dock = UI_BOTTOM},
     {.kind = UI_CANVAS,
      .id = ID_OVERLAY_BAR,
      .dock = UI_OVER,
      .flags = UI_HIDDEN | UI_DECORATIVE,
      .motion = UI_MOTION_FADE,
      .duration = DF_MEDIA_OVERLAY_FADE_MS,
      .state = offsetof(df_media_view_block, overlay_bar)},
     {.kind = UI_COLUMN, .children = 2, .dock = UI_FILL, .pad = OVERLAY_PAD, .gap = 6},
     {.kind = UI_CANVAS,
      .id = ID_OVERLAY_TAGS_ABOVE,
      .flags = UI_HIDDEN,
      .motion = UI_MOTION_FADE,
      .duration = DF_MEDIA_OVERLAY_FADE_MS,
      .state = offsetof(df_media_view_block, overlay_tags_above)},
     {.kind = UI_ROW, .children = 9, .gap = OVERLAY_GAP},
     {.kind = UI_BUTTON,
      .id = ID_OVERLAY_PLAY_PAUSE,
      .width = OVERLAY_BUTTON,
      .style = UI_BUTTON_ICON,
      .icon = DF_ICON_PLAY,
      .align = UI_ALIGN_CENTRE,
      .flags = UI_HIDDEN,
      .motion = UI_MOTION_FADE,
      .duration = DF_MEDIA_OVERLAY_FADE_MS,
      .state = offsetof(df_media_view_block, overlay_play_pause)},
     {.kind = UI_LABEL,
      .id = ID_OVERLAY_TIME,
      .style = UI_TEXT_SMALL,
      .align = UI_ALIGN_CENTRE,
      .flags = UI_HIDDEN,
      .motion = UI_MOTION_FADE,
      .duration = DF_MEDIA_OVERLAY_FADE_MS,
      .state = offsetof(df_media_view_block, overlay_time),
      .buffer = offsetof(df_media_view_block, pic_time_buf),
      .capacity = sizeof(((df_media_view_block*)0)->pic_time_buf)},
     {.kind = UI_DOCK, .children = 2, .grow = 1, .align = UI_ALIGN_CENTRE},
     {.kind = UI_CANVAS,
      .id = ID_OVERLAY_LOOK_MARK,
      .dock = UI_OVER,
      .flags = UI_HIDDEN,
      .motion = UI_MOTION_FADE,
      .duration = DF_MEDIA_OVERLAY_FADE_MS,
      .state = offsetof(df_media_view_block, overlay_look_mark)},
     {.kind = UI_SLIDER,
      .id = ID_OVERLAY_SCRUBBER,
      .style = UI_SLIDER_TIMELINE,
      .dock = UI_FILL,
      .flags = UI_HIDDEN | UI_TOOLTIP,
      .max = 1000.0,
      .step = 1.0,
      .motion = UI_MOTION_FADE,
      .duration = DF_MEDIA_OVERLAY_FADE_MS,
      .state = offsetof(df_media_view_block, overlay_scrubber)},
     {.kind = UI_LABEL,
      .id = ID_OVERLAY_NAME,
      .align = UI_ALIGN_CENTRE,
      .flags = UI_HIDDEN | UI_TOOLTIP,
      .motion = UI_MOTION_FADE,
      .duration = DF_MEDIA_OVERLAY_FADE_MS,
      .state = offsetof(df_media_view_block, overlay_name),
      .buffer = offsetof(df_media_view_block, overlay_name_buf),
      .capacity = sizeof(((df_media_view_block*)0)->overlay_name_buf)},
     {.kind = UI_CANVAS,
      .id = ID_OVERLAY_TAGS,
      .align = UI_ALIGN_CENTRE,
      .flags = UI_HIDDEN,
      .motion = UI_MOTION_FADE,
      .duration = DF_MEDIA_OVERLAY_FADE_MS,
      .state = offsetof(df_media_view_block, overlay_tags)},
     {.kind = UI_BUTTON,
      .id = ID_OVERLAY_ZOOM,
      .width = OVERLAY_BUTTON,
      .label = DF_T_COMMAND_ZOOM_PRESETS,
      .style = UI_BUTTON_MENU,
      .icon = DF_ICON_ZOOM_IN,
      .group = DF_MENU_ZOOM,
      .align = UI_ALIGN_CENTRE,
      .flags = UI_HIDDEN | UI_TOOLTIP | UI_BUTTON_ICON_ONLY,
      .motion = UI_MOTION_FADE,
      .duration = DF_MEDIA_OVERLAY_FADE_MS,
      .state = offsetof(df_media_view_block, overlay_zoom)},
     {.kind = UI_BUTTON,
      .id = ID_OVERLAY_OPTIONS,
      .width = OVERLAY_BUTTON,
      .label = DF_T_COMMAND_PLAYBACK_MENU,
      .style = UI_BUTTON_MENU,
      .icon = DF_ICON_MEDIA_OPTIONS,
      .group = DF_MENU_PLAYBACK,
      .align = UI_ALIGN_CENTRE,
      .flags = UI_HIDDEN | UI_TOOLTIP | UI_BUTTON_ICON_ONLY,
      .motion = UI_MOTION_FADE,
      .duration = DF_MEDIA_OVERLAY_FADE_MS,
      .state = offsetof(df_media_view_block, overlay_options)},
     {.kind = UI_BUTTON,
      .id = ID_OVERLAY_TO_CLIPS,
      .label = DF_T_FULL_SCREEN_TO_CLIPS,
      .align = UI_ALIGN_CENTRE,
      .flags = UI_HIDDEN | UI_TOOLTIP,
      .motion = UI_MOTION_FADE,
      .duration = DF_MEDIA_OVERLAY_FADE_MS,
      .state = offsetof(df_media_view_block, overlay_to_clips)},
     {.kind = UI_BUTTON,
      .id = ID_OVERLAY_EXIT,
      .width = OVERLAY_BUTTON,
      .label = DF_T_COMMAND_FULLSCREEN,
      .style = UI_BUTTON_ICON,
      .icon = DF_ICON_FULLSCREEN_EXIT,
      .command = DF_CMD_VIEW_FULLSCREEN,
      .align = UI_ALIGN_CENTRE,
      .flags = UI_HIDDEN | UI_TOOLTIP,
      .motion = UI_MOTION_FADE,
      .duration = DF_MEDIA_OVERLAY_FADE_MS,
      .state = offsetof(df_media_view_block, overlay_exit)},

     /* Child 1: Centred stack of panels */
     {.kind = UI_ROW,
      .children = 3,
      .id = ID_STACK_ROW,
      .pad = 12,
      .gap = 12,
      .align = UI_ALIGN_CENTRE | UI_JUSTIFY_CENTRE,
      .state = offsetof(df_media_view_block, stack_row)},
     {.kind = UI_BUTTON,
      .id = ID_STACK_LEFT_ARROW,
      .width = 44,
      .height = 64,
      .style = UI_BUTTON_ICON,
      .icon = DF_ICON_LEFT,
      .command = DF_CMD_BROWSE_PREVIOUS_ITEM,
      .state = offsetof(df_media_view_block, stack_left_arrow)},
     {.kind = UI_COLUMN,
      .children = 4,
      .id = ID_STACK_COL,
      .width = DF_MEDIA_STACK_MAX_WIDTH,
      .max_width = DF_MEDIA_STACK_MAX_WIDTH,
      .gap = 8,
      .state = offsetof(df_media_view_block, stack_col)},
     {.kind = UI_CANVAS,
      .id = ID_STACK_MONITOR,
      .min_height = DF_STACK_MONITOR_MIN_HEIGHT,
      .flags = UI_PANEL,
      .state = offsetof(df_media_view_block, stack_monitor)},
     {.kind = UI_LIST,
      .id = ID_STACK_ARCHIVE,
      .min_height = 160,
      .flags = UI_PANEL | UI_HIDDEN,
      .state = offsetof(df_media_view_block, stack_archive)},
     {.kind = UI_PROPERTIES,
      .id = ID_STACK_PROPS,
      .max_height = 400,
      .flags = UI_PANEL,
      .state = offsetof(df_media_view_block, stack_props)},
     {.kind = UI_LABEL,
      .id = ID_STACK_DESC,
      .max_height = DF_STACK_DESCRIPTION_MAX_HEIGHT,
      .pad = 8,
      .flags = UI_PANEL | UI_WRAP | UI_SELECTABLE | UI_HIDDEN,
      .state = offsetof(df_media_view_block, stack_desc),
      .buffer = offsetof(df_media_view_block, stack_desc_buf),
      .capacity = sizeof(((df_media_view_block*)0)->stack_desc_buf)},
     {.kind = UI_BUTTON,
      .id = ID_STACK_RIGHT_ARROW,
      .width = 44,
      .height = 64,
      .style = UI_BUTTON_ICON,
      .icon = DF_ICON_RIGHT,
      .command = DF_CMD_BROWSE_NEXT_ITEM,
      .state = offsetof(df_media_view_block, stack_right_arrow)}};

/* Close floats over the picture's top right, so showing it as the pointer moves never moves the picture; the zoom
   navigator lies below it. */
enum
{
	PRES_CLOSE_DIP = 36
};

static const ui_def presentation_def[] =
	{{.kind = UI_DOCK, .children = 3, .flags = UI_POINTER},
     {.kind = UI_LABEL,
      .id = ID_PRES_CAPTION,
      .dock = UI_BOTTOM,
      .pad = 8,
      .style = UI_TEXT_HEADING,
      .motion = UI_MOTION_FADE,
      .flags = UI_HIDDEN,
      .state = offsetof(df_presentation_view_block, pres_caption),
      .buffer = offsetof(df_presentation_view_block, pres_caption_buf),
      .capacity = sizeof(((df_presentation_view_block*)0)->pres_caption_buf)},
     {.kind = UI_SWITCH,
      .children = 3,
      .id = ID_PRES_SWITCH,
      .dock = UI_FILL,
      .state = offsetof(df_presentation_view_block, pres_switch)},
     {.kind = UI_VIEWER,
      .id = ID_PRES_VIEWER,
      .style = UI_VIEWER_CLICK_ZOOM | UI_VIEWER_WHEEL_ZOOM,
      .state = offsetof(df_presentation_view_block, pres_viewer)},
     {.kind = UI_VIDEO, .id = ID_PRES_VIDEO, .state = offsetof(df_presentation_view_block, pres_video)},
     {.kind = UI_CANVAS, .id = ID_PRES_MONITOR, .state = offsetof(df_presentation_view_block, pres_monitor)},
     {.kind = UI_ROW, .children = 1, .dock = UI_OVER, .align = UI_JUSTIFY_END},
     {.kind = UI_BUTTON,
      .id = ID_PRES_CLOSE,
      .width = PRES_CLOSE_DIP,
      .height = PRES_CLOSE_DIP,
      .align = UI_ALIGN_START,
      .style = UI_BUTTON_ICON,
      .icon = DF_ICON_CLOSE,
      .motion = UI_MOTION_FADE,
      .flags = UI_HIDDEN,
      .state = offsetof(df_presentation_view_block, pres_close)}};

/* The views' rows are their own from the start: their controls take updates before any window shows them. */
static df_media_view_state media_state = {
	.block = {.view = {.def = media_def,
                       .count = (uint32_t)(sizeof media_def / sizeof media_def[0]),
                       .size = (uint32_t)sizeof(df_media_view_block),
                       .name = DD_STR("media")}},
};

static df_presentation_view_state pres_state = {
	.block = {.view = {.def = presentation_def,
                       .count = (uint32_t)(sizeof presentation_def / sizeof presentation_def[0]),
                       .size = (uint32_t)sizeof(df_presentation_view_block),
                       .name = DD_STR("presentation")}},
};

/* ---- Helpers ------------------------------------------------------------------------------------------------- */

static inline bool df_display_is_comparison(const df_display_state* d)
{
	return df_display_state_is_comparison(d);
}

static inline bool df_display_is_zoom_mode(const df_display_state* d)
{
	return df_display_state_is_zoom_mode(d);
}

static inline draw_texture_ref df_display_primary_texture(const df_display_state* d)
{
	if (d == NULL || d->selected_texture1 == NULL)
	{
		return (draw_texture_ref){0};
	}
	return d->selected_texture1->vid_tex.generation != 0 ? d->selected_texture1->vid_tex : d->selected_texture1->tex;
}

static inline ld_size df_display_primary_size(const df_display_state* d)
{
	return (d != NULL && d->selected_texture1 != NULL) ? d->selected_texture1->display_dimensions : (ld_size){0, 0};
}

static inline bool df_display_is_pending(const df_display_state* d)
{
	return d != NULL && d->selected_texture1 != NULL && d->selected_texture1->loading_packed;
}

static void sync_video_frame(ui_view* view, uint32_t id, ui_video_state* video, const df_display_state* d)
{
	df_view_sync_video(video, d);
	ui_update(view, id);
}

void df_view_media_video_frame_changed(const df_display_state* d, bool fullscreen, bool presentation)
{
	if (fullscreen && media_state.active_kind == DF_MEDIA_PRES_VIDEO)
	{
		sync_video_frame(&media_state.block.view, ID_PIC_VIDEO, &media_state.block.pic_video, d);
	}
	if (presentation && pres_state.active_kind == DF_MEDIA_PRES_VIDEO)
	{
		sync_video_frame(&pres_state.block.view, ID_PRES_VIDEO, &pres_state.block.pres_video, d);
	}
}

static inline double df_display_playback_pos(const df_display_state* d)
{
	return df_display_state_playback_position(d, df_av_now()) - df_display_state_media_start(d);
}

static inline double df_display_playback_duration(const df_display_state* d)
{
	return df_display_state_media_end(d) - df_display_state_media_start(d);
}

static inline int32_t df_display_slideshow_pos(const df_display_state* d)
{
	return df_display_state_slideshow_pos(d);
}

static df_view_state* get_media_model(void)
{
	return media_state.model != NULL ? media_state.model : df_view_state_instance();
}

/* The photo laid out in its viewer's pixels as they are now, and the viewer from that layout: an inspect decodes the
   photo whole, as zoom mode does. */
static void sync_picture(df_view_state* s, df_display_state* d)
{
	const df_zoom_view_state* zs = df_display_is_comparison(d) ? &d->comparison_zoom.primary
	                                                           : &s->common_display_state.zoom;
	const float scale = media_state.block.view.scale > 0.0f ? media_state.block.view.scale : 1.0f;
	media_state.port = df_view_viewer_port(&media_state.block.view, &media_state.block.pic_viewer.control);
	df_display_state_layout_pictures(d, s, zs, media_state.port, 2.0f * scale,
	                                 ui_viewer_inspecting(&media_state.block.view, ID_PIC_VIEWER), pf_textures());
	df_view_sync_viewer(&media_state.block.pic_viewer, d, zs, df_display_state_zoom_fit_scale(d, DF_ZOOM_PANE_PRIMARY),
	                    df_view_projected_panorama(s, d));
	df_zoom_nav_sync(&media_state.zoom_nav, &media_state.block.view, ID_PIC_VIEWER, &media_state.block.pic_viewer, s,
	                 false, 0.0f);
	ui_update(&media_state.block.view, ID_PIC_VIEWER);
}

/* The other screen's viewer in pixels: its bounds once laid out, else the screen's client area. */
static ld_sizef presentation_port(void)
{
	const ui_control* ctl = &pres_state.block.pres_viewer.control;
	if ((ctl->bounds.width > 0.0f && ctl->bounds.height > 0.0f) || pres_state.extent.width <= 0 ||
	    pres_state.extent.height <= 0)
	{
		return df_view_viewer_port(&pres_state.block.view, ctl);
	}
	const float scale = pres_state.block.view.scale > 0.0f ? pres_state.block.view.scale : 1.0f;
	return (ld_sizef){floorf((float)pres_state.extent.width * scale + 0.5f),
	                  floorf((float)pres_state.extent.height * scale + 0.5f)};
}

/* The other screen's picture at that screen's own zoom, laid out and decoded for its pixels; a panorama shows flat. */
static void sync_presentation_picture(df_view_state* s, df_display_state* d)
{
	df_zoom_view_state* oz = &s->common_display_state.other_zoom;
	const float scale = pres_state.block.view.scale > 0.0f ? pres_state.block.view.scale : 1.0f;
	pres_state.port = presentation_port();
	df_display_state_layout_other_screen(d, oz, pres_state.port, 2.0f * scale,
	                                     ui_viewer_inspecting(&pres_state.block.view, ID_PRES_VIEWER), pf_textures());
	df_view_sync_viewer(&pres_state.block.pres_viewer, d, oz, df_display_state_other_zoom_fit_scale(d), NULL);
	df_zoom_nav_sync(&pres_state.zoom_nav, &pres_state.block.view, ID_PRES_VIEWER, &pres_state.block.pres_viewer, s,
	                 true, (float)PRES_CLOSE_DIP);
	ui_update(&pres_state.block.view, ID_PRES_VIEWER);
}

static bool port_moved(ld_sizef was, ld_sizef now)
{
	return now.width > 0.0f && now.height > 0.0f &&
	       (fabsf(now.width - was.width) > 0.5f || fabsf(now.height - was.height) > 0.5f);
}

/* The photo's viewer grows and shrinks as the overlay row and the transport hide and show, which RESIZED does not
   tell: the picture is laid out again for its new pixels. */
static void follow_picture_port(df_view_state* s)
{
	df_display_state* d = s->display;
	if (d == NULL || media_state.block.root_switch.shown != 0u || media_state.block.pic_switch.shown != 0u ||
	    media_state.block.pic_viewer.control.bounds.width <= 0.0f)
	{
		return;
	}
	if (port_moved(media_state.port,
	               df_view_viewer_port(&media_state.block.view, &media_state.block.pic_viewer.control)))
	{
		sync_picture(s, d);
	}
}

/* As the photo's viewer: the other screen's moves as its caption shows and hides. */
static void follow_presentation_port(df_view_state* s)
{
	if (s == NULL || s->display == NULL || pres_state.block.pres_switch.shown != 0u ||
	    pres_state.block.pres_viewer.control.bounds.width <= 0.0f)
	{
		return;
	}
	if (port_moved(pres_state.port, presentation_port()))
	{
		sync_presentation_picture(s, s->display);
	}
}

/* The size the platform reports for the other screen, in dips, while its view has not been laid out. */
static ld_size presentation_screen_extent(void)
{
	pf_window_info wi = {0};
	if (pf_window_get(DF_WINDOW_OTHER_SCREEN, &wi) != DD_OK || wi.size.width <= 0 || wi.size.height <= 0)
	{
		return (ld_size){0, 0};
	}
	const double scale = wi.scale > 0.0 ? wi.scale : 1.0;
	return (ld_size){df_round_i32((double)wi.size.width / scale), df_round_i32((double)wi.size.height / scale)};
}

static bool fullscreen_scrub_target_is_current(const df_view_state* s)
{
	return media_state.scrub_target_set && s != NULL && s->display != NULL &&
	       media_state.scrub_display_generation == s->display_generation &&
	       media_state.scrub_av_generation == s->display->av_generation;
}

static void cancel_fullscreen_scrub(void)
{
	ui_view* view = &media_state.block.view;
	media_state.scrub_target_set = false;
	/* Capture loss commits a live drag, possibly after this callback has returned. Cancel the drag first. */
	media_state.block.pic_scrubber.dragging = 0;
	media_state.block.overlay_scrubber.dragging = 0;
	if (view->window != NULL && (view->capture == ID_PIC_SCRUBBER || view->capture == ID_OVERLAY_SCRUBBER))
	{
		const ui_input lost = {.kind = UI_IN_CAPTURE_LOST};
		(void)ui_window_input(view->window, &lost);
	}
}

static void fullscreen_overlay_timer(uint32_t timer, uint32_t ms)
{
	ui_view* view = &media_state.block.view;
	if (ui_view_shown(view))
	{
		const dd_status status = ui_view_timer(view, timer, ms);
		if (status != DD_OK)
		{
			df_log(df_cs("fullscreen overlay timer"), dd_status_name(status));
		}
	}
}

static void set_overlay_leaf(uint32_t id, bool show)
{
	ui_view* view = &media_state.block.view;
	ui_show(view, id, show);
	if (!df_render_animations_enabled())
	{
		ui_control* control = ui_state(view, id);
		control->motion = 0;
	}
}

static void sync_overlay_visibility(void)
{
	const bool show = media_state.overlay_active && media_state.overlay_visible;
	const bool transport = show && media_state.overlay_can_play;
	const bool tags = show && media_state.overlay_tags.count != 0;
	set_overlay_leaf(ID_OVERLAY_BAR, show);
	set_overlay_leaf(ID_OVERLAY_TAGS_ABOVE, tags && !media_state.overlay_tags_inline);
	set_overlay_leaf(ID_OVERLAY_PLAY_PAUSE, transport);
	set_overlay_leaf(ID_OVERLAY_TIME, transport && media_state.block.view.bounds.width >= (float)OVERLAY_TIME_FROM);
	set_overlay_leaf(ID_OVERLAY_SCRUBBER, transport);
	set_overlay_leaf(ID_OVERLAY_LOOK_MARK, transport);
	set_overlay_leaf(ID_OVERLAY_NAME, show && media_state.block.overlay_name_buf[0] != '\0');
	set_overlay_leaf(ID_OVERLAY_TAGS, tags && media_state.overlay_tags_inline);
	set_overlay_leaf(ID_OVERLAY_ZOOM, show && media_state.active_kind == DF_MEDIA_PRES_PHOTO);
	set_overlay_leaf(ID_OVERLAY_OPTIONS, transport);
	set_overlay_leaf(ID_OVERLAY_TO_CLIPS, show && df_view_state_instance()->full_screen_from_faces);
	set_overlay_leaf(ID_OVERLAY_EXIT, show);
}

static ui_def* media_def_of(uint32_t id)
{
	for (size_t i = 0; i < sizeof media_def / sizeof media_def[0]; ++i)
	{
		if (media_def[i].id == id)
		{
			return &media_def[i];
		}
	}
	return NULL;
}

/* Purpose: how wide a line of the window's own text is, in dips, rounded up. */
static float overlay_text_width(dd_string text, float scale)
{
	draw_text_cache* cache = pf_text_cache();
	const draw_font font = cache != NULL ? df_window_body_font(cache, scale) : 0;
	return font != 0 ? ceilf((float)df_monitor_measure_text(cache, font, DRAW_TEXT_SINGLE_LINE, text, 0).width / scale)
	                 : 8.0f * (float)text.len;
}

/* Purpose: puts as much of the name as fits in width into the bar's label, with an ellipsis where it is cut. */
static void shorten_overlay_name(dd_string name, float width, float scale)
{
	df_media_view_block* b = &media_state.block;
	const dd_slice_u8 out = dd_slice_of(b->overlay_name_buf, sizeof b->overlay_name_buf);
	(void)df_text_copy(out, name);
	if (4.0f + overlay_text_width(name, scale) <= width)
	{
		return;
	}
	static const char dots[] = "\xE2\x80\xA6";
	size_t fits = 0;
	size_t over = df_min_size(name.len, sizeof b->overlay_name_buf - sizeof dots);
	while (over - fits > 1)
	{
		const size_t middle = fits + (over - fits) / 2;
		memcpy(b->overlay_name_buf, name.p, middle);
		memcpy(b->overlay_name_buf + middle, dots, sizeof dots);
		if (4.0f + overlay_text_width(df_cs(b->overlay_name_buf), scale) <= width)
		{
			fits = middle;
		}
		else
		{
			over = middle;
		}
	}
	while (fits > 0 && (name.p[fits] & 0xC0u) == 0x80u)
	{
		--fits; /* not through the middle of a character */
	}
	memcpy(b->overlay_name_buf, name.p, fits);
	memcpy(b->overlay_name_buf + fits, dots, sizeof dots);
}

/* Purpose: shares the bar's one line out. The progress bar takes what is left, a quarter of the width at least; tags
   that do not fit beside the whole name go on a line of their own above, and only then is the name shortened. */
static void fit_overlay(void)
{
	ui_view* view = &media_state.block.view;
	const float width = view->bounds.width;
	if (!media_state.overlay_active || width <= 0.0f)
	{
		return;
	}
	const float scale = view->scale > 0.0f ? view->scale : 1.0f;
	const float button = (float)(OVERLAY_BUTTON + OVERLAY_GAP);
	float taken = 2.0f * (float)OVERLAY_PAD + (float)OVERLAY_BUTTON; /* the edges, and the way out */
	float seek = 0.0f;
	if (media_state.overlay_can_play)
	{
		taken += 2.0f * button + (float)OVERLAY_GAP;
		taken += width >= (float)OVERLAY_TIME_FROM
		             ? (float)OVERLAY_GAP + overlay_text_width(df_cs(media_state.block.pic_time_buf), scale)
		             : 0.0f;
		seek = fmaxf((float)OVERLAY_SEEK_MIN, width * 0.25f);
	}
	taken += media_state.active_kind == DF_MEDIA_PRES_PHOTO ? button : 0.0f;
	if (df_view_state_instance()->full_screen_from_faces)
	{
		taken += 40.0f + overlay_text_width(df_tt(DF_T_FULL_SCREEN_TO_CLIPS), scale);
	}
	const float room = width - taken - seek - (float)OVERLAY_GAP;
	const dd_view_string tags = {(const dd_string*)media_state.overlay_tags.p, media_state.overlay_tags.count};
	const dd_string stem = df_path_stem(media_state.overlay_file);
	const float name = 4.0f + overlay_text_width(stem, scale);
	const float boxes = df_tag_chips_line_width(tags, scale);
	const bool in_line = tags.len != 0 && name + (float)OVERLAY_GAP + boxes <= room;
	const float most = fmaxf((float)OVERLAY_NAME_MIN, in_line ? name : fminf(name, room));

	media_state.overlay_tags_inline = in_line;
	shorten_overlay_name(stem, most, scale);
	media_def_of(ID_OVERLAY_NAME)->max_width = (int16_t)fminf(ceilf(most), (float)INT16_MAX);
	media_def_of(ID_OVERLAY_TAGS)->width = (int16_t)(in_line ? boxes : 0.0f);
	ui_update(view, ID_OVERLAY_NAME);
	if (tags.len != 0)
	{
		ui_canvas_state* canvas = in_line ? &media_state.block.overlay_tags : &media_state.block.overlay_tags_above;
		media_state.overlay_chips.width = in_line ? boxes : width - 2.0f * (float)OVERLAY_PAD;
		const dd_status status = df_tag_chips_set(&media_state.overlay_chips, canvas, tags, scale);
		if (status != DD_OK)
		{
			df_log(df_cs("full screen tags"), dd_status_name(status));
			df_array_clear(&media_state.overlay_tags);
		}
		canvas->wants = UI_CANVAS_SNAPSHOT; /* shown, not pressed: the picture beneath keeps the keyboard */
		canvas->cursor = UI_CURSOR_ARROW;
		ui_update(view, in_line ? ID_OVERLAY_TAGS : ID_OVERLAY_TAGS_ABOVE);
	}
}

static void reveal_overlay(void)
{
	media_state.overlay_visible = true;
	fit_overlay();
	sync_overlay_visibility();
	fullscreen_overlay_timer(DF_MEDIA_TIMER_REST, DF_MEDIA_OVERLAY_REST_MS);
}

/* Purpose: whether the bar is in use though the cursor is still: a seek, a menu open from it, or the name being read. */
static bool overlay_in_use(void)
{
	const df_media_view_block* b = &media_state.block;
	const ld_rectf name = b->overlay_name.control.bounds;
	const ld_pointf at = media_state.pointer_now;
	return b->view.capture == ID_OVERLAY_SCRUBBER || (b->overlay_options.control.live & UI_OPEN) != 0 ||
	       (b->overlay_zoom.control.live & UI_OPEN) != 0 ||
	       (media_state.pointer_known && at.x >= name.x && at.x < name.x + name.width && at.y >= name.y &&
	        at.y < name.y + name.height);
}

static void rest_overlay(void)
{
	fullscreen_overlay_timer(DF_MEDIA_TIMER_REST, 0);
	if (!media_state.overlay_active)
	{
		return;
	}
	if (overlay_in_use())
	{
		fullscreen_overlay_timer(DF_MEDIA_TIMER_REST, DF_MEDIA_OVERLAY_REST_MS);
		return;
	}
	cancel_fullscreen_scrub();
	media_state.overlay_visible = false;
	sync_overlay_visibility();
}

/* Purpose: whether the cursor was moved, by hand. A window also reports where the cursor is as it opens, changes size
   or shows something else under it, and a mouse on a shaking desk moves a dot: neither brings the bar back. */
static bool overlay_pointer_moved(ld_pointf at)
{
	media_state.pointer_now = at;
	const bool moved = media_state.pointer_known &&
	                   fabsf(at.x - media_state.pointer.x) + fabsf(at.y - media_state.pointer.y) >= 3.0f;
	if (moved || !media_state.pointer_known)
	{
		media_state.pointer = at;
		media_state.pointer_known = true;
	}
	return moved;
}

/* Purpose: the file's name and tags, for the bar. */
static void sync_overlay_facts(const df_view_state* s)
{
	df_media_view_block* b = &media_state.block;
	b->overlay_name_buf[0] = '\0';
	media_state.overlay_file = df_string_empty();
	if (media_state.overlay_tags.stride == 0)
	{
		df_array_init(&media_state.overlay_tags, sizeof(dd_string));
		media_state.overlay_tags.alloc = df_alloc_process();
	}
	df_array_clear(&media_state.overlay_tags);
	if (!media_state.overlay_active)
	{
		return;
	}
	const df_item* item = df_listing_find(&s->listing, s->display->item1_key);
	if (item == NULL)
	{
		return;
	}
	media_state.overlay_file = item->name;
	(void)df_text_copy(dd_slice_of(b->overlay_name_buf, sizeof b->overlay_name_buf), df_path_stem(item->name));
	const df_item_metadata* md = df_item_metadata_of(item);
	df_tag_set tags;
	df_tag_set_init(&tags);
	dd_status status = md != NULL ? df_tag_set_parse(&tags, md->tags) : DD_OK;
	for (size_t i = 0; status == DD_OK && i < df_tag_set_size(&tags); ++i)
	{
		const dd_string tag = df_intern(df_tag_set_at(&tags, i));
		status = df_array_append(&media_state.overlay_tags, dd_view_of(&tag, sizeof tag));
	}
	if (status != DD_OK)
	{
		df_log(df_cs("full screen tags"), dd_status_name(status));
	}
	df_tag_set_free(&tags);
}

static void sync_fullscreen_transport(df_view_state* s, bool compare_video, bool allowed)
{
	df_media_view_block* b = &media_state.block;
	df_display_state* d = s->display;
	const df_selection_status_result st = df_view_state_selection_status(s);
	const bool show = d != NULL && (compare_video || (allowed && st.can_play_media));
	const bool seekable = show && (compare_video || df_display_state_can_seek_steps(d));
	const uint32_t scrubber_id = media_state.overlay_active ? ID_OVERLAY_SCRUBBER : ID_PIC_SCRUBBER;
	ui_slider_state* slider = media_state.overlay_active ? &b->overlay_scrubber : &b->pic_scrubber;
	ui_button_state* play = media_state.overlay_active ? &b->overlay_play_pause : &b->pic_play_pause;
	media_state.overlay_can_play = media_state.overlay_active && show;
	if (!seekable || !fullscreen_scrub_target_is_current(s) || media_state.scrubber_id != scrubber_id)
	{
		cancel_fullscreen_scrub();
	}
	if (seekable)
	{
		media_state.scrub_display_generation = s->display_generation;
		media_state.scrub_av_generation = d->av_generation;
		media_state.scrub_target_set = true;
		media_state.scrubber_id = scrubber_id;
	}
	if (show)
	{
		play->checked = st.is_playing ? 1u : 0u;
		play->icon = st.is_playing ? DF_ICON_PAUSE : DF_ICON_PLAY;
		const double pos = df_display_playback_pos(d);
		const double dur = df_display_playback_duration(d);
		char pbuf[32];
		char dbuf[32];
		const dd_string ps = df_format_duration((int32_t)pos, dd_slice_of(pbuf, sizeof pbuf));
		const dd_string ds = df_format_duration((int32_t)dur, dd_slice_of(dbuf, sizeof dbuf));
		snprintf(media_state.block.pic_time_buf, sizeof media_state.block.pic_time_buf, "%.*s / %.*s", (int)ps.len,
		         (const char*)ps.p, (int)ds.len, (const char*)ds.p);
		if (compare_video)
		{
			df_display_state_compare_video_time(d, s,
			                                    dd_slice_of(media_state.block.pic_time_buf,
			                                                sizeof media_state.block.pic_time_buf));
		}
		double tracks[2] = {0};
		if (compare_video)
		{
			df_display_state_compare_video_durations(d, s, tracks);
		}
		const double length = compare_video ? fmax(tracks[0], tracks[1]) : dur;
		slider->wheel_step = length > 0.0 ? 1000.0 * df_setting()->seek_step / length : 0.0;
		for (size_t i = 0; i < 2; ++i)
		{
			slider->track_fraction[i] = length > 0.0 ? (float)(tracks[i] / length) : 0.0f;
		}
		if (slider->dragging == 0)
		{
			slider->value = compare_video ? (double)d->compare_video_pos
			                : dur > 0.0   ? df_clamp_f64((pos / dur) * 1000.0, 0.0, 1000.0)
			                              : 0.0;
		}
		df_media_timeline_hide_line(slider);
		ui_enable(&b->view, scrubber_id, seekable);
		ui_show(&media_state.block.view, ID_PIC_SLIDESHOW_PROGRESS, st.is_slideshow);
		if (st.is_slideshow)
		{
			media_state.block.pic_slideshow_progress.value = (double)df_display_slideshow_pos(d);
		}
		ui_update(&media_state.block.view, ID_PIC_TRANSPORT);
		if (media_state.overlay_active)
		{
			ui_update(&b->view, ID_OVERLAY_TIME);
			ui_update(&b->view, ID_OVERLAY_PLAY_PAUSE);
			ui_update(&b->view, ID_OVERLAY_SCRUBBER);
		}
	}
	ui_show(&media_state.block.view, ID_PIC_PLAY_PAUSE, !compare_video);
	ui_show(&media_state.block.view, ID_PIC_OPTIONS, !compare_video);
	ui_show(&media_state.block.view, ID_PIC_TRANSPORT, show && !media_state.overlay_active);
}

static void fit_stack_monitor(float view_height)
{
	const uint32_t kind = media_state.active_kind;
	float height = (float)DF_STACK_CONTENT_HEIGHT;
	if (kind == DF_MEDIA_PRES_SID || kind == DF_MEDIA_PRES_TRACKER || kind == DF_MEDIA_PRES_AUDIO)
	{
		height = (float)DF_STACK_MONITOR_HEIGHT;
		if (view_height > 0.0f)
		{
			height = fminf(height, view_height * (2.0f / 3.0f));
		}
	}
	/* The canvas measures at the stack's fixed width. */
	const float ratio = height / (float)DF_MEDIA_STACK_MAX_WIDTH;
	if (media_state.block.stack_monitor.height_per_width != ratio)
	{
		media_state.block.stack_monitor.height_per_width = ratio;
		ui_update(&media_state.block.view, ID_STACK_MONITOR);
	}
}

static void sync_media_view(df_view_state* s)
{
	df_display_state* d = s->display;
	const df_media_presentation pres = df_classify_media_presentation(s, d, true);
	const bool compare_video = d != NULL && d->is_compare_video;
	const bool is_stack = !pres.picture;
	const bool hide_overlay = d != NULL && (df_display_is_zoom_mode(d) || df_display_is_comparison(d));
	const bool overlay = d != NULL && df_display_state_is_one(d) && !hide_overlay &&
	                     (pres.kind == DF_MEDIA_PRES_PHOTO || pres.kind == DF_MEDIA_PRES_VIDEO);
	if (overlay != media_state.overlay_active)
	{
		cancel_fullscreen_scrub();
		media_state.overlay_active = overlay;
		media_state.overlay_visible = false; /* until the cursor moves */
		media_state.pointer_known = false;
		fullscreen_overlay_timer(DF_MEDIA_TIMER_REST, 0);
	}
	const uint32_t props_target = is_stack                    ? ID_STACK_PROPS
	                              : !hide_overlay && !overlay ? ID_PIC_OVERLAY_PROPS
	                                                          : 0;
	if (media_state.active_kind != (uint32_t)pres.kind)
	{
		df_media_monitor_clear(&media_state.monitor);
	}
	media_state.active_kind = (uint32_t)pres.kind;
	if (pres.kind != DF_MEDIA_PRES_C64_RUNNING)
	{
		df_c64_picture_clear(&media_state.c64_picture, &media_state.block.view, ID_PIC_C64_FRAME);
	}
	sync_fullscreen_transport(s, compare_video, is_stack ? pres.kind == DF_MEDIA_PRES_AUDIO : !hide_overlay);

	/* Compact selection panel rows */
	if (media_state.props.stride == 0)
	{
		df_array_init(&media_state.props, sizeof(df_media_prop_record));
		media_state.props.alloc = df_alloc_process();
	}
	df_array rows;
	df_array_init(&rows, sizeof(df_selection_row));
	const dd_status rows_status = df_view_state_create_selection_controls(s, true, &rows);
	/* Hidden controls keep their bindings, even when the media view is detached. */
	if (media_state.props_target != 0 &&
	    (media_state.props_target != props_target || rows.count > media_state.props.capacity))
	{
		ui_unbind(&media_state.block.view, media_state.props_target);
	}
	media_state.props_target = props_target;
	df_array_clear(&media_state.props);
	sync_overlay_facts(s);
	if (rows_status == DD_OK && props_target != 0)
	{
		for (size_t i = 0; i < rows.count; ++i)
		{
			const df_selection_row* r = (const df_selection_row*)df_array_at(&rows, i);
			df_media_prop_record* rec = (df_media_prop_record*)df_array_push(&media_state.props);
			if (rec == NULL)
			{
				break;
			}
			memset(rec, 0, sizeof *rec);
			rec->key = (uint64_t)media_state.props.count;
			rec->label = r->label;
			rec->value = r->value;
			if (pres.kind == DF_MEDIA_PRES_COMPARISON)
			{
				char paired[DF_LINE_CAP];
				const dd_string a = r->value.len != 0 ? r->value : df_cs("-");
				const dd_string b = r->other_value.len != 0 ? r->other_value : df_cs("-");
				snprintf(paired, sizeof paired, "%.*s  |  %.*s", (int)a.len, a.p, (int)b.len, b.p);
				rec->value = df_intern(df_cs(paired));
			}
			rec->icon = (uint32_t)r->icon;
			rec->command = (uint32_t)r->command;
			rec->group = 0;
			rec->important = r->important ? 1u : 0u;
			rec->has_link = r->has_link ? 1u : 0u;
			rec->link = r->link;
		}
	}
	df_array_free(&rows);
	media_state.props_generation += 1;

	ui_binding b;
	memset(&b, 0, sizeof b);
	b.fields = media_prop_fields;
	b.field_count = (uint32_t)(sizeof media_prop_fields / sizeof media_prop_fields[0]);
	b.records = media_state.props.p;
	b.count = (uint32_t)media_state.props.count;
	b.stride = (uint32_t)sizeof(df_media_prop_record);
	b.generation = media_state.props_generation;
	b.tags[0] = df_array_tag(&media_state.props);
	if (props_target != 0)
	{
		const dd_status status = ui_bind(&media_state.block.view, props_target, b);
		if (status != DD_OK)
		{
			df_log(df_cs("fullscreen properties binding"), dd_status_name(status));
		}
	}
	media_state.block.root_switch.shown = is_stack ? 1u : 0u;
	ui_update(&media_state.block.view, ID_MEDIA_ROOT_SWITCH);
	if (is_stack || d == NULL || pres.kind == DF_MEDIA_PRES_VIDEO || pres.kind == DF_MEDIA_PRES_C64_RUNNING)
	{
		df_zoom_nav_clear(&media_state.zoom_nav, &media_state.block.pic_viewer);
	}

	char title_buf[128];
	char desc_buf[DF_MESSAGE_CAP];
	const dd_string desc = df_view_state_create_selection_description(s, dd_slice_of(title_buf, sizeof title_buf),
	                                                                  dd_slice_of(desc_buf, sizeof desc_buf));
	fit_overlay();
	sync_overlay_visibility();

	if (is_stack)
	{
		fit_stack_monitor(media_state.block.view.bounds.height);
		ui_show(&media_state.block.view, ID_STACK_ARCHIVE, pres.kind == DF_MEDIA_PRES_ARCHIVE);
		ui_show(&media_state.block.view, ID_STACK_MONITOR,
		        pres.kind != DF_MEDIA_PRES_ARCHIVE && pres.kind != DF_MEDIA_PRES_COMPARISON);
		media_state.block.stack_monitor.wants = UI_CANVAS_POINTER | UI_CANVAS_HOVER | UI_CANVAS_WHEEL | UI_CANVAS_STEP |
		                                        UI_CANVAS_SNAPSHOT;
		media_state.block.stack_monitor.updates += 1;
		ui_update(&media_state.block.view, ID_STACK_MONITOR);

		if (desc.len > 0)
		{
			df_text_copy(dd_slice_of(media_state.block.stack_desc_buf, sizeof media_state.block.stack_desc_buf), desc);
			ui_show(&media_state.block.view, ID_STACK_DESC, true);
			ui_update(&media_state.block.view, ID_STACK_DESC);
		}
		else
		{
			ui_show(&media_state.block.view, ID_STACK_DESC, false);
		}
		return;
	}

	/* Picture mode */
	if (d != NULL)
	{
		if (pres.kind == DF_MEDIA_PRES_VIDEO)
		{
			media_state.block.pic_switch.shown = 1u;
			sync_video_frame(&media_state.block.view, ID_PIC_VIDEO, &media_state.block.pic_video, d);
		}
		else if (pres.kind == DF_MEDIA_PRES_C64_RUNNING)
		{
			media_state.block.pic_switch.shown = 2u;
			media_state.block.pic_c64.wants = UI_CANVAS_POINTER | UI_CANVAS_HOVER | UI_CANVAS_KEYS | UI_CANVAS_TEXT |
			                                  UI_CANVAS_STEP | UI_CANVAS_SNAPSHOT;
			(void)df_c64_picture_sync(&media_state.c64_picture, &media_state.block.view, ID_PIC_C64_FRAME, d);
			media_state.block.pic_c64.updates += 1;
			ui_update(&media_state.block.view, ID_PIC_C64);
		}
		else
		{
			media_state.block.pic_switch.shown = 0u;
			sync_picture(s, d);
		}
		ui_update(&media_state.block.view, ID_PIC_SWITCH);
	}

	ui_show(&media_state.block.view, ID_PIC_OVERLAY_ROW, !hide_overlay && !overlay);

	if (!hide_overlay && !overlay)
	{
		if (desc.len > 0)
		{
			df_text_copy(dd_slice_of(media_state.block.pic_overlay_desc_buf,
			                         sizeof media_state.block.pic_overlay_desc_buf),
			             desc);
			ui_show(&media_state.block.view, ID_PIC_OVERLAY_DESC, true);
			ui_update(&media_state.block.view, ID_PIC_OVERLAY_DESC);
		}
		else
		{
			ui_show(&media_state.block.view, ID_PIC_OVERLAY_DESC, false);
		}
	}
}

static void sync_presentation_view(df_view_state* s)
{
	if (s == NULL)
	{
		return;
	}
	if (pres_state.extent.width <= 0 || pres_state.extent.height <= 0)
	{
		pres_state.extent = presentation_screen_extent();
	}
	df_display_state* d = s->display;
	const df_media_presentation pres = df_classify_media_presentation(s, d, true);
	pres_state.active_kind = (uint32_t)pres.kind;

	if (d != NULL)
	{
		if (pres.kind == DF_MEDIA_PRES_VIDEO)
		{
			pres_state.block.pres_switch.shown = 1u;
			sync_video_frame(&pres_state.block.view, ID_PRES_VIDEO, &pres_state.block.pres_video, d);
		}
		else if (pres.picture && pres.kind != DF_MEDIA_PRES_C64_RUNNING)
		{
			pres_state.block.pres_switch.shown = 0u;
			sync_presentation_picture(s, d);
		}
		else
		{
			pres_state.block.pres_switch.shown = 2u;
			pres_state.block.pres_monitor.updates += 1;
			ui_update(&pres_state.block.view, ID_PRES_MONITOR);
		}
		ui_update(&pres_state.block.view, ID_PRES_SWITCH);
	}
	else
	{
		pres_state.block.pres_switch.shown = 2u;
		pres_state.block.pres_monitor.updates += 1;
		ui_update(&pres_state.block.view, ID_PRES_MONITOR);
		ui_update(&pres_state.block.view, ID_PRES_SWITCH);
	}
	if (pres_state.block.pres_switch.shown != 0u)
	{
		df_zoom_nav_clear(&pres_state.zoom_nav, &pres_state.block.pres_viewer);
	}

	const dd_string cap = df_view_state_other_screen_caption(s, dd_slice_of(pres_state.block.pres_caption_buf,
	                                                                        sizeof pres_state.block.pres_caption_buf));
	const bool show_cap = cap.len > 0 && df_view_state_other_screen_caption_shown(s);
	ui_show(&pres_state.block.view, ID_PRES_CAPTION, show_cap);
	if (show_cap)
	{
		ui_update(&pres_state.block.view, ID_PRES_CAPTION);
	}
}

/* ---- Monitor canvases ---------------------------------------------------------------------------------------- */

void df_media_monitor_clear(df_media_monitor_state* m)
{
	if (m->kind == DF_MEDIA_PRES_TRACKER)
	{
		df_tracker_monitor_destroy(&m->control.tracker);
	}
	else if (m->kind == DF_MEDIA_PRES_C64_DISK)
	{
		df_c64_disk_free(&m->control.disk);
	}
	m->kind = DF_MEDIA_PRES_NONE;
	m->display = NULL;
	m->source = NULL;
	m->key = 0;
	m->source_size = 0;
	m->c64_generation = 0;
	m->textures = NULL;
	m->laid_out = false;
	m->audio_pressed = false;
}

/* A new item or newly loaded model data must not inherit the last layout or an in-progress press. */
static void sync_monitor(df_media_monitor_state* m, df_media_presentation_kind kind, df_view_state* s, bool interactive)
{
	df_display_state* d = s->display;
	const uint64_t key = d != NULL ? d->item1_key : 0;
	const void* source = NULL;
	size_t source_size = 0;
	uint64_t c64_generation = 0;
	draw_textures* textures = NULL;
	if (d != NULL)
	{
		if (kind == DF_MEDIA_PRES_SID)
		{
			source = d->sid;
		}
		else if (kind == DF_MEDIA_PRES_TRACKER)
		{
			source = d->tracker;
		}
		else if (kind == DF_MEDIA_PRES_C64_RUNNING)
		{
			c64_generation = d->c64_generation;
		}
		else if (kind == DF_MEDIA_PRES_C64_CARTRIDGE || kind == DF_MEDIA_PRES_C64_DISK)
		{
			source = d->selected_item_data.p;
			source_size = d->selected_item_data.count;
			textures = kind == DF_MEDIA_PRES_C64_DISK ? s->textures : NULL;
		}
	}
	if (m->kind == kind && m->display == d && m->key == key && m->source == source && m->source_size == source_size &&
	    m->textures == textures && m->c64_generation == c64_generation)
	{
		return;
	}
	df_media_monitor_clear(m);
	m->kind = kind;
	m->display = d;
	m->key = key;
	m->source = source;
	m->source_size = source_size;
	m->c64_generation = c64_generation;
	m->textures = textures;
	switch (kind)
	{
	case DF_MEDIA_PRES_SID: df_sid_monitor_init(&m->control.sid, d, interactive, false); break;
	case DF_MEDIA_PRES_TRACKER: df_tracker_monitor_init(&m->control.tracker, d, interactive); break;
	case DF_MEDIA_PRES_AUDIO: df_music_visualizer_init(&m->control.audio, d, interactive, false); break;
	case DF_MEDIA_PRES_C64_RUNNING: df_c64_screen_init(&m->control.screen, d, false); break;
	case DF_MEDIA_PRES_C64_CARTRIDGE: df_c64_cartridge_init(&m->control.cartridge, d); break;
	case DF_MEDIA_PRES_C64_DISK: df_c64_disk_init(&m->control.disk, d, textures); break;
	case DF_MEDIA_PRES_NONE:
	case DF_MEDIA_PRES_PHOTO:
	case DF_MEDIA_PRES_VIDEO:
	case DF_MEDIA_PRES_COMPARISON:
	case DF_MEDIA_PRES_COLLAGE:
	case DF_MEDIA_PRES_ARCHIVE:
	case DF_MEDIA_PRES_DOCUMENT:
	default: break;
	}
}

void df_media_monitor_paint(df_media_monitor_state* m, df_media_presentation_kind kind, df_view_state* s, ui_view* view,
                            const ui_paint_event* p, bool interactive)
{
	sync_monitor(m, kind, s, interactive);
	switch (kind)
	{
	case DF_MEDIA_PRES_SID: df_sid_monitor_paint(&m->control.sid, view, p); break;
	case DF_MEDIA_PRES_TRACKER: df_tracker_monitor_paint(&m->control.tracker, view, p); break;
	case DF_MEDIA_PRES_AUDIO: df_music_visualizer_paint(&m->control.audio, p); break;
	case DF_MEDIA_PRES_C64_RUNNING: df_c64_screen_paint_controls(&m->control.screen, p); break;
	case DF_MEDIA_PRES_C64_CARTRIDGE: df_c64_cartridge_paint(&m->control.cartridge, p); break;
	case DF_MEDIA_PRES_C64_DISK: df_c64_disk_paint(&m->control.disk, p); break;
	case DF_MEDIA_PRES_NONE:
	case DF_MEDIA_PRES_PHOTO:
	case DF_MEDIA_PRES_VIDEO:
	case DF_MEDIA_PRES_COMPARISON:
	case DF_MEDIA_PRES_COLLAGE:
	case DF_MEDIA_PRES_ARCHIVE:
	case DF_MEDIA_PRES_DOCUMENT:
	default: return;
	}
	m->laid_out = true;
}

uint32_t df_media_monitor_pointer(df_media_monitor_state* m, df_media_presentation_kind kind, df_view_state* s,
                                  ui_view* view, ui_canvas_state* canvas, uint32_t id, const ui_input* input)
{
	sync_monitor(m, kind, s, true);
	if (!m->laid_out)
	{
		canvas->cursor = UI_CURSOR_ARROW;
		return UI_DEFAULT;
	}
	ui_input in = *input;
	if (in.kind == UI_IN_CAPTURE_LOST)
	{
		in.kind = UI_IN_POINTER_LEAVE;
	}
	uint32_t result;
	uint32_t cursor = UI_CURSOR_ARROW;
	switch (kind)
	{
	case DF_MEDIA_PRES_SID:
		result = df_sid_monitor_pointer(&m->control.sid, view, &in);
		cursor = m->control.sid.canvas.cursor;
		break;
	case DF_MEDIA_PRES_TRACKER:
		result = df_tracker_monitor_pointer(&m->control.tracker, view, &in);
		cursor = m->control.tracker.canvas.cursor;
		break;
	case DF_MEDIA_PRES_AUDIO:
		if (in.kind == UI_IN_POINTER_LEAVE)
		{
			m->audio_pressed = false;
			return UI_DEFAULT;
		}
		if (in.kind == UI_IN_POINTER_UP && in.button == UI_POINTER_LEFT)
		{
			const bool pressed = m->audio_pressed;
			m->audio_pressed = false;
			if (!pressed || in.at.x < 0 || in.at.y < 0 || in.at.x >= canvas->control.bounds.width ||
			    in.at.y >= canvas->control.bounds.height)
			{
				return UI_DEFAULT;
			}
		}
		else if (in.kind == UI_IN_POINTER_DOWN && in.button == UI_POINTER_LEFT)
		{
			m->audio_pressed = true;
		}
		return df_music_visualizer_pointer(&m->control.audio, view, &in);
	case DF_MEDIA_PRES_C64_RUNNING:
		result = df_c64_screen_pointer(&m->control.screen, view, &in);
		cursor = m->control.screen.controls.cursor;
		break;
	case DF_MEDIA_PRES_C64_CARTRIDGE:
		result = df_c64_cartridge_pointer(&m->control.cartridge, view, &in);
		cursor = m->control.cartridge.canvas.cursor;
		break;
	case DF_MEDIA_PRES_C64_DISK:
		result = df_c64_disk_pointer(&m->control.disk, view, &in);
		cursor = m->control.disk.canvas.cursor;
		break;
	case DF_MEDIA_PRES_NONE:
	case DF_MEDIA_PRES_PHOTO:
	case DF_MEDIA_PRES_VIDEO:
	case DF_MEDIA_PRES_COMPARISON:
	case DF_MEDIA_PRES_COLLAGE:
	case DF_MEDIA_PRES_ARCHIVE:
	case DF_MEDIA_PRES_DOCUMENT:
	default: return UI_DEFAULT;
	}
	canvas->cursor = cursor;
	if (result == UI_DONE)
	{
		ui_changed(view, id, 0);
	}
	return result;
}

/* Paints what stands above the panel in the stack, or fills the other screen when it is not a picture. */
static void paint_monitor_canvas(df_media_monitor_state* m, uint32_t kind, ui_view* view, const ui_paint_event* p,
                                 df_view_state* s, bool interactive)
{
	if (kind == DF_MEDIA_PRES_NONE)
	{
		static df_app_logo logo;
		df_app_logo_init(&logo, false, false, 4.0);
		df_app_logo_set_text(&logo, df_string_empty());
		const int32_t w = p->pixels.right - p->pixels.left;
		const int32_t h = p->pixels.bottom - p->pixels.top;
		const ld_sizef sz = df_app_logo_measure(p->text, p->scale, &logo, (float)w);
		const int32_t iw = (int32_t)sz.width;
		const int32_t ih = (int32_t)sz.height;
		const int32_t lx = p->pixels.left + (w - iw) / 2;
		const int32_t ly = p->pixels.top + (h - ih) / 2;
		ui_paint_event centered = *p;
		centered.pixels = (ld_rect){lx, ly, lx + iw, ly + ih};
		const ld_rectf bounds = {(float)lx, (float)ly, sz.width, sz.height};
		ui_theme theme;
		ui_theme_defaults(true, &theme);
		df_app_logo_paint(&logo, &centered, bounds, ui_color_draw(theme.text), 1.0f);
		df_app_logo_free_graphics_resources(&logo);
	}
	else if (kind == DF_MEDIA_PRES_COLLAGE)
	{
		df_view_items_paint_collage(p, s);
	}
	else
	{
		df_media_monitor_paint(m, (df_media_presentation_kind)kind, s, view, p, interactive);
	}
}

/* docs/zoom.md#input: fullscreen is one surface, so the wheel that nothing under the pointer took - the scrubber,
   the picture while it is inspected or turned with Control, a monitor - steps through the items over the picture and
   over the stack alike. A panel with more to read than room stops at its end rather than stepping on. */
static bool media_wheel(df_view_state* s, const ui_input* in)
{
	const df_media_view_block* b = &media_state.block;
	if (in->kind != UI_IN_WHEEL ||
	    df_view_scrolls_at(&b->pic_overlay_props.control, &b->pic_overlay_props.items.scroll, in->at) ||
	    df_view_scrolls_at(&b->stack_props.control, &b->stack_props.items.scroll, in->at) ||
	    df_view_scrolls_at(&b->stack_archive.control, &b->stack_archive.items.scroll, in->at))
	{
		return false;
	}
	return df_view_wheel_navigate(s, &media_state.wheel, in);
}

/* The bar's ground, and the way out marked in the accent on it. */
static void paint_overlay_bar(const ui_paint_event* p)
{
	ui_theme theme;
	df_window_theme(&theme);
	draw_list_fill_rect(p->rec, p->pixels, draw_color_with_alpha(ui_color_draw(theme.panel), 0.86f));
	const ld_rectf bar = media_state.block.overlay_bar.control.bounds;
	const ld_rectf out = media_state.block.overlay_exit.control.bounds;
	if (out.width > 0.0f)
	{
		const int32_t left = p->pixels.left + (int32_t)lroundf((out.x - bar.x) * p->scale);
		const int32_t top = p->pixels.top + (int32_t)lroundf((out.y - bar.y) * p->scale);
		const ld_rect box = {left, top, left + (int32_t)lroundf(out.width * p->scale),
		                     top + (int32_t)lroundf(out.height * p->scale)};
		draw_list_fill_rounded_rect(p->rec, box, (int32_t)lroundf(5.0f * p->scale), ui_color_draw(theme.accent));
	}
}

/* ---- Media view callback & ops ------------------------------------------------------------------------------- */

static uint32_t media_view_fn(void* app, ui_view* view, const ui_event* e, ui_reply* reply)
{
	(void)app;
	(void)view;
	(void)reply;
	df_view_state* s = get_media_model();

	switch (e->type)
	{
	case UI_EV_OPENED:
		fullscreen_overlay_timer(DF_MEDIA_TIMER_TICK, 50);
		return UI_DONE;

	case UI_EV_CLOSED:
		media_state.scrub_target_set = false;
		media_state.overlay_active = false;
		media_state.overlay_visible = false;
		df_tag_chips_free(&media_state.overlay_chips);
		df_c64_picture_clear(&media_state.c64_picture, view, ID_PIC_C64_FRAME);
		df_media_monitor_clear(&media_state.monitor);
		return UI_DONE;

	case UI_EV_TIMER:
		if (e->id == DF_MEDIA_TIMER_REST)
		{
			rest_overlay();
			return UI_DONE;
		}
		if (e->id == DF_MEDIA_TIMER_TICK && s != NULL && s->display != NULL)
		{
			const df_selection_status_result st = df_view_state_selection_status(s);
			if (st.is_playing || st.is_slideshow)
			{
				const bool compare = s->display->is_compare_video;
				const bool allowed = !df_display_is_zoom_mode(s->display) && !df_display_is_comparison(s->display);
				sync_fullscreen_transport(s, compare, allowed);
			}
			if (media_state.block.root_switch.shown == 0u && media_state.block.pic_switch.shown == 0u)
			{
				df_zoom_nav_tick(&media_state.zoom_nav, &media_state.block.view, ID_PIC_VIEWER,
				                 &media_state.block.pic_viewer, s);
			}
			follow_picture_port(s);
			df_tag_chips_settle(&media_state.overlay_chips, view,
			                    media_state.overlay_tags_inline ? ID_OVERLAY_TAGS : ID_OVERLAY_TAGS_ABOVE,
			                    media_state.overlay_tags_inline ? &media_state.block.overlay_tags
			                                                    : &media_state.block.overlay_tags_above);
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_PRESS:
		if (e->id == ID_OVERLAY_TO_CLIPS && s != NULL)
		{
			s->full_screen_from_faces = false; /* so leaving goes to the clips, with this one selected */
			df_frame_invoke(DF_CMD_VIEW_FULLSCREEN);
			return UI_DONE;
		}
		if ((e->id == ID_PIC_PLAY_PAUSE && !media_state.overlay_active) ||
		    (e->id == ID_OVERLAY_PLAY_PAUSE && media_state.overlay_active && media_state.overlay_visible))
		{
			const df_selection_status_result st = df_view_state_selection_status(s);
			if (st.is_playing)
			{
				df_view_state_pause(s);
			}
			else
			{
				df_view_state_play(s);
			}
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_CHANGE:
	case UI_EV_COMMIT:
		if (e->id == ID_PIC_SCRUBBER || e->id == ID_OVERLAY_SCRUBBER)
		{
			if (media_state.scrubber_id != e->id || !fullscreen_scrub_target_is_current(s) ||
			    (e->id == ID_OVERLAY_SCRUBBER && !media_state.overlay_visible))
			{
				return UI_DONE;
			}
			if (s->display->is_compare_video)
			{
				df_display_state_load_compare_preview(s->display, s, (int32_t)llround(e->in.number), 1000);
				df_display_state_compare_video_time(s->display, s,
				                                    dd_slice_of(media_state.block.pic_time_buf,
				                                                sizeof media_state.block.pic_time_buf));
				ui_update(view, ID_PIC_TIME);
				return UI_DONE;
			}
			const double dur = df_display_playback_duration(s->display);
			if (dur > 0.0 && df_display_state_can_seek_steps(s->display))
			{
				df_av_player_seek(s->player, s->display->session,
				                  df_display_state_media_start(s->display) + (e->in.number / 1000.0) * dur,
				                  e->type == UI_EV_CHANGE);
				df_frame_invalidate_view(DF_VIEW_INVALID_MEDIA_ELEMENTS);
			}
			if (e->id == ID_OVERLAY_SCRUBBER && e->type == UI_EV_COMMIT && e->via == UI_VIA_POINTER)
			{
				(void)ui_focus(view, ID_MEDIA_ROOT_SWITCH); /* the arrows go on to the next clip, as before the press */
			}
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_POINTER:
		if (media_state.overlay_active && e->in.input.kind == UI_IN_POINTER_MOVE &&
		    (e->id == 0 || view->capture == e->id) && overlay_pointer_moved(e->in.input.at))
		{
			if (!media_state.overlay_visible)
			{
				reveal_overlay();
				if (s != NULL && s->display != NULL)
				{
					sync_fullscreen_transport(s, false, true);
				}
			}
			else
			{
				fullscreen_overlay_timer(DF_MEDIA_TIMER_REST, DF_MEDIA_OVERLAY_REST_MS);
			}
		}
		if (e->id == ID_STACK_MONITOR || e->id == ID_PIC_C64)
		{
			ui_canvas_state* canvas = e->id == ID_STACK_MONITOR ? &media_state.block.stack_monitor
			                                                    : &media_state.block.pic_c64;
			const uint32_t result = df_media_monitor_pointer(&media_state.monitor,
			                                                 (df_media_presentation_kind)media_state.active_kind, s,
			                                                 view, canvas, e->id, &e->in.input);
			if (e->id == ID_PIC_C64 && (s == NULL || s->display == NULL || s->display->c64 == NULL))
			{
				df_c64_picture_clear(&media_state.c64_picture, view, ID_PIC_C64_FRAME);
			}
			return result;
		}
		if (e->id == 0)
		{
			return media_wheel(s, &e->in.input) ? UI_DONE : UI_DEFAULT;
		}
		if (e->id == ID_PIC_VIEWER && df_zoom_nav_pointer(&media_state.zoom_nav, view, ID_PIC_VIEWER,
		                                                  &media_state.block.pic_viewer, s, &e->in.input))
		{
			return UI_DONE;
		}
		if (e->id == ID_PIC_SCRUBBER || e->id == ID_OVERLAY_SCRUBBER)
		{
			df_media_timeline_pointer(s, view, e,
			                          e->id == ID_PIC_SCRUBBER ? &media_state.block.pic_scrubber
			                                                   : &media_state.block.overlay_scrubber);
		}
		return UI_DEFAULT;

	case UI_Q_TOOLTIP:
		if (e->id == ID_OVERLAY_SCRUBBER)
		{
			return df_media_timeline_tooltip(s, &media_state.block.overlay_scrubber, reply);
		}
		if (e->id == ID_OVERLAY_NAME && media_state.overlay_file.len != 0)
		{
			(void)ui_reply_text(reply, media_state.overlay_file);
			return UI_ANSWERED;
		}
		if (e->id == ID_OVERLAY_TO_CLIPS)
		{
			(void)ui_reply_text(reply, df_tt(DF_T_FULL_SCREEN_TO_CLIPS_HINT));
			return UI_ANSWERED;
		}
		return e->id == ID_PIC_SCRUBBER ? df_media_timeline_tooltip(s, &media_state.block.pic_scrubber, reply)
		                                : UI_DEFAULT;

	case UI_EV_CONTEXT:
	{
		const df_view_menu* menu = df_media_view_menu();
		if (menu != NULL)
		{
			df_frame_track_view_menu(&media_state.block.view, e->in.point, menu);
			return UI_DONE;
		}
		return UI_DEFAULT;
	}

	case UI_EV_PAINT:
		if (e->id == ID_PIC_LOOK_MARK || e->id == ID_OVERLAY_LOOK_MARK)
		{
			df_media_timeline_paint_look(s, &e->in.paint);
			return UI_DONE;
		}
		if (e->id == ID_OVERLAY_TAGS || e->id == ID_OVERLAY_TAGS_ABOVE)
		{
			df_tag_chips_paint(&media_state.overlay_chips, &e->in.paint);
			return UI_DONE;
		}
		if (e->id == ID_OVERLAY_BAR)
		{
			paint_overlay_bar(&e->in.paint);
			return UI_DONE;
		}
		if (e->id == ID_PIC_VIEWER)
		{
			df_zoom_nav_paint(&media_state.zoom_nav, &e->in.paint, &media_state.block.pic_viewer, s);
			return UI_DONE;
		}
		if (e->id == ID_PIC_VIDEO)
		{
			const ui_paint_event* p = &e->in.paint;
			df_display_state_draw_subtitles(s->display, p->rec, pf_textures(), p->pixels, p->now, p->scale);
			return UI_DONE;
		}
		if (e->id == ID_PIC_C64 || e->id == ID_STACK_MONITOR)
		{
			paint_monitor_canvas(&media_state.monitor, media_state.active_kind, view, &e->in.paint, s, true);
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_STEP:
		if (e->id == ID_PIC_C64)
		{
			df_view_media_c64_frame_changed(s);
			return UI_DONE;
		}
		if (e->id == ID_STACK_MONITOR && media_state.block.root_switch.shown == 1u)
		{
			media_state.block.stack_monitor.updates += 1;
			ui_update(&media_state.block.view, ID_STACK_MONITOR);
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_Q_SNAPSHOT:
		if (e->id == ID_OVERLAY_TAGS || e->id == ID_OVERLAY_TAGS_ABOVE)
		{
			df_tag_chips_snapshot(&media_state.overlay_chips, reply);
			return UI_ANSWERED;
		}
		if (e->id == ID_STACK_MONITOR && media_state.active_kind == DF_MEDIA_PRES_AUDIO)
		{
			df_music_visualizer_state spectrum;
			df_music_visualizer_init(&spectrum, s->display, true, false);
			spectrum.canvas.control.bounds = media_state.block.stack_monitor.control.bounds;
			return df_music_visualizer_snapshot(&spectrum, reply);
		}
		return UI_DEFAULT;

	case UI_EV_KEY:
		if (e->id == ID_PIC_C64 && media_state.active_kind == DF_MEDIA_PRES_C64_RUNNING)
		{
			if (df_view_state_c64_key_down(s, e->in.input.key, e->in.input.mods))
			{
				return UI_DONE;
			}
		}
		return df_frame_common_event(view, e, reply);

	case UI_EV_VIEW:
		if (e->id == ID_PIC_VIEWER && s != NULL && s->display != NULL)
		{
			df_display_state* d = s->display;
			if (ui_viewer_inspecting(view, ID_PIC_VIEWER))
			{
				/* A press over the fitted photo inspects it, decoded whole, with the overlay and the transport out of
				   its way until it ends. The model's zoom stays as it was until then. */
				if (!df_display_is_zoom_mode(d))
				{
					d->temporary_zoom = true;
					sync_media_view(s);
					df_frame_invalidate_view(DF_VIEW_INVALID_APP_LAYOUT | DF_VIEW_INVALID_COMMAND_STATE);
				}
				else
				{
					sync_picture(s, d);
				}
				return UI_DONE;
			}
			df_view_take_viewer(s, &media_state.block.pic_viewer);
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_RESIZED:
	case UI_EV_SCALE:
		if (media_state.overlay_active)
		{
			media_state.pointer_known = false; /* the cursor is elsewhere in it, with no one having moved it */
			fit_overlay();
			sync_overlay_visibility();
		}
		if (e->type == UI_EV_RESIZED && media_state.block.root_switch.shown == 1u)
		{
			fit_stack_monitor(e->in.size.height);
		}
		if (s != NULL && s->display != NULL && media_state.block.root_switch.shown == 0u &&
		    media_state.block.pic_switch.shown == 0u)
		{
			sync_picture(s, s->display);
		}
		return df_frame_common_event(view, e, reply);

	case UI_EV_LINK:
		if (e->id == media_state.props_target && s != NULL && e->item > 0 &&
		    (size_t)(e->item - 1u) < media_state.props.count)
		{
			const df_media_prop_record* rec = (const df_media_prop_record*)df_array_at(&media_state.props,
			                                                                           (size_t)(e->item - 1u));
			if (rec != NULL && rec->has_link && !df_search_is_empty(&rec->link))
			{
				df_view_state_open(s, &rec->link, (dd_view_string){NULL, 0});
				return UI_DONE;
			}
		}
		return UI_DEFAULT;

	default: return df_frame_common_event(view, e, reply);
	}
}

static ui_view* media_view_ptr(void)
{
	return &media_state.block.view;
}

static void media_activate(df_view_state* s, ld_size extent)
{
	(void)extent;
	media_state.model = s;
	media_state.wheel = 0.0f;
	sync_media_view(s);
	(void)ui_focus(&media_state.block.view,
	               media_state.active_kind == DF_MEDIA_PRES_C64_RUNNING ? ID_PIC_C64 : ID_MEDIA_ROOT_SWITCH);
}

static void media_refresh(df_view_state* s)
{
	df_view_state_open(s, &s->search, (dd_view_string){NULL, 0});
}

static void media_deactivate(df_view_state* s)
{
	cancel_fullscreen_scrub();
	(void)s;
	media_state.overlay_active = false;
	media_state.overlay_visible = false;
	df_c64_picture_clear(&media_state.c64_picture, &media_state.block.view, ID_PIC_C64_FRAME);
}

static void media_update_media_elements(df_view_state* s)
{
	media_state.model = s;
	sync_media_view(s);
}

static void media_display_changed(df_view_state* s)
{
	media_state.model = s;
	sync_media_view(s);
}

static const df_view_menu* media_context_menu(df_view_state* s, ld_pointf at)
{
	(void)s;
	(void)at;
	return df_media_view_menu();
}

const df_view_ops df_view_media_ops = {
	.type = DF_VIEW_TYPE_MEDIA,
	.view = media_view_ptr,
	.fn = media_view_fn,
	.activate = media_activate,
	.deactivate = media_deactivate,
	.refresh = media_refresh,
	.update_media_elements = media_update_media_elements,
	.display_changed = media_display_changed,
	.context_menu = media_context_menu,
};

/* ---- Presentation view callback & ops ------------------------------------------------------------------------ */

static uint32_t presentation_view_fn(void* app, ui_view* view, const ui_event* e, ui_reply* reply)
{
	(void)app;
	(void)view;
	(void)reply;
	df_view_state* s = pres_state.model != NULL ? pres_state.model : df_view_state_instance();

	switch (e->type)
	{
	case UI_EV_OPENED: (void)ui_view_timer(&pres_state.block.view, DF_PRES_TIMER_TICK, 100); return UI_DONE;

	case UI_EV_CLOSED: df_media_monitor_clear(&pres_state.monitor); return UI_DONE;

	case UI_EV_RESIZED:
	case UI_EV_SCALE:
		if (e->type == UI_EV_RESIZED)
		{
			pres_state.extent = (ld_size){df_round_i32((double)e->in.size.width),
			                              df_round_i32((double)e->in.size.height)};
		}
		if (s != NULL && s->display != NULL && pres_state.block.pres_switch.shown == 0u)
		{
			sync_presentation_picture(s, s->display);
		}
		return e->type == UI_EV_RESIZED ? UI_DONE : UI_DEFAULT;

	case UI_EV_TIMER:
		if (e->id == DF_PRES_TIMER_TICK)
		{
			df_view_presentation_tick(s, (double)df_now_ms() / 1000.0);
			if (s != NULL && pres_state.block.pres_switch.shown == 0u)
			{
				df_zoom_nav_tick(&pres_state.zoom_nav, &pres_state.block.view, ID_PRES_VIEWER,
				                 &pres_state.block.pres_viewer, s);
			}
			follow_presentation_port(s);
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_POINTER:
	{
		/* The navigator's own pointer; its moving off it is no leaving the screen. */
		const bool held = e->id == ID_PRES_VIEWER && s != NULL &&
		                  df_zoom_nav_pointer(&pres_state.zoom_nav, view, ID_PRES_VIEWER, &pres_state.block.pres_viewer,
		                                      s, &e->in.input);
		if (e->in.input.kind == UI_IN_POINTER_MOVE)
		{
			pres_state.pointer_moved_at = e->in.input.time > 0.0 ? e->in.input.time : (double)df_now_ms() / 1000.0;
			if (!pres_state.close_shown)
			{
				pres_state.close_shown = true;
				ui_show(&pres_state.block.view, ID_PRES_CLOSE, true);
			}
		}
		else if (e->in.input.kind == UI_IN_POINTER_LEAVE && !held)
		{
			pres_state.close_shown = false;
			ui_show(&pres_state.block.view, ID_PRES_CLOSE, false);
		}
		return held ? UI_DONE : UI_DEFAULT;
	}

	case UI_EV_PRESS:
		if (e->id == ID_PRES_CLOSE)
		{
			df_frame_invoke(DF_CMD_VIEW_OTHER_SCREEN);
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_VIEW:
		if (e->id == ID_PRES_VIEWER && s != NULL && s->display != NULL)
		{
			/* An inspect decodes the picture whole until it ends; what it ends at is the other screen's zoom. */
			if (!ui_viewer_inspecting(view, ID_PRES_VIEWER) &&
			    pres_state.block.pres_viewer.projection == UI_PROJECT_FLAT)
			{
				(void)df_view_zoom_from_viewer(&s->common_display_state.other_zoom, &pres_state.block.pres_viewer);
			}
			sync_presentation_picture(s, s->display);
			df_frame_invalidate_view(DF_VIEW_INVALID_VIEW_REDRAW);
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_PAINT:
		if (e->id == ID_PRES_VIEWER)
		{
			df_zoom_nav_paint(&pres_state.zoom_nav, &e->in.paint, &pres_state.block.pres_viewer, s);
			return UI_DONE;
		}
		if (e->id == ID_PRES_VIDEO)
		{
			const ui_paint_event* p = &e->in.paint;
			df_display_state_draw_subtitles(s->display, p->rec, pf_textures(), p->pixels, p->now, p->scale);
			return UI_DONE;
		}
		if (e->id == ID_PRES_MONITOR)
		{
			paint_monitor_canvas(&pres_state.monitor, pres_state.active_kind, view, &e->in.paint, s, false);
			return UI_DONE;
		}
		return UI_DEFAULT;

	default: return UI_DEFAULT;
	}
}

static ui_view* presentation_view_ptr(void)
{
	return &pres_state.block.view;
}

static void presentation_activate(df_view_state* s, ld_size extent)
{
	pres_state.extent = extent;
	pres_state.model = s;
	sync_presentation_view(s);
}

static void presentation_deactivate(df_view_state* s)
{
	(void)s;
	df_zoom_nav_clear(&pres_state.zoom_nav, &pres_state.block.pres_viewer);
	df_media_monitor_clear(&pres_state.monitor);
	pres_state.model = NULL;
}

static void presentation_update_media_elements(df_view_state* s)
{
	pres_state.model = s;
	sync_presentation_view(s);
}

void df_view_presentation_tick(df_view_state* s, double time_now)
{
	if (pres_state.close_shown && time_now - pres_state.pointer_moved_at > DF_CLOSE_REST_SECONDS)
	{
		pres_state.close_shown = false;
		ui_show(&pres_state.block.view, ID_PRES_CLOSE, false);
	}
	const bool show_cap = pres_state.block.pres_caption_buf[0] != '\0' && df_view_state_other_screen_caption_shown(s);
	ui_show(&pres_state.block.view, ID_PRES_CAPTION, show_cap);
}

void df_view_media_forget_model(const df_view_state* s)
{
	if (media_state.model == s)
	{
		cancel_fullscreen_scrub();
		media_state.overlay_active = false;
		media_state.overlay_visible = false;
		df_c64_picture_clear(&media_state.c64_picture, &media_state.block.view, ID_PIC_C64_FRAME);
		df_media_monitor_clear(&media_state.monitor);
		media_state.model = NULL;
	}
	if (pres_state.model == s)
	{
		df_media_monitor_clear(&pres_state.monitor);
		pres_state.model = NULL;
	}
}

void df_view_media_c64_frame_changed(const df_view_state* s)
{
	if (s != NULL && media_state.model == s && s->view_mode == DF_VIEW_TYPE_MEDIA &&
	    media_state.active_kind == DF_MEDIA_PRES_C64_RUNNING &&
	    df_c64_picture_sync(&media_state.c64_picture, &media_state.block.view, ID_PIC_C64_FRAME, s->display))
	{
		media_state.block.pic_c64.updates += 1;
		ui_update(&media_state.block.view, ID_PIC_C64);
	}
}

const df_view_state* df_view_media_model_for_tests(void)
{
	return media_state.model;
}

void df_media_view_stack_bounds_for_tests(ld_rectf* out_monitor, ld_rectf* out_props)
{
	if (out_monitor != NULL)
	{
		*out_monitor = media_state.block.stack_monitor.control.bounds;
	}
	if (out_props != NULL)
	{
		*out_props = media_state.block.stack_props.control.bounds;
	}
	/* stack_col holds stack_monitor and stack_props */
}

void df_media_view_picture_bounds_for_tests(ld_rectf* out_viewer, ld_rectf* out_row)
{
	if (out_viewer != NULL)
	{
		*out_viewer = media_state.block.pic_viewer.control.bounds;
	}
	if (out_row != NULL)
	{
		*out_row = media_state.block.pic_overlay_row.control.bounds;
	}
}

void df_presentation_view_viewer_bounds_for_tests(ld_rectf* out_viewer)
{
	if (out_viewer != NULL)
	{
		*out_viewer = pres_state.block.pres_viewer.control.bounds;
	}
}

void df_presentation_view_content_bounds_for_tests(ld_rectf* out_content)
{
	if (out_content != NULL)
	{
		*out_content = pres_state.block.pres_switch.control.bounds;
	}
}

const ui_viewer_state* df_media_view_viewer_for_tests(void)
{
	return &media_state.block.pic_viewer;
}

const ui_viewer_state* df_presentation_view_viewer_for_tests(void)
{
	return &pres_state.block.pres_viewer;
}

const struct df_zoom_nav* df_media_view_zoom_nav_for_tests(bool presentation)
{
	return presentation ? &pres_state.zoom_nav : &media_state.zoom_nav;
}

uint32_t df_presentation_view_monitor_id_for_tests(void)
{
	return ID_PRES_MONITOR;
}

void df_presentation_view_close_for_tests(bool* out_shown, ld_rectf* out_bounds)
{
	if (out_shown != NULL)
	{
		*out_shown = pres_state.close_shown;
	}
	if (out_bounds != NULL)
	{
		*out_bounds = pres_state.block.pres_close.control.bounds;
	}
}

uint32_t df_presentation_view_caption_id_for_tests(void)
{
	return ID_PRES_CAPTION;
}

void df_presentation_view_caption_for_tests(bool* out_shown, ld_rectf* out_bounds)
{
	if (out_shown != NULL)
	{
		*out_shown = (pres_state.block.pres_caption.control.flags & UI_HIDDEN) == 0;
	}
	if (out_bounds != NULL)
	{
		*out_bounds = pres_state.block.pres_caption.control.bounds;
	}
}

bool df_view_presentation_close_at(df_pointd* out_at)
{
	if (out_at == NULL)
	{
		return false;
	}
	if (pres_state.extent.width < 1 || pres_state.extent.height < 1)
	{
		pres_state.extent = presentation_screen_extent();
	}
	if (pres_state.extent.width < 1 || pres_state.extent.height < 1)
	{
		return false;
	}
	const ld_rectf b = pres_state.block.pres_close.control.bounds;
	if (b.width <= 0.0f || b.height <= 0.0f)
	{
		out_at->x = ((double)pres_state.extent.width - 18.0) / (double)pres_state.extent.width;
		out_at->y = 18.0 / (double)pres_state.extent.height;
		return true;
	}
	out_at->x = ((double)b.x + (double)b.width * 0.5) / (double)pres_state.extent.width;
	out_at->y = ((double)b.y + (double)b.height * 0.5) / (double)pres_state.extent.height;
	return true;
}

const df_view_ops df_view_presentation_ops = {
	.type = DF_VIEW_TYPE_MEDIA,
	.view = presentation_view_ptr,
	.fn = presentation_view_fn,
	.activate = presentation_activate,
	.deactivate = presentation_deactivate,
	.update_media_elements = presentation_update_media_elements,
	.display_changed = presentation_update_media_elements,
};
