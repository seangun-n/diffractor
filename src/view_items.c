// This file is part of the Diffractor photo and video organizer
// Copyright 2026  Zac Walker
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Purpose: Items grid/list view. Displays thumbnails in grid or detail layout, handles selection,
// keyboard navigation, rename in place, drag/drop, context menus, minimap, and scroll tooltips.
// Also builds the selection detail pane, including the verbose metadata block tree, and the stack of
// panels a selection is presented as, which fullscreen shares; and the line above the results that
// says how a search was answered, or that the collection is being read the first time.

#include "view_items.h"
#include "view_duplicates.h"
#include "view_media.h"
#include "view_movie.h"

#include "app.h"
#include "app_colors.h"
#include "app_command_ids.h"
#include "app_command_line.h"
#include "app_commands.h"
#include "app_icons.h"
#include "app_settings.h"
#include "app_text.h"
#include "app_text_ids.h"
#include "av_player.h"
#include "df_async.h"
#include "df_base.h"
#include "files.h"
#include "libdesktop/draw/list.h"
#include "libdesktop/draw/surface.h"
#include "libdesktop/draw/text.h"
#include "libdesktop/draw/textures.h"
#include "libdesktop/platform/clipboard.h"
#include "libdesktop/platform/dialogs.h"
#include "libdesktop/platform/system.h"
#include "libdesktop/platform/window.h"
#include "libdesktop/sys/atomic.h"
#include "libdesktop/sys/launch.h"
#include "libdesktop/sys/path.h"
#include "libdesktop/text/compare.h"
#include "libdesktop/text/strings.h"
#include "libdesktop/text/utf.h"
#include "libdesktop/ui/agent.h"
#include "libdesktop/ui/bind.h"
#include "libdesktop/ui/controls.h"
#include "libdesktop/ui/def.h"
#include "ui_elements.h"
#include "view_faces.h"
#include "view_faces_actions.h"
#include "libdesktop/ui/event.h"
#include "libdesktop/ui/theme.h"
#include "model_db.h"
#include "model_display.h"
#include "model_index.h"
#include "model_looks.h"
#include "model_items.h"
#include "model_location.h"
#include "model_property.h"
#include "model_search.h"
#include "platform_media_shell.h"
#include "ui_document.h"
#include "ui_media_monitor.h"
#include "ui_place_line.h"
#include "ui_tag_chips.h"

#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

/* ---- Control IDs --------------------------------------------------------------------------------------------- */

enum
{
	DF_DESC_FIELDS = 6
};

enum
{
	ID_ROOT_SWITCH = 1,
	ID_ITEMS_SPLIT,
	ID_ITEMS_EDGE,
	ID_ITEMS_EDGE_BEFORE,
	ID_ITEMS_EDGE_COVER,
	ID_MEDIA_SCROLL,
	ID_MEDIA_COLUMN,
	ID_MEDIA_SWITCH,
	ID_MEDIA_NONE,
	ID_MEDIA_VIEWER,
	ID_MEDIA_VIDEO,
	ID_MEDIA_COLLAGE,
	ID_MEDIA_MONITOR,
	ID_VIDEO_TRANSPORT,
	ID_VIDEO_PLAY_PAUSE,
	ID_VIDEO_OPTIONS,
	ID_VIDEO_FULL_SCREEN,
	ID_VIDEO_ELAPSED,
	ID_VIDEO_SCRUBBER,
	ID_SELECTION_FORM_TITLE,
	ID_SELECTION_PROPS,
	ID_SELECTION_TAGS,
	ID_SELECTION_TAG_TEXT,
	ID_COMPARISON_TABLE,
	ID_COMPARE_ACTIONS,
	ID_COMPARE_PIN_A,
	ID_COMPARE_PIN_B,
	ID_COMPARE_DELETE_A,
	ID_COMPARE_DELETE_B,
	ID_COMPARE_UNSELECT_A,
	ID_COMPARE_UNSELECT_B,
	ID_COMPARE_EQUALITY,
	ID_DESC_SECTION,
	ID_DESC_TITLE,
	ID_DESC_URLS,
	ID_DESC_COPY,
	ID_DESC_EDIT,
	ID_FACES_SECTION,
	ID_FACES_TITLE,
	ID_FACES_NOTE,
	ID_FACES_CELLS,
	ID_FACES_MARKS,
	ID_FACE_CONFIRM,
	ID_FACE_REJECT,
	ID_FACE_NAME,
	ID_FACE_HIDE,
	ID_FACE_NOT_A_FACE,
	ID_FACE_TICK,
	ID_FACES_NAME_ALL,
	ID_FACES_CONFIRM_ALL,
	ID_FACES_ADD_PERSON,
	ID_FACES_NAMED,
	ID_FACES_NAMED_PERSON,
	ID_FACES_NAMED_REMOVE,
	ID_BELOW_SECTION,
	ID_BELOW_SWITCH,
	ID_BELOW_NONE,
	ID_BELOW_CODE,
	ID_BELOW_HEX,
	ID_BELOW_LIST,
	ID_VERBOSE_SECTION,
	ID_VERBOSE_PANEL,
	ID_VERBOSE_COPY,
	ID_VERBOSE_TREE,
	ID_VERBOSE_TEXT,
	ID_VERBOSE_HEX,
	ID_VERBOSE_PICTURE,
	ID_VERBOSE_TOGGLE,
	ID_ITEMS_PANE,
	ID_READING_LINE,
	ID_NOTICE_ROW,
	ID_NOTICE_TEXT,
	ID_NOTICE_ACTION,
	ID_RELATED_ROW,
	ID_RELATED_TEXT,
	ID_RELATED_PRESENCE,
	ID_PLACES_ROW,
	ID_PLACES_CHIPS,
	ID_PLACES_CHIP_BTN,
	ID_PLACES_HEADER,
	ID_ITEMS_TILES,
	ID_PLAYING_MARKS,
	ID_PLAYING_MARK_BEFORE,
	ID_PLAYING_MARK,
	ID_PLAYING_BACK_PLACE,
	ID_PLAYING_BACK_ABOVE,
	ID_PLAYING_BACK_GROUND,
	ID_PLAYING_BACK_ICON,
	ID_PLAYING_BACK,
	ID_PLAYING_BACK_MAP,
	ID_FOOTER_COL,
	ID_FOOTER_SEP,
	ID_FOOTER_STATUS,
	ID_FOOTER_COPIES_ROW,
	ID_FOOTER_COPIES_TEXT,
	ID_FOOTER_COPIES_LINK,
	ID_FOOTER_ACTIONS,
	ID_FOOTER_ACTION_BTN,
	ID_ZOOM_VIEWER,
	ID_SELECTION_ACTIONS,
	ID_SELECTION_ACTION,
	ID_SELECTION_NAME,
	ID_SELECTION_DETAILS,
	ID_SELECTION_MORE,
	ID_SELECTION_GRADING,
	ID_SELECTION_GRADE_ACTION,
	ID_SELECTION_RULE,
	ID_DESC_ROW,
	ID_DESC_TOGGLE = ID_DESC_ROW + DF_DESC_FIELDS,
	ID_DESC_BODY = ID_DESC_TOGGLE + DF_DESC_FIELDS,
	ID_SELECTION_PANEL = ID_DESC_BODY + DF_DESC_FIELDS,
	ID_MEDIA_C64_FRAME,
	ID_MEDIA_C64_CONTROLS,
	ID_SELECTION_FOLDER,
	ID_READING_NOTICE,
	ID_READING_NOTICE_BACKGROUND,
	ID_INDEXING_NOTICE,
	ID_INDEXING_NOTICE_BACKGROUND,
	ID_VIDEO_DURATION,
	ID_VIDEO_LOOK_MARK,
	ID_VIDEO_TIMELINE,
	ID_LOOKS_STRIP,
	ID_LOOKS_COUNT,
	ID_LOOKS_STATUS,
	ID_LOOKS_MORE, /* opens the options */
	ID_LOOKS_DETAILS,
	ID_LOOKS_OPTIONS,
	ID_LOOKS_SLIDER, /* the strip's controls run from here */
	ID_LOOKS_BRIGHTNESS,
	ID_LOOKS_WARMTH,
	ID_LOOKS_COLORS,
	ID_LOOKS_CONTRAST,
	ID_LOOKS_LAYOUT,
	ID_LOOKS_COMPARE,
	ID_LOOKS_START_AT,    /* to here */
	ID_LOOKS_BEST_MOMENT, /* the choices of Compare */
	ID_LOOKS_WHOLE_CLIP,
	ID_LOOKS_MATCHING_MOMENT, /* and of Start at */
	ID_LOOKS_BEGINNING,
	ID_SORT_ROW,
	ID_SORT_FLIP,
	ID_SORT_FLIP_GROUND,
	ID_SORT_FLIP_TEXT,
	ID_SORT_FLIP_ICON,
	ID_SORT_TEXT,
	ID_SORT_WHERE,
	ID_SORT_NEW_FOLDER,
	ID_SORT_RECURSIVE,
	ID_SORT_DETAILS
};

enum
{
	DF_TIMER_FIRST_READ = 1,
	DF_TIMER_THUMBNAIL_RETRY = 2,
	DF_TIMER_PLAYBACK_TICK = 3,
	DF_MAX_PLACES_CHIPS = 16,
	DF_MAX_FOOTER_ACTIONS = 8,
	DF_MAX_SELECTION_ACTIONS = 16,
	DF_MAX_GRADING_ACTIONS = 6,
	DF_DESC_OPEN_LINK = 0x10000,
	DF_TAG_SHOW_CLIPS = 0x10100, /* the menu of a tag: DF_MENU_TAG */
	DF_TAG_COPY_ONE = 0x10101,
	DF_TAG_COPY_SELECTED = 0x10102,
	DF_TAG_COPY_ALL = 0x10103,
	DF_FACE_DO_NAME = 0x10110, /* the menu of a face below the item: DF_MENU_FACE */
	DF_FACE_DO_CONFIRM,
	DF_FACE_DO_CLEAR_NAME,
	DF_FACE_DO_REJECT,
	DF_FACE_DO_HIDE,
	DF_FACE_DO_NOT_A_FACE,
	DF_COLLAGE_PADDING = 8,   /* dips around the collage: the C++ panel's content padding */
	DF_COLLAGE_MIN_CELLS = 6, /* the cells a collage offers however small its area */
	DF_THUMB_CACHE_SLOTS = 512,
	DF_THUMB_CACHE_BUDGET = 64 * 1024 * 1024
};

/* ---- Repeat element structs ---------------------------------------------------------------------------------- */

typedef struct df_chip_item
{
	ui_button_state btn;
	char text[128];
	df_search search;
} df_chip_item;

enum
{
	DF_MAX_ITEM_FACES = 64, /* what a video keeps at most: docs/faces.md#33-videos */
	DF_MAX_ITEM_NAMES = 24, /* people named in one with no face to show for it */
	DF_ITEM_FACE_EDGE = 224, /* pixels of a face's tile */
	DF_ITEM_FACE_SIZE = 144, /* dips it is drawn at */
	DF_ITEM_FACE_PAD = 3,
	DF_ITEM_FACE_SPANS = 64, /* the last goes on over any more */
	DF_ITEM_FACE_BUTTON = 24,
	DF_ITEM_FACE_INSET = 2 /* of a button in the picture's corner */
};

/* In the order of their ids. */
enum
{
	DF_FACE_BUTTON_CONFIRM,
	DF_FACE_BUTTON_REJECT,
	DF_FACE_BUTTON_NAME,
	DF_FACE_BUTTON_HIDE,
	DF_FACE_BUTTON_NOT_A_FACE,
	DF_FACE_BUTTONS
};

/* One face found in the shown item, with what can be done to it. */
typedef struct df_item_face_cell
{
	ui_box_state box;
	ui_picture_state picture;
	ui_label_state name; /* who it is */
	ui_label_state detail;
	ui_button_state pick; /* over the picture and the name, and draws nothing: a click selects the face */
	ui_box_state ground[DF_FACE_BUTTONS]; /* what each button lies on, since a picture is under it */
	ui_button_state confirm;
	ui_button_state reject;
	ui_button_state rename;
	ui_button_state hide;
	ui_button_state not_a_face;
	char name_text[DF_NAME_CAP];
	char detail_text[64];
	uint32_t face; /* in the store the cells were made from */
	df_face_spot spot;
	bool named;
	bool offered;
	bool over; /* its buttons show: the pointer or the keyboard is on it */
	df_faces_time_span seen[DF_ITEM_FACE_SPANS]; /* when a video shows it, in the file's milliseconds */
	uint32_t seen_count;
} df_item_face_cell;

/* Someone said to be in the item with no face to show for it. */
typedef struct df_item_named_person
{
	ui_box_state box;
	ui_button_state person;
	ui_button_state remove;
	char name_text[DF_NAME_CAP];
} df_item_named_person;

typedef struct df_footer_action_item
{
	ui_button_state btn;
	char text[128];
	uint32_t command;
	bool has_search;
	df_search search;
} df_footer_action_item;

typedef struct df_selection_action
{
	ui_button_state button;
	char text[DF_NAME_CAP];
	df_command command;
} df_selection_action;

/* ---- Thumbnail texture cache --------------------------------------------------------------------------------- */

/* A texture made from an item's tile surface. The tiles' entries are keyed by the surface's version and whether it was
   turned upright, so a texture is never drawn for another surface or another setting; the hover frame's by the
   item's modified time. */
typedef struct df_thumb_cache_entry
{
	uint64_t key;
	int64_t timestamp;
	uint64_t version;
	bool rotated;
	draw_texture_ref tex;
	ld_size size;
	size_t bytes;
	uint64_t last_used;
	bool occupied;
} df_thumb_cache_entry;

typedef struct df_notice_task
{
	struct df_index_state* index; /* captured on the UI thread: the worker never reads the view's model */
	uint64_t request_id;
	uint64_t view_generation;
	df_search search;
	bool listed_nothing;
	bool reading;
	char language[32];
	uint32_t cancel_gen;
} df_notice_task;

typedef struct df_notice_result
{
	uint64_t request_id;
	uint64_t view_generation;
	df_search_notice_facts facts;
} df_notice_result;

/* ---- Selection property record for UI_PROPERTIES ------------------------------------------------------------- */

typedef struct df_selection_prop_record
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
	uint8_t interactive;
	df_search link;
} df_selection_prop_record;

typedef struct df_verbose_row
{
	uint64_t key;
	dd_string title;
	dd_string text;
	dd_string label;
	dd_view_u8 bytes;
	const df_image* image;
	uint32_t depth;
	uint8_t ui_state;
} df_verbose_row;

typedef struct df_description_row
{
	ui_box_state row;
	ui_button_state toggle;
	ui_label_state body;
	uint8_t summary[384];
	dd_string field_id;
} df_description_row;

enum
{
	DF_GALLERY_DETAIL_COLUMNS = 4,
	DF_GALLERY_ROW_PADDING = 4 /* DIP a gallery row adds round its thumbnail */
};

typedef struct df_gallery_detail_band
{
	ui_tiles_details spec;
	ui_tiles_detail_column columns[DF_GALLERY_DETAIL_COLUMNS];
} df_gallery_detail_band;

/* ---- View block & module state ------------------------------------------------------------------------------- */

typedef struct df_items_view_block
{
	ui_view view;
	ui_switch_state root_switch;
	ui_split_state items_split;
	ui_box_state edge_cover;
	ui_canvas_state edge;
	float edge_grab; /* where the pointer took the edge */
	bool edge_dragged;
	ui_scroll_state media_scroll;
	ui_switch_state media_switch;
	ui_viewer_state media_viewer;
	ui_video_state media_video;
	ui_canvas_state media_collage;
	ui_canvas_state media_monitor;
	ui_framebuffer_state media_c64_frame;
	ui_canvas_state media_c64_controls;

	ui_box_state selection_panel;
	ui_box_state video_transport;
	ui_button_state video_play_pause;
	ui_button_state video_options;
	ui_label_state video_elapsed;
	char video_elapsed_buf[24];
	ui_label_state video_duration;
	char video_duration_buf[24];
	ui_slider_state video_scrubber;
	ui_canvas_state video_look_mark;
	ui_canvas_state video_timeline; /* over the scrubber: takes the pointer, and leaves the wheel to the panel */

	ui_label_state selection_form_title;
	char selection_form_title_buf[128];
	ui_properties_state selection_props;
	ui_box_state selection_tags;
	ui_canvas_state selection_tag_text;
	ui_button_state selection_folder;
	char selection_folder_buf[DF_PATH_CAP];
	ui_table_state comparison_table;
	ui_button_state selection_name;
	char selection_name_buf[DF_PATH_CAP];
	ui_button_state selection_details;
	ui_button_state selection_more;
	ui_button_state video_full_screen;
	ui_repeat_state selection_grading;
	df_selection_action selection_grade_items[DF_MAX_GRADING_ACTIONS];
	ui_repeat_state selection_actions;
	df_selection_action selection_action_items[DF_MAX_SELECTION_ACTIONS];
	ui_control selection_rule;

	ui_box_state compare_actions;
	ui_button_state compare_pin_a;
	ui_button_state compare_pin_b;
	ui_button_state compare_delete_a;
	ui_button_state compare_delete_b;
	ui_button_state compare_unselect_a;
	ui_button_state compare_unselect_b;
	ui_label_state compare_equality;
	char compare_equality_buf[128];

	ui_box_state desc_section;
	ui_label_state desc_title;
	char desc_title_buf[128];
	ui_button_state desc_urls;
	ui_button_state desc_copy;
	ui_button_state desc_edit;
	df_description_row desc_rows[DF_DESC_FIELDS];
	df_array desc_text;
	df_array desc_pending;
	df_array desc_links;
	uint64_t desc_item;
	uint32_t desc_generation;

	ui_box_state faces_section;
	ui_label_state faces_title;
	ui_button_state faces_confirm_all;
	char faces_confirm_all_buf[64];
	ui_button_state faces_name_all;
	char faces_name_all_buf[64];
	ui_label_state faces_note;
	char faces_note_buf[128];
	char faces_title_buf[256];
	ui_canvas_state faces_marks;
	ui_repeat_state faces;
	df_item_face_cell face_cells[DF_MAX_ITEM_FACES];
	ui_button_state faces_add_person;
	ui_repeat_state faces_named;
	df_item_named_person named_people[DF_MAX_ITEM_NAMES];

	ui_box_state below_section;
	ui_switch_state below_switch;
	ui_code_state below_code;
	ui_hex_state below_hex;
	ui_list_state below_list;

	ui_box_state verbose_section;
	ui_box_state verbose_panel;
	ui_label_state verbose_title;
	ui_button_state verbose_copy;
	ui_tree_state verbose_tree;
	ui_label_state verbose_text;
	ui_hex_state verbose_hex;
	ui_picture_state verbose_picture;
	ui_button_state verbose_toggle;
	char verbose_toggle_buf[128];

	ui_box_state reading_notice;
	ui_canvas_state reading_notice_background;
	ui_label_state reading_line;
	char reading_line_buf[DF_LINE_CAP];
	ui_box_state notice_row;
	ui_label_state notice_text;
	char notice_text_buf[DF_LINE_CAP];
	ui_button_state notice_action;
	char notice_action_buf[DF_LINE_CAP];

	ui_box_state related_row;
	ui_label_state related_text;
	char related_text_buf[DF_LINE_CAP];
	ui_label_state related_presence;
	char related_presence_buf[128];

	ui_box_state looks_strip;
	ui_box_state looks_options;
	ui_button_state looks_more;
	ui_button_state looks_details;
	ui_label_state looks_labels[5]; /* what names the parts, in their order */
	ui_label_state looks_count;
	char looks_count_buf[64];
	ui_label_state looks_status;
	char looks_status_buf[DF_LINE_CAP];
	ui_slider_state looks_slider;
	ui_check_state looks_brightness;
	ui_check_state looks_warmth;
	ui_check_state looks_colors;
	ui_check_state looks_contrast;
	ui_check_state looks_layout;
	ui_radio_state looks_compare;
	ui_radio_state looks_start_at;

	ui_box_state places_row;
	ui_repeat_state places_chips;
	df_chip_item places_chip_items[DF_MAX_PLACES_CHIPS];
	ui_button_state places_header;
	ui_box_state sort_row;
	ui_canvas_state sort_where;
	ui_canvas_state playing_marks;
	ui_button_state playing_mark;
	ui_box_state playing_back_place;
	ui_canvas_state playing_back_ground;
	ui_icon_state playing_back_icon;
	ui_label_state playing_back_text;
	ui_button_state playing_back;
	ui_canvas_state sort_flip_ground;
	ui_label_state sort_flip_text;
	ui_icon_state sort_flip_icon;
	ui_button_state sort_new_folder;
	ui_button_state sort_recursive;
	ui_button_state sort_details;
	ui_button_state sort_flip;
	ui_label_state sort_text;
	char sort_flip_buf[64];
	char sort_text_buf[64];
	char places_header_buf[128];

	ui_tiles_state tiles;
	char rename_buf[DF_NAME_CAP];
	uint8_t rename_undo[512];

	ui_box_state footer_col;
	ui_separator_state footer_sep;
	ui_label_state footer_status;
	char footer_status_buf[DF_LINE_CAP];
	ui_box_state indexing_notice;
	ui_canvas_state indexing_notice_background;
	ui_label_state indexing_text;
	ui_box_state footer_copies_row;
	ui_label_state footer_copies_text;
	char footer_copies_text_buf[DF_LINE_CAP];
	ui_button_state footer_copies_link;
	ui_repeat_state footer_actions;
	df_footer_action_item footer_action_items[DF_MAX_FOOTER_ACTIONS];

	ui_viewer_state zoom_viewer;
} df_items_view_block;

enum
{
	PLAYING_MARK_HEIGHT = 18, /* dips: what a press on the map's mark takes */
	PLAYING_MARK_ARROW = 10
};

static const uint32_t playing_color = UINT32_C(0xFF2BAEFF); /* 0xAABBGGRR: orange */

/* What the playing clip's marks were last placed from. place_playing_marks */
typedef struct playing_marks_seen
{
	ld_rectf tile;
	float offset;
	int32_t beyond;
	int16_t before;
	int16_t wide;
	bool found;
	bool closed;
} playing_marks_seen;

/* The clip that plays, as the tiles laid it out, in their content's dips. In a closed group it is that group's heading. */
typedef struct playing_place
{
	ld_rectf tile;
	bool closed;
	bool found;
} playing_place;

typedef struct df_items_view_state
{
	df_items_view_block block;
	df_view_state* model;
	const df_view_state* bound_model; /* whose listing ID_ITEMS_TILES is bound over, or NULL */
	bool shown;                       /* between UI_EV_OPENED and UI_EV_CLOSED: the block's bounds are laid out */

	uint64_t playing_key;        /* whose place in the listing playing_position is */
	uint32_t playing_generation; /* the tiles' binding it was found in */
	uint32_t playing_position;   /* UINT32_MAX: not listed */
	playing_marks_seen playing_seen;
	playing_place playing_last; /* that clip's, for when the tiles are about to be laid out again */
	bool looks_options_open;

	df_array sections;             /* ui_section */
	df_array detail_bands;         /* df_gallery_detail_band, borrowed by the bound sections */
	uint64_t staged_item;          /* A nonzero tile key for the coalesced paint pass. */
	uint64_t minimap_pending_item; /* Only the current tooltip's requested thumbnail. */
	bool minimap_picture_ready;
	df_array sel_props;     /* df_selection_prop_record */
	/* What the face cells were made from. The pointers are only compared; a tile that arrives late finds turn moved on. */
	uint64_t faces_item;
	const df_face_store* faces_store;
	const df_overview* faces_overview;
	uint64_t faces_book_generation;
	bool faces_editable;
	bool faces_ticked; /* the section's buttons act on the ticked faces, not on all of them */
	char faces_said[DF_LINE_CAP]; /* what Ctrl+Z took back, in the heading until faces change again */
	bool faces_say_new;           /* not yet shown once: the change it tells of is not the next one */
	uint64_t
		face_pressed_at; /* df_now_ms: when a button of a face was last pressed, and which button of which face, where */
	uint64_t face_press_held_ms; /* a test's: a second click however slow the machine is */
	uint64_t face_pressed_place;
	uint32_t face_pressed;
	uint32_t face_pressed_button;
	bool faces_spent;     /* the selection was used by one of the section's buttons: the change that makes ends it */
	df_face_spot face_clicked; /* the face last selected or let go by a click, and when: a second click goes to it */
	uint64_t face_clicked_at;
	df_face_spot face_outlined; /* what the video was taken to: outlined until the video plays or moves */
	uint64_t face_outlined_item; /* 0: none */
	uint64_t face_outlined_at;
	double face_outlined_pos; /* where the video then stands; below 0 until it is there */
	bool faces_by_key;    /* the keyboard was brought to a face by a key, not by a press */
	df_face_spot faces_anchor; /* the face last selected on its own, where Shift's range starts */
	uint32_t faces_turn;
	df_array tags;          /* dd_string, interned: the shown item's */
	df_tag_chips tag_chips; /* the tags as they show */
	uint64_t tag_item;      /* whose tags show; 0: none */
	df_array menu_tags; /* dd_string: those the menu of a tag was opened over, and which of them it is for */
	size_t menu_tag;
	df_face_spot menu_face;   /* the face whose menu is open */
	size_t menu_picked_first; /* those selected, where that one was among them */
	size_t menu_picked;
	df_place_line place_line;
	df_array compare_rows;  /* df_selection_row */
	float comparison_width; /* the panel's, when the comparison's columns were last given theirs */
	df_array verbose_rows;  /* df_verbose_row */
	df_array verbose_bytes; /* uint8_t */
	dd_arena verbose_titles;
	uint64_t verbose_key;
	const df_display_state* verbose_display;
	const void* verbose_blocks;
	const void* verbose_streams;
	size_t verbose_block_count;
	size_t verbose_stream_count;
	df_array visible_keys;    /* uint64_t: the items marked VISIBLE, in the order their thumbnails are wanted */
	df_array visible_scratch; /* uint64_t: the window's positions in listing.order while it is built */
	const df_view_state* window_model; /* whose listing the range, the window and its marks are in, or NULL */
	uint32_t range_first;              /* the positions of listing.order the tiles show, collapsed sections included */
	uint32_t range_count;
	uint32_t range_shown; /* how many of those positions show */
	size_t trim_first;    /* the window the last trim kept, and the listing it kept it in */
	size_t trim_count;
	uint64_t trim_generation;
	bool trim_due; /* the tiles have moved half a page from that window, or show another listing */

	df_thumb_cache_entry thumb_cache[DF_THUMB_CACHE_SLOTS];
	size_t thumb_cache_bytes;
	uint64_t thumb_cache_clock;
	df_hash thumb_cache_map; /* item key -> slot index + 1 */
	bool thumb_cache_map_init;
	draw_textures* thumb_cache_textures; /* the table the cache's textures are in; a ref means nothing in another */

	df_search notice_asked_search;
	df_search_notice notice_scratch;
	char drop_destination[DF_PATH_CAP];
	bool notice_asked_nothing;
	bool notice_asked_reading;
	bool has_notice_asked;
	bool has_notice_facts;
	df_search_notice_facts notice_facts;
	uint64_t notice_request;
	df_cancel notice_cancel;
	df_search notice_action_search;
	df_search footer_copies_search;

	bool breakdown_expanded;
	bool reading_line_active;
	double next_first_read_check;
	double next_thumbnail_retry;
	int32_t scroll_direction;
	uint32_t sel_props_generation;
	uint64_t selection_folder_key;
	dd_string selection_name;        /* interned: the shown item's file name */
	dd_string selection_name_fitted; /* what the link was made from, and the width it had */
	float selection_name_room;
	uint32_t active_monitor_kind; /* df_media_presentation_kind */
	ld_pointf compare_pointer;    /* in the window's dips, including when the preview pane gives way */
	df_media_monitor_state monitor;
	df_c64_picture_state c64_picture;
	float wheel;          /* notches turned over the picture towards the next item, less those taken */
	df_zoom_nav zoom_nav; /* over the zoom viewer */
} df_items_view_state;

/* ---- View definition ----------------------------------------------------------------------------------------- */

/* A button over a face, on a ground of its own: two rows. */
#define FACE_BUTTON_DEF(at, member, button_id, glyph, text_id)                                                         \
	{.kind = UI_ROW,                                                                                                   \
	 .children = 1,                                                                                                    \
	 .width = DF_ITEM_FACE_BUTTON,                                                                                     \
	 .height = DF_ITEM_FACE_BUTTON,                                                                                    \
	 .flags = UI_PANEL | UI_BORDER,                                                                                    \
	 .state = offsetof(df_items_view_block, face_cells) + offsetof(df_item_face_cell, ground) +                        \
	          (at) * sizeof(ui_box_state)},                                                                            \
	{                                                                                                                  \
		.kind = UI_BUTTON, .id = (button_id), .label = (text_id), .icon = (glyph), .width = DF_ITEM_FACE_BUTTON,       \
		.height = DF_ITEM_FACE_BUTTON, .flags = UI_TOOLTIP | UI_BUTTON_ICON_ONLY,                                      \
		.state = offsetof(df_items_view_block, face_cells) + offsetof(df_item_face_cell, member)                       \
	}

#define DESCRIPTION_ROW(n)                                                                                             \
	{.kind = UI_COLUMN,                                                                                                \
	 .children = 2,                                                                                                    \
	 .id = ID_DESC_ROW + (n),                                                                                          \
	 .flags = UI_HIDDEN,                                                                                               \
	 .state = (uint32_t)offsetof(df_items_view_block, desc_rows[n].row)},                                              \
		{.kind = UI_ROW, .children = 1},                                                                               \
		{.kind = UI_BUTTON,                                                                                            \
	     .id = ID_DESC_TOGGLE + (n),                                                                                   \
	     .style = UI_BUTTON_FLAT,                                                                                      \
	     .flags = UI_HIDDEN,                                                                                           \
	     .state = (uint32_t)offsetof(df_items_view_block, desc_rows[n].toggle),                                        \
	     .buffer = (uint32_t)offsetof(df_items_view_block, desc_rows[n].summary),                                      \
	     .capacity = sizeof(((df_description_row*)0)->summary)},                                                       \
	{                                                                                                                  \
		.kind = UI_LABEL, .id = ID_DESC_BODY + (n), .flags = UI_WRAP | UI_SELECTABLE | UI_FOCUSABLE | UI_HIDDEN,       \
		.state = (uint32_t)offsetof(df_items_view_block, desc_rows[n].body)                                            \
	}

static ui_def items_def[] =
	{{.kind = UI_SWITCH,
      .children = 2,
      .id = ID_ROOT_SWITCH,
      .flags = UI_POINTER,
      .state = offsetof(df_items_view_block, root_switch)},

     /* Child 0: Normal split view (media pane | items pane) */
     {.kind = UI_DOCK, .children = 2},
     {.kind = UI_SPLIT,
      .children = 2,
      .id = ID_ITEMS_SPLIT,
      .style = UI_SPLIT_ROW,
      .flags = UI_SPLIT_RATIO,
      .state = offsetof(df_items_view_block, items_split)},

     /* Left pane: scrollable media & selection column */
     {.kind = UI_SCROLL,
      .children = 1,
      .id = ID_MEDIA_SCROLL,
      .style = UI_SCROLL_VERTICAL,
      .state = offsetof(df_items_view_block, media_scroll)},
     {.kind = UI_COLUMN, .children = 6, .pad = 8, .gap = 8, .align = UI_JUSTIFY_CENTRE},

     {.kind = UI_SWITCH,
      .children = 6,
      .id = ID_MEDIA_SWITCH,
      .min_height = 64,
      .flags = UI_SCROLL_FIT,
      .state = offsetof(df_items_view_block, media_switch)},
     {.kind = UI_SPACER, .id = ID_MEDIA_NONE},
     {.kind = UI_VIEWER,
      .id = ID_MEDIA_VIEWER,
      .style = UI_VIEWER_CLICK_ZOOM | UI_VIEWER_WHEEL_PASS,
      .flags = UI_FOCUSABLE,
      .state = offsetof(df_items_view_block, media_viewer)},
     {.kind = UI_VIDEO, .id = ID_MEDIA_VIDEO, .state = offsetof(df_items_view_block, media_video)},
     {.kind = UI_CANVAS,
      .id = ID_MEDIA_COLLAGE,
      .min_height = 120,
      .state = offsetof(df_items_view_block, media_collage)},
     {.kind = UI_CANVAS,
      .id = ID_MEDIA_MONITOR,
      .min_height = 120,
      .state = offsetof(df_items_view_block, media_monitor)},
     {.kind = UI_COLUMN, .children = 2, .gap = 4},
     {.kind = UI_FRAMEBUFFER, .id = ID_MEDIA_C64_FRAME, .state = offsetof(df_items_view_block, media_c64_frame)},
     {.kind = UI_CANVAS,
      .id = ID_MEDIA_C64_CONTROLS,
      .height = 36,
      .flags = UI_FOCUSABLE,
      .state = offsetof(df_items_view_block, media_c64_controls)},

     {.kind = UI_COLUMN,
      .children = 9,
      .id = ID_SELECTION_PANEL,
      .pad = 8,
      .gap = 4,
      .flags = UI_PANEL | UI_HIDDEN,
      .state = offsetof(df_items_view_block, selection_panel)},
     {.kind = UI_ROW,
      .children = 6,
      .id = ID_VIDEO_TRANSPORT,
      .gap = 6,
      .flags = UI_HIDDEN,
      .state = offsetof(df_items_view_block, video_transport)},
     {.kind = UI_BUTTON,
      .id = ID_VIDEO_PLAY_PAUSE,
      .width = 28,
      .style = UI_BUTTON_ICON,
      .icon = DF_ICON_PLAY,
      .state = offsetof(df_items_view_block, video_play_pause)},
     {.kind = UI_LABEL,
      .id = ID_VIDEO_ELAPSED,
      .style = UI_TEXT_SMALL,
      .state = offsetof(df_items_view_block, video_elapsed),
      .buffer = offsetof(df_items_view_block, video_elapsed_buf),
      .capacity = sizeof(((df_items_view_block*)0)->video_elapsed_buf)},
     {.kind = UI_DOCK, .children = 3, .grow = 1},
     {.kind = UI_SLIDER,
      .id = ID_VIDEO_SCRUBBER,
      .style = UI_SLIDER_TIMELINE,
      .flags = UI_TOOLTIP,
      .dock = UI_FILL,
      .min = 0.0,
      .max = 1000.0,
      .step = 1.0,
      .state = offsetof(df_items_view_block, video_scrubber)},
     {.kind = UI_CANVAS,
      .id = ID_VIDEO_TIMELINE,
      .dock = UI_OVER,
      .flags = UI_TOOLTIP | UI_DECORATIVE,
      .state = offsetof(df_items_view_block, video_timeline)},
     {.kind = UI_CANVAS,
      .id = ID_VIDEO_LOOK_MARK,
      .dock = UI_OVER,
      .flags = UI_DECORATIVE,
      .state = offsetof(df_items_view_block, video_look_mark)},
     {.kind = UI_LABEL,
      .id = ID_VIDEO_DURATION,
      .style = UI_TEXT_SMALL,
      .state = offsetof(df_items_view_block, video_duration),
      .buffer = offsetof(df_items_view_block, video_duration_buf),
      .capacity = sizeof(((df_items_view_block*)0)->video_duration_buf)},
     {.kind = UI_BUTTON,
      .id = ID_VIDEO_OPTIONS,
      .label = DF_T_COMMAND_PLAYBACK_MENU,
      .style = UI_BUTTON_MENU,
      .flags = UI_BUTTON_ICON_ONLY | UI_TOOLTIP,
      .icon = DF_ICON_MEDIA_OPTIONS,
      .group = DF_MENU_PLAYBACK,
      .state = offsetof(df_items_view_block, video_options)},
     {.kind = UI_BUTTON,
      .id = ID_VIDEO_FULL_SCREEN,
      .label = DF_T_COMMAND_FULLSCREEN,
      .style = UI_BUTTON_ICON,
      .icon = DF_ICON_FULLSCREEN,
      .command = DF_CMD_VIEW_FULLSCREEN,
      .width = 28,
      .flags = UI_TOOLTIP,
      .state = offsetof(df_items_view_block, video_full_screen)},

     /* A click on a tag lists the items that hold it. A drag selects them to copy, which a fact is not for. */
     {.kind = UI_ROW,
      .children = 1,
      .id = ID_SELECTION_TAGS,
      .gap = 4,
      .flags = UI_HIDDEN,
      .state = offsetof(df_items_view_block, selection_tags)},
     {.kind = UI_CANVAS,
      .id = ID_SELECTION_TAG_TEXT,
      .grow = 1,
      .align = UI_ALIGN_CENTRE,
      .state = offsetof(df_items_view_block, selection_tag_text)},
     {.kind = UI_LABEL,
      .id = ID_SELECTION_FORM_TITLE,
      .min_width = 64,
      .style = UI_TEXT_HEADING,
      .flags = UI_HIDDEN,
      .state = offsetof(df_items_view_block, selection_form_title),
      .buffer = offsetof(df_items_view_block, selection_form_title_buf),
      .capacity = sizeof(((df_items_view_block*)0)->selection_form_title_buf)},
     /* One item's name and, to the right or below where they do not fit, the grade and what acts on it. */
     {.kind = UI_ROW, .children = 2, .gap = 4, .flags = UI_WRAP, .align = UI_JUSTIFY_BETWEEN},
     {.kind = UI_ROW, .children = 2, .gap = 4},
     {.kind = UI_BUTTON,
      .id = ID_SELECTION_NAME,
      .style = UI_BUTTON_LINK,
      .align = UI_ALIGN_CENTRE,
      .flags = UI_HIDDEN | UI_TOOLTIP,
      .state = offsetof(df_items_view_block, selection_name),
      .buffer = offsetof(df_items_view_block, selection_name_buf),
      .capacity = sizeof(((df_items_view_block*)0)->selection_name_buf)},
     {.kind = UI_BUTTON,
      .id = ID_SELECTION_DETAILS,
      .label = DF_T_DETAILS,
      .style = UI_BUTTON_FLAT,
      .icon = DF_ICON_DOWN,
      .align = UI_ALIGN_CENTRE,
      .flags = UI_HIDDEN | UI_TOOLTIP,
      .state = offsetof(df_items_view_block, selection_details)},
     {.kind = UI_ROW, .children = 3, .gap = 4, .align = UI_ALIGN_CENTRE, .flags = UI_WRAP},
     {.kind = UI_REPEAT,
      .children = 1,
      .id = ID_SELECTION_GRADING,
      .style = UI_REPEAT_ROW,
      .gap = 1,
      .flags = UI_WRAP | UI_HIDDEN,
      .state = offsetof(df_items_view_block, selection_grading),
      .extra = offsetof(df_items_view_block, selection_grade_items),
      .extra_capacity = sizeof(((df_items_view_block*)0)->selection_grade_items),
      .stride = sizeof(df_selection_action)},
     {.kind = UI_BUTTON,
      .id = ID_SELECTION_GRADE_ACTION,
      .style = UI_BUTTON_FLAT,
      .width = 18,
      .flags = UI_TOOLTIP | UI_BUTTON_ICON_ONLY,
      .state = offsetof(df_items_view_block, selection_grade_items) + offsetof(df_selection_action, button),
      .buffer = offsetof(df_items_view_block, selection_grade_items) + offsetof(df_selection_action, text),
      .capacity = sizeof(((df_selection_action*)0)->text)},
     {.kind = UI_REPEAT,
      .children = 1,
      .id = ID_SELECTION_ACTIONS,
      .style = UI_REPEAT_ROW,
      .gap = 2,
      .flags = UI_WRAP | UI_HIDDEN,
      .state = offsetof(df_items_view_block, selection_actions),
      .extra = offsetof(df_items_view_block, selection_action_items),
      .extra_capacity = sizeof(((df_items_view_block*)0)->selection_action_items),
      .stride = sizeof(df_selection_action)},
     {.kind = UI_BUTTON,
      .id = ID_SELECTION_ACTION,
      .style = UI_BUTTON_FLAT,
      .flags = UI_TOOLTIP,
      .state = offsetof(df_items_view_block, selection_action_items) + offsetof(df_selection_action, button),
      .buffer = offsetof(df_items_view_block, selection_action_items) + offsetof(df_selection_action, text),
      .capacity = sizeof(((df_selection_action*)0)->text)},
     {.kind = UI_BUTTON,
      .id = ID_SELECTION_MORE,
      .label = DF_T_MORE,
      .style = UI_BUTTON_FLAT,
      .icon = DF_ICON_MORE,
      .flags = UI_HIDDEN | UI_TOOLTIP | UI_BUTTON_ICON_ONLY,
      .state = offsetof(df_items_view_block, selection_more)},
     {.kind = UI_SEPARATOR,
      .id = ID_SELECTION_RULE,
      .flags = UI_HIDDEN,
      .state = offsetof(df_items_view_block, selection_rule)},
     {.kind = UI_BUTTON,
      .id = ID_SELECTION_FOLDER,
      .style = UI_BUTTON_LINK,
      .flags = UI_HIDDEN,
      .state = offsetof(df_items_view_block, selection_folder),
      .buffer = offsetof(df_items_view_block, selection_folder_buf),
      .capacity = sizeof(((df_items_view_block*)0)->selection_folder_buf)},
     {.kind = UI_PROPERTIES,
      .id = ID_SELECTION_PROPS,
      .style = UI_PROPERTIES_INLINE,
      .flags = UI_HIDDEN,
      .state = offsetof(df_items_view_block, selection_props)},

     {.kind = UI_ROW,
      .children = 7,
      .id = ID_COMPARE_ACTIONS,
      .gap = 6,
      .align = UI_ALIGN_CENTRE,
      .flags = UI_HIDDEN | UI_WRAP,
      .state = offsetof(df_items_view_block, compare_actions)},
     {.kind = UI_BUTTON,
      .id = ID_COMPARE_PIN_A,
      .style = UI_BUTTON_TOGGLE,
      .icon = DF_ICON_PINNED,
      .text = DD_STR("Pin A"),
      .state = offsetof(df_items_view_block, compare_pin_a)},
     {.kind = UI_BUTTON,
      .id = ID_COMPARE_UNSELECT_A,
      .style = UI_BUTTON_FLAT,
      .text = DD_STR("Unselect A"),
      .state = offsetof(df_items_view_block, compare_unselect_a)},
     {.kind = UI_BUTTON,
      .id = ID_COMPARE_DELETE_A,
      .style = UI_BUTTON_FLAT,
      .text = DD_STR("Delete A"),
      .state = offsetof(df_items_view_block, compare_delete_a)},
     {.kind = UI_BUTTON,
      .id = ID_COMPARE_PIN_B,
      .style = UI_BUTTON_TOGGLE,
      .icon = DF_ICON_PINNED,
      .text = DD_STR("Pin B"),
      .state = offsetof(df_items_view_block, compare_pin_b)},
     {.kind = UI_BUTTON,
      .id = ID_COMPARE_UNSELECT_B,
      .style = UI_BUTTON_FLAT,
      .text = DD_STR("Unselect B"),
      .state = offsetof(df_items_view_block, compare_unselect_b)},
     {.kind = UI_BUTTON,
      .id = ID_COMPARE_DELETE_B,
      .style = UI_BUTTON_FLAT,
      .text = DD_STR("Delete B"),
      .state = offsetof(df_items_view_block, compare_delete_b)},
     {.kind = UI_LABEL,
      .id = ID_COMPARE_EQUALITY,
      .grow = 1,
      .style = UI_TEXT_MUTED,
      .state = offsetof(df_items_view_block, compare_equality),
      .buffer = offsetof(df_items_view_block, compare_equality_buf),
      .capacity = sizeof(((df_items_view_block*)0)->compare_equality_buf)},

     {.kind = UI_TABLE,
      .id = ID_COMPARISON_TABLE,
      .min_height = 96,
      .flags = UI_HIDDEN | UI_READ_ONLY,
      .state = offsetof(df_items_view_block, comparison_table)},

     {.kind = UI_COLUMN,
      .children = 1 + DF_DESC_FIELDS,
      .id = ID_DESC_SECTION,
      .pad = 8,
      .gap = 4,
      .flags = UI_PANEL | UI_HIDDEN,
      .state = offsetof(df_items_view_block, desc_section)},
     {.kind = UI_ROW, .children = 4, .gap = 4, .align = UI_ALIGN_CENTRE},
     {.kind = UI_LABEL,
      .id = ID_DESC_TITLE,
      .grow = 1,
      .style = UI_TEXT_STRONG,
      .state = offsetof(df_items_view_block, desc_title),
      .buffer = offsetof(df_items_view_block, desc_title_buf),
      .capacity = sizeof(((df_items_view_block*)0)->desc_title_buf)},
     {.kind = UI_BUTTON,
      .id = ID_DESC_URLS,
      .label = DF_T_OPEN_LINK_CHOOSE,
      .width = 24,
      .style = UI_BUTTON_ICON,
      .icon = DF_ICON_LINK,
      .flags = UI_TOOLTIP | UI_BUTTON_ICON_ONLY | UI_HIDDEN,
      .state = offsetof(df_items_view_block, desc_urls)},
     {.kind = UI_BUTTON,
      .id = ID_DESC_COPY,
      .label = DF_T_COPY_TO_CLIPBOARD,
      .width = 24,
      .style = UI_BUTTON_ICON,
      .icon = DF_ICON_EDIT_COPY,
      .flags = UI_TOOLTIP | UI_BUTTON_ICON_ONLY,
      .state = offsetof(df_items_view_block, desc_copy)},
     {.kind = UI_BUTTON,
      .id = ID_DESC_EDIT,
      .width = 24,
      .style = UI_BUTTON_ICON,
      .command = DF_CMD_TOOL_EDIT_DESCRIPTION,
      .flags = UI_TOOLTIP,
      .state = offsetof(df_items_view_block, desc_edit)},
     DESCRIPTION_ROW(0),
     DESCRIPTION_ROW(1),
     DESCRIPTION_ROW(2),
     DESCRIPTION_ROW(3),
     DESCRIPTION_ROW(4),
     DESCRIPTION_ROW(5),

     /* The faces found in the item, below what shares the room with its media. */
     {.kind = UI_COLUMN,
      .children = 4,
      .id = ID_FACES_SECTION,
      .pad = 8,
      .gap = 6,
      .flags = UI_PANEL | UI_HIDDEN | UI_SCROLL_DETAIL,
      .state = offsetof(df_items_view_block, faces_section)},
     {.kind = UI_ROW, .children = 4, .gap = 8, .flags = UI_WRAP},
     {.kind = UI_LABEL,
      .id = ID_FACES_TITLE,
      .style = UI_TEXT_STRONG,
      .grow = 1,
      .state = offsetof(df_items_view_block, faces_title),
      .buffer = offsetof(df_items_view_block, faces_title_buf),
      .capacity = sizeof(((df_items_view_block*)0)->faces_title_buf)},
     {.kind = UI_BUTTON,
      .id = ID_FACES_CONFIRM_ALL,
      .icon = DF_ICON_CHECK,
      .flags = UI_TOOLTIP | UI_HIDDEN,
      .state = offsetof(df_items_view_block, faces_confirm_all),
      .buffer = offsetof(df_items_view_block, faces_confirm_all_buf),
      .capacity = sizeof(((df_items_view_block*)0)->faces_confirm_all_buf)},
     {.kind = UI_BUTTON,
      .id = ID_FACES_NAME_ALL,
      .icon = DF_ICON_RENAME,
      .flags = UI_TOOLTIP | UI_HIDDEN,
      .state = offsetof(df_items_view_block, faces_name_all),
      .buffer = offsetof(df_items_view_block, faces_name_all_buf),
      .capacity = sizeof(((df_items_view_block*)0)->faces_name_all_buf)},
     {.kind = UI_BUTTON,
      .id = ID_FACES_ADD_PERSON,
      .icon = DF_ICON_ADD,
      .label = DF_T_FACES_ADD_PERSON,
      .flags = UI_TOOLTIP,
      .state = offsetof(df_items_view_block, faces_add_person)},
     {.kind = UI_LABEL,
      .id = ID_FACES_NOTE,
      .flags = UI_WRAP | UI_HIDDEN,
      .state = offsetof(df_items_view_block, faces_note),
      .buffer = offsetof(df_items_view_block, faces_note_buf),
      .capacity = sizeof(((df_items_view_block*)0)->faces_note_buf)},
     {.kind = UI_DOCK, .children = 2},
     {.kind = UI_REPEAT,
      .children = 1,
      .dock = UI_FILL,
      .id = ID_FACES_CELLS,
      .style = UI_REPEAT_ROW,
      .gap = 4,
      .flags = UI_WRAP,
      .state = offsetof(df_items_view_block, faces),
      .extra = offsetof(df_items_view_block, face_cells),
      .extra_capacity = sizeof(((df_items_view_block*)0)->face_cells),
      .stride = sizeof(df_item_face_cell)},
     {.kind = UI_COLUMN,
      .children = 1,
      .width = DF_ITEM_FACE_SIZE + 2 * DF_ITEM_FACE_PAD,
      .state = offsetof(df_items_view_block, face_cells) + offsetof(df_item_face_cell, box)},
     {.kind = UI_DOCK, .children = 3},
     {.kind = UI_COLUMN, .children = 3, .dock = UI_FILL, .pad = DF_ITEM_FACE_PAD, .gap = 2},
     {.kind = UI_PICTURE,
      .width = DF_ITEM_FACE_SIZE,
      .height = DF_ITEM_FACE_SIZE,
      .align = UI_ALIGN_CENTRE,
      .state = offsetof(df_items_view_block, face_cells) + offsetof(df_item_face_cell, picture)},
     {.kind = UI_LABEL,
      .align = UI_JUSTIFY_CENTRE,
      .flags = UI_WRAP,
      .state = offsetof(df_items_view_block, face_cells) + offsetof(df_item_face_cell, name),
      .buffer = offsetof(df_items_view_block, face_cells) + offsetof(df_item_face_cell, name_text),
      .capacity = sizeof(((df_item_face_cell*)0)->name_text)},
     {.kind = UI_LABEL,
      .style = UI_TEXT_SMALL,
      .align = UI_JUSTIFY_CENTRE,
      .state = offsetof(df_items_view_block, face_cells) + offsetof(df_item_face_cell, detail),
      .buffer = offsetof(df_items_view_block, face_cells) + offsetof(df_item_face_cell, detail_text),
      .capacity = sizeof(((df_item_face_cell*)0)->detail_text)},
     {.kind = UI_BUTTON,
      .id = ID_FACE_TICK,
      .style = UI_BUTTON_LINK,
      .dock = UI_OVER,
      .flags = UI_TOOLTIP | UI_BUTTON_ICON_ONLY,
      .state = offsetof(df_items_view_block, face_cells) + offsetof(df_item_face_cell, pick),
      .buffer = offsetof(df_items_view_block, face_cells) + offsetof(df_item_face_cell, name_text),
      .capacity = sizeof(((df_item_face_cell*)0)->name_text)},
     /* The buttons over the picture, as in Faces: two rows of them, and what is between is the face's to be clicked. */
     {.kind = UI_COLUMN, .children = 3, .dock = UI_OVER, .pad = DF_ITEM_FACE_PAD + DF_ITEM_FACE_INSET},
     {.kind = UI_ROW, .children = 3, .height = DF_ITEM_FACE_BUTTON},
     FACE_BUTTON_DEF(DF_FACE_BUTTON_CONFIRM, confirm, ID_FACE_CONFIRM, DF_ICON_CHECK, DF_T_BUTTON_CONFIRM),
     {.kind = UI_SPACER, .grow = 1},
     FACE_BUTTON_DEF(DF_FACE_BUTTON_REJECT, reject, ID_FACE_REJECT, DF_ICON_REMOVE2, DF_T_FACES_REJECT),
     {.kind = UI_SPACER, .height = DF_ITEM_FACE_SIZE - 2 * (DF_ITEM_FACE_BUTTON + DF_ITEM_FACE_INSET)},
     {.kind = UI_ROW, .children = 5, .height = DF_ITEM_FACE_BUTTON},
     FACE_BUTTON_DEF(DF_FACE_BUTTON_NAME, rename, ID_FACE_NAME, DF_ICON_RENAME, DF_T_FACES_NAME_FACE),
     {.kind = UI_SPACER, .grow = 1},
     FACE_BUTTON_DEF(DF_FACE_BUTTON_HIDE, hide, ID_FACE_HIDE, DF_ICON_CANCEL, DF_T_COMMAND_FACE_HIDE),
     {.kind = UI_SPACER, .grow = 1},
     FACE_BUTTON_DEF(DF_FACE_BUTTON_NOT_A_FACE, not_a_face, ID_FACE_NOT_A_FACE, DF_ICON_BLOCK,
                     DF_T_COMMAND_FACE_NOT_A_FACE),
     {.kind = UI_CANVAS,
      .id = ID_FACES_MARKS,
      .dock = UI_OVER,
      .flags = UI_DECORATIVE,
      .state = offsetof(df_items_view_block, faces_marks)},
     {.kind = UI_REPEAT,
      .children = 1,
      .id = ID_FACES_NAMED,
      .style = UI_REPEAT_ROW,
      .gap = 12,
      .flags = UI_WRAP | UI_HIDDEN,
      .state = offsetof(df_items_view_block, faces_named),
      .extra = offsetof(df_items_view_block, named_people),
      .extra_capacity = sizeof(((df_items_view_block*)0)->named_people),
      .stride = sizeof(df_item_named_person)},
     {.kind = UI_ROW,
      .children = 2,
      .align = UI_ALIGN_CENTRE,
      .state = offsetof(df_items_view_block, named_people) + offsetof(df_item_named_person, box)},
     {.kind = UI_BUTTON,
      .id = ID_FACES_NAMED_PERSON,
      .style = UI_BUTTON_FLAT,
      .icon = DF_ICON_PERSON,
      .flags = UI_TOOLTIP,
      .state = offsetof(df_items_view_block, named_people) + offsetof(df_item_named_person, person),
      .buffer = offsetof(df_items_view_block, named_people) + offsetof(df_item_named_person, name_text),
      .capacity = sizeof(((df_item_named_person*)0)->name_text)},
     {.kind = UI_BUTTON,
      .id = ID_FACES_NAMED_REMOVE,
      .label = DF_T_FACES_REMOVE_PERSON,
      .width = 24,
      .style = UI_BUTTON_ICON,
      .icon = DF_ICON_REMOVE2,
      .flags = UI_TOOLTIP | UI_BUTTON_ICON_ONLY,
      .state = offsetof(df_items_view_block, named_people) + offsetof(df_item_named_person, remove)},

     {.kind = UI_COLUMN,
      .children = 1,
      .id = ID_BELOW_SECTION,
      .flags = UI_HIDDEN | UI_SCROLL_DETAIL,
      .state = offsetof(df_items_view_block, below_section)},
     {.kind = UI_SWITCH, .children = 4, .id = ID_BELOW_SWITCH, .state = offsetof(df_items_view_block, below_switch)},
     {.kind = UI_SPACER, .id = ID_BELOW_NONE},
     {.kind = UI_CODE,
      .id = ID_BELOW_CODE,
      .min_height = 160,
      .flags = UI_READ_ONLY,
      .state = offsetof(df_items_view_block, below_code)},
     {.kind = UI_HEX, .id = ID_BELOW_HEX, .min_height = 160, .state = offsetof(df_items_view_block, below_hex)},
     {.kind = UI_LIST, .id = ID_BELOW_LIST, .min_height = 160, .state = offsetof(df_items_view_block, below_list)},

     {.kind = UI_COLUMN,
      .children = 2,
      .id = ID_VERBOSE_SECTION,
      .gap = 6,
      .flags = UI_HIDDEN | UI_SCROLL_DETAIL,
      .state = offsetof(df_items_view_block, verbose_section)},
     {.kind = UI_COLUMN,
      .children = 5,
      .id = ID_VERBOSE_PANEL,
      .pad = 8,
      .gap = 4,
      .flags = UI_PANEL | UI_HIDDEN,
      .state = offsetof(df_items_view_block, verbose_panel)},
     {.kind = UI_ROW, .children = 2, .gap = 4, .align = UI_ALIGN_CENTRE},
     {.kind = UI_LABEL,
      .label = DF_T_METADATA_TITLE,
      .grow = 1,
      .style = UI_TEXT_STRONG,
      .state = offsetof(df_items_view_block, verbose_title)},
     {.kind = UI_BUTTON,
      .id = ID_VERBOSE_COPY,
      .label = DF_T_COPY_TO_CLIPBOARD,
      .width = 24,
      .style = UI_BUTTON_ICON,
      .icon = DF_ICON_EDIT_COPY,
      .flags = UI_TOOLTIP | UI_BUTTON_ICON_ONLY,
      .state = offsetof(df_items_view_block, verbose_copy)},
     {.kind = UI_TREE,
      .id = ID_VERBOSE_TREE,
      .flags = UI_SCROLL_CONTENT,
      .state = offsetof(df_items_view_block, verbose_tree)},
     {.kind = UI_LABEL,
      .id = ID_VERBOSE_TEXT,
      .flags = UI_HIDDEN | UI_WRAP | UI_SELECTABLE | UI_FOCUSABLE,
      .state = offsetof(df_items_view_block, verbose_text)},
     {.kind = UI_HEX,
      .id = ID_VERBOSE_HEX,
      .flags = UI_HIDDEN | UI_READ_ONLY | UI_SCROLL_CONTENT,
      .state = offsetof(df_items_view_block, verbose_hex)},
     {.kind = UI_PICTURE,
      .id = ID_VERBOSE_PICTURE,
      .height = 180,
      .flags = UI_HIDDEN,
      .state = offsetof(df_items_view_block, verbose_picture)},
     {.kind = UI_ROW, .children = 1, .align = UI_JUSTIFY_CENTRE},
     {.kind = UI_BUTTON,
      .id = ID_VERBOSE_TOGGLE,
      .style = UI_BUTTON_LINK,
      .command = DF_CMD_VERBOSE_METADATA,
      .state = offsetof(df_items_view_block, verbose_toggle),
      .buffer = offsetof(df_items_view_block, verbose_toggle_buf),
      .capacity = sizeof(((df_items_view_block*)0)->verbose_toggle_buf)},

     /* Right pane: notices, the tiles grid and footer */
     {.kind = UI_COLUMN, .children = 8, .pad_y = 4},

     {.kind = UI_DOCK,
      .children = 2,
      .id = ID_READING_NOTICE,
      .pad_x = 8,
      .pad_y = 4,
      .flags = UI_HIDDEN,
      .state = offsetof(df_items_view_block, reading_notice)},
     {.kind = UI_CANVAS,
      .id = ID_READING_NOTICE_BACKGROUND,
      .dock = UI_OVER,
      .state = offsetof(df_items_view_block, reading_notice_background)},
     {.kind = UI_COLUMN, .children = 1, .dock = UI_FILL, .pad_x = 12, .pad_y = 8},
     {.kind = UI_LABEL,
      .id = ID_READING_LINE,
      .flags = UI_WRAP,
      .state = offsetof(df_items_view_block, reading_line),
      .buffer = offsetof(df_items_view_block, reading_line_buf),
      .capacity = sizeof(((df_items_view_block*)0)->reading_line_buf)},

     {.kind = UI_ROW,
      .children = 2,
      .id = ID_NOTICE_ROW,
      .pad_x = 8,
      .pad_y = 4,
      .gap = 8,
      .align = UI_ALIGN_CENTRE | UI_JUSTIFY_CENTRE,
      .flags = UI_HIDDEN,
      .state = offsetof(df_items_view_block, notice_row)},
     {.kind = UI_LABEL,
      .id = ID_NOTICE_TEXT,
      .flags = UI_WRAP,
      .state = offsetof(df_items_view_block, notice_text),
      .buffer = offsetof(df_items_view_block, notice_text_buf),
      .capacity = sizeof(((df_items_view_block*)0)->notice_text_buf)},
     {.kind = UI_BUTTON,
      .id = ID_NOTICE_ACTION,
      .style = UI_BUTTON_LINK,
      .state = offsetof(df_items_view_block, notice_action),
      .buffer = offsetof(df_items_view_block, notice_action_buf),
      .capacity = sizeof(((df_items_view_block*)0)->notice_action_buf)},

     {.kind = UI_ROW,
      .children = 2,
      .id = ID_RELATED_ROW,
      .pad_x = 8,
      .pad_y = 4,
      .gap = 8,
      .align = UI_ALIGN_CENTRE | UI_JUSTIFY_CENTRE,
      .flags = UI_HIDDEN,
      .state = offsetof(df_items_view_block, related_row)},
     {.kind = UI_LABEL,
      .id = ID_RELATED_TEXT,
      .state = offsetof(df_items_view_block, related_text),
      .buffer = offsetof(df_items_view_block, related_text_buf),
      .capacity = sizeof(((df_items_view_block*)0)->related_text_buf)},
     {.kind = UI_LABEL,
      .id = ID_RELATED_PRESENCE,
      .style = UI_TEXT_MUTED,
      .state = offsetof(df_items_view_block, related_presence),
      .buffer = offsetof(df_items_view_block, related_presence_buf),
      .capacity = sizeof(((df_items_view_block*)0)->related_presence_buf)},

     /* What finds similar looks: how close, by what, and how a match plays (docs/looks.md). */
     {.kind = UI_COLUMN,
      .children = 4,
      .id = ID_LOOKS_STRIP,
      .pad_x = 12,
      .pad_y = 6,
      .gap = 6,
      .flags = UI_HIDDEN,
      .state = offsetof(df_items_view_block, looks_strip)},
     {.kind = UI_ROW, .children = 4, .gap = 12},
     {.kind = UI_LABEL,
      .label = DF_T_LOOKS_TITLE,
      .style = UI_TEXT_HEADING,
      .state = (uint32_t)offsetof(df_items_view_block, looks_labels[0])},
     {.kind = UI_LABEL,
      .id = ID_LOOKS_COUNT,
      .grow = 1,
      .align = UI_ALIGN_CENTRE,
      .state = offsetof(df_items_view_block, looks_count),
      .buffer = offsetof(df_items_view_block, looks_count_buf),
      .capacity = sizeof(((df_items_view_block*)0)->looks_count_buf)},
     {.kind = UI_BUTTON,
      .id = ID_LOOKS_MORE,
      .align = UI_ALIGN_CENTRE,
      .icon = DF_ICON_DOWN,
      .label = DF_T_LOOKS_OPTIONS,
      .style = UI_BUTTON_TOGGLE,
      .flags = UI_TOOLTIP,
      .state = offsetof(df_items_view_block, looks_more)},
     {.kind = UI_BUTTON,
      .id = ID_LOOKS_DETAILS,
      .align = UI_ALIGN_CENTRE,
      .width = 28,
      .style = UI_BUTTON_ICON,
      .flags = UI_TOOLTIP | UI_HIDDEN,
      .state = offsetof(df_items_view_block, looks_details)},
     {.kind = UI_LABEL,
      .id = ID_LOOKS_STATUS,
      .style = UI_TEXT_MUTED,
      .flags = UI_WRAP | UI_HIDDEN,
      .state = offsetof(df_items_view_block, looks_status),
      .buffer = offsetof(df_items_view_block, looks_status_buf),
      .capacity = sizeof(((df_items_view_block*)0)->looks_status_buf)},
     {.kind = UI_ROW, .children = 3, .gap = 8},
     {.kind = UI_LABEL, .label = DF_T_LOOKS_VERY_CLOSE, .state = (uint32_t)offsetof(df_items_view_block, looks_labels[1])},
     {.kind = UI_SLIDER,
      .id = ID_LOOKS_SLIDER,
      .grow = 1,
      .max_width = 420,
      .min = 0.0,
      .max = 100.0,
      .step = 1.0,
      .state = offsetof(df_items_view_block, looks_slider)},
     {.kind = UI_LABEL, .label = DF_T_LOOKS_LOOSELY_ALIKE, .state = (uint32_t)offsetof(df_items_view_block, looks_labels[2])},
     {.kind = UI_COLUMN,
      .children = 3,
      .id = ID_LOOKS_OPTIONS,
      .gap = 6,
      .flags = UI_HIDDEN,
      .state = offsetof(df_items_view_block, looks_options)},
     {.kind = UI_ROW, .children = 5, .gap = 16, .flags = UI_WRAP},
     {.kind = UI_CHECK,
      .id = ID_LOOKS_BRIGHTNESS,
      .label = DF_T_LOOKS_BRIGHTNESS,
      .state = offsetof(df_items_view_block, looks_brightness)},
     {.kind = UI_CHECK,
      .id = ID_LOOKS_WARMTH,
      .label = DF_T_LOOKS_WARMTH,
      .state = offsetof(df_items_view_block, looks_warmth)},
     {.kind = UI_CHECK,
      .id = ID_LOOKS_COLORS,
      .label = DF_T_LOOKS_COLORS,
      .state = offsetof(df_items_view_block, looks_colors)},
     {.kind = UI_CHECK,
      .id = ID_LOOKS_CONTRAST,
      .label = DF_T_LOOKS_CONTRAST,
      .state = offsetof(df_items_view_block, looks_contrast)},
     {.kind = UI_CHECK,
      .id = ID_LOOKS_LAYOUT,
      .label = DF_T_LOOKS_LAYOUT,
      .flags = UI_TOOLTIP,
      .state = offsetof(df_items_view_block, looks_layout)},
     {.kind = UI_ROW, .children = 2, .gap = 8},
     {.kind = UI_LABEL, .label = DF_T_LOOKS_COMPARE, .state = (uint32_t)offsetof(df_items_view_block, looks_labels[3])},
     {.kind = UI_RADIO,
      .children = 2,
      .id = ID_LOOKS_COMPARE,
      .style = UI_RADIO_ROW,
      .flags = UI_TOOLTIP,
      .state = offsetof(df_items_view_block, looks_compare)},
     {.kind = UI_LABEL, .id = ID_LOOKS_BEST_MOMENT, .label = DF_T_LOOKS_BEST_MOMENT},
     {.kind = UI_LABEL, .id = ID_LOOKS_WHOLE_CLIP, .label = DF_T_LOOKS_WHOLE_CLIP},
     {.kind = UI_ROW, .children = 2, .gap = 8},
     {.kind = UI_LABEL, .label = DF_T_LOOKS_START_AT, .state = (uint32_t)offsetof(df_items_view_block, looks_labels[4])},
     {.kind = UI_RADIO,
      .children = 2,
      .id = ID_LOOKS_START_AT,
      .style = UI_RADIO_ROW,
      .state = offsetof(df_items_view_block, looks_start_at)},
     {.kind = UI_LABEL, .id = ID_LOOKS_MATCHING_MOMENT, .label = DF_T_LOOKS_MATCHING_MOMENT},
     {.kind = UI_LABEL, .id = ID_LOOKS_BEGINNING, .label = DF_T_LOOKS_BEGINNING},

     {.kind = UI_ROW,
      .children = 2,
      .id = ID_PLACES_ROW,
      .pad_x = 8,
      .pad_y = 4,
      .gap = 6,
      .align = UI_ALIGN_CENTRE,
      .flags = UI_WRAP | UI_HIDDEN,
      .state = offsetof(df_items_view_block, places_row)},
     {.kind = UI_REPEAT,
      .children = 1,
      .id = ID_PLACES_CHIPS,
      .style = UI_REPEAT_ROW,
      .gap = 6,
      .flags = UI_WRAP,
      .state = offsetof(df_items_view_block, places_chips),
      .extra = offsetof(df_items_view_block, places_chip_items),
      .extra_capacity = sizeof(((df_items_view_block*)0)->places_chip_items),
      .stride = sizeof(df_chip_item)},
     {.kind = UI_BUTTON,
      .id = ID_PLACES_CHIP_BTN,
      .style = UI_BUTTON_FLAT,
      .state = offsetof(df_items_view_block, places_chip_items) + offsetof(df_chip_item, btn),
      .buffer = offsetof(df_items_view_block, places_chip_items) + offsetof(df_chip_item, text),
      .capacity = sizeof(((df_chip_item*)0)->text)},
     {.kind = UI_BUTTON,
      .id = ID_PLACES_HEADER,
      .style = UI_BUTTON_LINK,
      .state = offsetof(df_items_view_block, places_header),
      .buffer = offsetof(df_items_view_block, places_header_buf),
      .capacity = sizeof(((df_items_view_block*)0)->places_header_buf)},

     /* Stays above the items as they scroll: where they are, and how they are sorted, which a press turns around. It is
        the only heading where they are all in one group. update_sort_row */
     {.kind = UI_ROW,
      .children = 4,
      .id = ID_SORT_ROW,
      .pad_x = 12,
      .pad_y = 8,
      .gap = 4,
      .flags = UI_HIDDEN | UI_PANEL,
      .state = offsetof(df_items_view_block, sort_row)},
     {.kind = UI_COLUMN, .children = 2, .gap = 6, .grow = 1},
     {.kind = UI_CANVAS,
      .id = ID_SORT_WHERE,
      .height = 22,
      .flags = UI_TOOLTIP,
      .state = offsetof(df_items_view_block, sort_where)},
     {.kind = UI_ROW, .children = 3},
     {.kind = UI_DOCK, .children = 3},
     {.kind = UI_CANVAS,
      .id = ID_SORT_FLIP_GROUND,
      .dock = UI_OVER,
      .flags = UI_DECORATIVE,
      .state = offsetof(df_items_view_block, sort_flip_ground)},
     {.kind = UI_ROW, .children = 2, .dock = UI_FILL, .pad_x = 10, .pad_y = 5, .gap = 6},
     {.kind = UI_LABEL,
      .id = ID_SORT_FLIP_TEXT,
      .flags = UI_DECORATIVE,
      .align = UI_ALIGN_CENTRE,
      .state = offsetof(df_items_view_block, sort_flip_text),
      .buffer = offsetof(df_items_view_block, sort_text_buf),
      .capacity = sizeof(((df_items_view_block*)0)->sort_text_buf)},
     {.kind = UI_ICON,
      .id = ID_SORT_FLIP_ICON,
      .icon = DF_ICON_SORT,
      .flags = UI_DECORATIVE,
      .align = UI_ALIGN_CENTRE,
      .state = offsetof(df_items_view_block, sort_flip_icon)},
     {.kind = UI_BUTTON,
      .id = ID_SORT_FLIP,
      .dock = UI_OVER,
      .style = UI_BUTTON_LINK,
      .flags = UI_TOOLTIP | UI_BUTTON_ICON_ONLY,
      .state = offsetof(df_items_view_block, sort_flip),
      .buffer = offsetof(df_items_view_block, sort_flip_buf),
      .capacity = sizeof(((df_items_view_block*)0)->sort_flip_buf)},
     {.kind = UI_LABEL,
      .id = ID_SORT_TEXT,
      .state = offsetof(df_items_view_block, sort_text),
      .buffer = offsetof(df_items_view_block, sort_text_buf),
      .capacity = sizeof(((df_items_view_block*)0)->sort_text_buf)},
     {.kind = UI_SPACER, .grow = 1},
     {.kind = UI_BUTTON,
      .id = ID_SORT_NEW_FOLDER,
      .width = 28,
      .style = UI_BUTTON_ICON,
      .flags = UI_TOOLTIP | UI_HIDDEN,
      .align = UI_ALIGN_CENTRE,
      .state = offsetof(df_items_view_block, sort_new_folder)},
     {.kind = UI_BUTTON,
      .id = ID_SORT_RECURSIVE,
      .width = 28,
      .style = UI_BUTTON_ICON,
      .flags = UI_TOOLTIP | UI_HIDDEN,
      .align = UI_ALIGN_CENTRE,
      .state = offsetof(df_items_view_block, sort_recursive)},
     {.kind = UI_BUTTON,
      .id = ID_SORT_DETAILS,
      .width = 28,
      .style = UI_BUTTON_ICON,
      .flags = UI_TOOLTIP | UI_HIDDEN,
      .align = UI_ALIGN_CENTRE,
      .state = offsetof(df_items_view_block, sort_details)},

     {.kind = UI_DOCK, .children = 4, .grow = 1},
     {.kind = UI_TILES,
      .id = ID_ITEMS_TILES,
      .dock = UI_FILL,
      .gap = 2,
      .style = UI_TILES_JUSTIFIED | UI_TILES_MINIMAP_TOOLTIP,
      .flags = UI_DROP | UI_DRAG | UI_TILE_CAPTIONS | UI_TILE_TITLE_HEADINGS | UI_POINTER,
      .state = offsetof(df_items_view_block, tiles),
      .buffer = offsetof(df_items_view_block, rename_buf),
      .capacity = sizeof(((df_items_view_block*)0)->rename_buf),
      .extra = offsetof(df_items_view_block, rename_undo),
      .extra_capacity = sizeof(((df_items_view_block*)0)->rename_undo)},

     /* Where the clip that plays is: painted over the tiles and their map, with a press on the map's mark, and a button
        at the edge beyond which the clip lies. Invariant: what holds them has no state, or it would take the tiles'
        presses. place_playing_marks */
     {.kind = UI_CANVAS,
      .id = ID_PLAYING_MARKS,
      .dock = UI_OVER,
      .flags = UI_DECORATIVE | UI_HIDDEN,
      .state = offsetof(df_items_view_block, playing_marks)},
     {.kind = UI_COLUMN, .children = 2, .dock = UI_OVER, .align = UI_ALIGN_STRETCH},
     {.kind = UI_SPACER, .id = ID_PLAYING_MARK_BEFORE},
     {.kind = UI_ROW, .children = 2},
     {.kind = UI_SPACER, .grow = 1},
     {.kind = UI_BUTTON,
      .id = ID_PLAYING_MARK,
      .width = 1,
      .height = PLAYING_MARK_HEIGHT,
      .style = UI_BUTTON_LINK,
      .label = DF_T_BACK_TO_PLAYING,
      .flags = UI_TOOLTIP | UI_BUTTON_ICON_ONLY | UI_NO_FOCUS | UI_HIDDEN,
      .state = offsetof(df_items_view_block, playing_mark)},
     {.kind = UI_COLUMN, .children = 2, .dock = UI_OVER, .pad_y = 10, .align = UI_ALIGN_STRETCH},
     {.kind = UI_SPACER, .id = ID_PLAYING_BACK_ABOVE},
     {.kind = UI_ROW, .children = 4},
     {.kind = UI_SPACER, .grow = 1},
     {.kind = UI_DOCK,
      .children = 3,
      .id = ID_PLAYING_BACK_PLACE,
      .flags = UI_HIDDEN,
      .state = offsetof(df_items_view_block, playing_back_place)},
     {.kind = UI_CANVAS,
      .id = ID_PLAYING_BACK_GROUND,
      .dock = UI_OVER,
      .flags = UI_DECORATIVE,
      .state = offsetof(df_items_view_block, playing_back_ground)},
     {.kind = UI_ROW, .children = 2, .dock = UI_FILL, .pad_x = 14, .pad_y = 7, .gap = 6},
     {.kind = UI_ICON,
      .id = ID_PLAYING_BACK_ICON,
      .icon = DF_ICON_UP,
      .flags = UI_DECORATIVE,
      .align = UI_ALIGN_CENTRE,
      .state = offsetof(df_items_view_block, playing_back_icon)},
     {.kind = UI_LABEL,
      .label = DF_T_BACK_TO_PLAYING,
      .flags = UI_DECORATIVE,
      .align = UI_ALIGN_CENTRE,
      .state = offsetof(df_items_view_block, playing_back_text)},
     {.kind = UI_BUTTON,
      .id = ID_PLAYING_BACK,
      .dock = UI_OVER,
      .style = UI_BUTTON_LINK,
      .label = DF_T_BACK_TO_PLAYING,
      .flags = UI_TOOLTIP | UI_BUTTON_ICON_ONLY,
      .state = offsetof(df_items_view_block, playing_back)},
     {.kind = UI_SPACER, .grow = 1},
     {.kind = UI_SPACER, .id = ID_PLAYING_BACK_MAP},

     {.kind = UI_COLUMN,
      .children = 5,
      .id = ID_FOOTER_COL,
      .pad = 8,
      .gap = 8,
      .align = UI_ALIGN_CENTRE,
      .flags = UI_HIDDEN,
      .state = offsetof(df_items_view_block, footer_col)},
     {.kind = UI_SEPARATOR, .id = ID_FOOTER_SEP, .state = offsetof(df_items_view_block, footer_sep)},
     {.kind = UI_LABEL,
      .id = ID_FOOTER_STATUS,
      .flags = UI_WRAP,
      .state = offsetof(df_items_view_block, footer_status),
      .buffer = offsetof(df_items_view_block, footer_status_buf),
      .capacity = sizeof(((df_items_view_block*)0)->footer_status_buf)},
     {.kind = UI_DOCK,
      .children = 2,
      .id = ID_INDEXING_NOTICE,
      .align = UI_ALIGN_STRETCH,
      .flags = UI_HIDDEN,
      .state = offsetof(df_items_view_block, indexing_notice)},
     {.kind = UI_CANVAS,
      .id = ID_INDEXING_NOTICE_BACKGROUND,
      .dock = UI_OVER,
      .state = offsetof(df_items_view_block, indexing_notice_background)},
     {.kind = UI_COLUMN, .children = 1, .dock = UI_FILL, .pad_x = 12, .pad_y = 8},
     {.kind = UI_LABEL,
      .flags = UI_WRAP,
      .state = offsetof(df_items_view_block, indexing_text),
      .buffer = offsetof(df_items_view_block, footer_status_buf),
      .capacity = sizeof(((df_items_view_block*)0)->footer_status_buf)},
     {.kind = UI_ROW,
      .children = 2,
      .id = ID_FOOTER_COPIES_ROW,
      .gap = 8,
      .align = UI_ALIGN_CENTRE | UI_JUSTIFY_CENTRE,
      .flags = UI_HIDDEN,
      .state = offsetof(df_items_view_block, footer_copies_row)},
     {.kind = UI_LABEL,
      .id = ID_FOOTER_COPIES_TEXT,
      .state = offsetof(df_items_view_block, footer_copies_text),
      .buffer = offsetof(df_items_view_block, footer_copies_text_buf),
      .capacity = sizeof(((df_items_view_block*)0)->footer_copies_text_buf)},
     {.kind = UI_BUTTON,
      .id = ID_FOOTER_COPIES_LINK,
      .style = UI_BUTTON_LINK,
      .label = DF_T_SHOW_ALL_COPIES,
      .state = offsetof(df_items_view_block, footer_copies_link)},
     {.kind = UI_REPEAT,
      .children = 1,
      .id = ID_FOOTER_ACTIONS,
      .style = UI_REPEAT_ROW,
      .gap = 8,
      .flags = UI_WRAP,
      .state = offsetof(df_items_view_block, footer_actions),
      .extra = offsetof(df_items_view_block, footer_action_items),
      .extra_capacity = sizeof(((df_items_view_block*)0)->footer_action_items),
      .stride = sizeof(df_footer_action_item)},
     {.kind = UI_BUTTON,
      .id = ID_FOOTER_ACTION_BTN,
      .style = UI_BUTTON_LINK,
      .state = offsetof(df_items_view_block, footer_action_items) + offsetof(df_footer_action_item, btn),
      .buffer = offsetof(df_items_view_block, footer_action_items) + offsetof(df_footer_action_item, text),
      .capacity = sizeof(((df_footer_action_item*)0)->text)},

     /* The split's own bar has a short grip that is easily taken for a scroll bar: this lies over it, and is dragged
        anywhere along its length instead. drag_edge and place_edge_cover */
     {.kind = UI_ROW, .children = 3, .dock = UI_OVER, .align = UI_ALIGN_STRETCH},
     {.kind = UI_SPACER, .id = ID_ITEMS_EDGE_BEFORE},
     {.kind = UI_COLUMN,
      .children = 1,
      .id = ID_ITEMS_EDGE_COVER,
      .align = UI_ALIGN_STRETCH,
      .state = offsetof(df_items_view_block, edge_cover)},
     {.kind = UI_CANVAS, .id = ID_ITEMS_EDGE, .grow = 1, .flags = UI_DECORATIVE, .state = offsetof(df_items_view_block, edge)},
     {.kind = UI_SPACER, .grow = 1},

     /* Child 1: Full-client zoom viewer */
     {.kind = UI_VIEWER,
      .id = ID_ZOOM_VIEWER,
      .style = UI_VIEWER_CLICK_ZOOM | UI_VIEWER_WHEEL_PASS,
      .flags = UI_FOCUSABLE,
      .state = offsetof(df_items_view_block, zoom_viewer)}};

/* The view's rows are its own from the start: its controls take updates before any window shows it. */
static df_items_view_state state = {
	.block = {.view = {.def = items_def,
                       .count = (uint32_t)(sizeof items_def / sizeof items_def[0]),
                       .size = sizeof(df_items_view_block),
                       .name = DD_STR("items")}},
};

/* ---- Field tables and templates ------------------------------------------------------------------------------ */

enum
{
	DF_GALLERY_TITLE_FIELD = 2,
	DF_GALLERY_ASPECT_FIELD = 3,
	DF_GALLERY_NAME_COLUMN_FIELD = 6,
	DF_GALLERY_SIZE_FIELD = 7,
	DF_GALLERY_DIMENSIONS_FIELD = 9,
	DF_GALLERY_CREATED_FIELD = 10,
	DF_GALLERY_DETAILS = 2
};

static const struct
{
	df_detail_column model;
	ui_tiles_detail_column ui;
} gallery_detail_columns[DF_GALLERY_DETAIL_COLUMNS] = {
	/* The icon shares Name so it can still draw when the gallery narrows to a single column. */
	{DF_DETAIL_COLUMN_TITLE,
     {.field = DF_GALLERY_NAME_COLUMN_FIELD,
      .min_width = 60,
      .children = 2,
      .flags = UI_TILES_DETAIL_SORT | UI_TILES_DETAIL_FILL}},
	{DF_DETAIL_COLUMN_FILE_SIZE,
     {.field = DF_GALLERY_SIZE_FIELD,
      .min_width = 24,
      .children = 1,
      .flags = UI_TILES_DETAIL_SORT | UI_TILES_DETAIL_FIRST_DESCENDING | UI_TILES_DETAIL_RESIZE}},
	{DF_DETAIL_COLUMN_DIMENSIONS,
     {.field = DF_GALLERY_DIMENSIONS_FIELD,
      .min_width = 24,
      .children = 1,
      .flags = UI_TILES_DETAIL_SORT | UI_TILES_DETAIL_FIRST_DESCENDING | UI_TILES_DETAIL_RESIZE}},
	{DF_DETAIL_COLUMN_CREATED,
     {.field = DF_GALLERY_CREATED_FIELD,
      .min_width = 24,
      .children = 1,
      .flags = UI_TILES_DETAIL_SORT | UI_TILES_DETAIL_FIRST_DESCENDING | UI_TILES_DETAIL_RESIZE}},
};

static const ui_def gallery_tile_rows[] = {{.kind = UI_COLUMN, .children = 1, .pad = 1, .align = UI_ALIGN_STRETCH},
                                           {.kind = UI_PICTURE, .grow = 1, .field = DF_GALLERY_ASPECT_FIELD}};

static const ui_def gallery_detail_rows[] = {
	{.kind = UI_ROW, .children = 5, .gap = 8, .align = UI_ALIGN_CENTRE},
	{.kind = UI_PICTURE,
     .style = UI_PICTURE_ICON_FALLBACK,
     .field = DF_GALLERY_ASPECT_FIELD,
     .width = 24,
     .height = 22},
	{.kind = UI_LABEL, .field = DF_GALLERY_TITLE_FIELD, .grow = 1},
	{.kind = UI_LABEL, .field = DF_GALLERY_SIZE_FIELD, .style = UI_TEXT_MUTED, .align = UI_JUSTIFY_END},
	{.kind = UI_LABEL, .field = DF_GALLERY_DIMENSIONS_FIELD, .style = UI_TEXT_MUTED, .align = UI_JUSTIFY_END},
	{.kind = UI_LABEL, .field = DF_GALLERY_CREATED_FIELD, .style = UI_TEXT_MUTED, .align = UI_JUSTIFY_END},
};

static const ui_template gallery_templates[] = {
	{gallery_tile_rows, (uint32_t)(sizeof gallery_tile_rows / sizeof gallery_tile_rows[0]), 100, 100},
	{gallery_detail_rows, (uint32_t)(sizeof gallery_detail_rows / sizeof gallery_detail_rows[0]), 0, 28},
};

static const ui_field items_fields[] = {
	{.use = UI_USE_KEY, .type = UI_TYPE_U64, .at = offsetof(df_item, key)},
	[DF_GALLERY_TITLE_FIELD -
     1] = {.use = UI_USE_TITLE, .type = UI_TYPE_STRING, .at = offsetof(df_item, name), .flags = UI_FIELD_EDIT},
	[DF_GALLERY_ASPECT_FIELD - 1] = {.use = UI_USE_ASPECT, .type = UI_TYPE_WH32, .at = offsetof(df_item, layout_width)},
	{.use = UI_USE_STATE, .type = UI_TYPE_U8, .at = offsetof(df_item, ui_state)},
	{.use = UI_USE_RATING, .type = UI_TYPE_I32, .at = offsetof(df_item, rating)},
	[DF_GALLERY_NAME_COLUMN_FIELD - 1] = {.use = UI_USE_COLUMN,
                                          .type = UI_TYPE_STRING,
                                          .at = offsetof(df_item, name),
                                          .label = DF_T_SORT_BY_NAME,
                                          .flags = UI_FIELD_SORT},
	{.use = UI_USE_COLUMN,
     .type = UI_TYPE_BYTES,
     .at = offsetof(df_item, size),
     .label = DF_T_PROP_NAME_SIZE,
     .flags = UI_FIELD_RIGHT | UI_FIELD_SORT},
	{.use = UI_USE_COLUMN,
     .type = UI_TYPE_DURATION,
     .at = offsetof(df_item, duration_ms),
     .label = DF_T_PROP_NAME_DURATION,
     .flags = UI_FIELD_RIGHT | UI_FIELD_SORT},
	{.use = UI_USE_COLUMN,
     .type = UI_TYPE_WH32,
     .at = offsetof(df_item, width),
     .label = DF_T_PROP_NAME_DIMENSIONS,
     .flags = UI_FIELD_RIGHT | UI_FIELD_SORT},
	{.use = UI_USE_COLUMN,
     .type = UI_TYPE_QUERY,
     .at = 0,
     .label = DF_T_PROP_NAME_CREATED,
     .flags = UI_FIELD_RIGHT | UI_FIELD_SORT},
	{.use = UI_USE_COLUMN,
     .type = UI_TYPE_QUERY,
     .at = 1,
     .label = DF_T_PROP_NAME_MODIFIED,
     .flags = UI_FIELD_RIGHT | UI_FIELD_SORT},
	{.use = UI_USE_COLUMN, .type = UI_TYPE_QUERY, .at = 2, .label = DF_T_DUPLICATES, .flags = UI_FIELD_SORT},
	{.use = UI_USE_COLUMN, .type = UI_TYPE_QUERY, .at = 3, .label = DF_T_PROP_NAME_LABEL, .flags = UI_FIELD_SORT}};

static const ui_field sel_prop_fields[] =
	{{.use = UI_USE_KEY, .type = UI_TYPE_U64, .at = offsetof(df_selection_prop_record, key)},
     {.use = UI_USE_TITLE, .type = UI_TYPE_STRING, .at = offsetof(df_selection_prop_record, label)},
     {.use = UI_USE_COLUMN, .type = UI_TYPE_STRING, .at = offsetof(df_selection_prop_record, value)},
     {.use = UI_USE_ICON, .type = UI_TYPE_U32, .at = offsetof(df_selection_prop_record, icon)},
     {.use = UI_USE_GROUP,
      .type = UI_TYPE_U32,
      .at = offsetof(df_selection_prop_record, group),
      .flags = UI_FIELD_HIDDEN},
     {.use = UI_USE_LINK, .type = UI_TYPE_BOOL, .at = offsetof(df_selection_prop_record, interactive)},
     {.use = UI_USE_STATE, .type = UI_TYPE_U8, .at = offsetof(df_selection_prop_record, ui_state)}};

/* ---- Context menus (REF/view_items.cpp) ---------------------------------------------------------------------- */

static const df_view_menu s_listing_menu = {
	.row = {DF_CMD_EDIT_CUT, DF_CMD_EDIT_COPY, DF_CMD_EDIT_PASTE, DF_CMD_TOOL_RENAME, DF_CMD_TOOL_DELETE},
	.row_count = 5,
	.list =
		{
			DF_CMD_MENU_NAVIGATE,
			DF_CMD_MENU_OPEN,
			DF_CMD_MENU_TOOLS,
			DF_CMD_MENU_RATE_OR_LABEL,
			DF_CMD_MENU_SELECT,
			DF_CMD_MENU_GROUP,
			DF_CMD_MENU_DISPLAY_OPTIONS,
			0,
			DF_CMD_SEARCH_LOOKS,
			0,
			DF_CMD_TOOL_COPY_TO_FOLDER,
			DF_CMD_TOOL_MOVE_TO_FOLDER,
			DF_CMD_EDIT_COPY_ITEM_PATH,
			0,
			DF_CMD_REFRESH,
			DF_CMD_TOOL_NEW_FOLDER,
		},
	.list_count = 16,
};

static const df_view_menu s_listing_space_menu = {
	.row = {DF_CMD_EDIT_PASTE, DF_CMD_TOOL_NEW_FOLDER},
	.row_count = 2,
	.list =
		{
			DF_CMD_MENU_NAVIGATE,
			DF_CMD_MENU_SELECT,
			DF_CMD_MENU_GROUP,
			DF_CMD_MENU_DISPLAY_OPTIONS,
			0,
			DF_CMD_REFRESH,
		},
	.list_count = 6,
};

/* ---- Helpers ------------------------------------------------------------------------------------------------- */

static df_view_state* get_model(void)
{
	return state.model != NULL ? state.model : df_view_state_instance();
}

static bool is_reading_collection(const df_index_state* index)
{
	return !df_index_state_is_init_complete(index) || sys_atomic_load_u32(&index->indexing) > 0;
}

static bool is_first_read(df_index_state* index)
{
	return !df_setting()->collection_read && !df_command_line_get()->no_indexing &&
	       df_index_state_has_index_roots(index) && !df_index_state_is_fully_loaded(index);
}

static void format_with_count(dd_string label, bool has_count, uint64_t count, dd_slice_u8 out)
{
	if (!has_count)
	{
		df_text_copy(out, label);
		return;
	}
	const df_fmt_arg args[2] = {df_arg_text(label), df_arg_count((int64_t)count)};
	df_format(df_cs("{} ({})"), (df_fmt_args){args, 2}, out);
}

static bool make_either_search(const df_search* search, df_search* out)
{
	if (df_search_has_selector(search) || df_search_has_related(search) || search->term_count != 2)
	{
		return false;
	}
	const df_search_term* terms = search->terms;
	for (size_t i = 0; i < 2; ++i)
	{
		const df_search_term_modifier m = terms[i].modifiers;
		if (!m.positive || m.logical_op == DF_SEARCH_BOOL_OR || m.begin_group != 0 || m.end_group != 0)
		{
			return false;
		}
	}
	df_search_init(out);
	df_search_term t0 = terms[0];
	df_search_term t1 = terms[1];
	t1.modifiers.logical_op = DF_SEARCH_BOOL_OR;
	(void)df_search_add_term(out, &t0);
	(void)df_search_add_term(out, &t1);
	return true;
}

static bool make_subfolders_search(const df_search* search, df_search* out)
{
	if (!df_search_has_terms(search) || df_search_has_related(search) || search->selector_count != 1)
	{
		return false;
	}
	const df_item_selector* sel = search->selectors;
	if (sel[0].recursive)
	{
		return false;
	}
	*out = *search;
	df_search_set_recursive(out, true);
	return true;
}

typedef struct df_occasion_offer
{
	char name[128];
	df_search search;
} df_occasion_offer;

static bool find_occasion_offer(const df_search* search, dd_string language, df_occasion_offer* out)
{
	if (df_search_has_related(search))
	{
		return false;
	}
	const df_search_term* terms = search->terms;
	const size_t term_count = search->term_count;

	for (size_t i = 0; i < term_count; ++i)
	{
		const df_search_term* word = &terms[i];
		if (word->type != DF_SEARCH_TERM_TEXT || !word->modifiers.positive)
		{
			continue;
		}
		df_search occasion;
		df_search_init(&occasion);
		if (!df_occasion_search_for_word_lang(word->text, language, &occasion) || occasion.term_count == 0)
		{
			continue;
		}

		const df_search_term* added = occasion.terms;
		const size_t added_count = occasion.term_count;
		bool all_asked = true;
		for (size_t a = 0; a < added_count; ++a)
		{
			bool found = false;
			for (size_t t = 0; t < term_count; ++t)
			{
				if (terms[t].type == added[a].type &&
				    memcmp(&terms[t].date_val, &added[a].date_val, sizeof(added[a].date_val)) == 0 &&
				    terms[t].modifiers.positive)
				{
					found = true;
					break;
				}
			}
			if (!found)
			{
				all_asked = false;
				break;
			}
		}
		if (all_asked)
		{
			continue;
		}

		df_search_init(&out->search);
		const df_item_selector* sels = search->selectors;
		for (size_t s = 0; s < search->selector_count; ++s)
		{
			(void)df_search_add_selector(&out->search, &sels[s]);
		}

		const bool alone = term_count == 1;
		for (size_t j = 0; j < term_count; ++j)
		{
			if (j != i)
			{
				(void)df_search_add_term(&out->search, &terms[j]);
				continue;
			}
			df_search_term widened = *word;
			const int32_t closes = widened.modifiers.end_group;
			widened.modifiers.end_group = 0;
			if (!alone)
			{
				widened.modifiers.begin_group += 1;
			}
			(void)df_search_add_term(&out->search, &widened);

			for (size_t k = 0; k < added_count; ++k)
			{
				df_search_term term = added[k];
				if (k == 0)
				{
					term.modifiers.logical_op = DF_SEARCH_BOOL_OR;
					if (added_count > 1)
					{
						term.modifiers.begin_group += 1;
					}
				}
				if (k + 1 == added_count)
				{
					term.modifiers.end_group += (added_count > 1 ? 1 : 0) + (alone ? 0 : 1) + closes;
				}
				(void)df_search_add_term(&out->search, &term);
			}
		}

		dd_string named = {NULL, 0};
		if (added[0].type == DF_SEARCH_TERM_DATE && added[0].date_val.occasion != DF_OCCASION_NONE)
		{
			named = df_occasion_display_name(added[0].date_val.occasion, language);
		}
		df_text_copy(dd_slice_of(out->name, sizeof out->name), named.len > 0 ? named : word->text);
		return true;
	}
	return false;
}

/* ---- Search notice public API -------------------------------------------------------------------------------- */

bool df_search_notice_needs_facts(const df_search* search, bool listed_nothing)
{
	df_search tmp;
	if (listed_nothing)
	{
		if (make_either_search(search, &tmp))
		{
			return true;
		}
		if (make_subfolders_search(search, &tmp))
		{
			return true;
		}
	}
	df_occasion_offer offer;
	if (find_occasion_offer(search, df_text_of(dd_view_of(df_setting()->language, sizeof df_setting()->language)),
	                        &offer))
	{
		return true;
	}
	return false;
}

df_search_notice_facts df_find_search_notice_facts(df_index_state* index, const df_search* search, bool listed_nothing,
                                                   bool reading, dd_string language, const df_cancel* cancel,
                                                   uint32_t cancel_gen)
{
	df_search_notice_facts result;
	memset(&result, 0, sizeof result);
	df_occasion_offer offer;

	if (listed_nothing && !reading)
	{
		if (make_either_search(search, &offer.search))
		{
			const df_search_term* terms = search->terms;
			df_search single_term;
			df_search_init(&single_term);
			(void)df_search_add_term(&single_term, &terms[0]);

			const df_file_group_histogram h0 = df_index_state_count_matches(index, &single_term, cancel, cancel_gen,
			                                                                DF_SEARCH_EXECUTION_AUTOMATIC);
			if (!df_cancelled(cancel, cancel_gen))
			{
				result.has_term_count[0] = true;
				result.term_count[0] = df_file_group_histogram_total_items(&h0).count;
			}
			df_search_init(&single_term);
			(void)df_search_add_term(&single_term, &terms[1]);
			const df_file_group_histogram h1 = df_index_state_count_matches(index, &single_term, cancel, cancel_gen,
			                                                                DF_SEARCH_EXECUTION_AUTOMATIC);
			if (!df_cancelled(cancel, cancel_gen))
			{
				result.has_term_count[1] = true;
				result.term_count[1] = df_file_group_histogram_total_items(&h1).count;
			}
			const df_file_group_histogram he = df_index_state_count_matches(index, &offer.search, cancel, cancel_gen,
			                                                                DF_SEARCH_EXECUTION_AUTOMATIC);
			if (!df_cancelled(cancel, cancel_gen))
			{
				result.has_either_count = true;
				result.either_count = df_file_group_histogram_total_items(&he).count;
			}
		}
	}

	if (listed_nothing)
	{
		if (make_subfolders_search(search, &offer.search))
		{
			const df_item_selector* sels = search->selectors;
			const dd_string folder = sels[0].folder;
			if (df_index_state_knows_folder(index, folder))
			{
				const df_index_folder* node = df_index_items_find(&index->items, folder);
				if (node != NULL)
				{
					result.folder_known = true;
					for (size_t i = 0; i < node->file_count; ++i)
					{
						if ((node->files[i].flags & DF_INDEX_ITEM_IS_SIDECAR) == 0)
						{
							result.folder_has_files = true;
							break;
						}
					}
					result.folder_has_subfolders = node->child_count > 0;
					df_index_folder_release(node);
				}
			}
			if (result.folder_has_subfolders && !reading && df_index_state_is_collection_search(index, &offer.search))
			{
				const df_file_group_histogram hs = df_index_state_count_matches(index, &offer.search, cancel,
				                                                                cancel_gen,
				                                                                DF_SEARCH_EXECUTION_AUTOMATIC);
				if (!df_cancelled(cancel, cancel_gen))
				{
					result.has_subfolders_count = true;
					result.subfolders_count = df_file_group_histogram_total_items(&hs).count;
				}
			}
		}
	}

	if (!reading && !df_search_has_selector(search))
	{
		if (find_occasion_offer(search, language, &offer))
		{
			const df_file_group_histogram hl = df_index_state_count_matches(index, search, cancel, cancel_gen,
			                                                                DF_SEARCH_EXECUTION_AUTOMATIC);
			if (!df_cancelled(cancel, cancel_gen))
			{
				result.has_listed_count = true;
				result.listed_count = df_file_group_histogram_total_items(&hl).count;
			}
			const df_file_group_histogram ho = df_index_state_count_matches(index, &offer.search, cancel, cancel_gen,
			                                                                DF_SEARCH_EXECUTION_AUTOMATIC);
			if (!df_cancelled(cancel, cancel_gen))
			{
				result.has_occasion_count = true;
				result.occasion_count = df_file_group_histogram_total_items(&ho).count;
			}
		}
	}

	return result;
}

bool df_make_search_notice(const df_search* search, bool listed_nothing, const df_search_notice_facts* facts,
                           df_search_notice* out)
{
	memset(out, 0, sizeof *out);
	df_search_init(&out->action_search);

	const dd_string typed = search->raw;
	if (typed.len > 0 && search->unknown_scope_count > 0)
	{
		const df_unknown_scope* scopes = search->unknown_scopes;
		for (size_t i = 0; i < search->unknown_scope_count; ++i)
		{
			char needle[128];
			snprintf(needle, sizeof needle, "%.*s:", (int)scopes[i].scope.len, (const char*)scopes[i].scope.p);
			size_t at = 0;
			if (txt_ifind(typed, df_cs(needle), &at))
			{
				const df_fmt_arg args[2] = {df_arg_text(scopes[i].scope), df_arg_text(scopes[i].term)};
				df_format(df_tt(DF_T_SEARCH_NOTICE_UNKNOWN_SCOPE_FMT), (df_fmt_args){args, 2},
				          dd_slice_of(out->text, sizeof out->text));
				out->has_text = true;
				return true;
			}
		}
	}

	if (facts == NULL)
	{
		return false;
	}

	df_occasion_offer offer;
	if (listed_nothing)
	{
		if (make_either_search(search, &offer.search) && facts->has_term_count[0] && facts->has_term_count[1] &&
		    facts->has_either_count && facts->either_count > 0)
		{
			const df_search_term* terms = search->terms;
			char t0_buf[256];
			char t1_buf[256];
			char c0_buf[256];
			char c1_buf[256];
			const dd_string f0 = df_format_term(&terms[0], dd_slice_of(t0_buf, sizeof t0_buf));
			const dd_string f1 = df_format_term(&terms[1], dd_slice_of(t1_buf, sizeof t1_buf));
			format_with_count(f0, true, facts->term_count[0], dd_slice_of(c0_buf, sizeof c0_buf));
			format_with_count(f1, true, facts->term_count[1], dd_slice_of(c1_buf, sizeof c1_buf));
			const df_fmt_arg args[2] = {df_arg_text(df_cs(c0_buf)), df_arg_text(df_cs(c1_buf))};
			df_format(df_tt(DF_T_SEARCH_NOTICE_BOTH_FMT), (df_fmt_args){args, 2},
			          dd_slice_of(out->text, sizeof out->text));
			format_with_count(df_tt(DF_T_SEARCH_NOTICE_SHOW_EITHER), true, facts->either_count,
			                  dd_slice_of(out->action, sizeof out->action));
			out->action_search = offer.search;
			out->has_text = true;
			out->has_action = true;
			return true;
		}

		if (make_subfolders_search(search, &offer.search) && facts->folder_known && facts->folder_has_subfolders &&
		    (!facts->has_subfolders_count || facts->subfolders_count > 0))
		{
			const df_item_selector* sels = search->selectors;
			const df_text_id fmt_id = facts->folder_has_files ? DF_T_SEARCH_NOTICE_NOT_SUBFOLDERS_FMT
			                                                  : DF_T_SEARCH_NOTICE_ONLY_FOLDERS_FMT;
			const df_fmt_arg args[1] = {df_arg_text(sels[0].folder)};
			df_format(df_tt(fmt_id), (df_fmt_args){args, 1}, dd_slice_of(out->text, sizeof out->text));
			format_with_count(df_tt(DF_T_SEARCH_NOTICE_INCLUDE_SUBFOLDERS), facts->has_subfolders_count,
			                  facts->subfolders_count, dd_slice_of(out->action, sizeof out->action));
			out->action_search = offer.search;
			out->has_text = true;
			out->has_action = true;
			return true;
		}
	}

	const dd_string lang = df_text_of(dd_view_of(df_setting()->language, sizeof df_setting()->language));
	if (find_occasion_offer(search, lang, &offer))
	{
		const uint64_t listed_c = facts->has_listed_count ? facts->listed_count : 0;
		if (!facts->has_occasion_count || facts->occasion_count > listed_c)
		{
			char fmt_buf[DF_LINE_CAP];
			const df_fmt_arg args[1] = {df_arg_text(df_cs(offer.name))};
			df_format(df_tt(DF_T_SEARCH_NOTICE_ALSO_OCCASION_FMT), (df_fmt_args){args, 1},
			          dd_slice_of(fmt_buf, sizeof fmt_buf));
			format_with_count(df_cs(fmt_buf), facts->has_occasion_count, facts->occasion_count,
			                  dd_slice_of(out->action, sizeof out->action));
			out->action_search = offer.search;
			out->has_action = true;
			return true;
		}
	}

	return false;
}

/* ---- Display state helpers ----------------------------------------------------------------------------------- */

static inline bool df_display_is_comparison(const df_display_state* d)
{
	return df_display_state_is_comparison(d);
}

static inline bool df_display_is_multi(const df_display_state* d)
{
	return df_display_state_is_multi(d);
}

static inline bool df_display_is_one(const df_display_state* d)
{
	return df_display_state_is_one(d);
}

static inline bool df_display_is_zoom_mode(const df_display_state* d)
{
	return df_display_state_is_zoom_mode(d);
}

static inline bool df_display_av_open_failed(const df_display_state* d)
{
	return d != NULL && d->av_open_failed;
}

static inline bool df_display_has_document_data(const df_display_state* d)
{
	return d != NULL && d->selected_item_data.count > 0;
}

static inline const df_item* df_display_item1_in(const df_view_state* s, const df_display_state* d)
{
	if (s == NULL || d == NULL || d->item1_key == 0)
	{
		return NULL;
	}
	return df_listing_find(&s->listing, d->item1_key);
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

static inline dd_orientation df_display_primary_orientation(const df_display_state* d)
{
	return (d != NULL && d->selected_texture1 != NULL && df_setting()->show_rotated)
	           ? d->selected_texture1->display_orientation
	           : DD_ORIENTATION_NONE;
}

static inline draw_texture_ref df_display_secondary_texture(const df_display_state* d)
{
	if (d == NULL || d->selected_texture2 == NULL)
	{
		return (draw_texture_ref){0};
	}
	return d->selected_texture2->vid_tex.generation != 0 ? d->selected_texture2->vid_tex : d->selected_texture2->tex;
}

static inline ld_size df_display_secondary_size(const df_display_state* d)
{
	return (d != NULL && d->selected_texture2 != NULL) ? d->selected_texture2->display_dimensions : (ld_size){0, 0};
}

static inline dd_orientation df_display_secondary_orientation(const df_display_state* d)
{
	return (d != NULL && d->selected_texture2 != NULL && df_setting()->show_rotated)
	           ? d->selected_texture2->display_orientation
	           : DD_ORIENTATION_NONE;
}

static inline bool df_display_is_pending(const df_display_state* d)
{
	return d != NULL && d->selected_texture1 != NULL && d->selected_texture1->loading_packed;
}

static inline double df_display_playback_pos(const df_display_state* d)
{
	return df_display_state_playback_position(d, df_av_now()) - df_display_state_media_start(d);
}

static inline double df_display_playback_duration(const df_display_state* d)
{
	return df_display_state_media_end(d) - df_display_state_media_start(d);
}

static dd_string df_display_comparison_equality_text(const df_view_state* s, const df_display_state* d)
{
	const df_item* a = df_listing_find(&s->listing, d->item1_key);
	const df_item* b = df_listing_find(&s->listing, d->item2_key);
	if (a != NULL && b != NULL && a->size == b->size && a->crc32c != 0 && a->crc32c == b->crc32c)
	{
		return df_tt(DF_T_ITEMS_IDENTICAL);
	}
	switch (d->pixel_difference)
	{
	case DRAW_DIFFERENCE_EQUAL: return df_tt(DF_T_PIXELS_IDENTICAL_FILES_NOT_IDENTICAL);
	case DRAW_DIFFERENCE_NOT_EQUAL: return df_tt(DF_T_ITEMS_NOT_IDENTICAL);
	case DRAW_DIFFERENCE_UNKNOWN: break;
	}
	return df_string_empty();
}

static bool verbose_block_visible(const df_metadata_block* block)
{
	return block->values.items.count > 0 || block->raw != NULL || !block->parsed;
}

static bool df_display_has_verbose_metadata(const df_display_state* d)
{
	if (d == NULL)
	{
		return false;
	}
	const df_av_media_info* info = &d->player_media_info;
	for (size_t i = 0; i < info->metadata.count; ++i)
	{
		if (verbose_block_visible(df_array_at(&info->metadata, i)))
		{
			return true;
		}
	}
	return info->streams.count > 0;
}

bool df_display_has_verbose_metadata_for_test(const df_view_state* s, const df_display_state* d)
{
	(void)s;
	return df_display_has_verbose_metadata(d);
}

/* ---- Media presentation classification ----------------------------------------------------------------------- */

df_media_presentation df_classify_media_presentation(const df_view_state* s, const struct df_display_state* display,
                                                     bool fullscreen)
{
	df_media_presentation res;
	memset(&res, 0, sizeof res);
	if (display == NULL)
	{
		return res;
	}

	if (df_display_is_comparison(display))
	{
		const df_item* item = df_display_item1_in(s, display);
		res.kind = DF_MEDIA_PRES_COMPARISON;
		res.picture = item == NULL || !df_file_type_has_trait(item->ft, DF_FILE_TRAIT_VISUALIZE_AUDIO);
		return res;
	}
	if (df_display_is_multi(display))
	{
		/* Several items are never a picture: Fullscreen and the other screen show their collage in the stack. */
		res.kind = DF_MEDIA_PRES_COLLAGE;
		return res;
	}
	if (!df_display_is_one(display))
	{
		return res;
	}

	const df_item* item = df_display_item1_in(s, display);
	if (item == NULL || item->ft == NULL)
	{
		return res;
	}

	const df_file_type_ref ft = item->ft;
	const bool media_unavailable = df_display_av_open_failed(display);
	const bool has_data = df_display_has_document_data(display);

	if (df_file_type_has_trait(ft, DF_FILE_TRAIT_BITMAP))
	{
		res.kind = DF_MEDIA_PRES_PHOTO;
		res.picture = true;
	}
	else if (df_file_type_has_trait(ft, DF_FILE_TRAIT_SID_TUNE) && !media_unavailable)
	{
		res.kind = DF_MEDIA_PRES_SID;
	}
	else if (df_is_tracker_extension(ft->extension) && !media_unavailable)
	{
		res.kind = DF_MEDIA_PRES_TRACKER;
		res.has_below_bank = !fullscreen;
	}
	else if (df_file_type_has_trait(ft, DF_FILE_TRAIT_VISUALIZE_AUDIO) && !media_unavailable)
	{
		res.kind = DF_MEDIA_PRES_AUDIO;
	}
	else if (df_file_type_has_trait(ft, DF_FILE_TRAIT_AV) && !media_unavailable)
	{
		res.kind = DF_MEDIA_PRES_VIDEO;
		res.picture = true;
	}
	else if (df_file_type_has_trait(ft, DF_FILE_TRAIT_ARCHIVE))
	{
		res.kind = DF_MEDIA_PRES_ARCHIVE;
		if (!fullscreen)
		{
			res.has_below_listing = true;
			res.scrolls = true;
		}
	}
	else if (df_file_type_has_trait(ft, DF_FILE_TRAIT_COMMODORE))
	{
		if (display->c64 != NULL)
		{
			res.kind = DF_MEDIA_PRES_C64_RUNNING;
			res.picture = true;
		}
		else if (df_is_c64_cartridge(ft))
		{
			res.kind = DF_MEDIA_PRES_C64_CARTRIDGE;
		}
		else if (!fullscreen)
		{
			res.kind = DF_MEDIA_PRES_C64_DISK;
			res.scrolls = true;
			if (has_data && (df_text_ieq(ft->extension, df_cs("prg")) || df_text_ieq(ft->extension, df_cs("p00"))))
			{
				res.has_below_document = true;
			}
		}
	}
	else if (!fullscreen)
	{
		res.kind = DF_MEDIA_PRES_DOCUMENT;
		res.scrolls = true;
		if (has_data)
		{
			res.has_below_document = true;
			res.document_truncated = item->size > (uint64_t)1024 * 1024;
		}
	}

	(void)s;
	return res;
}

/* ---- Thumbnail LRU texture cache ----------------------------------------------------------------------------- */

static void thumb_cache_ensure_init(void)
{
	if (!state.thumb_cache_map_init)
	{
		df_hash_init(&state.thumb_cache_map);
		/* The cache outlives any one window, test or model, so its table is the process's. */
		state.thumb_cache_map.alloc = df_alloc_process();
		state.thumb_cache_map_init = true;
	}
}

static df_thumb_cache_entry hover_frame;
static const draw_textures* hover_frame_textures;
static draw_texture_ref seek_preview_texture;
static const df_image* seek_preview_image;

static void clear_seek_preview_texture(draw_textures* textures)
{
	if (textures != NULL && seek_preview_texture.generation != 0)
	{
		draw_textures_remove(textures, seek_preview_texture);
	}
	seek_preview_texture = (draw_texture_ref){0};
	df_image_release(seek_preview_image);
	seek_preview_image = NULL;
}

static void look_pictures_forget(draw_textures* textures);

static void seek_preview_ready(void* ctx)
{
	ui_tooltip_refresh(ctx, 0);
}

/* Where the pointer last was over a timeline, in its view. */
static float timeline_pointer_at;

void df_media_timeline_hide_line(ui_slider_state* slider)
{
	const ld_rectf b = slider->control.bounds;
	slider->pointer_at = b.x + b.width * (float)df_clamp_f64(slider->value / 1000.0, 0.0, 1.0);
}

void df_media_timeline_pointer(df_view_state* s, ui_view* view, const ui_event* event, ui_slider_state* slider)
{
	timeline_pointer_at = slider->control.bounds.x + slider->control.bounds.width * event->in.input.item_fraction;
	df_media_timeline_hide_line(slider);
	const bool moving = event->in.input.kind == UI_IN_POINTER_MOVE;
	const int32_t percent = moving ? (int32_t)llround(100.0 * (double)event->in.input.item_fraction) : -1;
	df_display_state_load_seek_preview(s->display, s, percent, seek_preview_ready, view);
	if (!moving)
	{
		clear_seek_preview_texture(s->textures);
	}
	ui_tooltip_refresh(view, event->id);
}

uint32_t df_media_timeline_tooltip(const df_view_state* s, const ui_slider_state* slider, ui_reply* reply)
{
	const df_display_state* d = s->display;
	const ld_rectf b = slider->control.bounds;
	if (d == NULL || b.width <= 0.0f)
	{
		return UI_DEFAULT;
	}
	double duration = df_display_playback_duration(d);
	if (d->is_compare_video)
	{
		double tracks[2];
		df_display_state_compare_video_durations(d, s, tracks);
		duration = fmax(tracks[0], tracks[1]);
	}
	if (duration <= 0.0)
	{
		return UI_DEFAULT;
	}
	const double fraction = df_clamp_f64((timeline_pointer_at - b.x) / b.width, 0, 1);
	char time[32];
	(void)ui_reply_text(reply, df_format_duration((int32_t)(fraction * duration), dd_slice_of(time, sizeof time)));
	ui_reply_tooltip_anchor(reply, (ld_rectf){timeline_pointer_at, b.y, 1.0f, b.height});
	if (d->hover_surface != seek_preview_image)
	{
		clear_seek_preview_texture(s->textures);
		if (d->hover_surface != NULL && s->textures != NULL)
		{
			const dd_status status = draw_textures_put(s->textures, dd_image_slice_view(d->hover_surface->pixels),
			                                           &seek_preview_texture);
			if (status == DD_OK)
			{
				seek_preview_image = df_image_retain(d->hover_surface);
			}
			else
			{
				df_log(df_cs("seek preview"), dd_status_name(status));
			}
		}
	}
	if (seek_preview_image != NULL)
	{
		ui_reply_picture(reply, seek_preview_texture,
		                 (ld_size){seek_preview_image->pixels.width, seek_preview_image->pixels.height});
	}
	return UI_ANSWERED;
}

static void thumb_cache_evict_slot(draw_textures* textures, size_t slot);

void df_view_items_show_hover_frame(df_view_state* s, uint64_t key, int64_t timestamp, const df_image* frame,
                                    bool poster_changed)
{
	draw_textures* textures = s != NULL ? s->textures : NULL;
	const uint64_t previous = hover_frame.key;
	uint64_t slot = 0;
	if (poster_changed && state.thumb_cache_map_init && df_hash_get(&state.thumb_cache_map, key, &slot) && slot != 0)
	{
		thumb_cache_evict_slot(textures, (size_t)(slot - 1));
	}
	draw_texture_ref fresh = {0};
	if (frame != NULL &&
	    (textures == NULL || draw_textures_put(textures, dd_image_slice_view(frame->pixels), &fresh) != DD_OK))
	{
		return;
	}
	if (textures != NULL && textures == hover_frame_textures && hover_frame.tex.generation != 0)
	{
		draw_textures_remove(textures, hover_frame.tex);
	}
	hover_frame = (df_thumb_cache_entry){.key = key, .timestamp = timestamp, .tex = fresh};
	hover_frame_textures = frame != NULL ? textures : NULL;
	if (frame != NULL)
	{
		hover_frame.size = (ld_size){frame->pixels.width, frame->pixels.height};
	}
	if (ui_view_shown(&state.block.view))
	{
		if (previous != 0 && previous != key)
		{
			ui_changed(&state.block.view, ID_ITEMS_TILES, previous);
		}
		if (key != 0)
		{
			ui_changed(&state.block.view, ID_ITEMS_TILES, key);
		}
	}
}

/* Forgets the texture in slot, and removes it from textures when that is the table it was put in: a ref names nothing
   in another table, and may name another picture there. */
static void thumb_cache_evict_slot(draw_textures* textures, size_t slot)
{
	df_thumb_cache_entry* e = &state.thumb_cache[slot];
	if (!e->occupied)
	{
		return;
	}
	df_hash_remove(&state.thumb_cache_map, e->key);
	if (textures != NULL && textures == state.thumb_cache_textures && e->tex.generation != 0)
	{
		draw_textures_remove(textures, e->tex);
	}
	if (state.thumb_cache_bytes >= e->bytes)
	{
		state.thumb_cache_bytes -= e->bytes;
	}
	else
	{
		state.thumb_cache_bytes = 0;
	}
	memset(e, 0, sizeof *e);
}

/* Forgets every texture, removing each from textures when that is their table, and lets the table go. */
static void thumb_cache_forget_all(draw_textures* textures)
{
	for (size_t i = 0; i < DF_THUMB_CACHE_SLOTS; ++i)
	{
		thumb_cache_evict_slot(textures, i);
	}
	if (state.thumb_cache_map_init)
	{
		df_hash_clear(&state.thumb_cache_map);
	}
	state.thumb_cache_bytes = 0;
	state.thumb_cache_textures = NULL;
}

/* The texture of key's tile made from the surface version names, turned as rotated says, in textures; null when the
   cache has none there. */
static const df_thumb_cache_entry* thumb_cache_lookup(const draw_textures* textures, uint64_t key, uint64_t version,
                                                      bool rotated)
{
	if (textures == NULL || textures != state.thumb_cache_textures)
	{
		return NULL;
	}
	thumb_cache_ensure_init();
	uint64_t slot_plus_1 = 0;
	if (!df_hash_get(&state.thumb_cache_map, key, &slot_plus_1) || slot_plus_1 == 0)
	{
		return NULL;
	}
	const size_t slot = (size_t)(slot_plus_1 - 1);
	if (slot >= DF_THUMB_CACHE_SLOTS)
	{
		return NULL;
	}
	df_thumb_cache_entry* e = &state.thumb_cache[slot];
	if (!e->occupied || e->key != key || e->version != version || e->rotated != rotated ||
	    draw_textures_get(textures, e->tex) == NULL)
	{
		return NULL;
	}
	state.thumb_cache_clock += 1;
	e->last_used = state.thumb_cache_clock;
	return e;
}

/* Whether the tile of key is in the visible window, so its texture is the last to go. */
static bool thumb_cache_key_visible(uint64_t key)
{
	const df_view_state* s = state.window_model;
	const df_item* item = s != NULL ? df_listing_find(&s->listing, key) : NULL;
	return item != NULL && (item->flags & DF_ITEM_VISIBLE) != 0;
}

/* The slot to give up next: the least recently used of the textures whose tiles are out of the visible window, else
   the least recently used of all; SIZE_MAX when the cache is empty. */
static size_t thumb_cache_victim(void)
{
	size_t victim = SIZE_MAX;
	size_t oldest = SIZE_MAX;
	uint64_t victim_clock = UINT64_MAX;
	uint64_t oldest_clock = UINT64_MAX;
	for (size_t i = 0; i < DF_THUMB_CACHE_SLOTS; ++i)
	{
		const df_thumb_cache_entry* e = &state.thumb_cache[i];
		if (!e->occupied)
		{
			continue;
		}
		if (e->last_used < oldest_clock)
		{
			oldest_clock = e->last_used;
			oldest = i;
		}
		if (e->last_used < victim_clock && !thumb_cache_key_visible(e->key))
		{
			victim_clock = e->last_used;
			victim = i;
		}
	}
	return victim != SIZE_MAX ? victim : oldest;
}

/* The source sample that lands at (x, y) of a plane turned by t, cx by cy before the turn: the mapping
   draw_surface_transform makes. */
static void turned_source(draw_simple_transform t, int32_t cx, int32_t cy, int32_t x, int32_t y, int32_t* sx,
                          int32_t* sy)
{
	*sx = x;
	*sy = y;
	switch (t)
	{
	case DRAW_SIMPLE_NONE: break;
	case DRAW_SIMPLE_FLIP_H: *sx = cx - 1 - x; break;
	case DRAW_SIMPLE_ROT_180:
		*sx = cx - 1 - x;
		*sy = cy - 1 - y;
		break;
	case DRAW_SIMPLE_FLIP_V: *sy = cy - 1 - y; break;
	case DRAW_SIMPLE_TRANSPOSE:
		*sx = y;
		*sy = x;
		break;
	case DRAW_SIMPLE_ROT_90:
		*sx = cx - 1 - y;
		*sy = x;
		break;
	case DRAW_SIMPLE_TRANSVERSE:
		*sx = cx - 1 - y;
		*sy = cy - 1 - x;
		break;
	case DRAW_SIMPLE_ROT_270:
		*sx = y;
		*sy = cy - 1 - x;
		break;
	}
}

/* Turns a plane of cx by cy samples, each elem bytes, into dst, which is the plane's size turned by t. */
static void turn_plane(const uint8_t* src, ptrdiff_t src_stride, int32_t cx, int32_t cy, size_t elem,
                       draw_simple_transform t, uint8_t* dst, ptrdiff_t dst_stride)
{
	const bool swaps = draw_simple_transform_swaps(t);
	const int32_t width = swaps ? cy : cx;
	const int32_t height = swaps ? cx : cy;
	for (int32_t y = 0; y < height; ++y)
	{
		uint8_t* const row = dst + (ptrdiff_t)y * dst_stride;
		for (int32_t x = 0; x < width; ++x)
		{
			int32_t sx = 0;
			int32_t sy = 0;
			turned_source(t, cx, cy, x, y, &sx, &sy);
			memcpy(row + (size_t)x * elem, src + (ptrdiff_t)sy * src_stride + (size_t)sx * elem, elem);
		}
	}
}

/* The pixels of view turned as its orientation says, in a new upright image of its format: every plane is turned, so
   planar and grey pictures turn as packed ones do. Null when there is no turn to make or no memory for it. A turn
   keeps the chroma siting, which moves chroma by under a pixel. */
static df_image* turn_upright(const dd_image_view* view)
{
	const draw_simple_transform t = draw_orientation_transform(view->orientation);
	if (t == DRAW_SIMPLE_NONE)
	{
		return NULL;
	}
	const bool swaps = draw_simple_transform_swaps(t);
	df_image* turned = df_image_create(view->format, swaps ? view->height : view->width,
	                                   swaps ? view->width : view->height);
	if (turned == NULL)
	{
		return NULL;
	}
	const size_t elem = dd_pixel_bytes(view->format);
	turn_plane(view->pixels, view->stride, view->width, view->height, elem, t, turned->pixels.pixels,
	           turned->pixels.stride);
	if (dd_pixel_is_planar(view->format))
	{
		const uint8_t* chroma = view->chroma != NULL ? view->chroma : view->pixels + view->stride * view->height;
		const ptrdiff_t chroma_stride = view->chroma != NULL ? view->chroma_stride : view->stride;
		turn_plane(chroma, chroma_stride, (view->width + 1) / 2, (view->height + 1) / 2, elem * 2, t,
		           turned->pixels.chroma, turned->pixels.chroma_stride);
	}
	turned->limited_range = view->limited_range;
	turned->matrix = view->matrix;
	turned->siting = view->siting;
	return turned;
}

/* The size img shows at: its own, or its width and height swapped where show_rotated turns it a quarter turn. */
static ld_size thumb_upright_size(const df_image* img, bool show_rotated)
{
	const bool swaps = show_rotated && draw_simple_transform_swaps(draw_orientation_transform(img->orientation));
	return swaps ? (ld_size){img->pixels.height, img->pixels.width} : (ld_size){img->pixels.width, img->pixels.height};
}

/* Puts img into the texture table as it shows: turned upright where show_rotated asks for its orientation, and marked
   upright either way, as a renderer may refuse a texture that is not, or ignore its orientation. *size is the
   texture's. A picture that could not be turned goes in as it is stored. */
static dd_status thumb_put_upright(draw_textures* textures, const df_image* img, bool show_rotated,
                                   draw_texture_ref* out, ld_size* size)
{
	dd_image_view view = df_image_view(img);
	df_image* turned = NULL;
	if (show_rotated && draw_orientation_transform(view.orientation) != DRAW_SIMPLE_NONE)
	{
		turned = turn_upright(&view);
		if (turned != NULL)
		{
			view = df_image_view(turned);
		}
		else
		{
			df_log_once(df_cs("thumbnail texture"), df_cs("Could not turn a thumbnail upright"));
		}
	}
	view.orientation = DD_ORIENTATION_TOP_LEFT;
	const dd_status st = draw_textures_put(textures, view, out);
	*size = (ld_size){view.width, view.height};
	df_image_release(turned);
	return st;
}

/* Makes the texture of key's tile from img, in place of any the tile had: version and rotated name the surface and the
   setting it was made from. Gives up textures of tiles out of the visible window first to stay within the budget.
   False, the tile keeping no texture, when it could not be made. */
static bool thumb_cache_insert(draw_textures* textures, uint64_t key, uint64_t version, const df_image* img,
                               bool show_rotated)
{
	if (textures == NULL || img == NULL)
	{
		return false;
	}
	thumb_cache_ensure_init();
	if (textures != state.thumb_cache_textures)
	{
		/* Another table: the textures in the last are its to free, and their refs mean nothing in this one. */
		thumb_cache_forget_all(NULL);
		look_pictures_forget(NULL);
		state.thumb_cache_textures = textures;
	}

	uint64_t existing = 0;
	if (df_hash_get(&state.thumb_cache_map, key, &existing) && existing > 0)
	{
		thumb_cache_evict_slot(textures, (size_t)(existing - 1));
	}

	const ld_size upright = thumb_upright_size(img, show_rotated);
	size_t stride = 0;
	size_t img_bytes = 0;
	if (!dd_image_layout(img->pixels.format, upright.width, upright.height, &stride, &img_bytes))
	{
		return false;
	}

	while (state.thumb_cache_bytes + img_bytes > DF_THUMB_CACHE_BUDGET)
	{
		const size_t victim = thumb_cache_victim();
		if (victim == SIZE_MAX)
		{
			break;
		}
		thumb_cache_evict_slot(textures, victim);
	}

	size_t free_slot = SIZE_MAX;
	for (size_t i = 0; i < DF_THUMB_CACHE_SLOTS && free_slot == SIZE_MAX; ++i)
	{
		if (!state.thumb_cache[i].occupied)
		{
			free_slot = i;
		}
	}
	if (free_slot == SIZE_MAX)
	{
		free_slot = thumb_cache_victim();
		thumb_cache_evict_slot(textures, free_slot);
	}

	draw_texture_ref tex = {0, 0};
	ld_size size = {0, 0};
	const dd_status put = thumb_put_upright(textures, img, show_rotated, &tex, &size);
	if (put != DD_OK)
	{
		df_log_once(df_cs("thumbnail texture"), dd_status_name(put));
		return false;
	}
	const dd_status st = df_hash_put(&state.thumb_cache_map, key, (uint64_t)(free_slot + 1));
	if (st != DD_OK)
	{
		draw_textures_remove(textures, tex);
		df_log(df_cs("thumbnail cache"), dd_status_name(st));
		return false;
	}

	state.thumb_cache_clock += 1;
	state.thumb_cache[free_slot] = (df_thumb_cache_entry){.key = key,
	                                                      .version = version,
	                                                      .rotated = show_rotated,
	                                                      .tex = tex,
	                                                      .size = size,
	                                                      .bytes = img_bytes,
	                                                      .last_used = state.thumb_cache_clock,
	                                                      .occupied = true};
	state.thumb_cache_bytes += img_bytes;
	return true;
}

/* ---- Visible window ------------------------------------------------------------------------------------------ */

/* The window is the tiles shown and up to half as many either side, each item of it marked VISIBLE: what the index
   loads thumbnails for, what a trim keeps whatever the budget, and the textures the cache gives up last. Its keys are
   kept in the order their thumbnails are wanted - the page from its middle out, then the side the tiles scroll
   towards - so every mark it makes is one it clears when the tiles move, the view closes or the model goes. */

/* The group holding position pos of l's order, or groups.count when none does. */
static size_t group_of_position(const df_listing* l, size_t pos)
{
	size_t lo = 0;
	size_t hi = l->groups.count;
	while (lo < hi)
	{
		const size_t mid = lo + (hi - lo) / 2;
		const df_item_group* g = (const df_item_group*)df_array_at(&l->groups, mid);
		if ((size_t)g->first + g->count > pos)
		{
			hi = mid;
		}
		else
		{
			lo = mid + 1;
		}
	}
	if (lo < l->groups.count && ((const df_item_group*)df_array_at(&l->groups, lo))->first <= pos)
	{
		return lo;
	}
	return l->groups.count;
}

/* The nearest position to pos that shows - pos itself, or the first past the collapsed groups after it, or before it
   when backwards is set - or SIZE_MAX when none does. */
static size_t shown_position(const df_listing* l, size_t pos, bool backwards)
{
	while (pos < l->order.count)
	{
		const size_t gi = group_of_position(l, pos);
		if (gi == l->groups.count)
		{
			return pos;
		}
		const df_item_group* g = (const df_item_group*)df_array_at(&l->groups, gi);
		if (!g->collapsed)
		{
			return pos;
		}
		if (backwards)
		{
			if (g->first == 0)
			{
				return SIZE_MAX;
			}
			pos = (size_t)g->first - 1;
		}
		else
		{
			pos = (size_t)g->first + g->count;
		}
	}
	return SIZE_MAX;
}

/* Readies a, an array of uint64_t, to take memory from the process's allocator: the window outlives any one test. */
static void ensure_key_array(df_array* a)
{
	if (a->stride == 0)
	{
		df_array_init(a, sizeof(uint64_t));
	}
	if (a->alloc == NULL)
	{
		a->alloc = df_alloc_process();
	}
}

/* Clears the marks the window made and empties it, keeping the range it was made for. */
static void clear_visible_window(void)
{
	const df_view_state* m = state.window_model;
	if (m != NULL)
	{
		for (size_t i = 0; i < state.visible_keys.count; ++i)
		{
			df_item* item = df_listing_find(&m->listing, *(const uint64_t*)df_array_at(&state.visible_keys, i));
			if (item != NULL)
			{
				df_item_set_visible(item, false);
			}
		}
	}
	df_array_clear(&state.visible_keys);
}

/* Adds the item at pos of l's order to the window and marks it; an item the window has no room for is not marked, so
   no mark outlives the window. */
static void window_add(const df_listing* l, uint64_t pos)
{
	df_item* item = df_listing_at_order(l, (size_t)pos);
	if (item == NULL)
	{
		return;
	}
	uint64_t* slot = (uint64_t*)df_array_push(&state.visible_keys);
	if (slot != NULL)
	{
		*slot = item->key;
		df_item_set_visible(item, true);
	}
}

static bool scratch_push(size_t pos)
{
	uint64_t* slot = (uint64_t*)df_array_push(&state.visible_scratch);
	if (slot == NULL)
	{
		return false;
	}
	*slot = pos;
	return true;
}

/* Makes the window of the tiles at positions [first, first + count) of s's order, in place of the last. */
static void update_visible_window(const df_view_state* s, size_t first, size_t count)
{
	clear_visible_window();
	ensure_key_array(&state.visible_keys);
	ensure_key_array(&state.visible_scratch);
	df_array_clear(&state.visible_scratch);
	state.window_model = s;

	const df_listing* l = &s->listing;
	const size_t total = l->order.count;
	const size_t begin = first < total ? first : total;
	const size_t end = count < total - begin ? begin + count : total;

	/* The page's shown positions, then up to half as many before it and after it, nearest first. */
	for (size_t pos = shown_position(l, begin, false); pos < end; pos = shown_position(l, pos + 1, false))
	{
		if (!scratch_push(pos))
		{
			break;
		}
	}
	const size_t n = state.visible_scratch.count;
	const size_t half = (n + 1) / 2;
	for (size_t pos = begin; state.visible_scratch.count < n + half && pos > 0;)
	{
		pos = shown_position(l, pos - 1, true);
		if (pos == SIZE_MAX || !scratch_push(pos))
		{
			break;
		}
	}
	const size_t nb = state.visible_scratch.count - n;
	for (size_t pos = shown_position(l, end, false); pos != SIZE_MAX && state.visible_scratch.count < n + nb + half;
	     pos = shown_position(l, pos + 1, false))
	{
		if (!scratch_push(pos))
		{
			break;
		}
	}
	const size_t na = state.visible_scratch.count - n - nb;

	const uint64_t* page = (const uint64_t*)state.visible_scratch.p;
	const uint64_t* before = page + n;
	const uint64_t* after = before + nb;
	const size_t mid = n / 2;
	for (size_t k = 0; k < n; ++k)
	{
		const size_t step = (k + 1) / 2;
		window_add(l, page[(k & 1u) != 0 ? mid - step : mid + step]);
	}
	if (state.scroll_direction > 0)
	{
		for (size_t i = 0; i < na; ++i)
		{
			window_add(l, after[i]);
		}
		for (size_t i = 0; i < nb; ++i)
		{
			window_add(l, before[i]);
		}
	}
	else if (state.scroll_direction < 0)
	{
		for (size_t i = 0; i < nb; ++i)
		{
			window_add(l, before[i]);
		}
		for (size_t i = 0; i < na; ++i)
		{
			window_add(l, after[i]);
		}
	}
	else
	{
		for (size_t i = 0; i < na || i < nb; ++i)
		{
			if (i < na)
			{
				window_add(l, after[i]);
			}
			if (i < nb)
			{
				window_add(l, before[i]);
			}
		}
	}
	state.range_shown = (uint32_t)n;
}

/* Drops the window, its marks and its range when s, whose listing they are in, goes. */
static void forget_visible_window(const df_view_state* s)
{
	if (state.window_model == s)
	{
		clear_visible_window();
		df_array_free(&state.visible_keys);
		df_array_free(&state.visible_scratch);
		state.window_model = NULL;
		state.range_first = 0;
		state.range_count = 0;
		state.range_shown = 0;
		state.trim_first = 0;
		state.trim_count = 0;
		state.trim_generation = 0;
		state.trim_due = false;
		state.scroll_direction = 0;
	}
}

static bool item_has_images(const df_item* item)
{
	return (item->flags & (DF_ITEM_HAS_THUMBNAIL | DF_ITEM_HAS_COVER_ART)) != 0;
}

static const df_thumb_cache_entry* gallery_thumbnail(draw_textures* textures, uint64_t key, df_tile_surface tile);

/* Whether a thumbnail is on its way to the item, or is read for it once its tile is in the window. */
static bool thumbnail_coming(const df_item* item)
{
	const uint32_t waiting = DF_THUMBNAIL_LOADING | DF_THUMBNAIL_SHELL_PENDING | DF_THUMBNAIL_SHELL_RETRY_PENDING |
	                         DF_THUMBNAIL_DB_QUERY_PENDING | DF_THUMBNAIL_DB_QUERY_IN_FLIGHT;
	const bool has = item_has_images(item);
	return (item->thumbnail_state & waiting) != 0 || df_item_should_load_thumbnail(item, has) ||
	       df_item_should_load_shell_thumbnail(item, has);
}

/* ---- Similar looks (docs/looks.md) --------------------------------------------------------------------------- */

/* The matching frame of each match on show, read when its tile is painted and kept while it is among the last
   DF_LOOK_PICTURES used. Until it comes the tile shows the clip's own thumbnail. */
enum
{
	DF_LOOK_PICTURES = 256,
	DF_LOOK_PICTURE_SIDE = 320,
	DF_LOOK_PICTURE_READS = 2 /* at once, so a drive that seeks is not asked for a page of frames together */
};

typedef struct df_look_picture
{
	uint64_t key;
	uint32_t look_ms;
	int64_t modified;
	uint64_t used;
	draw_texture_ref tex;
	ld_size size;
	bool pending;
	bool failed;
} df_look_picture;

typedef struct df_look_picture_read
{
	uint64_t key;
	dd_string path; /* interned */
	int64_t modified;
	uint32_t look_ms;
	const df_image* frame; /* the answer; null where it could not be read */
} df_look_picture_read;

static struct
{
	df_look_picture items[DF_LOOK_PICTURES];
	const draw_textures* textures;
	uint64_t clock;
	uint32_t reads;
} look_pictures;

static void look_pictures_forget(draw_textures* textures)
{
	for (size_t i = 0; i < DF_LOOK_PICTURES; ++i)
	{
		df_look_picture* p = &look_pictures.items[i];
		if (p->tex.generation != 0 && textures != NULL && textures == look_pictures.textures)
		{
			draw_textures_remove(textures, p->tex);
		}
		memset(p, 0, sizeof *p);
	}
	look_pictures.textures = NULL;
}

static df_look_picture* look_picture_find(uint64_t key, uint32_t look_ms, int64_t modified)
{
	for (size_t i = 0; i < DF_LOOK_PICTURES; ++i)
	{
		df_look_picture* p = &look_pictures.items[i];
		if (p->key == key && p->look_ms == look_ms && p->modified == modified)
		{
			return p;
		}
	}
	return NULL;
}

static void look_picture_read_release(void* block)
{
	df_look_picture_read* read = (df_look_picture_read*)block;
	df_image_release(read->frame);
	dd_free(df_alloc(), read, sizeof *read);
}

static void look_picture_ready(void* block)
{
	df_look_picture_read* read = (df_look_picture_read*)block;
	if (look_pictures.reads > 0)
	{
		--look_pictures.reads;
	}
	df_look_picture* p = look_picture_find(read->key, read->look_ms, read->modified);
	draw_textures* const textures = df_ui_textures();
	if (p != NULL && p->pending)
	{
		p->pending = false;
		p->failed = read->frame == NULL || textures == NULL || textures != look_pictures.textures ||
		            draw_textures_put(textures, dd_image_slice_view(read->frame->pixels), &p->tex) != DD_OK;
		if (!p->failed)
		{
			p->size = (ld_size){read->frame->pixels.width, read->frame->pixels.height};
		}
	}
	if (ui_view_shown(&state.block.view))
	{
		ui_changed(&state.block.view, ID_ITEMS_TILES, 0); /* the others waiting for a read ask again */
	}
	look_picture_read_release(read);
}

static void look_picture_worker(void* block)
{
	df_look_picture_read* read = (df_look_picture_read*)block;
	const ld_size bound = {DF_LOOK_PICTURE_SIDE, DF_LOOK_PICTURE_SIDE};
	const df_image* frame = df_look_read_frame(read->path, read->look_ms, bound);
	read->frame = df_upright_movie_frame(frame); /* a phone's clip is stored turned */
	df_image_release(frame);
	/* Refused, the window is closing: the tiles it would have gone to are gone. */
	(void)df_ui_post_owned(look_picture_ready, read, look_picture_read_release);
}

/* Answers with the matching frame of item, a match of one moment; or asks for it, and the tile shows its thumbnail. */
static bool reply_look_picture(df_view_state* s, const df_item* item, ui_reply* reply)
{
	if (!item->look_has_moment || s->textures == NULL)
	{
		return false;
	}
	if (look_pictures.textures != s->textures)
	{
		look_pictures_forget(NULL);
		look_pictures.textures = s->textures;
	}
	df_look_picture* p = look_picture_find(item->key, item->look_ms, item->modified);
	if (p != NULL)
	{
		p->used = ++look_pictures.clock;
		if (p->pending || p->failed || draw_textures_get(s->textures, p->tex) == NULL)
		{
			return false;
		}
		ui_reply_picture(reply, p->tex, p->size);
		return true;
	}
	if (look_pictures.reads >= DF_LOOK_PICTURE_READS || item->online_status != DF_ITEM_ONLINE_STATUS_DISK)
	{
		return false;
	}

	df_look_picture_read* read = (df_look_picture_read*)dd_alloc(df_alloc(), sizeof *read);
	if (read == NULL)
	{
		return false;
	}
	char path[DF_PATH_CAP];
	*read = (df_look_picture_read){.key = item->key,
	                               .path = df_intern(df_item_path(item, dd_slice_of(path, sizeof path))),
	                               .modified = item->modified,
	                               .look_ms = item->look_ms};
	p = &look_pictures.items[0];
	for (size_t i = 1; i < DF_LOOK_PICTURES; ++i)
	{
		if (!look_pictures.items[i].pending && (p->pending || look_pictures.items[i].used < p->used))
		{
			p = &look_pictures.items[i];
		}
	}
	if (p->tex.generation != 0)
	{
		draw_textures_remove(s->textures, p->tex);
	}
	*p = (df_look_picture){.key = item->key,
	                       .look_ms = item->look_ms,
	                       .modified = item->modified,
	                       .used = ++look_pictures.clock,
	                       .pending = true};
	++look_pictures.reads;
	if (df_async_post_owned(DF_QUEUE_THUMBNAIL_DECODE, look_picture_worker, read, look_picture_read_release) != DD_OK)
	{
		--look_pictures.reads;
		memset(p, 0, sizeof *p); /* the next paint asks again */
	}
	return false;
}

void df_media_timeline_paint_look(const df_view_state* s, const ui_paint_event* p)
{
	double at = 0.0;
	const double length = s != NULL ? df_display_playback_duration(s->display) : 0.0;
	if (length <= 0.0 || !df_view_state_look_moment(s, &at) || at > length)
	{
		return;
	}
	const float width = (float)(p->pixels.right - p->pixels.left);
	const float middle = ((float)p->pixels.top + (float)p->pixels.bottom) * 0.5f;
	const float x = (float)p->pixels.left + width * (float)(at / length);
	const ld_rect mark = {(int32_t)lroundf(x - 2.0f * p->scale), (int32_t)lroundf(middle - 8.0f * p->scale),
	                      (int32_t)lroundf(x + 2.0f * p->scale), (int32_t)lroundf(middle + 8.0f * p->scale)};
	draw_list_fill_rounded_rect(p->rec, mark, (int32_t)lroundf(2.0f * p->scale), draw_color_rgba8(255, 176, 32, 255));
}

/* What the strip says beside the count: what is still missing from the list, or why it is empty. */
static void format_looks_status(const df_view_state* s, const df_look_options* options, size_t matches, dd_slice_u8 out)
{
	const df_looks* looks = df_index_state_looks(s->item_index);
	const df_look_progress progress = df_looks_progress(looks);
	const bool nothing_on = !options->brightness && !options->warmth && !options->colors && !options->contrast &&
	                        !options->layout;
	const df_fmt_arg args[2] = {df_arg_count((int64_t)progress.done), df_arg_count((int64_t)progress.eligible)};
	if (nothing_on)
	{
		(void)df_text_copy(out, df_tt(DF_T_LOOKS_NOTHING_ON));
	}
	else if (!df_looks_start_is_read(looks, s->search.related.path, df_related_info_look_moment(&s->search.related)))
	{
		(void)df_text_copy(out, df_tt(progress.running ? DF_T_LOOKS_READING_START : DF_T_LOOKS_START_UNREADABLE));
	}
	else if (progress.done < progress.eligible && progress.held)
	{
		(void)df_format(df_tt(DF_T_LOOKS_HELD_FMT), (df_fmt_args){args, 2}, out);
	}
	else if (progress.done < progress.eligible && progress.running)
	{
		(void)df_format(df_tt(DF_T_LOOKS_READING_FMT), (df_fmt_args){args, 2}, out);
	}
	else
	{
		(void)df_text_copy(out, matches == 0 ? df_tt(DF_T_LOOKS_NONE) : df_string_empty());
	}
}

/* Writes text into buffer, and answers whether it changed. */
static bool replace_text(char* buffer, size_t capacity, const char* text)
{
	if (strcmp(buffer, text) == 0)
	{
		return false;
	}
	(void)df_text_copy(dd_slice_of(buffer, capacity), df_cs(text));
	return true;
}

static void update_looks_status(const df_view_state* s, const df_look_options* options)
{
	df_items_view_block* b = &state.block;
	size_t matches = 0;
	for (size_t i = 0; i < s->listing.items.count; ++i)
	{
		const uint8_t look = ((const df_item*)df_array_at(&s->listing.items, i))->look;
		matches += look == DF_ITEM_LOOK_MOMENT || look == DF_ITEM_LOOK_WHOLE ? 1u : 0u;
	}
	char text[DF_LINE_CAP];
	df_format_plural(DF_P_LOOKS_MATCHES_FMT, (int64_t)matches, 0, dd_slice_of(text, sizeof text));
	if (replace_text(b->looks_count_buf, sizeof b->looks_count_buf, text))
	{
		ui_update(&b->view, ID_LOOKS_COUNT);
	}
	format_looks_status(s, options, matches, dd_slice_of(text, sizeof text));
	if (replace_text(b->looks_status_buf, sizeof b->looks_status_buf, text))
	{
		ui_show(&b->view, ID_LOOKS_STATUS, text[0] != 0);
		ui_update(&b->view, ID_LOOKS_STATUS);
	}
}

static void show_looks_options(void)
{
	df_items_view_block* b = &state.block;
	b->looks_more.checked = state.looks_options_open ? 1u : 0u;
	b->looks_more.icon = state.looks_options_open ? DF_ICON_UP : DF_ICON_DOWN;
	ui_show(&b->view, ID_LOOKS_OPTIONS, state.looks_options_open);
	ui_update(&b->view, ID_LOOKS_STRIP);
}

static void update_looks_strip(const df_view_state* s)
{
	df_items_view_block* b = &state.block;
	const bool shown = df_search_is_look(&s->search) && s->item_index != NULL;
	ui_show(&b->view, ID_LOOKS_STRIP, shown);
	if (!shown)
	{
		return;
	}
	const df_look_options options = df_looks_options(df_index_state_looks(s->item_index));
	if (b->looks_slider.dragging == 0)
	{
		b->looks_slider.value = options.looseness;
	}
	b->looks_brightness.value = options.brightness ? UI_CHECK_ON : UI_CHECK_OFF;
	b->looks_warmth.value = options.warmth ? UI_CHECK_ON : UI_CHECK_OFF;
	b->looks_colors.value = options.colors ? UI_CHECK_ON : UI_CHECK_OFF;
	b->looks_contrast.value = options.contrast ? UI_CHECK_ON : UI_CHECK_OFF;
	b->looks_layout.value = options.layout ? UI_CHECK_ON : UI_CHECK_OFF;
	const bool from_moment = df_related_info_look_moment(&s->search.related) != NULL;
	const bool whole_clip = options.whole_clip && !from_moment;
	b->looks_compare.value = whole_clip ? ID_LOOKS_WHOLE_CLIP : ID_LOOKS_BEST_MOMENT;
	/* A whole clip has no one moment to start at. */
	b->looks_start_at.value = whole_clip || df_setting()->looks.start_at_beginning ? ID_LOOKS_BEGINNING
	                                                                                       : ID_LOOKS_MATCHING_MOMENT;
	ui_enable(&b->view, ID_LOOKS_START_AT, !whole_clip);
	ui_enable(&b->view, ID_LOOKS_COMPARE, !from_moment);
	update_looks_status(s, &options);
	show_looks_options();
}

/* A control of the strip was moved, switched or chosen: false for a control of another part. */
static bool looks_strip_event(df_view_state* s, const ui_event* e)
{
	if (e->id < ID_LOOKS_SLIDER || e->id > ID_LOOKS_START_AT || s == NULL || s->item_index == NULL)
	{
		return false;
	}
	if (e->id == ID_LOOKS_START_AT)
	{
		df_setting()->looks.start_at_beginning = e->in.value == ID_LOOKS_BEGINNING;
		df_frame_invalidate_view(DF_VIEW_INVALID_OPTIONS_SAVE);
		return true;
	}
	df_looks* const looks = df_index_state_looks(s->item_index);
	df_look_options options = df_looks_options(looks);
	switch (e->id)
	{
	case ID_LOOKS_SLIDER: options.looseness = e->in.number; break;
	case ID_LOOKS_BRIGHTNESS: options.brightness = e->in.value == UI_CHECK_ON; break;
	case ID_LOOKS_WARMTH: options.warmth = e->in.value == UI_CHECK_ON; break;
	case ID_LOOKS_COLORS: options.colors = e->in.value == UI_CHECK_ON; break;
	case ID_LOOKS_CONTRAST: options.contrast = e->in.value == UI_CHECK_ON; break;
	case ID_LOOKS_LAYOUT: options.layout = e->in.value == UI_CHECK_ON; break;
	case ID_LOOKS_COMPARE: options.whole_clip = e->in.value == ID_LOOKS_WHOLE_CLIP; break;
	default: return false;
	}
	if (df_looks_set_options(looks, &options))
	{
		df_view_state_looks_changed(s);
		update_looks_strip(s);
	}
	return true;
}

uint32_t df_view_items_reply_thumbnail(df_view_state* s, uint64_t key, ui_reply* reply, bool hover)
{
	df_item* item = df_listing_find(&s->listing, key);
	if (item == NULL)
	{
		return UI_DEFAULT;
	}
	if (hover && hover_frame.key == item->key && hover_frame.timestamp == item->modified &&
	    s->textures == hover_frame_textures && draw_textures_get(s->textures, hover_frame.tex) != NULL)
	{
		ui_reply_picture(reply, hover_frame.tex, hover_frame.size);
		return UI_ANSWERED;
	}
	if (reply_look_picture(s, item, reply))
	{
		return UI_ANSWERED;
	}
	/* Only the index reads the source; this path stages a surface from the stored thumbnail. */
	const df_tile_surface tile = df_item_request_tile_surface(item);
	if (tile.surface != NULL)
	{
		const df_thumb_cache_entry* cached = gallery_thumbnail(s->textures, item->key, tile);
		if (cached != NULL)
		{
			ui_reply_picture(reply, cached->tex, cached->size);
			return UI_ANSWERED;
		}
	}
	if (tile.surface != NULL || tile.needs_stage || tile.staging || thumbnail_coming(item))
	{
		ui_reply_pending(reply);
	}
	ui_reply_picture_fallback_icon(reply, (uint32_t)df_item_populate_info(item).icon);
	return UI_ANSWERED;
}

/* What the window still lacks, asked for again: the shell's thumbnails that were generic icons, the decodes that were
   refused - each repainting its tile as it lands - and the reads the index has not planned. */
static void retry_visible_thumbnails(df_view_state* s)
{
	if (state.window_model != s)
	{
		return;
	}
	df_item_set shell;
	df_item_set_init(&shell);
	for (size_t i = 0; i < state.visible_keys.count; ++i)
	{
		df_item* item = df_listing_find(&s->listing, *(const uint64_t*)df_array_at(&state.visible_keys, i));
		if (item == NULL)
		{
			continue;
		}
		if ((item->thumbnail_state & DF_THUMBNAIL_SHELL_RETRY_PENDING) != 0)
		{
			df_item_set_shell_thumbnail_retry_pending(item, false, false);
			if (df_item_should_load_shell_thumbnail(item, item_has_images(item)))
			{
				(void)df_item_set_add(&shell, item);
			}
		}
		if (df_item_tile_surface(item).needs_stage)
		{
			df_item_stage_thumbnail_surface(item, true);
		}
	}
	if (s->item_index != NULL)
	{
		if (!df_item_set_is_empty(&shell))
		{
			df_index_state_queue_scan_offline_thumbnails(s->item_index, &shell, true, DF_VIEW_INVALID_VIEW_REDRAW);
		}
		df_index_state_extend_visible_thumbnails(s->item_index, &state.visible_keys);
	}
	df_item_set_free(&shell);
}

void df_view_items_trim_offscreen(df_view_state* s, bool force)
{
	if (s == NULL || (!force && !state.trim_due && !df_item_thumbnails_need_trim(DF_MAX_THUMBNAIL_BYTES)))
	{
		return;
	}
	/* The range is kept only in the listing it was reported for. */
	const bool ours = state.window_model == s;
	df_thumb_keep keep = {.listing = &s->listing,
	                      .first = ours ? state.range_first : 0,
	                      .count = ours ? state.range_count : 0};
	if (s->display != NULL)
	{
		keep.display_keys[0] = s->display->item1_key;
		keep.display_keys[1] = s->display->item2_key;
	}
	(void)df_item_trim_thumbnails(&keep, DF_MAX_THUMBNAIL_BYTES);
	state.trim_first = keep.first;
	state.trim_count = keep.count;
	state.trim_generation = s->listing.generation;
	state.trim_due = false;
}

uint32_t df_view_items_tiles_id_for_tests(void)
{
	return ID_ITEMS_TILES;
}

uint32_t df_view_items_sort_details_id_for_tests(void)
{
	return ID_SORT_DETAILS;
}

/* ---- Background search notice -------------------------------------------------------------------------------- */

static void notice_result_release(void* block)
{
	df_notice_result* res = (df_notice_result*)block;
	dd_free(df_alloc(), res, sizeof *res);
}

static void notice_ui_complete(void* block)
{
	df_notice_result* res = (df_notice_result*)block;

	if (ui_view_shown(&state.block.view) && state.block.view.generation == res->view_generation &&
	    res->request_id == state.notice_request)
	{
		state.notice_facts = res->facts;
		state.has_notice_facts = true;
		df_frame_invalidate_view(DF_VIEW_INVALID_GROUP_LAYOUT_COMPLETE);
	}
	notice_result_release(res);
}

static void notice_task_release(void* block)
{
	df_notice_task* task = (df_notice_task*)block;
	dd_free(df_alloc(), task, sizeof *task);
}

static void notice_worker(void* block)
{
	df_notice_task* task = (df_notice_task*)block;

	if (!df_cancelled(&state.notice_cancel, task->cancel_gen))
	{
		const df_search_notice_facts facts = df_find_search_notice_facts(task->index, &task->search,
		                                                                 task->listed_nothing, task->reading,
		                                                                 df_text_of(dd_view_of(task->language,
		                                                                                       sizeof task->language)),
		                                                                 &state.notice_cancel, task->cancel_gen);

		if (!df_cancelled(&state.notice_cancel, task->cancel_gen))
		{
			df_notice_result* res = (df_notice_result*)dd_alloc(df_alloc(), sizeof *res);
			if (res != NULL)
			{
				res->request_id = task->request_id;
				res->view_generation = task->view_generation;
				res->facts = facts;
				/* Refused, the facts are released: the search shows no notice for them. */
				(void)df_ui_post_owned(notice_ui_complete, res, notice_result_release);
			}
		}
	}

	notice_task_release(task);
}

static void ask_search_notice(struct df_index_state* index, const df_search* search, bool listed_nothing, bool reading)
{
	const uint32_t cancel_gen = df_cancel_begin(&state.notice_cancel);
	if (index == NULL || !df_search_notice_needs_facts(search, listed_nothing))
	{
		return;
	}

	df_notice_task* task = (df_notice_task*)dd_alloc(df_alloc(), sizeof *task);
	if (task == NULL)
	{
		return;
	}
	memset(task, 0, sizeof *task);
	task->index = index;
	task->request_id = state.notice_request;
	task->view_generation = state.block.view.generation;
	task->search = *search;
	task->listed_nothing = listed_nothing;
	task->reading = reading;
	df_text_copy(dd_slice_of(task->language, sizeof task->language),
	             df_text_of(dd_view_of(df_setting()->language, sizeof df_setting()->language)));
	task->cancel_gen = cancel_gen;

	/* Refused, the task is released: no notice is computed for the search. */
	(void)df_async_post_owned(DF_QUEUE_QUERY, notice_worker, task, notice_task_release);
}

/* ---- Binding listing to UI_TILES ----------------------------------------------------------------------------- */

void df_view_items_unbind_listing(const df_view_state* s)
{
	/* Keyed on the state bound, not state.model: a model can change without a rebind, and the old one's listing must
	   still be let go before it is cleared or freed. */
	if (s != NULL && state.bound_model == s)
	{
		ui_unbind(&state.block.view, ID_ITEMS_TILES);
		state.bound_model = NULL;
		state.staged_item = 0;
		state.minimap_pending_item = 0;
		state.minimap_picture_ready = false;
	}
}

typedef enum gallery_action
{
	GALLERY_REFINE,
	GALLERY_NEW_FOLDER,
	GALLERY_RECURSIVE,
	GALLERY_DETAILS
} gallery_action;

static uint64_t gallery_group_key(df_group_by order, const df_group_key* k)
{
	uint64_t h = df_hash_combine((uint64_t)order, k->type);
	h = df_hash_combine(h, (uint32_t)k->order1);
	h = df_hash_combine(h, (uint32_t)k->order2);
	h = df_hash_combine(h, (uint32_t)k->order3);
	h = df_hash_combine(h, df_hash_string_nocase(k->text1));
	h = df_hash_combine(h, df_hash_string_nocase(k->text2));
	return df_hash_combine(h, df_hash_string_nocase(k->text3));
}

static void gallery_set_action(ui_section* sec, uint64_t group, gallery_action action, dd_string name, uint32_t icon,
                               uint32_t flags)
{
	const uint64_t key = df_hash_combine(group, (uint64_t)action + 1u);
	sec->actions[action] = (ui_section_action){.key = key != 0 ? key : UINT64_MAX,
	                                           .name = name,
	                                           .icon = icon,
	                                           .flags = flags};
}

static dd_string gallery_heading_title(df_view_state* s, const df_item_group* g, df_group_by order)
{
	const df_group_key* k = &g->key;
	if (k->type != DF_GROUP_KEY_GROUPED_VALUE)
	{
		return g->title.len != 0 ? g->title : df_tt(DF_T_GROUP_TITLE_ITEMS);
	}
	uint8_t buf[DF_LINE_CAP];
	ld_string_buf title = ld_string_buf_make(dd_slice_of(buf, sizeof buf));
	if (df_is_date_group_order(order))
	{
		if (k->order1 == 0 || k->order1 == 1)
		{
			return df_tt(k->order1 == 0 ? DF_T_GROUP_TITLE_TODAY : DF_T_GROUP_TITLE_YESTERDAY);
		}
		ld_string_buf_add(&title, txt_month_short_name(df_words(), 100 - k->order2, true));
		ld_string_buf_add(&title, df_cs(" "));
		ld_string_buf_add_u64(&title, (uint32_t)(3000 - k->order1));
	}
	else if (order == DF_GROUP_BY_LOCATION || order == DF_GROUP_BY_CAMERA || order == DF_GROUP_BY_ALBUM_SHOW ||
	         order == DF_GROUP_BY_RESOLUTION)
	{
		const dd_string parts[] = {k->text1, k->text2, k->text3};
		for (size_t i = 0; i < sizeof parts / sizeof parts[0]; ++i)
		{
			if (parts[i].len != 0)
			{
				if (ld_string_buf_text(&title).len != 0)
				{
					ld_string_buf_add(&title, df_cs(order == DF_GROUP_BY_RESOLUTION ? ":" : " / "));
				}
				ld_string_buf_add(&title, parts[i]);
			}
		}
		if (order == DF_GROUP_BY_ALBUM_SHOW && k->order3 > 0)
		{
			ld_string_buf_add(&title, df_cs(" / "));
			ld_string_buf_add(&title, df_tt(DF_T_PROP_NAME_SEASON));
			ld_string_buf_add(&title, df_cs(" "));
			ld_string_buf_add_u64(&title, (uint32_t)k->order3);
		}
	}
	else if (order == DF_GROUP_BY_RATING_LABEL)
	{
		const df_item* item = df_listing_at_order(&s->listing, g->first);
		if (item != NULL && item->rating != 0)
		{
			if (item->rating < 0)
			{
				ld_string_buf_add(&title, df_tt(DF_T_COMMAND_RATE_REJECTED));
			}
			else
			{
				for (int32_t i = 0; i < item->rating && i < 5; ++i)
				{
					ld_string_buf_add(&title, dd_string_cstr("\xE2\x98\x85"));
				}
			}
		}
		if (k->text1.len != 0)
		{
			if (ld_string_buf_text(&title).len != 0)
			{
				ld_string_buf_add(&title, df_cs(" / "));
			}
			ld_string_buf_add(&title, k->text1);
		}
	}
	else if (order == DF_GROUP_BY_SHUFFLE)
	{
		return df_tt(DF_T_GROUP_TITLE_SHUFFLE);
	}
	else if (order == DF_GROUP_BY_SIZE && g->scroll_text.len != 0)
	{
		return g->scroll_text;
	}
	const dd_string result = ld_string_buf_text(&title);
	return result.len != 0 ? df_intern(result) : (g->title.len != 0 ? g->title : df_tt(DF_T_GROUP_TITLE_ITEMS));
}

static bool gallery_can_refine(df_group_by order, const df_group_key* k)
{
	if (k->type == DF_GROUP_KEY_GROUPED_NO_VALUE)
	{
		return order == DF_GROUP_BY_EXTENSION || order == DF_GROUP_BY_LOCATION || order == DF_GROUP_BY_RATING_LABEL ||
		       order == DF_GROUP_BY_CAMERA;
	}
	if (k->type != DF_GROUP_KEY_GROUPED_VALUE)
	{
		return false;
	}
	return df_is_date_group_order(order) || order == DF_GROUP_BY_EXTENSION || order == DF_GROUP_BY_LOCATION ||
	       order == DF_GROUP_BY_RATING_LABEL || order == DF_GROUP_BY_CAMERA || order == DF_GROUP_BY_ALBUM_SHOW ||
	       order == DF_GROUP_BY_YEAR || (order == DF_GROUP_BY_FOLDER && k->text1.len != 0);
}

static dd_status gallery_refine(df_view_state* s, const df_item_group* g, df_search* out)
{
	const df_group_by order = df_view_state_effective_group_order(s);
	const df_group_key* k = &g->key;
	*out = s->search;
	if (k->type == DF_GROUP_KEY_GROUPED_NO_VALUE)
	{
		if (order == DF_GROUP_BY_EXTENSION)
		{
			return df_search_add_without_extension(out);
		}
		if (order == DF_GROUP_BY_LOCATION)
		{
			return df_search_add_without_type(out, DF_PROP_LOCATION_COUNTRY);
		}
		if (order == DF_GROUP_BY_RATING_LABEL)
		{
			return df_search_add_without_type(out, DF_PROP_RATING);
		}
		return order == DF_GROUP_BY_CAMERA ? df_search_add_without_type(out, DF_PROP_CAMERA_MODEL) : DD_UNSUPPORTED;
	}
	if (df_is_date_group_order(order))
	{
		const df_date_parts_prop target = order == DF_GROUP_BY_DATE_CREATED    ? DF_DATE_PARTS_CREATED
		                                  : order == DF_GROUP_BY_DATE_MODIFIED ? DF_DATE_PARTS_MODIFIED
		                                                                       : DF_DATE_PARTS_ORIGINAL;
		if (k->order1 <= 1)
		{
			const uint32_t today = df_local_today_days();
			const txt_day day = txt_date_to_day(txt_date_from_days(today - (uint32_t)k->order1));
			return df_search_add_day(out, day.day, day.month, day.year, target);
		}
		return df_search_add_day(out, 0, 100 - k->order2, 3000 - k->order1, target);
	}
	dd_status st = DD_OK;
	switch (order)
	{
	case DF_GROUP_BY_EXTENSION: return df_search_add_extension(out, k->text1);
	case DF_GROUP_BY_FOLDER: df_search_init(out); return df_search_add_selector_text(out, k->text1);
	case DF_GROUP_BY_LOCATION:
		if (k->text3.len != 0)
		{
			st = df_search_add_location_name(out, k->text3, DF_LOCATION_LEVEL_PLACE);
		}
		if (st == DD_OK && k->text2.len != 0)
		{
			st = df_search_add_location_name(out, k->text2, DF_LOCATION_LEVEL_STATE);
		}
		if (st == DD_OK && k->text1.len != 0)
		{
			st = df_search_add_location_name(out, k->text1, DF_LOCATION_LEVEL_COUNTRY);
		}
		return st;
	case DF_GROUP_BY_RATING_LABEL:
		if (k->order1 != 0)
		{
			const df_item* item = df_listing_at_order(&s->listing, g->first);
			if (item == NULL)
			{
				return DD_NOT_FOUND;
			}
			st = df_search_add_prop_int(out, DF_PROP_RATING, item->rating);
		}
		return st == DD_OK && k->text1.len != 0 ? df_search_add_prop_text(out, DF_PROP_LABEL, k->text1) : st;
	case DF_GROUP_BY_CAMERA:
		st = df_search_add_prop_text(out, DF_PROP_CAMERA_MANUFACTURER, k->text1);
		return st == DD_OK && k->text2.len != 0 ? df_search_add_prop_text(out, DF_PROP_CAMERA_MODEL, k->text2) : st;
	case DF_GROUP_BY_ALBUM_SHOW:
		if (k->text1.len != 0)
		{
			st = df_search_add_prop_text(out, k->text1_prop_type, k->text1);
		}
		if (st == DD_OK && k->order3 != 0)
		{
			st = df_search_add_prop_int(out, DF_PROP_SEASON, k->order3);
		}
		return st == DD_OK && k->text2.len != 0 ? df_search_add_prop_text(out, DF_PROP_ALBUM, k->text2) : st;
	case DF_GROUP_BY_YEAR: return df_search_add_prop_int(out, DF_PROP_YEAR, k->order1 < 0 ? -k->order1 : k->order1);
	case DF_GROUP_BY_FILE_TYPE:
	case DF_GROUP_BY_SHUFFLE:
	case DF_GROUP_BY_SIZE:
	case DF_GROUP_BY_DATE_CREATED:
	case DF_GROUP_BY_DATE_MODIFIED:
	case DF_GROUP_BY_DATE_ORIGINAL:
	case DF_GROUP_BY_RESOLUTION:
	case DF_GROUP_BY_PRESENCE:
	case DF_GROUP_BY_ASPECT_RATIO:
	case DF_GROUP_BY_RELATED:
	case DF_GROUP_BY_ARTIST:
	case DF_GROUP_BY_GENRE: break;
	}
	return DD_UNSUPPORTED;
}

static const ui_section_action* gallery_find_action(uint64_t key, size_t* group, gallery_action* action)
{
	for (size_t i = 0; key != 0 && i < state.sections.count; ++i)
	{
		const ui_section* sec = (const ui_section*)df_array_at(&state.sections, i);
		for (uint32_t j = 0; j < UI_SECTION_ACTIONS; ++j)
		{
			if (sec->actions[j].key == key)
			{
				*group = i;
				*action = (gallery_action)j;
				return &sec->actions[j];
			}
		}
	}
	return NULL;
}

static bool gallery_press(df_view_state* s, uint64_t key)
{
	size_t group_index;
	gallery_action action;
	if (gallery_find_action(key, &group_index, &action) == NULL || group_index >= s->listing.groups.count)
	{
		return false;
	}
	df_item_group* g = (df_item_group*)df_array_at(&s->listing.groups, group_index);
	switch (action)
	{
	case GALLERY_REFINE:
	{
		df_search search;
		const dd_status st = gallery_refine(s, g, &search);
		if (st == DD_OK)
		{
			df_view_state_open(s, &search, (dd_view_string){0});
		}
		else
		{
			df_log(df_cs("gallery search"), dd_status_name(st));
		}
		break;
	}
	case GALLERY_NEW_FOLDER:
	case GALLERY_RECURSIVE:
	{
		const df_command cmd = action == GALLERY_NEW_FOLDER ? DF_CMD_TOOL_NEW_FOLDER : DF_CMD_BROWSE_RECURSIVE;
		if (df_command_enabled(cmd))
		{
			df_frame_invoke(cmd);
		}
		break;
	}
	case GALLERY_DETAILS:
	{
		const df_item_group_display display = g->display == DF_ITEM_GROUP_DISPLAY_DETAIL ? DF_ITEM_GROUP_DISPLAY_ICONS
		                                                                                 : DF_ITEM_GROUP_DISPLAY_DETAIL;
		const dd_status st = df_view_state_set_group_display(s, g, display);
		if (st == DD_OK)
		{
			df_frame_invalidate_view(DF_VIEW_INVALID_GROUP_LAYOUT_COMPLETE | DF_VIEW_INVALID_COMMAND_STATE);
		}
		else
		{
			df_log(df_cs("gallery display"), dd_status_name(st));
		}
		break;
	}
	}
	return true;
}

static ui_def* items_def_of(uint32_t id);

static void sync_gallery_rename(const df_view_state* s)
{
	/* With several selected, let F2 reach the app's pattern-rename command instead of editing the focused row. */
	if (s->selected.items.count > 1)
	{
		state.block.tiles.control.flags |= UI_READ_ONLY;
	}
	else
	{
		state.block.tiles.control.flags &= ~(uint32_t)UI_READ_ONLY;
	}
}

static uint16_t gallery_detail_width(const df_detail_group_choice* choice, df_detail_column column)
{
	return choice != NULL ? (uint16_t)df_clamp_f64(round(choice->widths[column]), 0, UINT16_MAX) : 0;
}

static void set_gallery_detail_band(df_gallery_detail_band* band, uint64_t group, const df_detail_group_choice* choice)
{
	band->spec = (ui_tiles_details){.columns = band->columns,
	                                .count = DF_GALLERY_DETAIL_COLUMNS,
	                                .flags = UI_TILES_DETAILS_PINNED};
	for (size_t i = 0; i < DF_GALLERY_DETAIL_COLUMNS; ++i)
	{
		const df_detail_column column = gallery_detail_columns[i].model;
		ui_tiles_detail_column* desc = &band->columns[i];
		*desc = gallery_detail_columns[i].ui;
		const uint64_t key = df_hash_combine(group, UINT64_C(0x44455441494c0000) + desc->field);
		desc->key = key != 0 ? key : UINT64_MAX;
		if ((desc->flags & UI_TILES_DETAIL_RESIZE) != 0)
		{
			desc->width = gallery_detail_width(choice, column);
		}
		if (choice != NULL && choice->sort_column == (int32_t)column)
		{
			band->spec.sort_field = desc->field;
			band->spec.descending = !choice->ascending;
		}
	}
}

/* Purpose: the tiles' zoom for the thumbnail size chosen. The 100-DIP tile template makes zoom the nominal row height,
   including the gallery's padding. */
static float gallery_zoom(void)
{
	return (float)df_settings_item_scale_dimension(df_setting()) + (float)DF_GALLERY_ROW_PADDING;
}

/* Purpose: puts the thumbnail size chosen on the tiles without binding the listing again, so the size slider and the
   size command show at once. */
void df_view_items_sync_item_size(void)
{
	const float zoom = gallery_zoom();
	if (state.block.tiles.zoom != zoom)
	{
		state.block.tiles.zoom = zoom;
		ui_update(&state.block.view, ID_ITEMS_TILES);
	}
}

/* Purpose: keeps the size a wheel or a pinch over the tiles gave them, which the slider then shows. */
static void keep_gallery_zoom(double zoom)
{
	const int32_t* const snaps = df_item_scale_snaps();
	const double least = (double)snaps[0];
	const double most = (double)snaps[DF_ITEM_SCALE_COUNT - 1];
	const double position = (zoom - DF_GALLERY_ROW_PADDING - least) * DF_ITEM_SCALE_POSITION_MAX / (most - least);
	df_settings_set_item_scale_position(df_setting(), (int32_t)lround(position));
	df_frame_invalidate_view(DF_VIEW_INVALID_VIEW_LAYOUT);
}

/* Purpose: whether the listing says how it is sorted above it. Only a look puts its results in order of how alike they
   are; another related search shows its groups. */
static bool sort_row_shown(const df_view_state* s)
{
	return s->listing.order.count != 0 &&
	       (df_view_state_effective_group_order(s) != DF_GROUP_BY_RELATED || df_search_is_look(&s->search));
}

/* Purpose: whether the heading above the listing stands for its one group's own. Detail rows keep theirs, whose column
   headings lie under it, as does a closed group. */
static bool one_heading(const df_view_state* s)
{
	const df_item_group* g = s->listing.groups.count == 1 ? df_array_at(&s->listing.groups, 0) : NULL;
	return g != NULL && !g->collapsed && g->display != DF_ITEM_GROUP_DISPLAY_DETAIL && sort_row_shown(s);
}

static void bind_gallery_listing(df_view_state* s)
{
	state.block.tiles.zoom = gallery_zoom();
	state.block.tiles.minimap = UI_TILES_MINIMAP_ADAPTIVE;
	state.block.video_timeline.wants = UI_CANVAS_POINTER | UI_CANVAS_HOVER;

	ui_binding b = {.fields = items_fields,
	                .field_count = sizeof items_fields / sizeof items_fields[0],
	                .records = s->listing.items.p,
	                .count = (uint32_t)s->listing.items.count,
	                .stride = sizeof(df_item),
	                .order = (const uint32_t*)s->listing.order.p,
	                .order_count = (uint32_t)s->listing.order.count,
	                .sections = (const ui_section*)state.sections.p,
	                .section_count = one_heading(s) ? 0u : (uint32_t)state.sections.count,
	                .templates = gallery_templates,
	                .template_count = sizeof gallery_templates / sizeof gallery_templates[0],
	                .generation = (uint32_t)s->listing.generation,
	                .tags = {df_array_tag(&s->listing.items), df_array_tag(&s->listing.order),
	                         df_array_tag(&state.sections)}};
	state.block.tiles.items.focus = s->focus_key;
	state.block.tiles.items.anchor = s->selection_anchor_key;
	/* A look's pictures say more than their names: paint_look_words. */
	ui_def* const tiles = items_def_of(ID_ITEMS_TILES);
	tiles->flags &= ~(uint32_t)UI_TILE_CAPTIONS;
	tiles->flags |= df_search_is_look(&s->search) ? 0u : UI_TILE_CAPTIONS;
	sync_gallery_rename(s);
	state.block.tiles.gallery_selection = true;
	state.block.tiles.selection_pin_icon = DF_ICON_PINNED;
	state.block.tiles.stop_at_ends = df_setting()->stop_at_ends;
	state.block.tiles.selection_pin = s->pin_item_key;
	const dd_status st = ui_bind(&state.block.view, ID_ITEMS_TILES, b);
	state.bound_model = st == DD_OK ? s : NULL;
	if (st != DD_OK)
	{
		df_log(df_cs("gallery binding"), dd_status_name(st));
	}
}

static void rebuild_sections_and_bind(df_view_state* s)
{
	df_view_items_unbind_listing(s);
	if (state.sections.stride == 0)
	{
		df_array_init(&state.sections, sizeof(ui_section));
		state.sections.alloc = df_alloc_process();
		df_array_init(&state.detail_bands, sizeof(df_gallery_detail_band));
		state.detail_bands.alloc = df_alloc_process();
	}
	df_array_clear(&state.sections);
	df_array_clear(&state.detail_bands);

	const size_t group_count = s->listing.groups.count;
	size_t detail_count = 0;
	for (size_t i = 0; i < group_count; ++i)
	{
		const df_item_group* g = df_array_at(&s->listing.groups, i);
		detail_count += g->display == DF_ITEM_GROUP_DISPLAY_DETAIL;
	}
	/* A later push must not move a band after a section has taken its address. */
	const dd_status reserve = df_array_reserve(&state.detail_bands, detail_count);
	if (reserve != DD_OK)
	{
		df_log(df_cs("gallery detail bands"), dd_status_name(reserve));
		return;
	}
	const df_group_by order = df_view_state_effective_group_order(s);
	for (size_t i = 0; i < group_count; ++i)
	{
		const df_item_group* g = (const df_item_group*)df_array_at(&s->listing.groups, i);
		ui_section* sec = (ui_section*)df_array_push(&state.sections);
		if (sec == NULL)
		{
			df_log(df_cs("gallery sections"), dd_status_name(DD_NO_MEMORY));
			return;
		}
		memset(sec, 0, sizeof *sec);
		sec->first = g->first;
		sec->count = g->count;
		sec->title = gallery_heading_title(s, g, order);
		sec->icon = g->icon;
		sec->flags = UI_SECTION_STATIC_HEADING | (g->collapsed ? UI_SECTION_COLLAPSED : 0u);
		const uint64_t group = gallery_group_key(order, &g->key);
		sec->key = group != 0 ? group : UINT64_MAX;
		const bool detail = g->display == DF_ITEM_GROUP_DISPLAY_DETAIL;
		sec->detail_template = detail ? DF_GALLERY_DETAILS : 0;
		if (detail)
		{
			df_gallery_detail_band* band = df_array_push(&state.detail_bands);
			if (band == NULL)
			{
				df_log(df_cs("gallery detail band"), dd_status_name(DD_NO_MEMORY));
				return;
			}
			set_gallery_detail_band(band, sec->key, df_view_state_detail_choice(s, &g->key));
			sec->details = &band->spec;
		}
		if (gallery_can_refine(order, &g->key))
		{
			gallery_set_action(sec, group, GALLERY_REFINE, sec->title, 0, 0);
		}
		if (g->key.type == DF_GROUP_KEY_FOLDER)
		{
			gallery_set_action(sec, group, GALLERY_NEW_FOLDER, df_command_text(DF_CMD_TOOL_NEW_FOLDER),
			                   DF_ICON_NEW_FOLDER, 0);
			gallery_set_action(sec, group, GALLERY_RECURSIVE, df_command_text(DF_CMD_BROWSE_RECURSIVE),
			                   DF_ICON_RECURSIVE,
			                   UI_SECTION_ACTION_CHECKABLE |
			                       (df_search_has_recursive_selector(&s->search) ? UI_SECTION_ACTION_CHECKED : 0));
		}
		gallery_set_action(sec, group, GALLERY_DETAILS, df_tt(DF_T_COMMAND_TOGGLE_DETAILS),
		                   detail ? DF_ICON_PHOTO : DF_ICON_DETAILS,
		                   UI_SECTION_ACTION_CHECKABLE | (detail ? UI_SECTION_ACTION_CHECKED : 0));
	}

	const bool show_rotated = df_setting()->show_rotated;
	for (size_t i = 0; i < s->listing.items.count; ++i)
	{
		df_item* item = (df_item*)df_array_at(&s->listing.items, i);
		if ((item->flags & DF_ITEM_LAYOUT_ASPECT_KNOWN) != 0 && item->width > 0 && item->height > 0)
		{
			const bool swaps = show_rotated && dd_orientation_swaps_axes((dd_orientation)item->orientation);
			item->layout_width = swaps ? item->height : item->width;
			item->layout_height = swaps ? item->width : item->height;
		}
		else
		{
			item->layout_width = 0;
			item->layout_height = 0;
		}
	}
	bind_gallery_listing(s);
}

static bool gallery_detail_event(df_view_state* s, const ui_event* e)
{
	if (s == NULL || s != state.bound_model || e->item == 0)
	{
		return false;
	}
	const bool sort = e->type == UI_EV_SORT;
	const uint32_t field = sort ? e->in.sort.field : e->in.column_resize.field;
	const uint16_t flag = sort ? UI_TILES_DETAIL_SORT : UI_TILES_DETAIL_RESIZE;
	size_t band_index = 0;
	for (size_t i = 0; i < state.sections.count && i < s->listing.groups.count; ++i)
	{
		const ui_section* sec = df_array_at(&state.sections, i);
		if (sec->details == NULL)
		{
			continue;
		}
		df_gallery_detail_band* band = df_array_at(&state.detail_bands, band_index++);
		if (sec->key != e->item)
		{
			continue;
		}
		const df_item_group* group = df_array_at(&s->listing.groups, i);
		for (size_t c = 0; c < DF_GALLERY_DETAIL_COLUMNS; ++c)
		{
			const ui_tiles_detail_column* desc = &gallery_detail_columns[c].ui;
			if (field != desc->field - 1u || (desc->flags & flag) == 0)
			{
				continue;
			}
			const df_detail_column column = gallery_detail_columns[c].model;
			if (sort)
			{
				df_view_state_sort_detail_group(s, &group->key, column,
				                                (desc->flags & UI_TILES_DETAIL_FIRST_DESCENDING) == 0);
			}
			else
			{
				df_view_state_size_detail_column(s, &group->key, column, e->in.column_resize.width);
				const uint16_t width = gallery_detail_width(df_view_state_detail_choice(s, &group->key), column);
				if (width != band->columns[c].width)
				{
					/* The control borrows the descriptors and caches their fitted widths. */
					df_view_items_unbind_listing(s);
					band->columns[c].width = width;
					bind_gallery_listing(s);
				}
			}
			return true;
		}
		return false;
	}
	return false;
}

static const df_thumb_cache_entry* gallery_thumbnail(draw_textures* textures, uint64_t key, df_tile_surface tile)
{
	const bool rotated = df_setting()->show_rotated;
	const df_thumb_cache_entry* cached = thumb_cache_lookup(textures, key, tile.version, rotated);
	if (cached == NULL && thumb_cache_insert(textures, key, tile.version, tile.surface, rotated))
	{
		cached = thumb_cache_lookup(textures, key, tile.version, rotated);
	}
	return cached;
}

static void gallery_reply_minimap_picture(ui_reply* reply, const ui_view* view, const df_thumb_cache_entry* entry)
{
	if (entry != NULL)
	{
		const double limit = floor(80.0 * (view->scale > 0.0f ? (double)view->scale : 1.0));
		const double factor = fmin(1.0, limit / fmax(entry->size.width, entry->size.height));
		const ld_size size = {(int32_t)fmax(1.0, round(entry->size.width * factor)),
		                      (int32_t)fmax(1.0, round(entry->size.height * factor))};
		ui_reply_picture(reply, entry->tex, size);
	}
}

static uint32_t gallery_minimap_tooltip(df_view_state* s, const ui_view* view, uint64_t section, ui_reply* reply)
{
	if (s == NULL || s != state.bound_model || section == 0)
	{
		return UI_DEFAULT;
	}
	for (size_t i = 0; i < state.sections.count; ++i)
	{
		const ui_section* sec = df_array_at(&state.sections, i);
		if (sec->key != section)
		{
			continue;
		}
		(void)ui_reply_text(reply, sec->title);
		df_item* candidate = NULL;
		for (uint32_t n = 0; n < sec->count; ++n)
		{
			df_item* item = df_listing_at_order(&s->listing, (size_t)sec->first + n);
			const df_tile_surface tile = df_item_tile_surface(item);
			if (tile.surface != NULL)
			{
				gallery_reply_minimap_picture(reply, view, gallery_thumbnail(s->textures, item->key, tile));
				return UI_ANSWERED;
			}
			if (candidate == NULL && (tile.staging || tile.needs_stage))
			{
				candidate = item;
			}
		}
		if (candidate != NULL)
		{
			state.minimap_pending_item = candidate->key;
			const df_tile_surface tile = df_item_request_tile_surface(candidate);
			if (tile.surface != NULL)
			{
				state.minimap_pending_item = 0;
				gallery_reply_minimap_picture(reply, view, gallery_thumbnail(s->textures, candidate->key, tile));
			}
		}
		return UI_ANSWERED;
	}
	return UI_DEFAULT;
}

/* ---- Reading line, notice, places row, and footer ------------------------------------------------------------ */

static void paint_collection_notice(const ui_paint_event* p)
{
	/* Tint the current ground rather than replacing it, leaving the label in the theme's normal text colour. */
	draw_list_fill_rounded_rect(p->rec, p->pixels, (int32_t)lroundf(6.0f * p->scale),
	                            draw_color_rgba8(45, 120, 199, 56));
}

static bool update_reading_line(df_index_state* index)
{
	if (!state.reading_line_active)
	{
		return false;
	}
	const df_index_progress prog = df_index_state_indexing_progress(index);
	const int64_t done = prog.index_item_count > prog.index_item_remaining
	                         ? (int64_t)(prog.index_item_count - prog.index_item_remaining)
	                         : 0;
	char next[DF_LINE_CAP];
	df_format_plural(DF_P_READING_COLLECTION_FMT, done, 0, dd_slice_of(next, sizeof next));
	if (strcmp(next, state.block.reading_line_buf) == 0)
	{
		return false;
	}
	df_text_copy(dd_slice_of(state.block.reading_line_buf, sizeof state.block.reading_line_buf), df_cs(next));
	ui_update(&state.block.view, ID_READING_LINE);
	return true;
}

static void update_places_and_related_rows(df_view_state* s)
{
	/* Related header row */
	update_looks_strip(s);
	bool show_related = false;
	if (df_search_has_related(&s->search) && !df_search_is_look(&s->search))
	{
		const dd_string name = sys_path_file_name(s->search.related.path);
		if (name.len > 0)
		{
			const df_fmt_arg args[2] = {df_arg_text(df_tt(DF_T_COMMAND_RELATED)), df_arg_text(name)};
			df_format(df_cs("{} | {}"), (df_fmt_args){args, 2},
			          dd_slice_of(state.block.related_text_buf, sizeof state.block.related_text_buf));
			state.block.related_presence_buf[0] = '\0';

			for (size_t i = 0; i < s->search_items.items.count; ++i)
			{
				const df_item* item = df_item_set_at(&s->search_items, i);
				char pbuf[DF_PATH_CAP];
				const dd_string p = df_item_path(item, dd_slice_of(pbuf, sizeof pbuf));
				if (df_text_ieq(p, s->search.related.path))
				{
					if (item->presence != DF_ITEM_PRESENCE_UNKNOWN)
					{
						df_text_copy(dd_slice_of(state.block.related_presence_buf,
						                         sizeof state.block.related_presence_buf),
						             df_item_presence_text((df_item_presence)item->presence, false));
					}
					break;
				}
			}
			show_related = true;
		}
	}
	ui_show(&state.block.view, ID_RELATED_ROW, show_related);

	/* Places breakdown row */
	const bool has_loc = df_search_has_term_type(&s->search, DF_SEARCH_TERM_LOCATION) ||
	                     df_search_has_term_type(&s->search, DF_SEARCH_TERM_AREA);
	const df_visit_timeline* visits = s->visits;
	const bool want_places = has_loc && s->group_order != DF_GROUP_BY_LOCATION && visits != NULL &&
	                         visits->places.count > 1;
	if (!want_places)
	{
		ui_show(&state.block.view, ID_PLACES_ROW, false);
		return;
	}

	uint32_t total = 0;
	const size_t n = df_min_size(visits->places.count, DF_MAX_PLACES_CHIPS);
	for (size_t i = 0; i < n; ++i)
	{
		const df_visit_place_tally* place = (const df_visit_place_tally*)df_array_at(&visits->places, i);
		total += place->count;
		const df_fmt_arg args[2] = {df_arg_text(df_cs(place->name)), df_arg_count((int64_t)place->count)};
		df_format(df_cs("{}|{}"), (df_fmt_args){args, 2},
		          dd_slice_of(state.block.places_chip_items[i].text, sizeof state.block.places_chip_items[i].text));
		state.block.places_chip_items[i].search = df_visit_place_search(&s->search, place);
	}
	state.block.places_chips.count = (uint32_t)n;

	const df_fmt_arg hargs[2] = {df_arg_text(df_tt(DF_T_PLACES_TITLE)), df_arg_count((int64_t)total)};
	df_format(df_cs("{}|{}"), (df_fmt_args){hargs, 2},
	          dd_slice_of(state.block.places_header_buf, sizeof state.block.places_header_buf));

	const bool collapsed = n > 6 && !state.breakdown_expanded;
	ui_show(&state.block.view, ID_PLACES_CHIPS, !collapsed);
	ui_show(&state.block.view, ID_PLACES_HEADER, collapsed);
	ui_show(&state.block.view, ID_PLACES_ROW, true);
}

static void add_footer_action_cmd(df_command cmd, dd_string label)
{
	if (state.block.footer_actions.count >= DF_MAX_FOOTER_ACTIONS)
	{
		return;
	}
	df_footer_action_item* item = &state.block.footer_action_items[state.block.footer_actions.count++];
	memset(item, 0, sizeof *item);
	df_text_copy(dd_slice_of(item->text, sizeof item->text), label);
	item->command = (uint32_t)cmd;
}

static void add_footer_action_search(dd_string label, const df_search* search)
{
	if (state.block.footer_actions.count >= DF_MAX_FOOTER_ACTIONS)
	{
		return;
	}
	df_footer_action_item* item = &state.block.footer_action_items[state.block.footer_actions.count++];
	memset(item, 0, sizeof *item);
	df_text_copy(dd_slice_of(item->text, sizeof item->text), label);
	item->has_search = true;
	item->search = *search;
}

static void add_empty_place_footer(const df_search* search)
{
	const df_search_term* place_term = df_search_single_place_term(search);
	if (place_term != NULL)
	{
		df_search action;
		const double km = place_term->float_val;
		if (km > 0.0)
		{
			char dist_buf[64];
			const dd_string dist = df_format_distance_km(km, dd_slice_of(dist_buf, sizeof dist_buf));
			const df_fmt_arg args[2] = {df_arg_text(dist), df_arg_text(place_term->text)};
			df_format(df_tt(DF_T_NOTHING_WITHIN_FMT), (df_fmt_args){args, 2},
			          dd_slice_of(state.block.footer_status_buf, sizeof state.block.footer_status_buf));

			const double wider = df_location_distance_at_detent(df_location_nearest_distance_detent(km) + 1);
			if (wider > km)
			{
				char wbuf[64];
				char abuf[128];
				const dd_string wdist = df_format_distance_km(wider, dd_slice_of(wbuf, sizeof wbuf));
				const df_fmt_arg wargs[1] = {df_arg_text(wdist)};
				df_format(df_tt(DF_T_WIDEN_TO_FMT), (df_fmt_args){wargs, 1}, dd_slice_of(abuf, sizeof abuf));
				action = *search;
				df_search_set_place_distance(&action, wider);
				add_footer_action_search(df_cs(abuf), &action);
			}
		}
		else
		{
			const df_fmt_arg args[1] = {df_arg_text(place_term->text)};
			df_format(df_tt(DF_T_NOTHING_AT_PLACE_FMT), (df_fmt_args){args, 1},
			          dd_slice_of(state.block.footer_status_buf, sizeof state.block.footer_status_buf));
		}

		action = *search;
		df_search_clear_terms(&action);
		(void)df_search_add_without_flag(&action, DF_SEARCH_TERM_HAS_LOCATION);
		add_footer_action_search(df_tt(DF_T_SHOW_WITHOUT_LOCATION), &action);
	}
}

static bool update_footer_copies(const df_view_state* s)
{
	const df_copies_elsewhere copies = df_count_copies_elsewhere(&s->search_items);
	if (copies.here == 0)
	{
		return false;
	}
	state.footer_copies_search = df_copies_elsewhere_search(s->search.selectors[0].folder);
	df_format_plural(DF_P_COPIES_ELSEWHERE_FMT, (int64_t)copies.here, 0,
	                 dd_slice_of(state.block.footer_copies_text_buf, sizeof state.block.footer_copies_text_buf));
	return true;
}

/* Purpose: where the listing is: its folder, which is its one group's where they are grouped so, then the rest of its
   search, and its one group's name where that says more. */
static void update_place_line(const df_view_state* s)
{
	uint8_t text[DF_PATH_CAP];
	char more[DF_PATH_CAP];
	const dd_slice_u8 out = dd_slice_of(more, sizeof more);
	const dd_string where = df_search_text(&s->search, dd_slice_of(text, sizeof text));
	const ui_section* sec = one_heading(s) && state.sections.count == 1 ? df_array_at(&state.sections, 0) : NULL;
	const df_item_group* g = sec != NULL ? df_array_at(&s->listing.groups, 0) : NULL;
	const bool by_folder = g != NULL && df_view_state_effective_group_order(s) == DF_GROUP_BY_FOLDER &&
	                       g->key.type == DF_GROUP_KEY_GROUPED_VALUE && g->key.text1.len != 0;
	const dd_string folder = by_folder                      ? g->key.text1
	                         : s->search.selector_count == 1 ? s->search.selectors[0].folder
	                                                         : df_string_empty();
	(void)df_text_copy(out, df_string_empty());
	if (folder.len == 0)
	{
		(void)df_text_copy(out, where);
	}
	else if (where.len >= folder.len && df_text_ieq(dd_string_make(where.p, folder.len), folder))
	{
		(void)df_text_copy(out, dd_string_make(where.p + folder.len, where.len - folder.len));
	}
	else if (df_search_has_terms(&s->search))
	{
		uint8_t terms[DF_PATH_CAP];
		(void)df_text_append(out, df_cs(" "));
		(void)df_text_append(out, df_search_format_terms(&s->search, dd_slice_of(terms, sizeof terms)));
	}
	const dd_string group = sec != NULL && !by_folder ? sec->title : df_string_empty();
	if (group.len != 0 && !df_text_ieq(group, where))
	{
		(void)df_text_append(out, df_cs(where.len != 0 ? "  \xC2\xB7  " : ""));
		(void)df_text_append(out, group);
	}
	df_place_line_set(&state.place_line, &state.block.sort_where, folder, df_cs(more), state.block.view.scale);
	ui_update(&state.block.view, ID_SORT_WHERE);
}

/* Purpose: lists all there is in a folder of the path above the listing: without the search and the filter, and with
   what is in the folders below where the listing has those of this one. */
static void open_place(df_view_state* s, dd_string folder)
{
	const df_item_selector* shown = s->search.selector_count == 1 ? &s->search.selectors[0] : NULL;
	const bool recursive = shown != NULL && shown->recursive && df_text_ieq(shown->folder, folder);
	const df_item_selector selector = df_item_selector_make(folder, recursive, df_string_empty());
	df_search search;
	df_search_init(&search);
	const dd_status st = df_search_add_selector(&search, &selector);
	if (st != DD_OK)
	{
		df_log(df_cs("open folder of path"), dd_status_name(st));
		return;
	}
	if (!df_filter_is_empty(&s->filter))
	{
		df_filter_clear(&s->filter);
		df_frame_invalidate_view(DF_VIEW_INVALID_GROUP_LAYOUT | DF_VIEW_INVALID_VIEW_REDRAW |
		                         DF_VIEW_INVALID_COMMAND_STATE | DF_VIEW_INVALID_STATUS);
	}
	if (!df_search_eq(&search, &s->search))
	{
		df_view_state_open(s, &search, (dd_view_string){0});
	}
}

/* The strip's own switch between pictures and a list. */
static void sync_looks_details(const df_view_state* s)
{
	const ui_section* sec = df_search_is_look(&s->search) && state.sections.count == 1
	                            ? df_array_at(&state.sections, 0)
	                            : NULL;
	const ui_section_action* a = sec != NULL && sec->actions[GALLERY_DETAILS].key != 0 ? &sec->actions[GALLERY_DETAILS]
	                                                                                   : NULL;
	if (a != NULL)
	{
		state.block.looks_details.icon = a->icon;
		state.block.looks_details.checked = (a->flags & UI_SECTION_ACTION_CHECKED) != 0 ? 1u : 0u;
	}
	ui_show(&state.block.view, ID_LOOKS_DETAILS, a != NULL);
	ui_update(&state.block.view, ID_LOOKS_DETAILS);
}

static void sync_sort_row_action(uint32_t id, ui_button_state* button, gallery_action action, bool shown)
{
	const ui_section* sec = shown && state.sections.count == 1 ? df_array_at(&state.sections, 0) : NULL;
	const ui_section_action* a = sec != NULL && sec->actions[action].key != 0 ? &sec->actions[action] : NULL;
	if (a != NULL)
	{
		button->icon = a->icon;
		button->checked = (a->flags & UI_SECTION_ACTION_CHECKED) != 0 ? 1u : 0u;
	}
	ui_show(&state.block.view, id, a != NULL);
	ui_update(&state.block.view, id);
}

static void update_sort_row(const df_view_state* s)
{
	df_items_view_block* const b = &state.block;
	const bool shown = sort_row_shown(s);
	const bool one = one_heading(s);
	bool reversible = false;
	const dd_string text = df_view_state_sort_text(s, &reversible);
	df_text_copy(dd_slice_of(b->sort_flip_buf, sizeof b->sort_flip_buf), text);
	df_text_copy(dd_slice_of(b->sort_text_buf, sizeof b->sort_text_buf), text);
	update_place_line(s);
	ui_theme theme;
	df_window_theme(&theme);
	b->sort_flip_text.color = theme.accent_text;
	b->sort_flip_icon.color = theme.accent_text;
	ui_show(&b->view, ID_SORT_ROW, shown && !df_search_is_look(&s->search)); /* the strip says it all */
	sync_looks_details(s);
	ui_show(&b->view, ID_SORT_FLIP, reversible);
	ui_show(&b->view, ID_SORT_FLIP_GROUND, reversible);
	ui_show(&b->view, ID_SORT_FLIP_TEXT, reversible);
	ui_show(&b->view, ID_SORT_FLIP_ICON, reversible);
	ui_show(&b->view, ID_SORT_TEXT, !reversible);
	sync_sort_row_action(ID_SORT_NEW_FOLDER, &b->sort_new_folder, GALLERY_NEW_FOLDER, one);
	sync_sort_row_action(ID_SORT_RECURSIVE, &b->sort_recursive, GALLERY_RECURSIVE, one);
	sync_sort_row_action(ID_SORT_DETAILS, &b->sort_details, GALLERY_DETAILS, one);
	ui_update(&b->view, ID_SORT_ROW);
}

static void update_notices_and_footer(df_view_state* s)
{
	df_index_state* index = s->item_index;
	if (!df_setting()->collection_read && df_index_state_is_fully_loaded(index) &&
	    df_index_state_has_index_roots(index))
	{
		df_setting()->collection_read = true;
	}

	const bool first_read = is_first_read(index);
	const bool reading = first_read || is_reading_collection(index);
	state.reading_line_active = first_read;
	if (first_read)
	{
		update_reading_line(index);
	}
	ui_show(&state.block.view, ID_READING_NOTICE, first_read);

	const bool has_items = s->listing.items.count > 0;
	const size_t total_count = s->search_items.items.count;
	const size_t shown_count = s->display_items.items.count;
	const bool is_searching = sys_atomic_load_u32(&index->searching) > 0;
	const bool has_filtered_out = !is_searching && total_count > shown_count;

	df_search_notice* const notice = &state.notice_scratch;
	bool has_notice = false;
	if (!is_searching)
	{
		const bool listed_nothing = total_count == 0;
		const bool same_q = state.has_notice_asked && state.notice_asked_nothing == listed_nothing &&
		                    state.notice_asked_reading == reading &&
		                    df_search_eq(&state.notice_asked_search, &s->search);
		if (!same_q)
		{
			state.notice_asked_search = s->search;
			state.notice_asked_nothing = listed_nothing;
			state.notice_asked_reading = reading;
			state.has_notice_asked = true;
			state.has_notice_facts = false;
			state.notice_request += 1;
			ask_search_notice(s->item_index, &s->search, listed_nothing, reading);
		}
		has_notice = df_make_search_notice(&s->search, listed_nothing,
		                                   state.has_notice_facts ? &state.notice_facts : NULL, notice);
	}

	if (has_notice && has_items)
	{
		df_text_copy(dd_slice_of(state.block.notice_text_buf, sizeof state.block.notice_text_buf), df_cs(notice->text));
		df_text_copy(dd_slice_of(state.block.notice_action_buf, sizeof state.block.notice_action_buf),
		             df_cs(notice->action));
		df_search_init(&state.notice_action_search);
		if (notice->has_action)
		{
			state.notice_action_search = notice->action_search;
		}
		ui_show(&state.block.view, ID_NOTICE_TEXT, notice->has_text);
		ui_show(&state.block.view, ID_NOTICE_ACTION, notice->has_action);
		ui_show(&state.block.view, ID_NOTICE_ROW, true);
	}
	else
	{
		ui_show(&state.block.view, ID_NOTICE_ROW, false);
	}

	/* Footer */
	state.block.footer_status_buf[0] = '\0';
	state.block.footer_actions.count = 0;
	bool show_copies = false;
	bool show_indexing = false;

	if (is_searching)
	{
		df_text_copy(dd_slice_of(state.block.footer_status_buf, sizeof state.block.footer_status_buf),
		             df_tt(DF_T_SEARCHING_TEXT));
	}
	else if (!has_items && (df_search_has_selector(&s->search) || df_search_has_terms(&s->search)))
	{
		const bool browsing_folder = df_search_is_folder(&s->search);
		const bool still_reading = reading && !df_search_has_selector(&s->search) && !has_filtered_out;
		const bool finding_copies = !still_reading && !has_filtered_out && df_search_is_duplicates(&s->search) &&
		                            df_index_state_has_index_roots(index) && df_index_state_finding_duplicates(index);

		if (still_reading)
		{
			if (!first_read)
			{
				df_text_copy(dd_slice_of(state.block.footer_status_buf, sizeof state.block.footer_status_buf),
				             df_tt(DF_T_INDEXING_MESSAGE));
				show_indexing = true;
			}
		}
		else if (finding_copies)
		{
			df_text_copy(dd_slice_of(state.block.footer_status_buf, sizeof state.block.footer_status_buf),
			             df_tt(DF_T_FINDING_COPIES));
		}
		else
		{
			df_text_copy(dd_slice_of(state.block.footer_status_buf, sizeof state.block.footer_status_buf),
			             df_tt(browsing_folder && !has_filtered_out ? DF_T_EMPTY_FOLDER : DF_T_NOTHING_FOUND1));
		}

		if (!browsing_folder && !has_filtered_out && !still_reading && !finding_copies)
		{
			add_empty_place_footer(&s->search);
		}

		if (has_notice)
		{
			if (notice->has_text)
			{
				df_text_copy(dd_slice_of(state.block.footer_status_buf, sizeof state.block.footer_status_buf),
				             df_cs(notice->text));
				show_indexing = false;
			}
			if (notice->has_action)
			{
				add_footer_action_search(df_cs(notice->action), &notice->action_search);
			}
		}

		if (!browsing_folder && !has_filtered_out && !still_reading && !finding_copies &&
		    !df_search_has_selector(&s->search))
		{
			if (state.block.footer_status_buf[0] == '\0')
			{
				df_text_copy(dd_slice_of(state.block.footer_status_buf, sizeof state.block.footer_status_buf),
				             df_tt(DF_T_NOTHING_FOUND2));
			}
			add_footer_action_cmd(DF_CMD_OPTIONS, df_tt(DF_T_NOTHING_FOUND_ADD_FOLDERS));
		}
	}

	if (has_filtered_out)
	{
		char fbuf[DF_LINE_CAP];
		const df_fmt_arg args[1] = {df_arg_count((int64_t)(total_count - shown_count))};
		df_format(df_tt(DF_T_SOME_ITEMS_FILTERED_FMT), (df_fmt_args){args, 1}, dd_slice_of(fbuf, sizeof fbuf));
		add_footer_action_cmd(DF_CMD_FILTER_ITEMS, df_cs(fbuf));
	}

	update_sort_row(s);

	const df_group_by shown_order = s->group_order;
	if (has_items && (df_is_date_group_order(shown_order) || shown_order == DF_GROUP_BY_YEAR))
	{
		const df_command cmd = df_setting()->sort_dates_descending ? DF_CMD_SORT_DATES_ASCENDING
		                                                           : DF_CMD_SORT_DATES_DESCENDING;
		add_footer_action_cmd(cmd, df_command_text(cmd));
	}

	const bool sorts_by_choice = has_items && shown_order != DF_GROUP_BY_RELATED && shown_order != DF_GROUP_BY_SHUFFLE;
	if (sorts_by_choice && s->sort_order == DF_SORT_BY_NAME)
	{
		const df_command cmd = df_setting()->sort_names_descending ? DF_CMD_SORT_NAMES_ASCENDING
		                                                           : DF_CMD_SORT_NAMES_DESCENDING;
		add_footer_action_cmd(cmd, df_command_text(cmd));
	}
	if (sorts_by_choice && (s->sort_order == DF_SORT_BY_SIZE || shown_order == DF_GROUP_BY_SIZE))
	{
		const df_command cmd = df_setting()->sort_sizes_ascending ? DF_CMD_SORT_SIZES_DESCENDING
		                                                          : DF_CMD_SORT_SIZES_ASCENDING;
		add_footer_action_cmd(cmd, df_command_text(cmd));
	}

	if (has_items && !is_searching && !reading && df_search_is_folder(&s->search) &&
	    df_search_is_showing_folder(&s->search) && !df_search_has_related(&s->search) && s->search_is_in_collection)
	{
		show_copies = update_footer_copies(s);
	}

	const bool show_footer = state.block.footer_status_buf[0] != '\0' || state.block.footer_actions.count > 0 ||
	                         show_copies;
	ui_show(&state.block.view, ID_FOOTER_SEP, has_items && show_footer);
	ui_show(&state.block.view, ID_FOOTER_STATUS, !show_indexing && state.block.footer_status_buf[0] != '\0');
	ui_show(&state.block.view, ID_INDEXING_NOTICE, show_indexing);
	ui_show(&state.block.view, ID_FOOTER_COPIES_ROW, show_copies);
	ui_show(&state.block.view, ID_FOOTER_ACTIONS, state.block.footer_actions.count > 0);
	ui_show(&state.block.view, ID_FOOTER_COL, show_footer);
	ui_update(&state.block.view, ID_FOOTER_COL);
}

/* ---- Media & selection panel synchronization ----------------------------------------------------------------- */

void df_view_sync_viewer(ui_viewer_state* v, const struct df_display_state* d, const df_zoom_view_state* zs, double fit,
                         const df_panorama_session* pano)
{
	v->texture = df_display_primary_texture(d);
	v->size = df_display_primary_size(d);
	v->orientation = (uint32_t)df_display_primary_orientation(d);
	v->other = df_display_secondary_texture(d);
	v->other_size = df_display_secondary_size(d);
	v->other_orientation = (uint32_t)df_display_secondary_orientation(d);
	v->pending = df_display_is_pending(d) ? 1u : 0u;
	v->smooth = 1u;

	v->compare = df_display_is_comparison(d) ? UI_COMPARE_SIDE : UI_COMPARE_NONE;

	const bool fitted = df_zoom_view_state_is_fit(zs) || df_zoom_view_state_is_carried_fit(zs);
	if (fitted && fit > 1.0 && v->compare == UI_COMPARE_NONE)
	{
		/* Scaled up to fit: the viewer's own Fit stops at a pixel to a pixel. */
		v->fit = UI_VIEWER_ZOOM;
		v->zoom = (float)fit;
	}
	else if (fitted)
	{
		v->fit = UI_VIEWER_FIT;
		v->zoom = (float)zs->scale;
	}
	else
	{
		/* Fit width and fill are scales the model works out for the viewer's pixels: each shows as that zoom. */
		v->fit = UI_VIEWER_ZOOM;
		v->zoom = (float)df_zoom_view_state_effective_scale(zs, fit);
	}
	const bool sideways = dd_orientation_swaps_axes((dd_orientation)v->orientation);
	v->centre = (ld_pointf){(float)(zs->center.x * (double)(sideways ? v->size.height : v->size.width)),
	                        (float)(zs->center.y * (double)(sideways ? v->size.width : v->size.height))};

	if (pano != NULL && !pano->flat)
	{
		/* Until the file's own geometry is read, the session's is assumed from its size: the viewer projects through
		   that, as the model does, and takes the geometry read when it comes. */
		const df_panorama_geometry* g = &pano->geometry;
		v->projection = UI_PROJECT_PANORAMA;
		v->yaw = (float)df_panorama_view_yaw(&pano->view) * 180.0f / (float)DF_PANORAMA_PI;
		v->pitch = (float)df_panorama_view_pitch(&pano->view) * 180.0f / (float)DF_PANORAMA_PI;
		v->fov = (float)df_panorama_view_fov_degrees(&pano->view);
		v->pano_full = (ld_size){g->full_width, g->full_height};
		v->pano_crop = (ld_rect){g->cropped_left, g->cropped_top, g->cropped_left + g->cropped_width,
		                         g->cropped_top + g->cropped_height};
	}
	else
	{
		v->projection = UI_PROJECT_FLAT;
	}
}

void df_view_sync_video(ui_video_state* v, const struct df_display_state* d)
{
	enum
	{
		SCALE_UP = 64, /* a 160 pixel video would still cover any screen */
		SCALE_UP_LIMIT = 1 << 20
	};
	v->frame = df_display_primary_texture(d);
	v->overlay = true;
	v->size = df_display_primary_size(d);
	/* The control asks for its size and fits the frame to what it is given: a larger one of the same shape fills it. */
	if (df_setting()->scale_up && v->size.width > 0 && v->size.width < SCALE_UP_LIMIT && v->size.height > 0 &&
	    v->size.height < SCALE_UP_LIMIT)
	{
		v->size.width *= SCALE_UP;
		v->size.height *= SCALE_UP;
	}
	v->pending = df_display_is_pending(d) ? 1u : 0u;
}

bool df_view_zoom_from_viewer(df_zoom_view_state* z, const ui_viewer_state* v)
{
	if (z == NULL || v == NULL || v->size.width <= 0 || v->size.height <= 0)
	{
		return false;
	}
	const bool sideways = dd_orientation_swaps_axes((dd_orientation)v->orientation);
	const df_pointd centre = {(double)v->centre.x / (double)(sideways ? v->size.height : v->size.width),
	                          (double)v->centre.y / (double)(sideways ? v->size.width : v->size.height)};
	if (v->fit == UI_VIEWER_FIT)
	{
		df_zoom_view_state_fit(z);
	}
	else
	{
		df_zoom_view_state_set_explicit(z, v->fit == UI_VIEWER_ACTUAL ? 1.0 : (double)v->zoom, centre);
	}
	return true;
}

const df_panorama_session* df_view_projected_panorama(const df_view_state* s, const struct df_display_state* d)
{
	return s != NULL && d != NULL && df_display_state_is_panorama_projected(d, s) ? &s->common_display_state.panorama
	                                                                              : NULL;
}

void df_view_take_viewer(df_view_state* s, const ui_viewer_state* v)
{
	df_display_state* d = s != NULL ? s->display : NULL;
	if (d == NULL || v == NULL)
	{
		return;
	}
	if (v->projection == UI_PROJECT_PANORAMA)
	{
		/* Turned or zoomed through the sphere: the camera is the session's, so that the next sync keeps it. */
		df_panorama_view* camera = &s->common_display_state.panorama.view;
		df_panorama_view_look_at(camera, (double)v->yaw * DF_PANORAMA_PI / 180.0,
		                         (double)v->pitch * DF_PANORAMA_PI / 180.0);
		if (v->fov > 0.0f)
		{
			df_panorama_view_set_fov(camera, (double)v->fov * DF_PANORAMA_PI / 180.0);
		}
		df_display_state_mark_zoom_activity(d);
		df_frame_invalidate_view(DF_VIEW_INVALID_VIEW_REDRAW | DF_VIEW_INVALID_MEDIA_ELEMENTS);
		return;
	}
	const bool comparison = df_display_state_is_comparison(d);
	df_zoom_view_state* z = comparison ? &d->comparison_zoom.primary : &s->common_display_state.zoom;
	d->temporary_zoom = false;
	if (df_view_zoom_from_viewer(z, v))
	{
		if (comparison)
		{
			d->comparison_zoom.secondary = *z;
		}
		else if (v->fit == UI_VIEWER_ACTUAL && df_display_state_declares_equirectangular(d, s))
		{
			/* docs/zoom.md#panoramas: 100% shows a panorama flat, as the press that kept it showed it. */
			s->common_display_state.panorama.flat = true;
		}
		df_display_state_mark_zoom_activity(d);
	}
	df_frame_invalidate_view(DF_VIEW_INVALID_APP_LAYOUT | DF_VIEW_INVALID_VIEW_LAYOUT | DF_VIEW_INVALID_COMMAND_STATE |
	                         DF_VIEW_INVALID_MEDIA_ELEMENTS);
}

/* ---- Zoom navigator (docs/zoom.md#the-navigator) ------------------------------------------------------------- */

static ld_rectf zoom_nav_union(ld_rectf a, ld_rectf b)
{
	if (a.width <= 0.0f || a.height <= 0.0f)
	{
		return b;
	}
	if (b.width <= 0.0f || b.height <= 0.0f)
	{
		return a;
	}
	const float x0 = fminf(a.x, b.x);
	const float y0 = fminf(a.y, b.y);
	const float x1 = fmaxf(a.x + a.width, b.x + b.width);
	const float y1 = fmaxf(a.y + a.height, b.y + b.height);
	return (ld_rectf){x0, y0, x1 - x0, y1 - y0};
}

/* Pinned, the navigator stays; else it shows while the pointer moved in the last five seconds. */
static float zoom_nav_target(const df_zoom_nav* nav, const df_view_state* s)
{
	if (df_setting()->zoom_navigator == DF_ZOOM_NAVIGATOR_MODE_PINNED)
	{
		return 1.0f;
	}
	if (nav->other_screen)
	{
		return pf_idle_seconds() < 5.0 ? 1.0f : 0.0f;
	}
	return df_view_state_should_show_overlays(s) ? 1.0f : 0.0f;
}

/* The navigator is the viewer's hold while it can be seen, so the picture under it takes none of the pointer there.
   Faded out, the picture has all of it again. */
static void zoom_nav_hold(const df_zoom_nav* nav, ui_viewer_state* v)
{
	v->hold = nav->shown && nav->alpha.val > 0.01f ? zoom_nav_union(nav->layout.label, nav->layout.panel)
	                                               : (ld_rectf){0.0f, 0.0f, 0.0f, 0.0f};
}

void df_zoom_nav_clear(df_zoom_nav* nav, ui_viewer_state* v)
{
	if (nav != NULL)
	{
		*nav = (df_zoom_nav){0};
	}
	if (v != NULL)
	{
		v->hold = (ld_rectf){0.0f, 0.0f, 0.0f, 0.0f};
		v->hold_cursor = UI_CURSOR_ARROW;
		v->overlay = false;
	}
}

void df_zoom_nav_sync(df_zoom_nav* nav, ui_view* view, uint32_t viewer_id, ui_viewer_state* v, const df_view_state* s,
                      bool other_screen, float top)
{
	if (nav == NULL || v == NULL)
	{
		return;
	}
	const df_display_state* d = s != NULL ? s->display : NULL;
	bool shown = false;
	bool inspect = false;
	if (d != NULL && df_setting()->zoom_navigator != DF_ZOOM_NAVIGATOR_MODE_OFF && !df_display_state_is_comparison(d) &&
	    df_display_state_can_zoom(d))
	{
		inspect = ui_viewer_inspecting(view, viewer_id) || (!other_screen && d->temporary_zoom);
		shown = other_screen ? inspect || df_display_state_other_zoom_magnified(d)
		                     : inspect || df_display_state_zoom(d) || df_display_state_is_panorama_projected(d, s);
	}
	if (!shown)
	{
		df_zoom_nav_clear(nav, v);
		return;
	}
	const bool was_shown = nav->shown;
	nav->shown = true;
	nav->inspect = inspect;
	nav->other_screen = other_screen;
	nav->top = fmaxf(0.0f, top);
	nav->readout_only = inspect || other_screen;
	v->overlay = true;
	const float target = zoom_nav_target(nav, s);
	if (was_shown)
	{
		df_animate_alpha_set_target(&nav->alpha, target);
	}
	else
	{
		/* Shown at once as the zoom starts, it fades as the pointer rests. */
		df_animate_alpha_reset(&nav->alpha, 1.0f, target);
	}
	zoom_nav_hold(nav, v);
}

void df_zoom_nav_tick(df_zoom_nav* nav, ui_view* view, uint32_t viewer_id, ui_viewer_state* v, const df_view_state* s)
{
	if (nav == NULL || v == NULL || !nav->shown)
	{
		return;
	}
	df_animate_alpha_set_target(&nav->alpha, zoom_nav_target(nav, s));
	if (df_animate_alpha_step(&nav->alpha))
	{
		zoom_nav_hold(nav, v);
		ui_update(view, viewer_id);
	}
}

/* The painter lays out in the canvas's dips; the hold and the pointer are in the viewer's, from its top-left. */
static void zoom_nav_shift(df_zoom_overlay_layout* l, float dx, float dy)
{
	ld_rectf* parts[] = {&l->label,  &l->panel, &l->navigator, &l->fit,       &l->out,
	                     &l->actual, &l->in,    &l->options,   &l->projection};
	for (size_t i = 0; i < sizeof parts / sizeof parts[0]; ++i)
	{
		if (parts[i]->width > 0.0f && parts[i]->height > 0.0f)
		{
			parts[i]->x += dx;
			parts[i]->y += dy;
		}
	}
}

void df_zoom_nav_paint(df_zoom_nav* nav, const ui_paint_event* p, ui_viewer_state* v, df_view_state* s)
{
	df_display_state* d = s != NULL ? s->display : NULL;
	if (nav == NULL || p == NULL || v == NULL || d == NULL || !nav->shown || p->rec == NULL || p->text == NULL)
	{
		return;
	}
	const float scale = p->scale > 0.0f ? p->scale : 1.0f;
	const ld_sizef px = {(float)(p->pixels.right - p->pixels.left), (float)(p->pixels.bottom - p->pixels.top)};
	const ld_rectf bounds = {(float)p->pixels.left / scale, (float)p->pixels.top / scale, px.width / scale,
	                         px.height / scale};

	const draw_texture_ref tex = df_texture_state_zoom_texture(d->selected_texture1, s->textures, (ld_size){0, 0});
	const dd_image_view* iv = tex.generation != 0 ? draw_textures_get(s->textures, tex) : NULL;

	const bool projected = !nav->other_screen && !nav->inspect && df_display_state_is_panorama_projected(d, s);
	int32_t percent = 0;
	if (nav->inspect)
	{
		percent = (int32_t)lroundf(v->part_scale * 100.0f);
	}
	else if (nav->other_screen)
	{
		percent = df_display_state_other_zoom_percent(d);
	}
	else
	{
		percent = df_display_state_zoom_scale_percent(d);
	}
	ld_rectf shown = v->part;
	double fov = 0.0;
	const df_panorama_session* pano = projected ? df_view_projected_panorama(s, d) : NULL;
	if (pano != NULL)
	{
		fov = df_panorama_view_fov_degrees(&pano->view);
		shown = df_panorama_view_covered_source_fraction(&pano->view, px, &pano->geometry);
	}

	/* The small picture is stored as the viewer's is, and shown turned as the viewer turns it. */
	const df_zoom_overlay_params params = {
		.scale_percent = percent,
		.fov_degrees = fov,
		.is_panorama_projected = projected,
		.is_provisional = df_texture_state_is_provisional(d->selected_texture1, s->textures),
		.has_projection_toggle = !nav->readout_only && df_display_state_declares_equirectangular(d, s),
		.readout_only = nav->readout_only,
		.alpha = nav->alpha.val,
		.shown_fraction = shown,
		.zoom_texture = iv != NULL ? tex : (draw_texture_ref){0, 0},
		.zoom_tex_dims = iv != NULL ? (ld_size){iv->width, iv->height} : (ld_size){0, 0},
		.zoom_tex_orientation = (dd_orientation)v->orientation,
		.navigator_dip = 0,
		.hover = nav->hover,
		.pressed = nav->pressed,
		.preview_text = df_tt(DF_T_COMMAND_EDIT_PREVIEW),
	};

	draw_font text_font = 0;
	draw_font icon_font = 0;
	const draw_font_desc text_desc = {.family = df_cs("Segoe UI"), .size = 13.0f * scale, .weight = 400};
	const draw_font_desc icon_desc = {.family = df_cs("FluentSystemIcons-Resizable"),
	                                  .size = 16.0f * scale,
	                                  .weight = 400};
	draw_font_make(p->text, &text_desc, &text_font);
	draw_font_make(p->text, &icon_desc, &icon_font);
	const ui_window* w = df_frame_window();
	const ui_theme* theme = w != NULL ? ui_window_tables(w)->theme : NULL;
	const ld_rectf room = {bounds.x, bounds.y + nav->top, bounds.width, fmaxf(0.0f, bounds.height - nav->top)};
	df_draw_zoom_overlay(p, theme, text_font, icon_font, room, &params, &nav->layout);
	zoom_nav_shift(&nav->layout, -bounds.x, -bounds.y);
	zoom_nav_hold(nav, v);
}

/* The navigator's picture pressed or dragged over: the zoom centres on that point of the picture, as near it as the
   picture's edges let it. Not while a press inspects the picture, nor through the sphere. */
static void zoom_nav_centre(const df_zoom_nav* nav, df_display_state* d, const df_view_state* s, ld_pointf at)
{
	const ld_rectf n = nav->layout.navigator;
	if (d == NULL || n.width <= 0.0f || n.height <= 0.0f || nav->inspect ||
	    (!nav->other_screen && df_display_state_is_panorama_projected(d, s)))
	{
		return;
	}
	const ld_pointf f = df_zoom_navigator_center((ld_pointf){at.x - n.x, at.y - n.y}, (ld_sizef){n.width, n.height});
	const df_pointd centre = {(double)f.x, (double)f.y};
	if (nav->other_screen)
	{
		df_display_state_other_zoom_center(d, centre);
		df_display_state_mark_zoom_activity(d);
	}
	else
	{
		df_display_state_zoom_center(d, centre);
	}
}

/* A button released over itself. */
static void zoom_nav_act(const df_zoom_nav* nav, ui_view* view, uint32_t viewer_id, const ui_viewer_state* v,
                         df_display_state* d, df_zoom_part part)
{
	if (d == NULL || nav->readout_only || !df_display_state_can_zoom(d))
	{
		return;
	}
	switch (part)
	{
	case DF_ZOOM_PART_FIT: df_display_state_set_zoom(d, false); break;
	case DF_ZOOM_PART_OUT: df_display_state_adjust_zoom_scale(d, -1); break;
	case DF_ZOOM_PART_IN: df_display_state_adjust_zoom_scale(d, 1); break;
	case DF_ZOOM_PART_ACTUAL: df_display_state_zoom_100(d); break;
	case DF_ZOOM_PART_PROJECTION: df_display_state_toggle_panorama_projection(d); break;
	case DF_ZOOM_PART_MORE:
	{
		const ld_rectf o = nav->layout.options;
		(void)ui_menu_show(view, DF_MENU_ZOOM, viewer_id, 0,
		                   (ld_pointf){v->control.bounds.x + o.x, v->control.bounds.y + o.y + o.height});
		return;
	}
	case DF_ZOOM_PART_NONE:
	case DF_ZOOM_PART_THUMB:
	default: return;
	}
	df_frame_invalidate_view(DF_VIEW_INVALID_APP_LAYOUT | DF_VIEW_INVALID_VIEW_LAYOUT | DF_VIEW_INVALID_COMMAND_STATE |
	                         DF_VIEW_INVALID_MEDIA_ELEMENTS);
}

static uint32_t zoom_nav_cursor(df_zoom_part part)
{
	switch (part)
	{
	case DF_ZOOM_PART_THUMB: return UI_CURSOR_MOVE;
	case DF_ZOOM_PART_FIT:
	case DF_ZOOM_PART_OUT:
	case DF_ZOOM_PART_ACTUAL:
	case DF_ZOOM_PART_IN:
	case DF_ZOOM_PART_PROJECTION:
	case DF_ZOOM_PART_MORE: return UI_CURSOR_LINK;
	case DF_ZOOM_PART_NONE:
	default: return UI_CURSOR_ARROW;
	}
}

bool df_zoom_nav_pointer(df_zoom_nav* nav, ui_view* view, uint32_t viewer_id, ui_viewer_state* v, df_view_state* s,
                         const ui_input* in)
{
	if (nav == NULL || v == NULL || in == NULL || !nav->shown)
	{
		return false;
	}
	df_display_state* d = s != NULL ? s->display : NULL;
	const uint8_t was_hover = nav->hover;
	const uint8_t was_pressed = nav->pressed;
	const df_zoom_part at = df_zoom_overlay_hit(&nav->layout, in->at);
	switch (in->kind)
	{
	case UI_IN_POINTER_DOWN:
		nav->hover = (uint8_t)at;
		nav->pressed = (uint8_t)at;
		if (at == DF_ZOOM_PART_THUMB)
		{
			zoom_nav_centre(nav, d, s, in->at);
		}
		break;
	case UI_IN_POINTER_MOVE:
		nav->hover = (uint8_t)at;
		if (nav->pressed == DF_ZOOM_PART_THUMB)
		{
			zoom_nav_centre(nav, d, s, in->at);
		}
		break;
	case UI_IN_POINTER_UP:
	{
		const df_zoom_part pressed = (df_zoom_part)nav->pressed;
		nav->pressed = DF_ZOOM_PART_NONE;
		nav->hover = (uint8_t)at;
		if (pressed != DF_ZOOM_PART_NONE && pressed != DF_ZOOM_PART_THUMB && pressed == at)
		{
			zoom_nav_act(nav, view, viewer_id, v, d, pressed);
		}
		break;
	}
	case UI_IN_POINTER_LEAVE:
	case UI_IN_CAPTURE_LOST:
		nav->hover = DF_ZOOM_PART_NONE;
		nav->pressed = DF_ZOOM_PART_NONE;
		break;
	default: return false;
	}
	v->hold_cursor = zoom_nav_cursor((df_zoom_part)(nav->pressed != DF_ZOOM_PART_NONE ? nav->pressed : nav->hover));
	if (nav->hover != was_hover || nav->pressed != was_pressed)
	{
		ui_update(view, viewer_id);
	}
	return true;
}

bool df_view_wheel_navigate(df_view_state* s, float* acc, const ui_input* in)
{
	const uint16_t chords = (uint16_t)(UI_MOD_CTRL | UI_MOD_ALT | UI_MOD_META);
	if (s == NULL || s->display == NULL || acc == NULL || in->kind != UI_IN_WHEEL || in->delta.y == 0.0f ||
	    (in->mods & chords) != 0)
	{
		return false;
	}
	const bool extend = (in->mods & (uint16_t)UI_MOD_SHIFT) != 0;
	*acc = df_clamp_f32(*acc + in->delta.y / 48.0f, -8.0f, 8.0f);
	while (*acc >= 1.0f || *acc <= -1.0f)
	{
		const bool forward = *acc > 0.0f;
		*acc -= forward ? 1.0f : -1.0f;
		df_view_state_select_next(s, forward, false, extend);
	}
	return true;
}

bool df_view_scrolls_at(const ui_control* c, const ui_scroller* sc, ld_pointf at)
{
	return ld_rectf_contains(c->bounds, at) && sc->content.height > sc->viewport.height + 0.5f;
}

static void sync_viewer_state(ui_viewer_state* v, const df_view_state* s, const struct df_display_state* d)
{
	const df_zoom_view_state* zs = df_display_state_is_comparison(d) ? &d->comparison_zoom.primary
	                                                                 : &s->common_display_state.zoom;
	df_view_sync_viewer(v, d, zs, df_display_state_zoom_fit_scale(d, DF_ZOOM_PANE_PRIMARY),
	                    df_view_projected_panorama(s, d));
}

/* Whether the row below one item leaves the command out: the line of the progress bar has it, where it shows, or the
   More button's menu does. */
static bool selection_action_is_elsewhere(df_command command, bool transport)
{
	if (command == DF_CMD_PLAY || command == DF_CMD_MENU_PLAYBACK || command == DF_CMD_VIEW_FULLSCREEN)
	{
		return transport;
	}
	return command == DF_CMD_SLIDESHOW || command == DF_CMD_PIN_ITEM || command == DF_CMD_TOOL_ROTATE_ANTICLOCKWISE ||
	       command == DF_CMD_TOOL_ROTATE_CLOCKWISE;
}

static void selection_add_action(ui_repeat_state* repeat, df_selection_action* items, uint32_t capacity,
                                 df_command command, uint32_t icon, bool words)
{
	if (repeat->count >= capacity || !df_command_visible(command))
	{
		return;
	}
	df_selection_action* action = &items[repeat->count++];
	action->command = command;
	action->button.icon = icon != 0 ? icon : df_command_icon(command);
	const bool icon_only = action->button.icon != 0 &&
	                       (!words || (command != DF_CMD_MENU_OPEN && command != DF_CMD_MENU_TOOLS_TOOLBAR));
	action->button.control.flags &= ~(uint32_t)(UI_DISABLED | UI_BUTTON_ICON_ONLY);
	action->button.control.flags |= (icon_only ? UI_BUTTON_ICON_ONLY : 0u) |
	                                (df_command_enabled(command) ? 0u : UI_DISABLED);
	df_text_copy(dd_slice_of(action->text, sizeof action->text), df_command_text(command));
}

static const df_selection_action* selection_action_at(const ui_event* e)
{
	if (e->id == ID_SELECTION_ACTION && e->item < state.block.selection_actions.count)
	{
		return &state.block.selection_action_items[e->item];
	}
	if (e->id == ID_SELECTION_GRADE_ACTION && e->item < state.block.selection_grading.count)
	{
		return &state.block.selection_grade_items[e->item];
	}
	return NULL;
}

static dd_string selected_result_folder(const df_view_state* s, const df_item* item)
{
	const df_search* search = &s->search;
	const bool plain_folder = df_search_is_showing_folder(search) && df_search_is_folder(search) &&
	                          !df_item_selector_has_wildcard(&search->selectors[0]) && !df_search_has_related(search);
	if (plain_folder || item == NULL || item->folder == NULL)
	{
		return df_string_empty();
	}
	const dd_string path = item->folder->path;
	if (!df_item_is_folder(item))
	{
		return path;
	}
	const dd_string parent = sys_path_folder(path);
	return parent.len < path.len ? parent : df_string_empty();
}

/* Purpose: shows an item's tags. The same tags of the same item stay as they are, keeping what is selected. */
static void sync_selection_tags(uint64_t item, const df_array* tags)
{
	ui_view* view = &state.block.view;
	const dd_view_string shown = {(const dd_string*)state.tags.p, state.tags.count};
	const dd_view_string next = {(const dd_string*)tags->p, tags->count};
	bool same = item == state.tag_item && shown.len == next.len;
	for (size_t i = 0; same && i < next.len; ++i)
	{
		same = dd_string_eq(shown.p[i], next.p[i]);
	}
	if (same)
	{
		return;
	}
	state.tag_item = 0;
	df_array_free(&state.tags);
	df_array_init(&state.tags, sizeof(dd_string));
	dd_status result = DD_OK;
	if (next.len != 0)
	{
		result = df_array_append(&state.tags, df_array_bytes(tags));
		if (result == DD_OK)
		{
			result = df_tag_chips_set(&state.tag_chips, &state.block.selection_tag_text, next, view->scale);
		}
		if (result == DD_OK)
		{
			state.tag_item = item;
			ui_update(view, ID_SELECTION_TAG_TEXT);
		}
		else
		{
			df_log(df_cs("selection tags"), dd_status_name(result));
		}
	}
	ui_show(view, ID_SELECTION_TAGS, state.tag_item != 0);
}

/* Purpose: the item's name as its link, whole where the panel has the width for it and Details, else shortened. */
static void settle_selection_name(void)
{
	df_items_view_block* b = &state.block;
	const float scale = b->view.scale > 0.0f ? b->view.scale : 1.0f;
	const float panel = b->selection_panel.control.bounds.width;
	const float details = b->selection_details.control.bounds.width;
	/* 16: the panel's edges; 4: between the two; 8: about a link's own */
	const float room = panel > 0.0f ? panel - 16.0f - 4.0f - (details > 0.0f ? details : 90.0f) - 8.0f : 400.0f;
	if (state.selection_name.len == 0 || (dd_string_eq(state.selection_name, state.selection_name_fitted) &&
	                                      fabsf(room - state.selection_name_room) < 1.0f))
	{
		return;
	}
	state.selection_name_fitted = state.selection_name;
	state.selection_name_room = room;
	df_window_text_fit(dd_slice_of(b->selection_name_buf, sizeof b->selection_name_buf), state.selection_name,
	                   fmaxf(room, 40.0f), scale);
	ui_update(&b->view, ID_SELECTION_NAME);
}

/* The comparison's two columns share what its names leave of the panel's width, until the user drags one. */
static void settle_comparison_columns(void)
{
	df_items_view_block* b = &state.block;
	const float width = b->media_scroll.control.bounds.width;
	if (width <= 0.0f || fabsf(width - state.comparison_width) < 1.0f)
	{
		return;
	}
	state.comparison_width = width;
	const float each = fmaxf(80.0f, (width - 132.0f) * 0.5f); /* 100: the names; 32: the panel's edges and the bar */
	b->comparison_table.widths[0] = each;
	b->comparison_table.widths[1] = each;
	ui_update(&b->view, ID_COMPARISON_TABLE);
}

/* The comparison's rows whose two values are not the same stand out, as selected ones do: nothing is selected there. */
static void mark_differing_rows(void)
{
	for (size_t i = 0; i < state.compare_rows.count; ++i)
	{
		df_selection_row* r = (df_selection_row*)df_array_at(&state.compare_rows, i);
		r->item_state = r->differs ? UI_ITEM_SELECTED : 0;
	}
}

static void sync_selection_properties(df_view_state* s)
{
	if (state.sel_props.stride == 0)
	{
		df_array_init(&state.sel_props, sizeof(df_selection_prop_record));
	}
	if (state.block.selection_props.items.binding.fields != NULL)
	{
		ui_unbind(&state.block.view, ID_SELECTION_PROPS);
	}
	df_array_clear(&state.sel_props);
	state.block.selection_grading.count = 0;
	state.block.selection_actions.count = 0;
	const bool one = s->display != NULL && df_display_state_is_one(s->display);
	const df_item* item = one ? df_listing_find(&s->listing, s->display->item1_key) : NULL;
	const df_item* result_item = df_item_set_count(&s->selected) == 1 ? df_item_set_at(&s->selected, 0) : NULL;
	const dd_string folder = selected_result_folder(s, result_item);
	state.selection_folder_key = folder.len != 0 ? result_item->key : 0;
	if (folder.len != 0)
	{
		const dd_string name = sys_path_file_name(folder);
		df_text_copy(dd_slice_of(state.block.selection_folder_buf, sizeof state.block.selection_folder_buf),
		             name.len != 0 ? name : folder);
		ui_update(&state.block.view, ID_SELECTION_FOLDER);
	}
	const bool details = !one || df_setting()->item_details;
	const bool transport = s->display != NULL && (df_view_state_selection_status(s).can_play_media ||
	                                              s->display->is_compare_video);
	ui_show(&state.block.view, ID_SELECTION_FOLDER, folder.len != 0 && details);
	ui_show(&state.block.view, ID_SELECTION_NAME, item != NULL);
	ui_show(&state.block.view, ID_SELECTION_DETAILS, item != NULL);
	ui_show(&state.block.view, ID_SELECTION_MORE, item != NULL);
	state.block.selection_details.icon = details ? DF_ICON_UP : DF_ICON_DOWN;
	ui_update(&state.block.view, ID_SELECTION_DETAILS);
	state.selection_name = item != NULL ? item->name : df_string_empty();
	settle_selection_name();
	settle_comparison_columns();
	if (item != NULL)
	{
		const int32_t rating = item->rating;
		selection_add_action(&state.block.selection_grading, state.block.selection_grade_items, DF_MAX_GRADING_ACTIONS,
		                     DF_CMD_MENU_RATE_OR_LABEL, rating < 0 ? DF_ICON_CANCEL : DF_ICON_TAG, false);
		if (df_file_type_has_trait(item->ft, DF_FILE_TRAIT_EDIT))
		{
			const df_command ratings[] = {DF_CMD_RATE_1, DF_CMD_RATE_2, DF_CMD_RATE_3, DF_CMD_RATE_4, DF_CMD_RATE_5};
			for (int32_t i = 0; i < (int32_t)(sizeof ratings / sizeof ratings[0]); ++i)
			{
				selection_add_action(&state.block.selection_grading, state.block.selection_grade_items,
				                     DF_MAX_GRADING_ACTIONS, ratings[i],
				                     rating > i ? DF_ICON_STAR_SOLID : DF_ICON_STAR, false);
			}
		}
	}

	df_array rows;
	df_array_init(&rows, sizeof(df_selection_row));
	df_array tags;
	df_array_init(&tags, sizeof(dd_string));
	bool scale_up = false;
	bool full_screen = false;
	const bool comparing = df_display_is_comparison(s->display);
	ui_unbind(&state.block.view, ID_COMPARISON_TABLE);
	df_array_free(&state.compare_rows);
	dd_status result = df_view_state_create_selection_controls(s, false, &rows);
	if (result == DD_OK && comparing)
	{
		static const ui_field columns[] = {
			{.use = UI_USE_KEY, .type = UI_TYPE_U64, .at = offsetof(df_selection_row, key)},
			{.use = UI_USE_TITLE, .type = UI_TYPE_STRING, .at = offsetof(df_selection_row, label)},
			{.use = UI_USE_STATE, .type = UI_TYPE_U8, .at = offsetof(df_selection_row, item_state)},
			{.use = UI_USE_COLUMN,
		     .type = UI_TYPE_STRING,
		     .at = offsetof(df_selection_row, value),
		     .text = DD_STR("A"),
		     .width = 150},
			{.use = UI_USE_COLUMN,
		     .type = UI_TYPE_STRING,
		     .at = offsetof(df_selection_row, other_value),
		     .text = DD_STR("B"),
		     .width = 150},
		};
		state.compare_rows = rows;
		mark_differing_rows();
		rows = (df_array){0};
		result = ui_bind(&state.block.view, ID_COMPARISON_TABLE,
		                 (ui_binding){.fields = columns,
		                              .field_count = sizeof columns / sizeof columns[0],
		                              .records = state.compare_rows.p,
		                              .count = (uint32_t)state.compare_rows.count,
		                              .stride = sizeof(df_selection_row),
		                              .generation = state.sel_props_generation + 1,
		                              .tags[0] = df_array_tag(&state.compare_rows)});
	}
	else if (result == DD_OK)
	{
		for (size_t i = 0; i < rows.count; ++i)
		{
			const df_selection_row* r = (const df_selection_row*)df_array_at(&rows, i);
			if (result_item != NULL && (r->command == DF_CMD_BROWSE_OPEN_CONTAININGFOLDER ||
			                            (df_item_is_folder(result_item) && r->icon == DF_ICON_FOLDER && r->has_link)))
			{
				continue;
			}
			const bool action_link = r->value.len == 0 &&
			                         (r->command == DF_CMD_TOOL_LOCATE || r->command == DF_CMD_EXPLORE_ITEM);
			if (action_link && !df_command_visible(r->command))
			{
				continue;
			}
			if (i < 2 && one && r->command == DF_CMD_NONE && dd_string_eq(r->label, df_tt(DF_T_SORT_BY_NAME)) &&
			    r->value.len != 0)
			{
				/* The name below says it, unless the file has a title of its own. */
				if (dd_string_eq(r->value, df_path_stem(item != NULL ? item->name : df_string_empty())))
				{
					continue;
				}
			}
			if (item != NULL && r->command == DF_CMD_BROWSE_OPEN_IN_FILE_BROWSER)
			{
				continue;
			}
			if (one && r->command == DF_CMD_TOOL_TAG && r->value.len != 0)
			{
				dd_string* tag = df_array_push(&tags);
				if (tag == NULL)
				{
					break;
				}
				*tag = r->value;
				continue;
			}
			if (r->command != DF_CMD_NONE && r->label.len == 0 && r->value.len == 0)
			{
				if (item != NULL && r->command == DF_CMD_OPTION_SCALE_UP)
				{
					scale_up = true; /* after the tools */
				}
				else if (item != NULL && r->command == DF_CMD_VIEW_FULLSCREEN && !transport)
				{
					full_screen = true;
				}
				else if (item == NULL || !selection_action_is_elsewhere(r->command, transport))
				{
					selection_add_action(&state.block.selection_actions, state.block.selection_action_items,
					                     DF_MAX_SELECTION_ACTIONS, r->command, (uint32_t)r->icon, item == NULL);
				}
				continue;
			}
			df_selection_prop_record* rec = (df_selection_prop_record*)df_array_push(&state.sel_props);
			if (rec == NULL)
			{
				break;
			}
			memset(rec, 0, sizeof *rec);
			rec->key = (uint64_t)i + 1u;
			rec->label = r->label;
			rec->value = r->value;
			rec->icon = (uint32_t)r->icon;
			rec->command = (uint32_t)r->command;
			rec->group = r->group;
			rec->important = r->important ? 1u : 0u;
			rec->has_link = r->has_link ? 1u : 0u;
			rec->interactive = r->has_link || action_link ? 1u : 0u;
			rec->link = r->link;
		}
	}
	df_array_free(&rows);
	if (scale_up)
	{
		selection_add_action(&state.block.selection_actions, state.block.selection_action_items,
		                     DF_MAX_SELECTION_ACTIONS, DF_CMD_OPTION_SCALE_UP, 0, false);
	}
	if (full_screen)
	{
		selection_add_action(&state.block.selection_actions, state.block.selection_action_items,
		                     DF_MAX_SELECTION_ACTIONS, DF_CMD_VIEW_FULLSCREEN, DF_ICON_FULLSCREEN, false);
	}
	sync_selection_tags(tags.count != 0 ? s->display->item1_key : 0, &tags);
	df_array_free(&tags);
	if (result != DD_OK)
	{
		df_log(df_cs("selection properties"), dd_status_name(result));
	}
	ui_show(&state.block.view, ID_COMPARISON_TABLE, comparing && result == DD_OK);
	state.sel_props_generation += 1;

	ui_binding b;
	memset(&b, 0, sizeof b);
	b.fields = sel_prop_fields;
	b.field_count = (uint32_t)(sizeof sel_prop_fields / sizeof sel_prop_fields[0]);
	b.records = state.sel_props.p;
	b.count = (uint32_t)state.sel_props.count;
	b.stride = (uint32_t)sizeof(df_selection_prop_record);
	b.generation = state.sel_props_generation;
	b.tags[0] = df_array_tag(&state.sel_props);
	const dd_status bound = ui_bind(&state.block.view, ID_SELECTION_PROPS, b);
	if (bound != DD_OK)
	{
		df_log(df_cs("selection properties"), dd_status_name(bound));
	}
	ui_show(&state.block.view, ID_SELECTION_PROPS, bound == DD_OK && b.count != 0 && details);
	ui_show(&state.block.view, ID_SELECTION_GRADING, state.block.selection_grading.count != 0);
	ui_update(&state.block.view, ID_SELECTION_GRADING);
	ui_show(&state.block.view, ID_SELECTION_ACTIONS, state.block.selection_actions.count != 0);
	ui_update(&state.block.view, ID_SELECTION_ACTIONS);
	ui_show(&state.block.view, ID_SELECTION_RULE,
	        item == NULL && state.block.selection_actions.count != 0 && bound == DD_OK && b.count != 0);
}

static dd_status add_verbose_row(uint32_t depth, dd_string title, dd_string text, dd_view_u8 bytes, bool expanded)
{
	df_verbose_row* row = df_array_push(&state.verbose_rows);
	if (row == NULL)
	{
		return DD_NO_MEMORY;
	}
	char buf[DF_LINE_CAP];
	const dd_slice_u8 out = dd_slice_of(buf, sizeof buf);
	dd_string label = df_string_empty();
	if (title.len != 0 && text.len != 0)
	{
		label = dd_arena_string(&state.verbose_titles, title);
		if (label.p == NULL) return DD_NO_MEMORY;
		df_text_copy(out, title);
		df_text_append(out, df_cs(": "));
		title = df_text_append(out, text);
	}
	const dd_string copied = dd_arena_string(&state.verbose_titles, title);
	if (copied.p == NULL)
	{
		return DD_NO_MEMORY;
	}
	*row = (df_verbose_row){.key = state.verbose_rows.count,
	                        .title = copied,
	                        .text = text,
	                        .label = label,
	                        .bytes = bytes,
	                        .depth = depth,
	                        .ui_state = expanded ? UI_ITEM_EXPANDED : 0};
	return DD_OK;
}

static dd_string verbose_block_name(df_metadata_standard standard)
{
	switch (standard)
	{
	case DF_METADATA_EXIF: return df_tt(DF_T_EXIF_METADATA_TITLE);
	case DF_METADATA_IPTC: return df_tt(DF_T_IPTC_METADATA_TITLE);
	case DF_METADATA_XMP: return df_tt(DF_T_XMP_METADATA_TITLE);
	case DF_METADATA_RAW: return df_tt(DF_T_RAW_METADATA_TITLE);
	case DF_METADATA_ICC: return df_tt(DF_T_ICC_METADATA_TITLE);
	case DF_METADATA_STRUCTURE: return df_cs("Structure");
	case DF_METADATA_MEDIA:
	case DF_METADATA_FFMPEG: return df_tt(DF_T_MEDIA_METADATA_TITLE);
	}
	return df_tt(DF_T_METADATA_TITLE);
}

static dd_status add_verbose_values(const df_metadata_kv_list* values, uint32_t base_depth, bool open_sections)
{
	for (size_t i = 0; i < values->items.count; ++i)
	{
		const df_metadata_kv* kv = df_array_at(&values->items, i);
		const dd_view_u8 raw = kv->detail_kind == DF_META_DETAIL_BINARY ? kv->detail.binary.bytes : (dd_view_u8){0};
		const uint32_t depth = base_depth + (uint32_t)df_max_i32(kv->depth, 0);
		const bool expanded = kv->open_by_default || (open_sections && kv->container && kv->depth == 0);
		dd_status st = add_verbose_row(depth, kv->key, kv->value, raw, expanded);
		if (st != DD_OK)
		{
			return st;
		}
		df_verbose_row* row = df_array_at(&state.verbose_rows, state.verbose_rows.count - 1);
		if (kv->detail_kind == DF_META_DETAIL_TEXT)
		{
			row->text = kv->detail.text;
			row->label = kv->key;
		}
		else if (kv->detail_kind == DF_META_DETAIL_IMAGE)
		{
			row->image = kv->detail.image;
		}
		else if (kv->detail_kind == DF_META_DETAIL_NUMERIC)
		{
			const dd_view_u16 nums = kv->detail.numeric.values;
			const size_t columns = kv->detail.numeric.columns > 0 ? (size_t)kv->detail.numeric.columns : 1;
			for (size_t j = 0; j < nums.len && st == DD_OK; j += columns)
			{
				uint8_t buf[DF_LINE_CAP];
				txt_str_out text = txt_str_out_make(dd_slice_of(buf, sizeof buf));
				for (size_t k = j; k - j < columns && k < nums.len; ++k)
				{
					char value[16];
					snprintf(value, sizeof value, "%u", (unsigned)nums.p[k]);
					txt_str_join(&text, df_cs(value), df_cs("  "), false);
				}
				st = add_verbose_row(depth + 1, txt_str_out_text(&text), df_string_empty(), (dd_view_u8){0}, false);
			}
			if (st != DD_OK)
			{
				return st;
			}
		}
	}
	return DD_OK;
}

static dd_status add_verbose_streams(const df_array* streams)
{
	dd_status st = add_verbose_row(0, df_tt(DF_T_PROP_NAME_STREAMS), df_string_empty(), (dd_view_u8){0}, true);
	int32_t audio = 0;
	for (size_t i = 0; i < streams->count && st == DD_OK; ++i)
	{
		const df_av_stream_info* stream = df_array_at(streams, i);
		df_text_id type_id = DF_T_DATA;
		switch (stream->type)
		{
		case DF_AV_STREAM_VIDEO: type_id = DF_T_VIDEO; break;
		case DF_AV_STREAM_AUDIO: type_id = DF_T_AUDIO; break;
		case DF_AV_STREAM_SUBTITLE: type_id = DF_T_SUBTITLE; break;
		case DF_AV_STREAM_DATA:
		default: break;
		}
		const dd_string type = df_tt_prep(df_tt(type_id));
		char name[128], title[DF_LINE_CAP], color[128], rate[64], channels[64], depth[24], rotation[32];
		snprintf(name, sizeof name, "#%d %.*s", (int)stream->index, (int)type.len, type.p);
		dd_string stream_title = stream->type == DF_AV_STREAM_AUDIO
		                             ? df_format_audio_stream_name(stream, ++audio, dd_slice_of(title, sizeof title))
		                             : stream->title;
		if (stream_title.len == 0)
		{
			stream_title = stream->language;
		}
		st = add_verbose_row(1, df_cs(name), df_intern(stream_title), (dd_view_u8){0}, false);
		uint8_t format[DF_LINE_CAP], codec[128];
		txt_str_out f = txt_str_out_make(dd_slice_of(format, sizeof format));
		txt_str_out c = txt_str_out_make(dd_slice_of(codec, sizeof codec));
		txt_str_join(&c, stream->codec, df_cs(" "), false);
		if (stream->type == DF_AV_STREAM_VIDEO)
		{
			txt_str_join(&c, stream->profile, df_cs(" "), false);
			txt_str_join(&f, stream->pixel_format, df_cs("  "), false);
			if (stream->bit_depth > 0)
			{
				snprintf(depth, sizeof depth, "%dbit", (int)stream->bit_depth);
				txt_str_join(&f, df_cs(depth), df_cs("  "), false);
			}
			txt_str_join(&f, df_av_colour_text(stream, dd_slice_of(color, sizeof color)), df_cs("  "), false);
			if (stream->hdr_transfer.len != 0)
			{
				txt_str_join(&f, df_cs("HDR"), df_cs("  "), false);
				txt_str_join(&f, stream->hdr_transfer, df_cs(" "), false);
			}
			txt_str_join(&f, df_av_scan_text(stream), df_cs("  "), false);
		}
		else if (stream->type == DF_AV_STREAM_AUDIO)
		{
			if (stream->audio_sample_rate > 0)
				txt_str_join(&f,
				             df_format_audio_sample_rate((uint32_t)stream->audio_sample_rate,
				                                         dd_slice_of(rate, sizeof rate)),
				             df_cs("  "), false);
			if (stream->audio_channels > 0)
				txt_str_join(&f,
				             df_format_audio_channels(stream->audio_channels, dd_slice_of(channels, sizeof channels)),
				             df_cs("  "), false);
			if (stream->audio_sample_type != DF_AUDIO_SAMPLE_NONE)
				txt_str_join(&f, df_format_audio_sample_type(stream->audio_sample_type), df_cs("  "), false);
		}
		if (stream->rotation != 0)
		{
			snprintf(rotation, sizeof rotation, "rotation=%d", (int)stream->rotation);
			txt_str_join(&f, df_cs(rotation), df_cs("  "), false);
		}
		const dd_string fields[] = {txt_str_out_text(&c), stream->fourcc.len == 4 ? stream->fourcc : df_string_empty(),
		                            txt_str_out_text(&f)};
		const dd_string labels[] = {df_tt(DF_T_TABLE_CODEC), df_cs("FourCC"), df_tt(DF_T_TABLE_FORMAT)};
		for (size_t j = 0; j < sizeof fields / sizeof fields[0] && st == DD_OK; ++j)
		{
			if (fields[j].len > 0) st = add_verbose_row(2, labels[j], df_intern(fields[j]), (dd_view_u8){0}, false);
		}
		if (st == DD_OK)
		{
			st = add_verbose_values(&stream->metadata, 2, false);
		}
	}
	return st;
}

static void show_verbose_detail(uint64_t key)
{
	ui_view* view = &state.block.view;
	ui_show(view, ID_VERBOSE_TEXT, false);
	ui_show(view, ID_VERBOSE_HEX, false);
	ui_show(view, ID_VERBOSE_PICTURE, false);
	ui_picture_state* picture = &state.block.verbose_picture;
	draw_textures* textures = pf_textures();
	if (textures != NULL && picture->texture.generation != 0) draw_textures_remove(textures, picture->texture);
	picture->texture = (draw_texture_ref){0};
	ui_unbind(view, ID_VERBOSE_TEXT);
	ui_unbind(view, ID_VERBOSE_HEX);
	df_array_clear(&state.verbose_bytes);
	if (key == 0 || key > state.verbose_rows.count)
	{
		return;
	}
	const df_verbose_row* row = df_array_at(&state.verbose_rows, (size_t)key - 1);
	dd_status st = DD_OK;
	if (row->image != NULL && textures != NULL)
	{
		const dd_image_view pixels = df_image_view(row->image);
		st = draw_textures_put(textures, pixels, &picture->texture);
		picture->size = (ld_size){pixels.width, pixels.height};
		ui_show(view, ID_VERBOSE_PICTURE, st == DD_OK);
		ui_update(view, ID_VERBOSE_PICTURE);
	}
	else if (row->bytes.len > 0)
	{
		if (state.verbose_bytes.stride == 0) df_array_init(&state.verbose_bytes, sizeof(uint8_t));
		st = df_array_append(&state.verbose_bytes, row->bytes);
		if (st == DD_OK)
		{
			st = ui_bind_bytes(view, ID_VERBOSE_HEX,
			                   (ui_bytes){.bytes = dd_slice_of(state.verbose_bytes.p, state.verbose_bytes.count)});
			ui_show(view, ID_VERBOSE_HEX, st == DD_OK);
		}
	}
	else if (row->text.len > 0)
	{
		st = ui_bind_text(view, ID_VERBOSE_TEXT, row->text, 0);
		ui_show(view, ID_VERBOSE_TEXT, st == DD_OK);
	}
	if (st != DD_OK)
	{
		df_log(df_cs("metadata detail"), dd_status_name(st));
	}
}

static void sync_verbose_rows(const df_display_state* display)
{
	const df_av_media_info empty = {0};
	const df_av_media_info* info = display != NULL ? &display->player_media_info : &empty;
	const uint64_t key = display != NULL ? display->item1_key : 0;
	if (display == state.verbose_display && key == state.verbose_key && info->metadata.p == state.verbose_blocks &&
	    info->streams.p == state.verbose_streams && info->metadata.count == state.verbose_block_count &&
	    info->streams.count == state.verbose_stream_count)
	{
		return;
	}
	ui_unbind(&state.block.view, ID_VERBOSE_TREE);
	show_verbose_detail(0);
	if (state.verbose_rows.stride == 0) df_array_init(&state.verbose_rows, sizeof(df_verbose_row));
	df_array_clear(&state.verbose_rows);
	dd_arena_free(&state.verbose_titles);
	if (display != NULL)
	{
		dd_arena_init_growable(&state.verbose_titles, df_alloc(), 4096);
	}
	df_display_state_release(state.verbose_display);
	state.verbose_display = display != NULL ? df_display_state_retain(display) : NULL;
	dd_status st = info->streams.count == 0 ? DD_OK : add_verbose_streams(&info->streams);
	for (size_t i = 0; i < info->metadata.count && st == DD_OK; ++i)
	{
		const df_metadata_block* block = df_array_at(&info->metadata, i);
		if (!verbose_block_visible(block)) continue;
		const dd_string name = verbose_block_name(block->standard);
		const dd_string size = block->bytes ? df_format_magnitude(block->bytes) : df_string_empty();
		size_t count = 0;
		for (size_t j = 0; j < block->values.items.count; ++j)
		{
			const df_metadata_kv* row = df_array_at(&block->values.items, j);
			count += !row->container;
		}
		char buf[256];
		snprintf(buf, sizeof buf, "%.*s  (%.*s%s%zu values%s)", (int)name.len, name.p, (int)size.len,
		         size.len ? size.p : (const uint8_t*)"", size.len ? ", " : "", count,
		         block->parsed ? "" : ", not understood");
		st = add_verbose_row(0, df_cs(buf), df_string_empty(), (dd_view_u8){0}, true);
		const bool xmp = block->standard == DF_METADATA_XMP;
		if (st == DD_OK) st = add_verbose_values(&block->values, 1, xmp);
		if (st == DD_OK && block->raw != NULL && (!xmp || !block->parsed || count == 0))
			st = add_verbose_row(1, df_cs("Raw data"), df_string_empty(), df_bytes_view(block->raw), false);
	}
	if (st == DD_OK && state.verbose_rows.count > 0)
	{
		static const ui_field fields[] = {
			{.use = UI_USE_KEY, .type = UI_TYPE_U64, .at = offsetof(df_verbose_row, key)},
			{.use = UI_USE_TITLE, .type = UI_TYPE_STRING, .at = offsetof(df_verbose_row, title)},
			{.use = UI_USE_DEPTH, .type = UI_TYPE_U32, .at = offsetof(df_verbose_row, depth)},
			{.use = UI_USE_STATE, .type = UI_TYPE_U8, .at = offsetof(df_verbose_row, ui_state)},
		};
		st = ui_bind(&state.block.view, ID_VERBOSE_TREE,
		             (ui_binding){.fields = fields,
		                          .field_count = sizeof fields / sizeof fields[0],
		                          .records = state.verbose_rows.p,
		                          .count = (uint32_t)state.verbose_rows.count,
		                          .stride = sizeof(df_verbose_row),
		                          .tags[0] = df_array_tag(&state.verbose_rows)});
	}
	if (st != DD_OK)
	{
		df_log(df_cs("verbose metadata"), dd_status_name(st));
		df_array_clear(&state.verbose_rows);
	}
	state.verbose_key = key;
	state.verbose_blocks = info->metadata.p;
	state.verbose_streams = info->streams.p;
	state.verbose_block_count = info->metadata.count;
	state.verbose_stream_count = info->streams.count;
}

static void copy_verbose_metadata(void)
{
	df_array out;
	df_array_init(&out, sizeof(uint8_t));
	dd_status result = DD_OK;
	for (size_t i = 0; i < state.verbose_rows.count && result == DD_OK; ++i)
	{
		const df_verbose_row* row = df_array_at(&state.verbose_rows, i);
		if (out.count != 0) result = df_array_append(&out, dd_string_bytes(df_cs("\r\n")));
		for (uint32_t j = 0; j < row->depth && result == DD_OK; ++j)
			result = df_array_append(&out, dd_string_bytes(df_cs("\t")));
		const dd_string parts[] = {row->label.len != 0 ? row->label : row->title,
		                           row->label.len != 0 ? df_cs(": ") : df_string_empty(),
		                           row->label.len != 0 ? row->text : df_string_empty()};
		for (size_t j = 0; j < sizeof parts / sizeof parts[0] && result == DD_OK; ++j)
			if (parts[j].len != 0) result = df_array_append(&out, dd_string_bytes(parts[j]));
	}
	if (result == DD_OK && out.count != 0)
		result = pf_clipboard_set(&(pf_clip_data){.text = dd_string_make(out.p, out.count)});
	if (result != DD_OK) df_log(df_cs("copy metadata"), dd_status_name(result));
	df_array_free(&out);
}

static size_t selection_description_fields(const df_view_state* s, df_text_field fields[DF_DESC_FIELDS])
{
	const df_display_state* d = s->display;
	const df_item* item = d != NULL && df_display_state_is_one(d) ? df_listing_find(&s->listing, d->item1_key) : NULL;
	const df_item_metadata* md = item != NULL ? df_item_metadata_of(item) : NULL;
	if (md == NULL)
	{
		return 0;
	}
	size_t count = df_descriptive_fields(md, (df_text_field_slice){fields, 3});
	df_windows_difference windows[3];
	const size_t differences = df_windows_differences(md, &d->player_media_info.windows,
	                                                  (df_windows_difference_slice){windows, 3});
	for (size_t i = 0; i < differences; ++i)
	{
		fields[count++] = (df_text_field){windows[i].id, windows[i].name, windows[i].text, false};
	}
	return count;
}

static dd_status description_text(df_array* out, const df_text_field* fields, size_t count, size_t offsets[])
{
	df_array_clear(out);
	for (size_t i = 0; i < count; ++i)
	{
		const dd_string prefix[] = {
			i > 0 ? df_cs("\n\n") : df_string_empty(),
			count > 1 ? fields[i].name : df_string_empty(),
			count > 1 ? df_cs(":\n") : df_string_empty(),
		};
		for (size_t j = 0; j < sizeof prefix / sizeof prefix[0]; ++j)
		{
			if (prefix[j].len > 0)
			{
				const dd_status result = df_array_append(out, dd_view_of(prefix[j].p, prefix[j].len));
				if (result != DD_OK)
				{
					return result;
				}
			}
		}
		offsets[i] = out->count;
		const dd_status result = df_array_append(out, dd_view_of(fields[i].text.p, fields[i].text.len));
		if (result != DD_OK)
		{
			return result;
		}
	}
	return DD_OK;
}

static void description_summary(df_description_row* row, const df_text_field* field)
{
	uint8_t buf[sizeof row->summary / 2];
	const dd_slice_u8 out = dd_slice_of(buf, sizeof buf);
	df_text_copy(out, field->name);
	df_text_append(out, df_cs(": "));
	const dd_string text = df_text_append(out, field->duplicate ? df_tt(DF_T_DUPLICATE_TEXT) : field->text);
	size_t written = 0;
	bool space = false;
	for (size_t i = 0; i < text.len; ++i)
	{
		const uint8_t ch = text.p[i];
		if (ch <= ' ')
		{
			space = written != 0;
			continue;
		}
		if (space)
		{
			row->summary[written++] = ' ';
			space = false;
		}
		if (ch == '&')
		{
			row->summary[written++] = '&';
		}
		row->summary[written++] = ch;
	}
	row->summary[written] = '\0';
}

static dd_status description_links(df_array* links, dd_string text)
{
	df_array_clear(links);
	size_t count = 0;
	dd_status result = txt_str_url_extract_all(text, (dd_slice_string){NULL, 0}, &count);
	if (result == DD_TOO_SMALL)
	{
		result = df_array_reserve(links, count);
		if (result == DD_OK)
		{
			result = txt_str_url_extract_all(text, (dd_slice_string){(dd_string*)links->p, count}, &count);
			if (result == DD_OK)
			{
				links->count = count;
			}
		}
	}
	return result;
}

static void description_set_open(df_items_view_block* b, uint32_t index, bool open)
{
	b->desc_rows[index].toggle.icon = open ? DF_ICON_DOWN : DF_ICON_RIGHT;
	ui_show(&b->view, ID_DESC_BODY + index, open);
	ui_update(&b->view, ID_DESC_TOGGLE + index);
}

static bool description_rows_match(const df_items_view_block* b, const df_text_field* fields, size_t count)
{
	for (size_t i = 0; i < count; ++i)
	{
		const df_description_row* row = &b->desc_rows[i];
		if (!dd_string_eq(row->field_id, fields[i].id) || row->body.bound.len != fields[i].text.len)
		{
			return false;
		}
	}
	return count == DF_DESC_FIELDS || b->desc_rows[count].field_id.len == 0;
}

static dd_status bind_description_rows(df_items_view_block* b, const df_text_field* fields, const size_t offsets[],
                                       size_t count, bool same_item)
{
	dd_string prior_open[DF_DESC_FIELDS] = {0};
	for (uint32_t i = 0; i < DF_DESC_FIELDS; ++i)
	{
		df_description_row* row = &b->desc_rows[i];
		if (same_item && row->toggle.icon == DF_ICON_DOWN)
		{
			prior_open[i] = row->field_id;
		}
		row->field_id = df_string_empty();
		ui_unbind(&b->view, ID_DESC_BODY + i);
		ui_show(&b->view, ID_DESC_ROW + i, false);
	}
	for (uint32_t i = 0; i < count; ++i)
	{
		df_description_row* row = &b->desc_rows[i];
		const dd_string body = dd_string_make(b->desc_text.p + offsets[i], fields[i].text.len);
		const dd_status result = ui_bind_text(&b->view, ID_DESC_BODY + i, body, b->desc_generation);
		if (result != DD_OK)
		{
			return result;
		}
		bool open = count == 1 || (!same_item && i == 0);
		bool known = false;
		for (size_t j = 0; j < DF_DESC_FIELDS; ++j)
		{
			known |= dd_string_eq(fields[i].id, prior_open[j]);
		}
		row->field_id = fields[i].id;
		description_summary(row, &fields[i]);
		description_set_open(b, i, open || known);
		ui_show(&b->view, ID_DESC_TOGGLE + i, count > 1);
		ui_show(&b->view, ID_DESC_ROW + i, true);
	}
	return DD_OK;
}

static void sync_description(const df_view_state* s)
{
	df_items_view_block* b = &state.block;
	if (b->desc_text.stride == 0)
	{
		df_array_init(&b->desc_text, 1);
		df_array_init(&b->desc_pending, 1);
		df_array_init(&b->desc_links, sizeof(dd_string));
	}
	df_text_field fields[DF_DESC_FIELDS];
	const size_t count = selection_description_fields(s, fields);
	const uint64_t key = count > 0 ? s->display->item1_key : 0;
	size_t offsets[DF_DESC_FIELDS];
	const dd_status result = description_text(&b->desc_pending, fields, count, offsets);
	const dd_string text = dd_string_make(b->desc_pending.p, b->desc_pending.count);
	const dd_string old_text = dd_string_make(b->desc_text.p, b->desc_text.count);
	if (result != DD_OK || key != b->desc_item || !dd_string_eq(text, old_text) ||
	    !description_rows_match(b, fields, count))
	{
		const bool same_item = key == b->desc_item;
		df_array_clear(&b->desc_links);
		b->desc_item = 0;
		b->desc_generation += 1;
		if (result != DD_OK)
		{
			(void)bind_description_rows(b, fields, offsets, 0, false);
			df_log(df_cs("selection description"), dd_status_name(result));
		}
		else
		{
			const df_array old = b->desc_text;
			b->desc_text = b->desc_pending;
			b->desc_pending = old;
			const dd_status bound = bind_description_rows(b, fields, offsets, count, same_item);
			if (bound == DD_OK)
			{
				b->desc_item = key;
				const dd_status links = description_links(&b->desc_links, text);
				if (links != DD_OK)
				{
					df_log(df_cs("description links"), dd_status_name(links));
				}
			}
			else
			{
				df_log(df_cs("description binding"), dd_status_name(bound));
			}
		}
		ui_show(&b->view, ID_DESC_URLS, b->desc_links.count != 0);
		ui_show(&b->view, ID_DESC_SECTION, b->desc_item != 0);
	}
	if (b->desc_item != 0)
	{
		const dd_string title = count == 1 ? fields[0].name : df_tt(DF_T_PROP_NAME_DESCRIPTION);
		if (!dd_string_eq(df_cs(b->desc_title_buf), title))
		{
			df_text_copy(dd_slice_of(b->desc_title_buf, sizeof b->desc_title_buf), title);
			ui_update(&b->view, ID_DESC_TITLE);
		}
	}
}

/* Purpose: lists what holds a tag. */
static void open_tag_search(df_view_state* s, dd_string tag)
{
	df_search link;
	df_search_init(&link);
	(void)df_search_add_prop_text(&link, DF_PROP_TAG, tag);
	df_view_state_open(s, &link, (dd_view_string){NULL, 0});
}

static void open_description_link(dd_string url, uint16_t via)
{
	if (via == UI_VIA_AGENT)
	{
		ui_agent_options options;
		ui_agent_command_line_options(&df_command_line_get()->agent, &options);
		if (!ui_agent_allows(&options.allow, UI_AGENT_TIER_LAUNCH))
		{
			df_log(df_cs("open description link"), dd_status_name(DD_ACCESS_DENIED));
			return;
		}
	}
	const dd_status result = sys_open_url(url, NULL);
	if (result != DD_OK)
	{
		df_log(df_cs("open description link"), dd_status_name(result));
	}
}

/* Purpose: answers a menu with a choice for each of texts, a list of dd_string: its item is the generation above its
   place from 1. */
/* Purpose: opens the menu of the tag at point, in the view's dips. Returns whether there is one there.
   Invariant: the menu keeps the tags it was opened over, as what plays next may show others by the time of a choice. */
static bool open_tag_menu(ld_pointf point)
{
	const ld_rectf box = state.block.selection_tag_text.control.bounds;
	const size_t tag = state.block.selection_tag_text.inside != 0 && state.tag_item != 0
	                       ? df_tag_chips_at(&state.tag_chips, (ld_pointf){point.x - box.x, point.y - box.y})
	                       : DF_NO_TAG;
	if (tag >= state.tags.count)
	{
		return false;
	}
	df_array_free(&state.menu_tags);
	df_array_init(&state.menu_tags, sizeof(dd_string));
	dd_status result = df_array_append(&state.menu_tags, df_array_bytes(&state.tags));
	if (result == DD_OK)
	{
		state.menu_tag = tag;
		state.menu_picked = df_tag_chips_is_selected(&state.tag_chips, tag)
		                        ? df_tag_chips_selected(&state.tag_chips, &state.menu_picked_first)
		                        : 0;
		result = ui_menu_show(&state.block.view, DF_MENU_TAG, ID_SELECTION_TAG_TEXT, 0, point);
	}
	if (result != DD_OK)
	{
		df_log(df_cs("tag menu"), dd_status_name(result));
	}
	return true;
}

/* Purpose: what the menu of a tag offers. Copying what is selected is offered where the tag is one of several. */
static void reply_tag_choices(ui_reply* reply)
{
	const ui_choice choices[] = {
		{.text = df_tt(DF_T_TAG_SHOW_CLIPS), .icon = DF_ICON_TAG, .command = DF_TAG_SHOW_CLIPS},
		{.text = df_tt(DF_T_TAG_COPY_ONE), .command = DF_TAG_COPY_ONE},
		{.text = df_tt(DF_T_TAG_COPY_PICKED), .command = DF_TAG_COPY_SELECTED},
		{.text = df_tt(DF_T_TAG_COPY_ALL), .command = DF_TAG_COPY_ALL}};
	for (size_t i = 0; i < sizeof choices / sizeof choices[0]; ++i)
	{
		if (choices[i].command != DF_TAG_COPY_SELECTED || state.menu_picked > 1)
		{
			(void)ui_reply_choice(reply, &choices[i]);
		}
	}
}

static void choose_from_tag_menu(df_view_state* s, uint32_t command)
{
	const dd_string* const tags = (const dd_string*)state.menu_tags.p;
	if (state.menu_tag >= state.menu_tags.count)
	{
		return;
	}
	switch (command)
	{
	case DF_TAG_SHOW_CLIPS:
		if (s != NULL)
		{
			open_tag_search(s, tags[state.menu_tag]);
		}
		break;
	case DF_TAG_COPY_ONE: df_tags_copy((dd_view_string){tags + state.menu_tag, 1}); break;
	case DF_TAG_COPY_SELECTED: df_tags_copy((dd_view_string){tags + state.menu_picked_first, state.menu_picked}); break;
	default: df_tags_copy((dd_view_string){tags, state.menu_tags.count}); break;
	}
}

static dd_status reply_link_choices(ui_reply* reply, const df_array* texts, df_icon icon, uint32_t command,
                                    uint32_t generation)
{
	df_array label;
	df_array_init(&label, 1);
	dd_status result = DD_OK;
	for (size_t i = 0; i < texts->count && result == DD_OK; ++i)
	{
		const dd_string url = *(const dd_string*)df_array_at(texts, i);
		dd_string title = url;
		if (memchr(url.p, '&', url.len) != NULL)
		{
			size_t capacity;
			result = dd_mul_size(url.len, 2, &capacity) ? df_array_reserve(&label, capacity) : DD_TOO_LARGE;
			if (result != DD_OK)
			{
				break;
			}
			size_t length = 0;
			for (size_t j = 0; j < url.len; ++j)
			{
				if (url.p[j] == '&')
				{
					label.p[length++] = '&';
				}
				label.p[length++] = url.p[j];
			}
			title = dd_string_make(label.p, length);
		}
		const ui_choice choice = {.text = title,
		                          .icon = (uint32_t)icon,
		                          .command = command,
		                          .item = ((uint64_t)generation << 32) | (uint64_t)(i + 1)};
		result = ui_reply_choice(reply, &choice);
	}
	df_array_free(&label);
	return result;
}

static float items_round_px(float v)
{
	return floorf(v + 0.5f);
}

/* The viewer's two-DIP gap, not the adjoining image areas, owns this gesture. */
static ld_rectf compare_gap(ld_rectf pane)
{
	return (ld_rectf){pane.x + pane.width * 0.5f - 1.0f, pane.y + pane.height / 7.0f, 2.0f, pane.height * 5.0f / 7.0f};
}

static float compare_split_at(const ui_view* view, const ui_viewer_state* v)
{
	const ld_rectf b = v->control.bounds;
	const float x = state.compare_pointer.x - view->bounds.x - b.x;
	return b.width > 2.0f ? df_clamp_f32(x, 1.0f, b.width - 1.0f) / b.width : 0.5f;
}

/* A viewer lays its pictures out in its pixels, each edge rounded as ui_px_rect rounds it. The model's zoom layout and
   each picture's decode are in the same pixels: the model's anchors then meet the viewer's, and a picture is decoded
   at the size the screen shows it, on a high-DPI screen too. */
ld_sizef df_view_viewer_port(const ui_view* view, const ui_control* ctl)
{
	const float scale = view->scale > 0.0f ? view->scale : 1.0f;
	if (ctl->bounds.width > 0.0f && ctl->bounds.height > 0.0f)
	{
		const ld_rectf b = ctl->bounds;
		return (ld_sizef){items_round_px((b.x + b.width) * scale) - items_round_px(b.x * scale),
		                  items_round_px((b.y + b.height) * scale) - items_round_px(b.y * scale)};
	}
	const float width = view->bounds.width > 0.0f ? view->bounds.width : 1280.0f;
	const float height = view->bounds.height > 0.0f ? view->bounds.height : 720.0f;
	return (ld_sizef){items_round_px(width * scale), items_round_px(height * scale)};
}

/* The photo's viewer - the zoom viewer across the client area while zoomed, else the media pane's - and the model's
   layout of what it shows, from the viewer's bounds now. */
static void sync_pictures(df_view_state* s, df_display_state* d, bool zoomed)
{
	ui_viewer_state* v = zoomed ? &state.block.zoom_viewer : &state.block.media_viewer;
	if (d != NULL)
	{
		const float scale = state.block.view.scale > 0.0f ? state.block.view.scale : 1.0f;
		const bool inspecting = ui_viewer_inspecting(&state.block.view, ID_ZOOM_VIEWER) ||
		                        ui_viewer_inspecting(&state.block.view, ID_MEDIA_VIEWER);
		const df_zoom_view_state* zs = df_display_is_comparison(d) ? &d->comparison_zoom.primary
		                                                           : &s->common_display_state.zoom;
		df_display_state_layout_pictures(d, s, zs, df_view_viewer_port(&state.block.view, &v->control), 2.0f * scale,
		                                 inspecting, pf_textures());
	}
	sync_viewer_state(v, s, d);
	if (!zoomed)
	{
		const ld_rectf b = v->control.bounds;
		v->overlay = df_display_is_comparison(d) && d->can_zoom && !d->is_compare_video && v->texture.generation != 0 &&
		             v->other.generation != 0 && b.width > 2.0f;
		v->hold = v->overlay ? compare_gap((ld_rectf){0.0f, 0.0f, b.width, b.height}) : (ld_rectf){0};
		v->hold_cursor = UI_CURSOR_SIZE_H;
	}
	else if (d != NULL && d->comparing)
	{
		v->compare = UI_COMPARE_SPLIT;
		v->split = compare_split_at(&state.block.view, v);
		v->fit = UI_VIEWER_FIT;
	}
	if (zoomed && d != NULL)
	{
		df_zoom_nav_sync(&state.zoom_nav, &state.block.view, ID_ZOOM_VIEWER, &state.block.zoom_viewer, s, false, 0.0f);
	}
	else
	{
		df_zoom_nav_clear(&state.zoom_nav, &state.block.zoom_viewer);
	}
	ui_update(&state.block.view, zoomed ? ID_ZOOM_VIEWER : ID_MEDIA_VIEWER);
}

/* After the view or its pixels change size: the picture is laid out again in the viewer's new bounds. */
static void relayout_pictures(df_view_state* s)
{
	df_display_state* d = s != NULL ? s->display : NULL;
	if (d == NULL)
	{
		return;
	}
	if (df_display_is_zoom_mode(d) || d->comparing)
	{
		sync_pictures(s, d, true);
	}
	else if (state.block.root_switch.shown == 0u && state.block.media_switch.shown == 1u)
	{
		sync_pictures(s, d, false);
	}
}

/* docs/zoom.md#the-wheel: the wheel the preview pane's controls leave steps through the items while the pane has no
   column of details to scroll - its end is no edge to fall off into the next item - and always over the zoomed
   picture across the view. */
static bool items_picture_wheel(df_view_state* s, const ui_input* in)
{
	if (!state.shown || in->kind != UI_IN_WHEEL)
	{
		return false;
	}
	if (state.block.root_switch.shown == 0u)
	{
		const ui_scroll_state* pane = &state.block.media_scroll;
		const ui_table_state* table = &state.block.comparison_table;
		if (!ld_rectf_contains(pane->control.bounds, in->at) ||
		    pane->scroll.content.height > pane->scroll.viewport.height + 0.5f ||
		    df_view_scrolls_at(&table->control, &table->items.scroll, in->at))
		{
			return false;
		}
	}
	return df_view_wheel_navigate(s, &state.wheel, in);
}

static bool fit_items_monitor(void)
{
	ui_canvas_state* canvas = &state.block.media_monitor;
	const uint32_t kind = state.active_monitor_kind;
	const bool audio = kind == DF_MEDIA_PRES_AUDIO || kind == DF_MEDIA_PRES_SID || kind == DF_MEDIA_PRES_TRACKER;
	/* Ask for the viewport; UI_SCROLL_FIT leaves room for the same panels it leaves below a photo. */
	const float height = audio ? state.block.view.bounds.height : 0.0f;
	if (canvas->height_extra == height)
	{
		return false;
	}
	canvas->height_extra = height;
	canvas->height_per_width = height > 0.0f ? 1.0f : 0.0f;
	return true;
}

static void set_video_times(double elapsed, double duration)
{
	df_items_view_block* b = &state.block;
	(void)df_format_duration((int32_t)elapsed, dd_slice_of(b->video_elapsed_buf, sizeof b->video_elapsed_buf));
	(void)df_format_duration((int32_t)duration, dd_slice_of(b->video_duration_buf, sizeof b->video_duration_buf));
}

/* ---- Faces of the shown item (docs/faces.md#93-faces-on-a-picture) ----------------------------------------------- */

static void clear_face_cells(df_view_state* s)
{
	(void)sys_atomic_add_u32(&state.faces_turn, 1);
	for (uint32_t i = 0; i < state.block.faces.count; ++i)
	{
		ui_picture_state* picture = &state.block.face_cells[i].picture;
		if (picture->texture.generation != 0 && s != NULL && s->textures != NULL)
		{
			draw_textures_remove(s->textures, picture->texture);
		}
		picture->texture = (draw_texture_ref){0};
	}
	state.block.faces.count = 0;
}

static ui_def* items_def_of(uint32_t id)
{
	for (size_t i = 0; i < sizeof items_def / sizeof items_def[0]; ++i)
	{
		if (items_def[i].id == id)
		{
			return &items_def[i];
		}
	}
	return NULL;
}

float df_view_items_media_most(float viewport, float between, float first_row)
{
	return fmaxf(viewport - 16.0f - between - first_row, viewport * 0.5f); /* 16: the column's edges */
}

/* Purpose: leaves the heading and the first row of the faces in sight below a tall picture, which gives up height for
   them as it does for the panels between, down to half the pane. The rows after the first scroll.
   Invariant: called from the view's tick, since it reads the last layout and changes the next. */
void df_view_items_settle_faces_room(void)
{
	const df_items_view_block* b = &state.block;
	const float viewport = b->media_scroll.scroll.viewport.height;
	const ld_rectf faces = b->faces_section.control.bounds;
	int16_t height = 0;
	if (b->root_switch.shown == 0u && viewport > 0.0f && faces.height > 0.0f)
	{
		float first = faces.height;
		if (b->faces.count != 0 && b->face_cells[0].box.control.bounds.height > 0.0f)
		{
			const ld_rectf cell = b->face_cells[0].box.control.bounds;
			first = fminf(first, cell.y + cell.height + 8.0f - faces.y);
		}
		const ld_rectf media = b->media_switch.control.bounds;
		const float between = faces.y - (media.y + media.height);
		height = (int16_t)df_clamp_f64((double)df_view_items_media_most(viewport, between, first), 1.0, 32000.0);
	}
	ui_def* media = items_def_of(ID_MEDIA_SWITCH);
	if (abs(media->max_height - height) > 1)
	{
		media->max_height = height;
		ui_update(&state.block.view, ID_MEDIA_SCROLL);
	}
}

/* Purpose: puts tiles into their cells. ctx packs the turn they were asked in above the first tile's cell. */
static void show_face_tiles(void* ctx, const df_image* const* tiles, size_t count)
{
	const uint64_t packed = (uint64_t)(uintptr_t)ctx;
	const uint32_t first = (uint32_t)(packed & 0xFFu);
	df_view_state* s = state.model;
	if ((uint32_t)(packed >> 8) != (sys_atomic_load_u32(&state.faces_turn) & 0xFFFFFFu) || s == NULL ||
	    s->textures == NULL)
	{
		return;
	}
	for (size_t i = 0; i < count && first + i < state.block.faces.count; ++i)
	{
		ui_picture_state* picture = &state.block.face_cells[first + i].picture;
		if (tiles[i] == NULL || picture->texture.generation != 0)
		{
			continue;
		}
		const dd_status put = draw_textures_put(s->textures, df_image_view(tiles[i]), &picture->texture);
		if (put != DD_OK)
		{
			df_log(df_cs("face picture"), dd_status_name(put));
			continue;
		}
		picture->size = (ld_size){tiles[i]->pixels.width, tiles[i]->pixels.height};
	}
	ui_update(&state.block.view, ID_FACES_CELLS);
}

typedef struct df_kept_face_tile
{
	df_face_spot spot;
	draw_texture_ref texture;
	ld_size size;
	bool ticked;
} df_kept_face_tile;

static bool same_face_spot(const df_face_spot* a, const df_face_spot* b)
{
	return dd_string_eq(a->path, b->path) && a->area.x == b->area.x && a->area.y == b->area.y &&
	       a->area.width == b->area.width && a->area.height == b->area.height && a->has_frame_ms == b->has_frame_ms &&
	       a->frame_ms == b->frame_ms;
}

/* Purpose: takes the tiles out of the cells, so that listing the same faces again neither blanks them nor reads the
   video for them. Answers how many. */
static uint32_t take_face_tiles(df_kept_face_tile* kept)
{
	uint32_t count = 0;
	for (uint32_t i = 0; i < state.block.faces.count; ++i)
	{
		df_item_face_cell* cell = &state.block.face_cells[i];
		if (cell->picture.texture.generation != 0 || cell->pick.checked != 0)
		{
			kept[count++] = (df_kept_face_tile){cell->spot, cell->picture.texture, cell->picture.size,
			                                    cell->pick.checked != 0};
			cell->picture.texture = (draw_texture_ref){0};
		}
	}
	return count;
}

/* Purpose: gives a cell the tile kept for its face, where there is one. */
static bool give_face_tile(df_item_face_cell* cell, df_kept_face_tile* kept, uint32_t count)
{
	for (uint32_t i = 0; i < count; ++i)
	{
		if (same_face_spot(&kept[i].spot, &cell->spot))
		{
			const bool has = kept[i].texture.generation != 0;
			cell->picture.texture = kept[i].texture;
			cell->picture.size = kept[i].size;
			cell->pick.checked = kept[i].ticked;
			kept[i].texture = (draw_texture_ref){0};
			return has;
		}
	}
	return false;
}

/* Amber that reads on the light ground and on the dark one. */
static const ui_color needs_name_color = 0xFF0677D9u;

static void set_face_button(ui_button_state* button, bool shown)
{
	button->control.flags &= ~(uint32_t)(UI_HIDDEN | UI_DISABLED);
	button->control.flags |= (shown ? 0u : UI_HIDDEN) | (state.faces_editable ? 0u : UI_DISABLED);
}

static void show_face_buttons(df_item_face_cell* cell, bool over)
{
	cell->over = over;
	for (uint32_t i = 0; i < DF_FACE_BUTTONS; ++i)
	{
		const bool shown = over && (cell->offered || (i != DF_FACE_BUTTON_CONFIRM && i != DF_FACE_BUTTON_REJECT));
		cell->ground[i].control.flags &= ~(uint32_t)UI_HIDDEN;
		cell->ground[i].control.flags |= shown ? 0u : UI_HIDDEN;
	}
}

void df_view_items_sync_face_hover(void)
{
	bool changed = false;
	for (uint32_t i = 0; i < state.block.faces.count; ++i)
	{
		df_item_face_cell* cell = &state.block.face_cells[i];
		const uint32_t live = (uint32_t)cell->pick.control.live | cell->confirm.control.live |
		                      cell->reject.control.live | cell->rename.control.live | cell->hide.control.live |
		                      cell->not_a_face.control.live;
		const bool over = (live & (UI_HOT | UI_PRESSED)) != 0 || (state.faces_by_key && (live & UI_FOCUSED) != 0);
		if (over != cell->over)
		{
			show_face_buttons(cell, over);
			changed = true;
			ui_update(&state.block.view, ID_VIDEO_LOOK_MARK);
		}
	}
	if (changed)
	{
		ui_update(&state.block.view, ID_FACES_CELLS);
		ui_update(&state.block.view, ID_FACES_MARKS);
	}
}

/* Purpose: notes whether a key or a press brought the keyboard to a face: a press leaves its buttons to the pointer. */
static void note_face_focus(uint32_t id)
{
	state.faces_by_key = id == ID_FACE_TICK || (id >= ID_FACE_CONFIRM && id <= ID_FACE_NOT_A_FACE);
	for (uint32_t i = 0; i < state.block.faces.count; ++i)
	{
		const df_item_face_cell* cell = &state.block.face_cells[i];
		const uint32_t live = (uint32_t)cell->pick.control.live | cell->confirm.control.live |
		                      cell->reject.control.live | cell->rename.control.live | cell->hide.control.live |
		                      cell->not_a_face.control.live;
		state.faces_by_key = state.faces_by_key && (live & UI_PRESSED) == 0;
	}
}

static void fill_face_cell(df_item_face_cell* cell, const df_face_on_picture* face)
{
	cell->seen_count = 0;
	cell->face = face->face;
	cell->named = face->name.len != 0;
	cell->offered = face->offered && cell->named;
	cell->pick.checked = 0;
	cell->name.color = cell->named ? 0 : needs_name_color;
	df_text_copy(dd_slice_of(cell->name_text, sizeof cell->name_text),
	             face->name.len != 0 ? face->name : df_tt(DF_T_FACES_NEEDS_NAME));
	df_text_copy(dd_slice_of(cell->detail_text, sizeof cell->detail_text),
	             face->name.len == 0 ? df_string_empty()
	                                 : df_tt(cell->offered ? DF_T_FACES_SUGGESTED : DF_T_FACES_CONFIRMED));
	cell->detail.control.flags &= ~(uint32_t)UI_HIDDEN;
	cell->detail.control.flags |= face->name.len == 0 ? UI_HIDDEN : 0u;
	show_face_buttons(cell, cell->over);
	set_face_button(&cell->confirm, true);
	set_face_button(&cell->reject, true);
	set_face_button(&cell->rename, true);
	set_face_button(&cell->hide, true);
	set_face_button(&cell->not_a_face, true);
}

/* Purpose: the faces one of the section's buttons acts on: those ticked, or with none ticked every one - but for a name,
   not one confirmed already, which only a tick names again. Answers how many. */
static uint32_t face_targets(bool confirming, uint32_t out[DF_MAX_ITEM_FACES])
{
	uint32_t count = 0;
	for (uint32_t i = 0; i < state.block.faces.count; ++i)
	{
		const df_item_face_cell* cell = &state.block.face_cells[i];
		const bool settled = cell->named && !cell->offered;
		if (state.faces_ticked ? cell->pick.checked != 0 && (!confirming || cell->offered)
		                       : (confirming ? cell->offered : !settled))
		{
			out[count++] = cell->face;
		}
	}
	return count;
}

static void sync_faces_button(uint32_t id, ui_button_state* button, dd_slice_u8 text, df_text_id fmt, uint32_t count,
                              bool shown)
{
	char number[16];
	(void)snprintf(number, sizeof number, "%u", count);
	(void)df_format1(df_tt(fmt), df_cs(number), text);
	button->control.flags &= ~(uint32_t)UI_DISABLED;
	button->control.flags |= state.faces_editable ? 0u : UI_DISABLED;
	ui_show(&state.block.view, id, shown && count > 0);
	ui_update(&state.block.view, id);
}

/* Purpose: a rectangle's outline in dashes, from its corners inward, so that every corner is drawn. */
static void paint_dashed_rect(draw_recorder* rec, ld_rect r, int32_t line, draw_color color)
{
	const int32_t dash = line * 2;
	for (int32_t axis = 0; axis < 2; ++axis)
	{
		const int32_t from = axis == 0 ? r.left : r.top;
		const int32_t length = (axis == 0 ? r.right : r.bottom) - from;
		/* An odd number of equal parts: a dash at each end and a gap between every two. */
		const int32_t parts = df_max_i32(1, ((length / dash) - 1) | 1);
		for (int32_t i = 0; i < parts; i += 2)
		{
			const int32_t a = from + (int32_t)((int64_t)length * i / parts);
			const int32_t b = from + (int32_t)((int64_t)length * (i + 1) / parts);
			const ld_rect first = axis == 0 ? (ld_rect){a, r.top, b, r.top + line}
			                                : (ld_rect){r.left, a, r.left + line, b};
			const ld_rect last = axis == 0 ? (ld_rect){a, r.bottom - line, b, r.bottom}
			                               : (ld_rect){r.right - line, a, r.right, b};
			draw_list_fill_rect(rec, first, color);
			draw_list_fill_rect(rec, last, color);
		}
	}
}

/* Purpose: how a face below the item stands out: one that needs a name in amber, a suggestion by dashes and a question
   mark, one selected by the accent's outline and a tick, and one confirmed by nothing. */
uint32_t df_view_items_face_marks_for_tests(uint32_t i)
{
	const df_item_face_cell* cell = &state.block.face_cells[i];
	const bool picked = cell->pick.checked != 0;
	return (picked ? (uint32_t)DF_ITEM_FACE_MARK_PICKED : 0u) |
	       (!picked && !cell->named ? (uint32_t)DF_ITEM_FACE_MARK_UNNAMED : 0u) |
	       (!picked && cell->offered ? (uint32_t)DF_ITEM_FACE_MARK_DASHES : 0u) |
	       (cell->offered && !cell->over ? (uint32_t)DF_ITEM_FACE_MARK_QUESTION : 0u); /* else a button is there */
}

/* Purpose: paints the marks of each face. origin is the marks' own place in the view. */
static void paint_face_marks(const ui_paint_event* p, ld_rectf origin)
{
	ui_theme theme;
	ui_theme_defaults(true, &theme);
	ui_theme window;
	df_window_theme(&window);
	for (uint32_t i = 0; i < state.block.faces.count; ++i)
	{
		const df_item_face_cell* cell = &state.block.face_cells[i];
		const uint32_t marks = df_view_items_face_marks_for_tests(i);
		const bool picked = (marks & DF_ITEM_FACE_MARK_PICKED) != 0;
		const ld_rectf b = cell->picture.control.bounds;
		if (marks == 0 || b.width <= 0.0f)
		{
			continue;
		}
		const float left = (float)p->pixels.left + (b.x - origin.x) * p->scale;
		const float top = (float)p->pixels.top + (b.y - origin.y) * p->scale;
		const int32_t line = df_max_i32(1, (int32_t)lroundf((picked ? 3.0f : 2.0f) * p->scale));
		const ld_rect edge = {(int32_t)lroundf(left) - line, (int32_t)lroundf(top) - line,
		                      (int32_t)lroundf(left + b.width * p->scale) + line,
		                      (int32_t)lroundf(top + b.height * p->scale) + line};
		if ((marks & DF_ITEM_FACE_MARK_DASHES) != 0)
		{
			paint_dashed_rect(p->rec, edge, line, ui_color_draw(window.text));
		}
		else
		{
			draw_list_stroke_rect(p->rec, edge, line, ui_color_draw(picked ? theme.accent : needs_name_color));
		}
		if ((marks & DF_ITEM_FACE_MARK_QUESTION) != 0)
		{
			const int32_t mark = (int32_t)lroundf(22.0f * p->scale);
			const int32_t in = picked ? line : 0;
			const ld_rect ground = {edge.right - in - mark, edge.top + in, edge.right - in, edge.top + in + mark};
			draw_list_fill_rect(p->rec, ground, ui_color_draw(window.text));
			const draw_font font = df_window_font(p->text, 17.0f * p->scale, 700);
			df_monitor_draw_text(p, font, DRAW_TEXT_SINGLE_LINE_CENTRE, df_cs("?"),
			                     df_text_on_capitals(p->text, font, ground), ui_color_draw(window.ground),
			                     (draw_highlight_view){NULL, 0});
		}
		if (picked && !cell->over) /* a button is in that corner then */
		{
			const float mark = 22.0f * p->scale;
			const float x = (float)edge.left;
			const float y = (float)edge.top;
			const ld_rect ground = {edge.left, edge.top, (int32_t)lroundf(x + mark), (int32_t)lroundf(y + mark)};
			draw_list_fill_rect(p->rec, ground, ui_color_draw(theme.accent));
			const ld_pointf tick[3] = {{x + mark * 0.25f, y + mark * 0.52f},
			                           {x + mark * 0.44f, y + mark * 0.71f},
			                           {x + mark * 0.77f, y + mark * 0.3f}};
			draw_list_polyline(p->rec, (draw_pointf_view){tick, 3}, 2.0f * p->scale, ui_color_draw(theme.accent_text));
		}
	}
}

/* Purpose: words the section's buttons for what they would act on. One face has its own buttons for that. */
static void sync_faces_buttons(void)
{
	df_items_view_block* b = &state.block;
	state.faces_ticked = false;
	for (uint32_t i = 0; i < b->faces.count; ++i)
	{
		state.faces_ticked = state.faces_ticked || b->face_cells[i].pick.checked != 0;
	}
	uint32_t faces[DF_MAX_ITEM_FACES];
	const bool several = b->faces.count > 1;
	sync_faces_button(ID_FACES_CONFIRM_ALL, &b->faces_confirm_all,
	                  dd_slice_of(b->faces_confirm_all_buf, sizeof b->faces_confirm_all_buf),
	                  state.faces_ticked ? DF_T_FACES_CONFIRM_TICKED_FMT : DF_T_FACES_CONFIRM_EVERY_FMT,
	                  face_targets(true, faces), several);
	sync_faces_button(ID_FACES_NAME_ALL, &b->faces_name_all,
	                  dd_slice_of(b->faces_name_all_buf, sizeof b->faces_name_all_buf),
	                  state.faces_ticked ? DF_T_FACES_NAME_TICKED_FMT : DF_T_FACES_NAME_EVERY_FMT,
	                  face_targets(false, faces), several);
}

static bool shift_for_test;

void df_view_items_hold_shift_for_test(bool held)
{
	shift_for_test = held;
}

/* Purpose: selects or lets go of the face pressed, or with Shift selects every one from the last pressed to it. */
static void pick_face(uint64_t index, bool shift)
{
	const uint32_t count = state.block.faces.count;
	if (index >= count)
	{
		return;
	}
	uint32_t from = count;
	for (uint32_t i = 0; shift && i < count; ++i)
	{
		if (same_face_spot(&state.faces_anchor, &state.block.face_cells[i].spot))
		{
			from = i;
			break;
		}
	}
	df_item_face_cell* cell = &state.block.face_cells[index];
	if (from < count)
	{
		const uint32_t to = (uint32_t)index;
		for (uint32_t i = from < to ? from : to; i <= (from < to ? to : from); ++i)
		{
			state.block.face_cells[i].pick.checked = 1;
		}
	}
	else
	{
		cell->pick.checked = cell->pick.checked == 0;
		state.faces_anchor = cell->spot;
	}
	state.faces_spent = false;
	ui_update(&state.block.view, ID_FACES_CELLS);
	ui_update(&state.block.view, ID_FACES_MARKS);
	sync_faces_buttons();
}

/* Purpose: puts the faces that need a name first, then those suggested, then those confirmed, each kind in the order it
   had. Answers how many need a name. */
static uint32_t order_item_faces(df_array* faces)
{
	uint32_t unnamed = 0;
	uint32_t offered = 0;
	df_face_on_picture* at = (df_face_on_picture*)faces->p;
	for (size_t i = 0; i < faces->count; ++i)
	{
		const df_face_on_picture face = at[i];
		const bool needs_name = face.name.len == 0;
		if (needs_name || face.offered)
		{
			const size_t to = needs_name ? unnamed : unnamed + offered;
			memmove(at + to + 1, at + to, (i - to) * sizeof *at);
			at[to] = face;
			++*(needs_name ? &unnamed : &offered);
		}
	}
	return unnamed;
}

static void sync_faces_title(uint32_t unnamed)
{
	const dd_slice_u8 out = dd_slice_of(state.block.faces_title_buf, sizeof state.block.faces_title_buf);
	char number[16];
	(void)snprintf(number, sizeof number, "%u", unnamed);
	if (unnamed > 1)
	{
		(void)df_format1(df_tt(DF_T_FACES_COUNT_NEEDS_NAME_FMT), df_cs(number), out);
	}
	else
	{
		(void)df_text_copy(out, df_tt(unnamed == 1 ? DF_T_FACES_ONE_NEEDS_NAME : DF_T_COMMAND_FACES));
	}
	if (state.faces_said[0] != '\0')
	{
		(void)df_text_append(out, df_cs(" \xC2\xB7 "));
		(void)df_text_append(out, df_cs(state.faces_said));
	}
	ui_update(&state.block.view, ID_FACES_TITLE);
}

void df_view_items_say_faces_undone(dd_string text)
{
	(void)df_text_copy(dd_slice_of(state.faces_said, sizeof state.faces_said), text);
	state.faces_say_new = text.len != 0;
}

/* Purpose: lists the people named in the item with no face, whose names are kept with the file. */
static void sync_named_people(df_face_book* book, dd_string path)
{
	df_items_view_block* b = &state.block;
	df_array names;
	df_array_init(&names, sizeof(dd_string));
	const dd_status listed = df_face_book_file_names(book, path, &names);
	if (listed != DD_OK)
	{
		df_log(df_cs("item people"), dd_status_name(listed));
	}
	const uint32_t count = (uint32_t)df_min_size(names.count, DF_MAX_ITEM_NAMES);
	for (uint32_t i = 0; i < count; ++i)
	{
		df_item_named_person* row = &b->named_people[i];
		df_text_copy(dd_slice_of(row->name_text, sizeof row->name_text), *(const dd_string*)df_array_at(&names, i));
		set_face_button(&row->remove, true);
	}
	df_array_free(&names);
	b->faces_named.count = count;
	set_face_button(&b->faces_add_person, true);
	ui_show(&b->view, ID_FACES_NAMED, count > 0);
	ui_update(&b->view, ID_FACES_NAMED);
	ui_update(&b->view, ID_FACES_ADD_PERSON);
}

/* Purpose: gives each listed face the stretches of the video it was seen in. */
static void fill_face_times(const df_face_store* store, uint32_t run)
{
	df_array lists;
	df_array_init(&lists, sizeof(df_array));
	const dd_status got = df_face_store_seen(store, run, &lists);
	if (got != DD_OK)
	{
		df_log(df_cs("face times"), dd_status_name(got));
	}
	const uint32_t first = df_face_store_run(store, run)->first;
	for (uint32_t i = 0; i < state.block.faces.count; ++i)
	{
		df_item_face_cell* cell = &state.block.face_cells[i];
		const size_t at = (size_t)cell->face - first;
		const df_array* spans = at < lists.count ? (const df_array*)df_array_at(&lists, at) : NULL;
		const size_t count = spans != NULL ? spans->count : 0;
		cell->seen_count = (uint32_t)df_min_size(count, DF_ITEM_FACE_SPANS);
		for (uint32_t n = 0; n < cell->seen_count; ++n)
		{
			cell->seen[n] = *(const df_faces_time_span*)df_array_at(spans, n);
		}
		if (count > DF_ITEM_FACE_SPANS)
		{
			cell->seen[DF_ITEM_FACE_SPANS - 1].end = ((const df_faces_time_span*)df_array_at(spans, count - 1))->end;
		}
	}
	for (size_t i = 0; i < lists.count; ++i)
	{
		df_array_free((df_array*)df_array_at(&lists, i));
	}
	df_array_free(&lists);
}

/* Yellow that stands out from the accent of the bar, on a light ground and on a dark one. */
static const ui_color face_moment_color = 0xFF30C2F2u;

/* Purpose: where on the video's bar something at ms is, from 0 to 1, or below 0 where the video has no length yet. */
static double face_moment_fraction(const df_display_state* d, uint32_t ms)
{
	const double length = df_display_playback_duration(d);
	return length > 0.0 ? df_clamp_f64(((double)ms / 1000.0 - df_display_state_media_start(d)) / length, 0.0, 1.0) : -1.0;
}

/* Purpose: lights the stretches of the bar in which the face pointed at is seen, and marks the moment its picture is
   from. */
static void paint_face_moments(const ui_paint_event* p, const df_view_state* s)
{
	const df_item_face_cell* cell = NULL;
	for (uint32_t i = 0; i < state.block.faces.count && cell == NULL; ++i)
	{
		cell = state.block.face_cells[i].over ? &state.block.face_cells[i] : NULL;
	}
	if (cell == NULL || !cell->spot.has_frame_ms || s == NULL || s->display == NULL || s->display->is_compare_video ||
	    s->display->item1_key != state.faces_item || df_display_playback_duration(s->display) <= 0.0)
	{
		return;
	}
	const double width = (double)(p->pixels.right - p->pixels.left);
	const float middle = ((float)p->pixels.top + (float)p->pixels.bottom) * 0.5f;
	const int32_t radius = (int32_t)lroundf(2.0f * p->scale);
	for (uint32_t i = 0; i < cell->seen_count; ++i)
	{
		const int32_t from = p->pixels.left +
		                     (int32_t)lround(width * face_moment_fraction(s->display, cell->seen[i].start));
		const int32_t to = p->pixels.left +
		                   (int32_t)lround(width * face_moment_fraction(s->display, cell->seen[i].end));
		const ld_rect lit = {from, (int32_t)lroundf(middle - 5.0f * p->scale),
		                     df_max_i32(to, from + (int32_t)lroundf(3.0f * p->scale)),
		                     (int32_t)lroundf(middle + 5.0f * p->scale)};
		draw_list_fill_rounded_rect(p->rec, lit, radius, ui_color_draw(face_moment_color));
	}
	/* White with a dark edge, for a light ground. */
	const float x = (float)p->pixels.left + (float)(width * face_moment_fraction(s->display, cell->spot.frame_ms));
	const ld_rect mark = {(int32_t)lroundf(x - 1.0f * p->scale), (int32_t)lroundf(middle - 8.0f * p->scale),
	                      (int32_t)lroundf(x + 1.0f * p->scale), (int32_t)lroundf(middle + 8.0f * p->scale)};
	const int32_t edge = df_max_i32(1, (int32_t)lroundf(p->scale));
	draw_list_fill_rect(p->rec, (ld_rect){mark.left - edge, mark.top - edge, mark.right + edge, mark.bottom + edge},
	                    draw_color_rgba8(40, 40, 40, 255));
	draw_list_fill_rect(p->rec, mark, draw_color_rgba8(255, 255, 255, 255));
}

static void paint_face_outline(const ui_paint_event* p, const df_view_state* s)
{
	if (state.face_outlined_item == 0 || state.face_outlined_pos < 0.0 || s->display == NULL ||
	    s->display->item1_key != state.face_outlined_item)
	{
		return;
	}
	const double width = (double)(p->pixels.right - p->pixels.left);
	const double height = (double)(p->pixels.bottom - p->pixels.top);
	const df_rectd* a = &state.face_outlined.area;
	const ld_rect face = {p->pixels.left + (int32_t)lround(a->x * width),
	                      p->pixels.top + (int32_t)lround(a->y * height),
	                      p->pixels.left + (int32_t)lround((a->x + a->width) * width),
	                      p->pixels.top + (int32_t)lround((a->y + a->height) * height)};
	draw_list_stroke_rounded_rect(p->rec, face, (int32_t)lroundf(5.0f * p->scale), 3.0f * p->scale,
	                              ui_color_draw(face_moment_color));
}

static void forget_face_outline(void)
{
	state.face_outlined_item = 0;
	ui_update(&state.block.view, ID_MEDIA_VIDEO);
}

/* Purpose: shows the outline once the video stands where the face is, and ends it as the video plays or moves. */
static void settle_face_outline(const df_view_state* s)
{
	if (state.face_outlined_item == 0)
	{
		return;
	}
	const df_display_state* d = s != NULL ? s->display : NULL;
	if (d == NULL || d->item1_key != state.face_outlined_item)
	{
		forget_face_outline();
		return;
	}
	const uint64_t since = df_now_ms() - state.face_outlined_at;
	const double pos = df_display_state_playback_position(d, df_av_now());
	const double wanted = (double)state.face_outlined.frame_ms / 1000.0;
	const bool playing = df_display_state_is_playing_media(d);
	if (!playing && fabs(pos - wanted) < 0.25 && (state.face_outlined_pos < 0.0 || since < 1000))
	{
		if (state.face_outlined_pos != pos)
		{
			state.face_outlined_pos = pos;
			ui_update(&state.block.view, ID_MEDIA_VIDEO);
		}
	}
	else
	{
		const bool there = state.face_outlined_pos >= 0.0;
		const bool moved = there && fabs(pos - state.face_outlined_pos) > 0.001;
		if (since > (there || playing ? 1000u : 5000u) && (playing || moved || !there))
		{
			forget_face_outline();
		}
	}
}

bool df_view_items_face_is_outlined_for_tests(void)
{
	return state.face_outlined_item != 0;
}

uint32_t df_view_items_face_times_for_tests(uint32_t i, uint32_t* out_first_ms, uint32_t* out_last_ms)
{
	const df_item_face_cell* cell = &state.block.face_cells[i];
	*out_first_ms = cell->seen_count > 0 ? cell->seen[0].start : 0;
	*out_last_ms = cell->seen_count > 0 ? cell->seen[cell->seen_count - 1].end : 0;
	return cell->seen_count;
}

/* Purpose: a second click on a face soon after the first takes the video to where its picture is from, and pauses it
   there. The two clicks between them leave the face selected or not, as it was. */
static void go_to_face_clicked_twice(df_view_state* s, uint64_t index)
{
	enum
	{
		SECOND_CLICK_MS = 500
	};
	if (index >= state.block.faces.count)
	{
		return;
	}
	const df_face_spot spot = state.block.face_cells[index].spot;
	const uint64_t now = df_now_ms();
	const bool twice = same_face_spot(&spot, &state.face_clicked) && now - state.face_clicked_at < SECOND_CLICK_MS;
	state.face_clicked = spot;
	state.face_clicked_at = twice ? 0 : now;
	if (!twice || !spot.has_frame_ms || s == NULL || s->display == NULL || s->display->session == NULL ||
	    s->display->item1_key != state.faces_item)
	{
		return;
	}
	df_view_state_stop(s); /* without its changing whether clips play by themselves */
	/* A little on, so that it is this frame that shows and not the one before. */
	df_av_player_seek(s->player, s->display->session, (double)spot.frame_ms / 1000.0 + 0.0005, false);
	state.face_outlined = spot;
	state.face_outlined_item = s->display->item1_key;
	state.face_outlined_at = now;
	state.face_outlined_pos = -1.0;
	df_frame_invalidate_view(DF_VIEW_INVALID_MEDIA_ELEMENTS);
}

void df_view_items_press_face_for_tests(df_view_state* s, uint64_t index)
{
	pick_face(index, false);
	go_to_face_clicked_twice(s, index);
}

/* Purpose: lists the faces face search found in the one item shown, whom each is or that it needs a name, or says that
   there are none or that the item has not been read. Called as a video plays, so what has not changed is left alone. */
static void sync_item_faces(df_view_state* s)
{
	/* A closed view keeps no changes to what it shows, so nothing may be noted as listed before it is open again. */
	if (!ui_view_shown(&state.block.view))
	{
		return;
	}
	const bool one = s->display != NULL && df_display_state_is_one(s->display);
	const df_item* item = one ? df_listing_find(&s->listing, s->display->item1_key) : NULL;
	df_face_search* fs = s->item_index != NULL ? s->item_index->faces : NULL;
	const bool video = item != NULL && item->ft != NULL && item->ft->group == &df_file_group_video;
	const bool photo = item != NULL && item->ft != NULL && item->ft->group == &df_file_group_photo;
	if (fs == NULL || (!video && !photo) || !df_face_search_is_enabled(fs))
	{
		if (state.faces_item != 0)
		{
			clear_face_cells(s);
			state.faces_item = 0;
		}
		ui_show(&state.block.view, ID_FACES_SECTION, false);
		return;
	}

	const df_face_store* store = df_faces_active_store();
	const df_overview* overview = df_faces_active_overview();
	const uint64_t generation = df_face_book_generation(&fs->book);
	const bool editable = df_face_search_can_change_book(fs);
	if (state.faces_item != item->key || state.faces_store != store || state.faces_overview != overview ||
	    state.faces_book_generation != generation || state.faces_editable != editable)
	{
		df_kept_face_tile kept[DF_MAX_ITEM_FACES];
		const uint32_t kept_count = state.faces_item == item->key ? take_face_tiles(kept) : 0;
		if (state.faces_book_generation != generation && state.faces_spent)
		{
			state.faces_spent = false;
			for (uint32_t i = 0; i < kept_count; ++i)
			{
				kept[i].ticked = false; /* what they were ticked for is done */
			}
		}
		if (state.faces_book_generation != generation || state.faces_item != item->key)
		{
			state.faces_said[0] = state.faces_say_new ? state.faces_said[0] : '\0';
			state.faces_say_new = false;
		}
		clear_face_cells(s);
		state.faces_item = item->key;
		state.faces_store = store;
		state.faces_overview = overview;
		state.faces_book_generation = generation;
		state.faces_editable = editable;

		uint8_t path_buf[DF_PATH_CAP];
		const dd_string path = df_item_path(item, dd_slice_of(path_buf, sizeof path_buf));
		uint32_t run = 0;
		const bool read = store != NULL && df_face_store_find(store, path, &run);
		df_array faces;
		df_array_init(&faces, sizeof(df_face_on_picture));
		if (read)
		{
			const dd_status listed = df_faces_on_picture(store, overview, &fs->book, path, &faces);
			if (listed != DD_OK)
			{
				df_log(df_cs("item faces"), dd_status_name(listed));
			}
		}
		const uint32_t unnamed = order_item_faces(&faces);
		const uint32_t count = (uint32_t)df_min_size(faces.count, DF_MAX_ITEM_FACES);
		df_face_spot spots[DF_MAX_ITEM_FACES];
		bool cut[DF_MAX_ITEM_FACES];
		for (uint32_t i = 0; i < count; ++i)
		{
			const df_face_on_picture* face = (const df_face_on_picture*)df_array_at(&faces, i);
			df_item_face_cell* cell = &state.block.face_cells[i];
			fill_face_cell(cell, face);
			cell->spot = spots[i] = df_face_spot_of(store, face->face);
			cut[i] = !give_face_tile(cell, kept, kept_count);
		}
		for (uint32_t i = 0; i < kept_count; ++i)
		{
			if (kept[i].texture.generation != 0 && s->textures != NULL)
			{
				draw_textures_remove(s->textures, kept[i].texture);
			}
		}
		df_array_free(&faces);
		state.block.faces.count = count;
		if (video && read)
		{
			fill_face_times(store, run);
		}
		const uint32_t turn = sys_atomic_load_u32(&state.faces_turn) & 0xFFFFFFu;
		for (uint32_t first = 0; first < count;)
		{
			if (!cut[first])
			{
				++first;
				continue;
			}
			uint32_t run_of = 1;
			while (first + run_of < count && run_of < DF_FACE_TILES_MAX && cut[first + run_of])
			{
				++run_of;
			}
			df_cut_face_tiles(s, spots + first, run_of, DF_ITEM_FACE_EDGE, show_face_tiles,
			                  (void*)(uintptr_t)(((uint64_t)turn << 8) | first), &state.faces_turn);
			first += run_of;
		}

		const bool reads = video ? df_face_search_reads_videos(fs) : df_face_search_reads_photos(fs);
		df_text_copy(dd_slice_of(state.block.faces_note_buf, sizeof state.block.faces_note_buf),
		             df_tt(read ? DF_T_FACES_NONE_IN_ITEM : DF_T_FACES_ITEM_NOT_READ));
		ui_show(&state.block.view, ID_FACES_NOTE, count == 0);
		sync_faces_title(unnamed);
		sync_faces_buttons();
		sync_named_people(&fs->book, path);
		ui_update(&state.block.view, ID_FACES_NOTE);
		ui_update(&state.block.view, ID_FACES_CELLS);
		ui_update(&state.block.view, ID_FACES_MARKS);
		ui_show(&state.block.view, ID_FACES_SECTION, read || (reads && (item->flags & DF_ITEM_IN_COLLECTION) != 0));
	}
	df_overview_release(overview);
	df_face_store_release(store);
}

enum
{
	FACE_PRESS_MS = 400
};

/* Purpose: does what a face's button says, unless what it was drawn for has been replaced since. */
static void press_face_button(df_view_state* s, uint32_t id, uint64_t index)
{
	const uint32_t turn = sys_atomic_load_u32(&state.faces_turn);
	sync_item_faces(s);
	if (turn != sys_atomic_load_u32(&state.faces_turn) || index >= state.block.faces.count || !state.faces_editable)
	{
		return;
	}
	df_item_face_cell* cell = &state.block.face_cells[index];
	/* A face just settled goes to the end, and the next takes its place: a second click of one press is not for that. */
	const uint64_t now = df_now_ms();
	const bool again = now - state.face_pressed_at < (uint64_t)FACE_PRESS_MS + state.face_press_held_ms &&
	                   index == state.face_pressed_place && id == state.face_pressed_button &&
	                   cell->face != state.face_pressed;
	state.face_pressed_at = now;
	state.face_pressed_place = index;
	state.face_pressed_button = id;
	if (again)
	{
		return;
	}
	state.face_pressed = cell->face;
	state.faces_spent = false; /* it is this face's alone: the others selected stay so */
	if (id != ID_FACE_NAME)
	{
		cell->pick.checked = 0;
	}
	switch (id)
	{
	case ID_FACE_CONFIRM: (void)df_place_picture_face(s, cell->face, DF_FACE_ACTION_ASSIGN); break;
	case ID_FACE_REJECT: (void)df_place_picture_face(s, cell->face, DF_FACE_ACTION_REJECT); break;
	case ID_FACE_HIDE: (void)df_place_picture_face(s, cell->face, DF_FACE_ACTION_HIDE); break;
	case ID_FACE_NOT_A_FACE: (void)df_place_picture_face(s, cell->face, DF_FACE_ACTION_NOT_A_FACE); break;
	default:
		df_name_picture_face(s, cell->face, cell->offered ? DF_PICTURE_NAMING_SOMEONE_ELSE : DF_PICTURE_NAMING_ANYONE,
		                     false, NULL, NULL);
		break;
	}
	sync_item_faces(s);
}

/* Purpose: the face below the item whose menu is open, or NULL once it is no longer listed. */
static df_item_face_cell* menu_face_cell(void)
{
	for (uint32_t i = 0; i < state.block.faces.count; ++i)
	{
		if (same_face_spot(&state.block.face_cells[i].spot, &state.menu_face))
		{
			return &state.block.face_cells[i];
		}
	}
	return NULL;
}

/* Purpose: opens the menu of the face at point, in the view's dips. Returns whether there is one there. */
static bool open_face_menu(ld_pointf point)
{
	if (!state.shown || !ld_rectf_contains(state.block.media_scroll.control.bounds, point))
	{
		return false;
	}
	for (uint32_t i = 0; i < state.block.faces.count; ++i)
	{
		if (ld_rectf_contains(state.block.face_cells[i].box.control.bounds, point))
		{
			state.menu_face = state.block.face_cells[i].spot;
			const dd_status result = ui_menu_show(&state.block.view, DF_MENU_FACE, ID_FACES_CELLS, 0, point);
			if (result != DD_OK)
			{
				df_log(df_cs("face menu"), dd_status_name(result));
			}
			return true;
		}
	}
	return false;
}

/* Purpose: what the menu of a face offers: what its buttons do, and taking a confirmed name off it. */
static void reply_face_choices(ui_reply* reply)
{
	const df_item_face_cell* cell = menu_face_cell();
	if (cell == NULL)
	{
		return;
	}
	char not_buf[DF_LINE_CAP];
	const dd_string not_them = df_format1(df_tt(DF_T_FACES_NOT_PERSON_FMT), df_cs(cell->name_text),
	                                      dd_slice_of(not_buf, sizeof not_buf));
	const struct
	{
		ui_choice choice;
		bool offered;
	} choices[] = {
		{{.text = df_tt(DF_T_FACES_NAME_FACE), .icon = DF_ICON_RENAME, .command = DF_FACE_DO_NAME}, true},
		{{.text = df_tt(DF_T_BUTTON_CONFIRM), .icon = DF_ICON_CHECK, .command = DF_FACE_DO_CONFIRM}, cell->offered},
		{{.text = df_tt(DF_T_COMMAND_FACE_CLEAR_NAME), .icon = DF_ICON_PERSON, .command = DF_FACE_DO_CLEAR_NAME},
	     cell->named && !cell->offered},
		{{.text = not_them, .icon = DF_ICON_REMOVE2, .command = DF_FACE_DO_REJECT}, cell->named},
		{{.text = df_tt(DF_T_COMMAND_FACE_HIDE), .icon = DF_ICON_CANCEL, .command = DF_FACE_DO_HIDE}, true},
		{{.text = df_tt(DF_T_COMMAND_FACE_NOT_A_FACE), .icon = DF_ICON_BLOCK, .command = DF_FACE_DO_NOT_A_FACE}, true}};
	for (size_t i = 0; i < sizeof choices / sizeof choices[0]; ++i)
	{
		if (choices[i].offered)
		{
			ui_choice choice = choices[i].choice;
			choice.flags = state.faces_editable ? 0u : (uint32_t)UI_CHOICE_DISABLED;
			(void)ui_reply_choice(reply, &choice);
		}
	}
}

static void choose_from_face_menu(df_view_state* s, uint32_t command)
{
	const df_item_face_cell* cell = menu_face_cell();
	if (s == NULL || cell == NULL)
	{
		return;
	}
	const uint64_t index = (uint64_t)(cell - state.block.face_cells);
	state.face_pressed_at = 0; /* not the second click of a button's press */
	switch (command)
	{
	case DF_FACE_DO_NAME: press_face_button(s, ID_FACE_NAME, index); break;
	case DF_FACE_DO_CONFIRM: press_face_button(s, ID_FACE_CONFIRM, index); break;
	case DF_FACE_DO_REJECT: press_face_button(s, ID_FACE_REJECT, index); break;
	case DF_FACE_DO_HIDE: press_face_button(s, ID_FACE_HIDE, index); break;
	case DF_FACE_DO_NOT_A_FACE: press_face_button(s, ID_FACE_NOT_A_FACE, index); break;
	default:
		if (state.faces_editable)
		{
			(void)df_place_picture_face(s, cell->face, DF_FACE_ACTION_UNASSIGN);
			sync_item_faces(s);
		}
		break;
	}
}

/* Purpose: names or confirms the faces ticked, or all of them, as one change. */
static void press_faces_button(df_view_state* s, bool confirming)
{
	const uint32_t turn = sys_atomic_load_u32(&state.faces_turn);
	sync_item_faces(s);
	uint32_t faces[DF_MAX_ITEM_FACES];
	const uint32_t count = face_targets(confirming, faces);
	if (turn != sys_atomic_load_u32(&state.faces_turn) || count == 0 || !state.faces_editable)
	{
		return;
	}
	state.faces_spent = true;
	if (confirming)
	{
		(void)df_confirm_picture_faces(s, (dd_view_u32){faces, count});
	}
	else
	{
		df_name_picture_faces(s, (dd_view_u32){faces, count});
	}
	sync_item_faces(s);
}

/* Purpose: adds someone to the item shown by name alone, opens everything of one added, or takes one off. */
static void press_named_button(df_view_state* s, uint32_t id, uint64_t index)
{
	const df_item* item = s->display != NULL ? df_listing_find(&s->listing, s->display->item1_key) : NULL;
	if (item == NULL || item->key != state.faces_item)
	{
		return;
	}
	uint8_t path_buf[DF_PATH_CAP];
	const dd_string path = df_item_path(item, dd_slice_of(path_buf, sizeof path_buf));
	if (id == ID_FACES_ADD_PERSON)
	{
		df_add_person_to_file(s, path);
		return;
	}
	if (index >= state.block.faces_named.count)
	{
		return;
	}
	const dd_string name = df_intern(df_cs(state.block.named_people[index].name_text));
	if (id == ID_FACES_NAMED_PERSON)
	{
		df_search search;
		df_search_init(&search);
		(void)df_search_add_prop_text(&search, DF_PROP_PERSON, name);
		(void)df_view_state_open(s, &search, (dd_view_string){NULL, 0});
		return;
	}
	df_book_edit edit;
	df_book_edit_init(&edit);
	(void)df_face_book_name_file(&s->item_index->faces->book, path, name, false, &edit);
	df_book_edit_free(&edit);
	sync_item_faces(s);
}

/* Purpose: what a button on a face, or one for several, does, in a sentence. */
static df_text_id face_button_tip(uint32_t id)
{
	switch (id)
	{
	case ID_FACE_CONFIRM: return DF_T_FACES_TIP_CONFIRM;
	case ID_FACE_REJECT: return DF_T_FACES_TIP_REJECT;
	case ID_FACE_NAME: return DF_T_FACES_TIP_NAME;
	case ID_FACE_HIDE: return DF_T_FACES_TIP_HIDE;
	case ID_FACE_NOT_A_FACE: return DF_T_FACES_TIP_NOT_A_FACE;
	case ID_FACE_TICK: return DF_T_FACES_TIP_TICK;
	case ID_FACES_NAME_ALL: return state.faces_ticked ? DF_T_FACES_TIP_NAME_TICKED : DF_T_FACES_TIP_NAME_EVERY;
	case ID_FACES_CONFIRM_ALL: return state.faces_ticked ? DF_T_FACES_TIP_CONFIRM_TICKED : DF_T_FACES_TIP_CONFIRM_EVERY;
	case ID_FACES_ADD_PERSON: return DF_T_FACES_TIP_ADD_PERSON;
	case ID_FACES_NAMED_PERSON: return DF_T_FACES_TIP_NAMED_ONLY;
	case ID_FACES_NAMED_REMOVE: return DF_T_FACES_TIP_REMOVE_PERSON;
	default: return (df_text_id)0;
	}
}

static dd_string face_button_name(uint32_t id, uint64_t index)
{
	switch (id)
	{
	case ID_FACE_CONFIRM: return df_tt(DF_T_BUTTON_CONFIRM);
	case ID_FACE_REJECT: return df_tt(DF_T_FACES_REJECT);
	case ID_FACE_NAME: return df_tt(DF_T_FACES_NAME_FACE);
	case ID_FACE_HIDE: return df_tt(DF_T_COMMAND_FACE_HIDE);
	case ID_FACE_NOT_A_FACE: return df_tt(DF_T_COMMAND_FACE_NOT_A_FACE);
	case ID_FACES_NAME_ALL: return df_cs(state.block.faces_name_all_buf);
	case ID_FACES_CONFIRM_ALL: return df_cs(state.block.faces_confirm_all_buf);
	case ID_FACES_ADD_PERSON: return df_tt(DF_T_FACES_ADD_PERSON);
	case ID_FACES_NAMED_REMOVE: return df_tt(DF_T_FACES_REMOVE_PERSON);
	case ID_FACES_NAMED_PERSON:
		return index < state.block.faces_named.count ? df_cs(state.block.named_people[index].name_text)
		                                             : df_string_empty();
	default:
		return index < state.block.faces.count ? df_cs(state.block.face_cells[index].name_text) : df_string_empty();
	}
}

void df_view_items_faces_changed(df_view_state* s)
{
	if (s != NULL && state.model == s)
	{
		sync_item_faces(s);
	}
}

static void sync_media_pane(df_view_state* s)
{
	df_display_state* d = s->display;
	const bool zoomed = df_display_is_zoom_mode(d) || (d != NULL && d->comparing);
	state.block.root_switch.shown = zoomed ? 1u : 0u;
	ui_update(&state.block.view, ID_ROOT_SWITCH);

	if (zoomed)
	{
		df_c64_picture_clear(&state.c64_picture, &state.block.view, ID_MEDIA_C64_FRAME);
		df_media_monitor_clear(&state.monitor);
		sync_pictures(s, d, true);
		return;
	}
	df_zoom_nav_clear(&state.zoom_nav, &state.block.zoom_viewer);

	const df_media_presentation pres = df_classify_media_presentation(s, d, false);
	if (state.active_monitor_kind != (uint32_t)pres.kind)
	{
		df_media_monitor_clear(&state.monitor);
	}
	state.active_monitor_kind = (uint32_t)pres.kind;
	if (pres.kind != DF_MEDIA_PRES_C64_RUNNING)
	{
		df_c64_picture_clear(&state.c64_picture, &state.block.view, ID_MEDIA_C64_FRAME);
	}

	switch (pres.kind)
	{
	case DF_MEDIA_PRES_COMPARISON:
		if (!pres.picture)
		{
			state.block.media_switch.shown = 0u;
			break;
		}
		/* fall through */
	case DF_MEDIA_PRES_PHOTO:
		state.block.media_switch.shown = 1u;
		sync_pictures(s, d, false);
		break;
	case DF_MEDIA_PRES_VIDEO:
		state.block.media_switch.shown = 2u;
		df_view_items_video_frame_changed(d);
		break;
	case DF_MEDIA_PRES_COLLAGE:
		state.block.media_switch.shown = 3u;
		state.block.media_collage.updates += 1;
		ui_update(&state.block.view, ID_MEDIA_COLLAGE);
		break;
	case DF_MEDIA_PRES_SID:
	case DF_MEDIA_PRES_TRACKER:
	case DF_MEDIA_PRES_AUDIO:
	case DF_MEDIA_PRES_C64_CARTRIDGE:
	case DF_MEDIA_PRES_C64_DISK:
		state.block.media_switch.shown = 4u;
		(void)fit_items_monitor();
		state.block.media_monitor.wants = UI_CANVAS_POINTER | UI_CANVAS_HOVER | UI_CANVAS_WHEEL | UI_CANVAS_STEP |
		                                  UI_CANVAS_SNAPSHOT;
		state.block.media_monitor.updates += 1;
		ui_update(&state.block.view, ID_MEDIA_MONITOR);
		break;
	case DF_MEDIA_PRES_C64_RUNNING:
		state.block.media_switch.shown = 5u;
		state.block.media_c64_controls.wants = UI_CANVAS_POINTER | UI_CANVAS_HOVER | UI_CANVAS_KEYS | UI_CANVAS_TEXT |
		                                       UI_CANVAS_STEP | UI_CANVAS_SNAPSHOT;
		(void)df_c64_picture_sync(&state.c64_picture, &state.block.view, ID_MEDIA_C64_FRAME, d);
		state.block.media_c64_controls.updates += 1;
		ui_update(&state.block.view, ID_MEDIA_C64_CONTROLS);
		break;
	case DF_MEDIA_PRES_NONE:
	case DF_MEDIA_PRES_ARCHIVE:
	case DF_MEDIA_PRES_DOCUMENT: state.block.media_switch.shown = 0u; break;
	}
	ui_show(&state.block.view, ID_MEDIA_SWITCH, state.block.media_switch.shown != 0);
	ui_update(&state.block.view, ID_MEDIA_SWITCH);

	/* Video transport & scrubber */
	const df_selection_status_result st = df_view_state_selection_status(s);
	const bool compare_video = d != NULL && d->is_compare_video;
	const bool show_transport = d != NULL && (st.can_play_media || compare_video);
	if (show_transport)
	{
		state.block.video_play_pause.icon = st.is_playing ? DF_ICON_PAUSE : DF_ICON_PLAY;
		const double pos = df_display_playback_pos(d);
		const double dur = df_display_playback_duration(d);
		double tracks[2] = {0};
		if (compare_video)
		{
			df_display_state_compare_video_durations(d, s, tracks);
		}
		const double length = compare_video ? fmax(tracks[0], tracks[1]) : dur;
		set_video_times(compare_video ? length * d->compare_video_pos / 1000.0 : pos, length);
		for (size_t i = 0; i < 2; ++i)
		{
			state.block.video_scrubber.track_fraction[i] = length > 0.0 ? (float)(tracks[i] / length) : 0.0f;
		}
		if (state.block.video_scrubber.dragging == 0)
		{
			state.block.video_scrubber.value = compare_video ? (double)d->compare_video_pos
			                                   : dur > 0.0   ? df_clamp_f64((pos / dur) * 1000.0, 0.0, 1000.0)
			                                                 : 0.0;
		}
		ui_enable(&state.block.view, ID_VIDEO_SCRUBBER, compare_video || df_display_state_can_seek_steps(d));
		ui_update(&state.block.view, ID_VIDEO_TRANSPORT);
	}
	ui_show(&state.block.view, ID_VIDEO_PLAY_PAUSE, !compare_video);
	ui_show(&state.block.view, ID_VIDEO_OPTIONS, !compare_video);
	ui_show(&state.block.view, ID_VIDEO_FULL_SCREEN, !compare_video);
	ui_show(&state.block.view, ID_VIDEO_TRANSPORT, show_transport);

	/* Selection form heading */
	if (d != NULL && df_display_is_comparison(d))
	{
		df_text_copy(dd_slice_of(state.block.selection_form_title_buf, sizeof state.block.selection_form_title_buf),
		             df_tt(DF_T_COMPARING_FILES));
		ui_show(&state.block.view, ID_SELECTION_FORM_TITLE, true);
		state.block.compare_pin_a.checked = s->pin_item_key == d->item1_key ? 1u : 0u;
		state.block.compare_pin_b.checked = s->pin_item_key == d->item2_key ? 1u : 0u;
		ui_update(&state.block.view, ID_COMPARE_PIN_A);
		ui_update(&state.block.view, ID_COMPARE_PIN_B);
		df_text_copy(dd_slice_of(state.block.compare_equality_buf, sizeof state.block.compare_equality_buf),
		             df_display_comparison_equality_text(s, d));
		ui_show(&state.block.view, ID_COMPARE_ACTIONS, true);
		ui_update(&state.block.view, ID_COMPARE_EQUALITY);
	}
	else if (d != NULL && !df_item_set_is_empty(&s->selected) && !df_display_state_is_one(d))
	{
		df_text_copy(dd_slice_of(state.block.selection_form_title_buf, sizeof state.block.selection_form_title_buf),
		             df_tt(DF_T_SELECTION_SUMMARY_TITLE));
		ui_show(&state.block.view, ID_SELECTION_FORM_TITLE, true);
		ui_show(&state.block.view, ID_COMPARE_ACTIONS, false);
	}
	else
	{
		ui_show(&state.block.view, ID_SELECTION_FORM_TITLE, false);
		ui_show(&state.block.view, ID_COMPARE_ACTIONS, false);
	}

	sync_selection_properties(s);
	ui_update(&state.block.view, ID_SELECTION_FORM_TITLE);
	ui_show(&state.block.view, ID_SELECTION_PANEL, d != NULL && !df_item_set_is_empty(&s->selected));
	sync_description(s);
	sync_item_faces(s);

	/* Below-panel document / listing */
	if (pres.has_below_document || pres.has_below_listing || pres.has_below_bank)
	{
		state.block.below_switch.shown = pres.has_below_document ? 1u : 3u;
		ui_show(&state.block.view, ID_BELOW_SECTION, true);
		ui_update(&state.block.view, ID_BELOW_SECTION);
	}
	else
	{
		ui_show(&state.block.view, ID_BELOW_SECTION, false);
	}

	/* Verbose metadata toggle */
	const bool has_verbose = df_display_is_one(d) && df_display_has_verbose_metadata(d);
	sync_verbose_rows(has_verbose && df_setting()->verbose_metadata ? d : NULL);
	if (has_verbose)
	{
		df_text_copy(dd_slice_of(state.block.verbose_toggle_buf, sizeof state.block.verbose_toggle_buf),
		             df_tt(df_setting()->verbose_metadata ? DF_T_HIDE_VERBOSE_METADATA : DF_T_SHOW_VERBOSE_METADATA));
		ui_show(&state.block.view, ID_VERBOSE_PANEL, df_setting()->verbose_metadata && state.verbose_rows.count > 0);
		ui_show(&state.block.view, ID_VERBOSE_SECTION, true);
		ui_update(&state.block.view, ID_VERBOSE_TOGGLE);
	}
	else
	{
		ui_show(&state.block.view, ID_VERBOSE_SECTION, false);
	}
}

static void items_end_comparison(df_view_state* s)
{
	s->display->comparing = false;
	sync_media_pane(s);
	(void)ui_focus(&state.block.view, ID_MEDIA_VIEWER);
	df_frame_invalidate_view(DF_VIEW_INVALID_APP_LAYOUT | DF_VIEW_INVALID_TOOLTIP);
}

/* Escape out of clips that were opened from the Duplicates page goes back to the page. */
static bool escape_to_duplicates(df_view_state* s)
{
	/* What the picture or the listing is in the middle of goes first. */
	const df_display_state* d = s->display;
	const bool busy = s->is_full_screen || (d != NULL && d->comparing) || !df_filter_is_empty(&s->filter) ||
	                  (d != NULL && (d->c64 != NULL || df_display_state_is_playing_slideshow(d) ||
	                                 df_display_state_is_zoom_mode(d)));
	return !busy && df_duplicates_return(s);
}

static bool items_cancel_comparison(df_view_state* s)
{
	if (s == NULL || s->display == NULL || !s->display->comparing)
	{
		return false;
	}
	ui_view* view = &state.block.view;
	items_end_comparison(s);
	if (view->window != NULL && view->capture == ID_MEDIA_VIEWER)
	{
		const ui_input lost = {.kind = UI_IN_CAPTURE_LOST};
		(void)ui_window_input(view->window, &lost);
	}
	return true;
}

static void items_comparison_pointer(df_view_state* s, ui_view* view, const ui_input* in)
{
	const ld_rectf b = state.block.media_viewer.control.bounds;
	df_display_state* d = s != NULL ? s->display : NULL;
	if (in->kind == UI_IN_POINTER_MOVE || in->kind == UI_IN_POINTER_DOWN)
	{
		state.compare_pointer = (ld_pointf){in->at.x + b.x + view->bounds.x, in->at.y + b.y + view->bounds.y};
	}
	if (d != NULL && d->comparing)
	{
		if (in->kind == UI_IN_CAPTURE_LOST || (in->kind == UI_IN_POINTER_UP && in->button == UI_POINTER_LEFT))
		{
			items_end_comparison(s);
		}
		else if (in->kind == UI_IN_POINTER_MOVE)
		{
			state.block.zoom_viewer.split = compare_split_at(view, &state.block.zoom_viewer);
			ui_update(view, ID_ZOOM_VIEWER);
		}
	}
	else if (in->kind == UI_IN_POINTER_DOWN && in->button == UI_POINTER_LEFT && d != NULL &&
	         state.block.media_viewer.overlay && !df_display_is_zoom_mode(d))
	{
		/* The fitted viewer still owns capture while the full-client viewer shows the split. */
		d->comparing = true;
		df_display_state_stop_slideshow(d);
		sync_media_pane(s);
		(void)ui_focus(view, ID_ZOOM_VIEWER);
		df_frame_invalidate_view(DF_VIEW_INVALID_APP_LAYOUT | DF_VIEW_INVALID_TOOLTIP);
	}
	else
	{
		ui_update(view, ID_MEDIA_VIEWER);
	}
}

static void items_paint_compare_gap(const ui_view* view, const ui_paint_event* p)
{
	const ui_viewer_state* v = &state.block.media_viewer;
	const ld_rectf gap = compare_gap(v->control.bounds);
	const ld_pointf at = {state.compare_pointer.x - view->bounds.x, state.compare_pointer.y - view->bounds.y};
	if (v->hold_hot && ld_rectf_contains(gap, at))
	{
		const float y = (float)p->pixels.top + gap.height * p->scale / 5.0f;
		const float x = ((float)p->pixels.left + (float)p->pixels.right) * 0.5f;
		const ld_rect px = {(int32_t)items_round_px(x - p->scale), (int32_t)items_round_px(y),
		                    (int32_t)items_round_px(x + p->scale), (int32_t)items_round_px(y + gap.height * p->scale)};
		ui_theme defaults;
		const ui_app_def* tables = ui_window_tables(view->window);
		const ui_theme* theme = tables != NULL ? tables->theme : NULL;
		if (theme == NULL)
		{
			ui_theme_defaults(true, &defaults);
			theme = &defaults;
		}
		draw_list_fill_rect(p->rec, px, ui_color_draw(theme->accent));
	}
}

/* ---- Collage & monitor canvas painting ----------------------------------------------------------------------- */

/* The selection's pictures as a collage, as the C++ images_control2 laid them out: as many cells as the area holds at
   96 dips or more each (6 to DF_DISPLAY_MAX_SURFACES), shaped by the pictures (df_layout_collage), each picture cut to
   fill its cell, a cell that counts what does not fit, and the pin's badge on the first cell when the pinned item
   leads. */
void df_view_items_paint_collage(const ui_paint_event* p, df_view_state* s)
{
	df_display_state* d = s->display;
	if (d == NULL)
	{
		return;
	}
	const ld_rect r = p->pixels;
	const int32_t pad = (int32_t)lroundf((float)DF_COLLAGE_PADDING * p->scale);
	const ld_rect bounds = {r.left + pad, r.top + pad, r.right - pad, r.bottom - pad};
	const int32_t bw = bounds.right - bounds.left;
	const int32_t bh = bounds.bottom - bounds.top;
	if (bw <= 0 || bh <= 0)
	{
		return;
	}

	const bool show_rotated = df_setting()->show_rotated;
	const size_t surface_count = d->surfaces.count;
	const int32_t minimum_cell = df_max_i32(1, (int32_t)lroundf(96.0f * p->scale));
	const size_t minimum_area = (size_t)minimum_cell * (size_t)minimum_cell;
	const size_t area_capacity = df_max_size(1u, ((size_t)bw * (size_t)bh) / minimum_area);
	const size_t cell_capacity = df_min_size(df_max_size(area_capacity, DF_COLLAGE_MIN_CELLS),
	                                         (size_t)DF_DISPLAY_MAX_SURFACES);
	const size_t visible_without_overflow = df_min_size(surface_count, cell_capacity);
	const bool has_overflow = d->selection_item_count > visible_without_overflow;
	const size_t shown = df_min_size(surface_count, cell_capacity - (has_overflow ? 1u : 0u));
	const size_t overflow = d->selection_item_count > shown ? d->selection_item_count - shown : 0u;

	ld_size dims[DF_DISPLAY_MAX_SURFACES];
	size_t dim_count = 0;
	for (size_t i = 0; i < shown; ++i)
	{
		const df_image* surface = *(const df_image* const*)df_array_at(&d->surfaces, i);
		ld_size dim = surface != NULL ? (ld_size){surface->pixels.width, surface->pixels.height} : (ld_size){256, 256};
		if (surface != NULL && show_rotated && dd_orientation_swaps_axes(surface->orientation))
		{
			dim = (ld_size){dim.height, dim.width};
		}
		dims[dim_count++] = dim;
	}
	if (has_overflow && dim_count < DF_DISPLAY_MAX_SURFACES)
	{
		dims[dim_count] = dim_count == 0 ? (ld_size){256, 256} : dims[dim_count - 1];
		dim_count += 1;
	}
	ld_rect cells[DF_DISPLAY_MAX_SURFACES];
	const size_t cell_count = df_layout_collage(bounds, (df_size_view){dims, dim_count},
	                                            (df_rect_slice){cells, DF_DISPLAY_MAX_SURFACES});
	const int32_t gutter = df_max_i32(1, (int32_t)lroundf(2.0f * p->scale));
	for (size_t i = 0; i < cell_count; ++i)
	{
		ld_rect* c = &cells[i];
		if (c->right - c->left > gutter * 2 && c->bottom - c->top > gutter * 2)
		{
			*c = (ld_rect){c->left + gutter, c->top + gutter, c->right - gutter, c->bottom - gutter};
		}
	}

	/* The textures are the display's, made again whenever their count is not the pictures': a set published after
	   the first paint is uploaded rather than drawn half against the shorter one. */
	draw_textures* textures = s->textures;
	if (textures != NULL && d->textures.count != surface_count)
	{
		df_display_free_collage_textures(d);
		for (size_t i = 0; i < surface_count; ++i)
		{
			const df_image* surface = *(const df_image* const*)df_array_at(&d->surfaces, i);
			draw_texture_ref ref = {0};
			if (surface != NULL)
			{
				ld_size size = {0, 0};
				if (thumb_put_upright(textures, surface, show_rotated, &ref, &size) != DD_OK)
				{
					ref = (draw_texture_ref){0};
				}
			}
			draw_texture_ref* slot = (draw_texture_ref*)df_array_push(&d->textures);
			if (slot != NULL)
			{
				*slot = ref;
			}
			else if (ref.generation != 0)
			{
				draw_textures_remove(textures, ref);
			}
		}
	}

	const size_t drawn = df_min_size(df_min_size(d->textures.count, shown), cell_count);
	for (size_t i = 0; i < drawn; ++i)
	{
		const draw_texture_ref tex = *(const draw_texture_ref*)df_array_at(&d->textures, i);
		const dd_image_view* view = tex.generation != 0 && textures != NULL ? draw_textures_get(textures, tex) : NULL;
		if (view == NULL || view->width <= 0 || view->height <= 0)
		{
			continue;
		}
		const ld_rect cell = cells[i];
		const bool flip = dd_orientation_swaps_axes(view->orientation);
		const double draw_w = (double)(flip ? cell.bottom - cell.top : cell.right - cell.left);
		const double draw_h = (double)(flip ? cell.right - cell.left : cell.bottom - cell.top);
		/* Cut to fill: the largest centred part of the picture with the cell's shape. */
		const double scale = fmax(draw_w / (double)view->width, draw_h / (double)view->height);
		const double src_w = draw_w / scale;
		const double src_h = draw_h / scale;
		const double src_x = ((double)view->width - src_w) / 2.0;
		const double src_y = ((double)view->height - src_h) / 2.0;
		const ld_rect src = {(int32_t)lround(src_x), (int32_t)lround(src_y), (int32_t)lround(src_x + src_w),
		                     (int32_t)lround(src_y + src_h)};
		const draw_sampler sampler = df_calc_sampler((ld_size){cell.right - cell.left, cell.bottom - cell.top},
		                                             (ld_size){src.right - src.left, src.bottom - src.top},
		                                             view->orientation, false, false);
		draw_list_image(p->rec, tex, cell, src, 0, 1.0f, sampler);
	}

	if (overflow > 0 && cell_count > shown)
	{
		/* With no cell beside it there is nothing for a "+N" to be more than, so while the pictures are still
		   decoding the cell names the whole selection, and becomes the remainder once they arrive. */
		const ld_rect cell = cells[shown];
		ui_theme theme;
		const ui_window* w = df_frame_window();
		const ui_theme* wt = w != NULL ? ui_window_tables(w)->theme : NULL;
		ui_theme_resolve(wt != NULL ? wt : &(ui_theme){.dark = 1}, &theme);
		char text_buf[64];
		dd_string text;
		if (shown == 0)
		{
			text = df_format_plural(DF_P_TITLE_ITEM_COUNT_FMT, (int64_t)d->selection_item_count, 0,
			                        dd_slice_of(text_buf, sizeof text_buf));
		}
		else
		{
			const int n = snprintf(text_buf, sizeof text_buf, "+%zu", overflow);
			text = dd_string_make((const uint8_t*)text_buf, n > 0 ? (size_t)n : 0u);
		}
		draw_list_fill_rect(p->rec, cell, ui_color_draw(theme.raised));
		draw_font font = 0;
		const draw_font_desc desc = {.family = df_cs("Segoe UI"), .size = 15.0f * p->scale, .weight = 400};
		draw_font_make(p->text, &desc, &font);
		const draw_text_layout* layout = NULL;
		if (font != 0 && text.len > 0 &&
		    draw_text_layout_build(p->text, p->scratch, font, DRAW_TEXT_SINGLE_LINE_CENTRE, text,
		                           cell.right - cell.left, cell.bottom - cell.top, &layout) == DD_OK &&
		    layout != NULL)
		{
			const int32_t y = cell.top + df_max_i32(0, (cell.bottom - cell.top - layout->extent.height) / 2);
			draw_list_text(p->rec, layout, (ld_point){cell.left, y}, ui_color_draw(theme.text),
			               (draw_highlight_view){NULL, 0});
		}
	}

	/* The pinned item always leads the collage, so its badge sits on the first cell: the pinned glyph on the orange
	   badge every pin mark has. */
	if (s->pin_item_key != 0 && shown > 0 && cell_count > 0 && d->collage_source_keys.count > 0 &&
	    *(const uint64_t*)df_array_at(&d->collage_source_keys, 0) == s->pin_item_key)
	{
		const ld_rect cell = cells[0];
		const int32_t icon = (int32_t)lroundf(16.0f * p->scale);
		const int32_t cxy = df_min_i32(icon * 3 / 2, df_min_i32(cell.right - cell.left, cell.bottom - cell.top));
		const ld_rect badge = {cell.left, cell.top, cell.left + cxy, cell.top + cxy};
		df_draw_pin_badge(p->rec, badge, 1.0f);
		draw_font icon_font = 0;
		const draw_font_desc icon_desc = {.family = df_cs("FluentSystemIcons-Resizable"),
		                                  .size = (float)icon,
		                                  .weight = 400};
		draw_font_make(p->text, &icon_desc, &icon_font);
		uint8_t glyph[8];
		const size_t glyph_len = txt_utf8_encode(DF_ICON_PINNED, dd_slice_of(glyph, sizeof glyph));
		const draw_text_layout* layout = NULL;
		if (icon_font != 0 && glyph_len > 0 &&
		    draw_text_layout_build(p->text, p->scratch, icon_font, DRAW_TEXT_SINGLE_LINE_CENTRE,
		                           dd_string_make(glyph, glyph_len), cxy, cxy, &layout) == DD_OK &&
		    layout != NULL)
		{
			const int32_t y = badge.top + df_max_i32(0, (cxy - layout->extent.height) / 2);
			draw_list_text(p->rec, layout, (ld_point){badge.left, y}, draw_color_rgba8(255, 255, 255, 255),
			               (draw_highlight_view){NULL, 0});
		}
	}
}

/* ---- View callback ------------------------------------------------------------------------------------------- */

static uint32_t items_folder_drop(df_view_state* s, const ui_event* e)
{
	const ui_drop* drop = &e->in.drop;
	const df_item* target = df_listing_find(&s->listing, e->item);
	if (!drop->local || df_frame_file_op_pending() || target == NULL || !df_item_is_folder(target) ||
	    drop->paths.len == 0 || drop->paths.len != df_item_set_count(&s->selected))
	{
		return UI_EFFECT_NONE;
	}
	const dd_string dest = df_item_path(target, dd_slice_of(state.drop_destination, sizeof state.drop_destination));
	if (dest.len == 0)
	{
		return UI_EFFECT_NONE;
	}
	for (size_t i = 0; i < drop->paths.len; ++i)
	{
		char path_buf[DF_PATH_CAP];
		const dd_string path = df_item_path(df_item_set_at(&s->selected, i), dd_slice_of(path_buf, sizeof path_buf));
		if (path.len == 0 || txt_icmp(path, drop->paths.p[i]) != 0 || txt_icmp(sys_path_folder(path), dest) == 0)
		{
			return UI_EFFECT_NONE;
		}
		for (dd_string parent = dest; parent.len != 0;)
		{
			if (txt_icmp(path, parent) == 0)
			{
				return UI_EFFECT_NONE;
			}
			const dd_string next = sys_path_folder(parent);
			if (next.len >= parent.len)
			{
				break;
			}
			parent = next;
		}
	}
	const bool copy = (drop->mods & (UI_MOD_CTRL | UI_MOD_META)) != 0;
	const uint32_t effect = drop->effects & (copy ? UI_EFFECT_COPY : UI_EFFECT_MOVE);
	if (effect == UI_EFFECT_NONE || e->type == UI_Q_DROP)
	{
		return effect;
	}
	const df_transfer_request request = {.dest = dest, .is_move = !copy, .collisions = DF_COLLISION_BLOCK_RUN};
	if (df_view_state_queue_selection_transfer(s, &request) != DD_OK)
	{
		char buf[DF_LINE_CAP];
		df_frame_set_status(df_tt(copy ? DF_T_COMMAND_COPY : DF_T_COMMAND_MOVE),
		                    df_format1(df_tt(DF_T_ERROR_CREATE_FILE_FAILED_FMT), dest, dd_slice_of(buf, sizeof buf)));
		return UI_EFFECT_NONE;
	}
	return effect;
}

static uint32_t items_view_fn(void* app, ui_view* view, const ui_event* e, ui_reply* reply);

/* Purpose: the pointer over Items' progress bar, which a canvas over the slider takes, because the slider would keep the
   wheel from scrolling the panel and draw a line at the pointer. A press and its moves seek as the slider's own do. */
static void timeline_input(df_view_state* s, ui_view* view, const ui_input* in)
{
	ui_slider_state* slider = &state.block.video_scrubber;
	const float width = slider->control.bounds.width;
	const bool left = in->button == UI_POINTER_LEFT;
	const float fraction = width > 0.0f ? (float)df_clamp_f64((double)in->at.x / (double)width, 0.0, 1.0) : 0.0f;
	if (in->kind == UI_IN_POINTER_DOWN && left && (slider->control.flags & UI_DISABLED) == 0)
	{
		slider->dragging = 1;
		/* The keyboard comes with the press, without the outline the slider would draw. */
		state.block.video_timeline.wants |= UI_CANVAS_KEYS;
		ui_focus(view, ID_VIDEO_TIMELINE);
	}
	if (slider->dragging == 0)
	{
		if (in->kind == UI_IN_POINTER_MOVE || in->kind == UI_IN_POINTER_LEAVE)
		{
			ui_event over = {.type = UI_EV_POINTER, .id = ID_VIDEO_TIMELINE, .in.input = *in};
			over.in.input.item_fraction = fraction;
			df_media_timeline_pointer(s, view, &over, slider);
		}
		return;
	}
	const bool done = in->kind == UI_IN_POINTER_UP && left;
	const bool lost = in->kind == UI_IN_CAPTURE_LOST;
	const double value = lost ? slider->value : round((double)fraction * 1000.0);
	if (value != slider->value || in->kind == UI_IN_POINTER_DOWN || done || lost)
	{
		slider->value = value;
		slider->dragging = done || lost ? 0 : 1;
		const ui_event moved = {
			.type = done || lost ? UI_EV_COMMIT : UI_EV_CHANGE, .id = ID_VIDEO_SCRUBBER, .in.number = value};
		(void)items_view_fn(NULL, view, &moved, NULL);
		ui_update(view, ID_VIDEO_SCRUBBER);
	}
}

/* Purpose: what the slider does with a key, for the canvas over it after a press. */
static bool timeline_key(ui_view* view, const ui_input* in)
{
	ui_slider_state* slider = &state.block.video_scrubber;
	if (in->kind != UI_IN_KEY_DOWN || (in->mods & UI_MOD_MASK) != 0 || (slider->control.flags & UI_DISABLED) != 0)
	{
		return false;
	}
	double value = slider->value;
	switch (in->key)
	{
	case UI_KEY_LEFT:
	case UI_KEY_DOWN: value -= 1.0; break;
	case UI_KEY_RIGHT:
	case UI_KEY_UP: value += 1.0; break;
	case UI_KEY_PAGE_DOWN: value -= 10.0; break;
	case UI_KEY_PAGE_UP: value += 10.0; break;
	case UI_KEY_HOME: value = 0.0; break;
	case UI_KEY_END: value = 1000.0; break;
	case UI_KEY_TAB: ui_focus(view, ID_VIDEO_SCRUBBER); return true;
	default: return false;
	}
	slider->value = df_clamp_f64(value, 0.0, 1000.0);
	const ui_event moved = {.type = UI_EV_COMMIT, .id = ID_VIDEO_SCRUBBER, .in.number = slider->value};
	(void)items_view_fn(NULL, view, &moved, NULL);
	ui_update(view, ID_VIDEO_SCRUBBER);
	return true;
}

/* Keeps what covers the bar between the panes over it. Invariant: called from a tick, since it changes the layout. */
static void place_edge_cover(void)
{
	const ld_rectf left = state.block.media_scroll.control.bounds;
	ui_theme theme;
	df_window_theme(&theme);
	ui_def* before = items_def_of(ID_ITEMS_EDGE_BEFORE);
	ui_def* cover = items_def_of(ID_ITEMS_EDGE_COVER);
	const int16_t at = (int16_t)df_clamp_i32((int32_t)lroundf(left.x + left.width), 0, INT16_MAX);
	const int16_t width = (int16_t)theme.metrics.splitter;
	if (left.width > 0.0f && (before->width != at || cover->width != width))
	{
		before->width = at;
		cover->width = width;
		ui_update(&state.block.view, ID_ITEMS_SPLIT);
	}
}

/* What the tiles keep of their rows (ui_tiles_state.rows_mem): the sections, then each position's cell, then the rows.
   Libdesktop has no call that says where a record lies. Invariant: these match its ui_items_row_section, ui_items_cell
   and ui_items_row; "Should mark the playing clip in the listing" fails where they stop to. */
typedef struct tiles_row_section
{
	uint32_t first_row;
	uint32_t row_count;
	float top;
	float bottom;
	size_t detail_fit;
} tiles_row_section;

typedef struct tiles_cell
{
	float x;
	float width;
} tiles_cell;

typedef struct tiles_row
{
	uint32_t first;
	uint32_t count;
	uint32_t section;
	float y;
	float height;
} tiles_row;

static playing_place tiles_place_of(const ui_tiles_state* t, uint32_t position)
{
	playing_place out = {0};
	const ui_binding* b = &t->items.binding;
	const size_t head = (size_t)t->row_section_count * sizeof(tiles_row_section);
	const size_t cells_size = (size_t)t->row_record_count * sizeof(tiles_cell);
	if (t->rows_mem == NULL || t->rows_valid == 0 || t->rows_generation != b->generation ||
	    position >= t->row_record_count ||
	    t->rows_mem_size < head + cells_size + (size_t)t->row_count * sizeof(tiles_row))
	{
		return out;
	}
	const uint8_t* mem = t->rows_mem;
	const tiles_row_section* sections = (const tiles_row_section*)(const void*)mem;
	const tiles_cell* cells = (const tiles_cell*)(const void*)(mem + head);
	const tiles_row* rows = (const tiles_row*)(const void*)(mem + head + cells_size);
	uint32_t low = 0;
	uint32_t high = t->row_count;
	while (low < high)
	{
		const uint32_t mid = low + (high - low) / 2;
		if (rows[mid].first + rows[mid].count <= position)
		{
			low = mid + 1;
		}
		else
		{
			high = mid;
		}
	}
	if (low < t->row_count && position >= rows[low].first)
	{
		const tiles_cell cell = cells[position];
		out = (playing_place){.tile = {cell.x, rows[low].y, cell.width, rows[low].height}, .found = true};
		return out;
	}
	for (uint32_t i = 0; i < b->section_count && i < t->row_section_count; ++i)
	{
		const ui_section* sec = &b->sections[i];
		if (position >= sec->first && position - sec->first < sec->count)
		{
			out = (playing_place){.tile = {0.0f, sections[i].top, t->rows_width, t->rows_heading},
			                      .closed = true,
			                      .found = true};
			break;
		}
	}
	return out;
}

/* Where the clip shown and playable lies among the tiles; not found where nothing plays or a filter leaves it out. */
static playing_place find_playing(const df_view_state* s)
{
	const ui_tiles_state* t = &state.block.tiles;
	const ui_binding* b = &t->items.binding;
	const df_display_state* d = s != NULL ? s->display : NULL;
	const uint64_t key = d != NULL && df_display_state_is_one(d) && df_display_state_can_play_media(d) ? d->item1_key : 0;
	if (key == 0 || state.bound_model != s || b->records == NULL)
	{
		return (playing_place){0};
	}
	if (state.playing_key != key || state.playing_generation != b->generation)
	{
		state.playing_last = state.playing_key == key ? state.playing_last : (playing_place){0};
		state.playing_key = key;
		state.playing_generation = b->generation;
		state.playing_position = UINT32_MAX;
		const uint32_t count = b->order != NULL ? b->order_count : b->count;
		for (uint32_t i = 0; i < count; ++i)
		{
			const df_item* item = df_listing_at_order(&s->listing, i);
			if (item != NULL && item->key == key)
			{
				state.playing_position = i;
				break;
			}
		}
	}
	if (state.playing_position == UINT32_MAX)
	{
		return (playing_place){0};
	}
	/* A preview's next frame has the tiles laid out again, and until they are they tell no place: it is where it was. */
	const playing_place at = tiles_place_of(t, state.playing_position);
	if (at.found)
	{
		state.playing_last = at;
	}
	return state.playing_last;
}

/* The map beside the tiles, in the tiles' dips, and how many of its dips one of the content's takes. Invariant: as the
   tiles' own map is scaled. */
static ld_rectf tiles_map(const ui_tiles_state* t, float* scale)
{
	const ld_rectf room = t->control.bounds;
	const float width = t->rows_width > 0.0f ? fmaxf(room.width - t->rows_width, 0.0f) : 0.0f;
	const float content = t->items.scroll.content.height;
	const float drawn = t->rows_width > 0.0f ? fminf(room.height, content * width / t->rows_width) : 0.0f;
	*scale = content > 0.0f ? drawn / content : 0.0f;
	return (ld_rectf){room.width - width, 0.0f, width, drawn};
}

/* Purpose: where on the map the playing clip's line is: at its very top for the first row, at its very bottom for the
   last, and in step with what the map draws between. */
static float playing_mark_y(const ui_tiles_state* t, const playing_place* at)
{
	float scale;
	const ld_rectf map = tiles_map(t, &scale);
	const float middle = at->tile.y + at->tile.height * 0.5f;
	const ui_binding* b = &t->items.binding;
	const uint32_t count = b->order != NULL ? b->order_count : b->count;
	const playing_place first = count > 0 ? tiles_place_of(t, 0) : (playing_place){0};
	const playing_place last = count > 0 ? tiles_place_of(t, count - 1) : (playing_place){0};
	const float from = first.tile.y + first.tile.height * 0.5f;
	const float to = last.tile.y + last.tile.height * 0.5f;
	if (!first.found || !last.found || to <= from)
	{
		return df_clamp_f32(middle * scale, 0.0f, map.height);
	}
	return df_clamp_f32((middle - from) / (to - from), 0.0f, 1.0f) * map.height;
}

/* Where what takes a press on the line starts: round the line, but inside the map. */
static float playing_press_y(const ui_tiles_state* t, const playing_place* at)
{
	float scale;
	const float room = tiles_map(t, &scale).height - (float)PLAYING_MARK_HEIGHT;
	return df_clamp_f32(playing_mark_y(t, at) - (float)PLAYING_MARK_HEIGHT * 0.5f, 0.0f, fmaxf(0.0f, room));
}

float df_view_items_playing_line_for_tests(float* map_height)
{
	const playing_place at = find_playing(state.bound_model);
	float scale;
	*map_height = tiles_map(&state.block.tiles, &scale).height;
	return at.found ? playing_mark_y(&state.block.tiles, &at) : -1.0f;
}

/* -1: the clip is above what shows; 1: below; 0: it shows, at least in part. */
static int32_t playing_beyond(const ui_tiles_state* t, const playing_place* at)
{
	const ui_scroller* sc = &t->items.scroll;
	const float sliver = 12.0f;
	return at->tile.y + at->tile.height <= sc->offset.y + sliver                ? -1
	       : at->tile.y >= sc->offset.y + sc->viewport.height - sliver ? 1
	                                                                   : 0;
}

/* Shows, moves and hides the marks as the tiles scroll, are laid out again, or another clip plays. Invariant: called
   from a tick, since it changes the layout. */
static void place_playing_marks(const df_view_state* s)
{
	df_items_view_block* const b = &state.block;
	const playing_place at = find_playing(s);
	const int32_t beyond = at.found ? playing_beyond(&b->tiles, &at) : 0;
	float scale;
	const ld_rectf map = tiles_map(&b->tiles, &scale);
	const bool mapped = at.found && map.width > 0.0f;
	const int16_t before = (int16_t)(mapped ? lroundf(playing_press_y(&b->tiles, &at)) : 0);
	const int16_t wide = (int16_t)lroundf(map.width);
	ui_def* const mark_before = items_def_of(ID_PLAYING_MARK_BEFORE);
	ui_def* const mark = items_def_of(ID_PLAYING_MARK);
	ui_def* const above = items_def_of(ID_PLAYING_BACK_ABOVE);
	ui_def* const beside = items_def_of(ID_PLAYING_BACK_MAP);
	const playing_marks_seen seen = {.tile = at.tile,
	                                 .offset = b->tiles.items.scroll.offset.y,
	                                 .beyond = beyond,
	                                 .before = before,
	                                 .wide = wide,
	                                 .found = at.found,
	                                 .closed = at.closed};
	/* It says the words of a look, too. */
	ui_show(&b->view, ID_PLAYING_MARKS, at.found || (s != NULL && df_search_is_look(&s->search)));
	const playing_marks_seen was = state.playing_seen;
	if (seen.tile.x == was.tile.x && seen.tile.y == was.tile.y && seen.tile.width == was.tile.width &&
	    seen.tile.height == was.tile.height && seen.offset == was.offset && seen.beyond == was.beyond &&
	    seen.before == was.before && seen.wide == was.wide && seen.found == was.found && seen.closed == was.closed)
	{
		return;
	}
	state.playing_seen = seen;
	mark_before->height = before;
	mark->width = (int16_t)(wide + PLAYING_MARK_ARROW);
	above->grow = beyond > 0 ? 1 : 0;
	beside->width = wide;
	if (beyond != 0)
	{
		ui_theme theme;
		df_window_theme(&theme);
		b->playing_back_text.color = theme.accent_text;
		b->playing_back_icon.color = theme.accent_text;
		b->playing_back_icon.icon = beyond < 0 ? DF_ICON_UP : DF_ICON_DOWN;
	}
	ui_show(&b->view, ID_PLAYING_MARK, mapped);
	ui_show(&b->view, ID_PLAYING_BACK_PLACE, beyond != 0);
	ui_update(&b->view, ID_PLAYING_MARKS);
	ui_update(&b->view, ID_PLAYING_MARK);
	ui_update(&b->view, ID_PLAYING_BACK_ICON);
	ui_update(&b->view, ID_PLAYING_BACK_PLACE);
}

/* Brings the playing clip to the middle of the tiles, or the heading of the closed group it is in. */
static void go_to_playing(const df_view_state* s)
{
	const playing_place at = find_playing(s);
	ui_scroller* const sc = &state.block.tiles.items.scroll;
	if (at.found)
	{
		const float most = fmaxf(0.0f, sc->content.height - sc->viewport.height);
		sc->offset.y = df_clamp_f32(at.tile.y + (at.tile.height - sc->viewport.height) * 0.5f, 0.0f, most);
		ui_update(&state.block.view, ID_ITEMS_TILES);
	}
}

/* The room text takes in font, in pixels, with a hair to spare. */
static int32_t words_wide(const ui_paint_event* p, draw_font font, dd_string text)
{
	return df_monitor_measure_text(p->text, font, DRAW_TEXT_SINGLE_LINE, text, 0).width + (int32_t)ceilf(p->scale);
}

/* What a look's pictures say: when each matches, in its corner; and of the one under the pointer its name and both
   moments, over its lower edge. The tiles draw no words of their own here, nor what is chosen. */
static void paint_look_words(const ui_paint_event* p, const df_view_state* s)
{
	const ui_tiles_state* t = &state.block.tiles;
	const df_item_group* g = s->listing.groups.count > 0 ? df_array_at(&s->listing.groups, 0) : NULL;
	if (state.bound_model != s || g == NULL || g->display == DF_ITEM_GROUP_DISPLAY_DETAIL)
	{
		return;
	}
	ui_theme theme;
	df_window_theme(&theme);
	const float k = p->scale;
	const draw_font font = df_window_font(p->text, 13.0f * k, 400);
	const draw_font strong = df_window_font(p->text, 13.0f * k, 700);
	const draw_color ground = ui_color_draw(UINT32_C(0xC8101010));
	const draw_color ink = ui_color_draw(UINT32_C(0xFFFFFFFF));
	const int32_t line = (int32_t)lroundf(19.0f * k);
	const uint64_t hot = (t->control.live & UI_HOT) != 0 && t->items.hot != 0 ? t->items.hot : 0;
	const df_item* pointed = NULL;
	const size_t last = df_min_size((size_t)state.range_first + state.range_count, s->listing.order.count);
	for (size_t i = state.range_first; hot != 0 && pointed == NULL && i < last; ++i)
	{
		const df_item* item = df_listing_at_order(&s->listing, i);
		pointed = item != NULL && item->key == hot ? item : NULL;
	}
	for (size_t i = state.range_first; i < last; ++i)
	{
		const df_item* item = df_listing_at_order(&s->listing, i);
		const playing_place at = tiles_place_of(t, (uint32_t)i);
		if (item == NULL || !at.found || at.closed)
		{
			continue;
		}
		const float left = (float)p->pixels.left + at.tile.x * k;
		const float top = (float)p->pixels.top + (at.tile.y - t->items.scroll.offset.y) * k;
		const ld_rect tile = {(int32_t)lroundf(left), (int32_t)lroundf(top), (int32_t)lroundf(left + at.tile.width * k),
		                      (int32_t)lroundf(top + at.tile.height * k)};
		if (tile.bottom <= p->pixels.top || tile.top >= p->pixels.bottom)
		{
			continue;
		}
		if ((item->ui_state & (UI_ITEM_SELECTED | UI_ITEM_FOCUSED)) != 0)
		{
			draw_list_stroke_rect(p->rec, tile, df_max_i32(2, (int32_t)lroundf(2.0f * k)), ui_color_draw(theme.accent));
		}
		if (item == pointed || item->layout_width == 0)
		{
			char moments[DF_SHORT_TEXT_CAP];
			const dd_string says = df_item_look_moments(item, dd_slice_of(moments, sizeof moments));
			const ld_rect strip = {tile.left, df_max_i32(tile.top, tile.bottom - line * 2 - (int32_t)lroundf(6.0f * k)),
			                       tile.right, tile.bottom};
			draw_list_fill_rect(p->rec, strip, ground);
			const int32_t pad = (int32_t)lroundf(4.0f * k);
			const ld_rect name = {strip.left + pad, strip.bottom - line * 2 - pad / 2, strip.right - pad,
			                      strip.bottom - line - pad / 2};
			const ld_rect when = {name.left, name.bottom, name.right, name.bottom + line};
			char fitted[DF_LINE_CAP];
			df_window_text_fit(dd_slice_of(fitted, sizeof fitted), item->name, (float)(name.right - name.left) / k / 0.9f,
			                   k);
			df_monitor_draw_text(p, strong, DRAW_TEXT_SINGLE_LINE_CENTRE, df_cs(fitted),
			                     df_text_on_capitals(p->text, strong, name), ink, (draw_highlight_view){NULL, 0});
			df_monitor_draw_text(p, font, DRAW_TEXT_SINGLE_LINE_CENTRE, says, df_text_on_capitals(p->text, font, when),
			                     ink, (draw_highlight_view){NULL, 0});
			continue;
		}
		/* The starting clip's own moment is another for each match, and is said while one is pointed at. */
		char label_buf[DF_SHORT_TEXT_CAP];
		const dd_string label = item->look == DF_ITEM_LOOK_START && pointed != NULL && pointed->look_with_text.len != 0
		                            ? pointed->look_with_text
		                            : df_item_look_label(item, dd_slice_of(label_buf, sizeof label_buf));
		const int32_t wide = words_wide(p, font, label) + (int32_t)lroundf(12.0f * k);
		const int32_t gap = (int32_t)lroundf(6.0f * k);
		if (label.len == 0 || tile.right - tile.left < wide + gap * 2 || tile.bottom - tile.top < line * 2)
		{
			continue;
		}
		const ld_rect badge = {tile.right - gap - wide, tile.bottom - gap - line, tile.right - gap, tile.bottom - gap};
		draw_list_fill_rounded_rect(p->rec, badge, (int32_t)lroundf(3.0f * k), ground);
		df_monitor_draw_text(p, font, DRAW_TEXT_SINGLE_LINE_CENTRE, label, df_text_on_capitals(p->text, font, badge), ink,
		                     (draw_highlight_view){NULL, 0});
	}
}

static void paint_playing_marks(const ui_paint_event* p, const df_view_state* s)
{
	const ui_tiles_state* t = &state.block.tiles;
	const playing_place at = find_playing(s);
	if (!at.found)
	{
		return;
	}
	const draw_color ink = ui_color_draw(playing_color);
	const float k = p->scale;
	const float left = (float)p->pixels.left;
	const float top = (float)p->pixels.top;
	const float y = top + (at.tile.y - t->items.scroll.offset.y) * k;
	const float bottom = y + at.tile.height * k;
	float scale;
	const ld_rectf map = tiles_map(t, &scale);
	if (!at.closed && bottom > top && y < (float)p->pixels.bottom)
	{
		const int32_t line = df_max_i32(2, (int32_t)lroundf(4.0f * k));
		const ld_rect edge = {(int32_t)lroundf(left + at.tile.x * k), (int32_t)lroundf(y),
		                      (int32_t)lroundf(left + (at.tile.x + at.tile.width) * k), (int32_t)lroundf(bottom)};
		draw_list_stroke_rect(p->rec, edge, line, ink);
		const draw_font font = df_window_font(p->text, 13.0f * k, 700);
		const dd_string said = df_tt(DF_T_PLAYING);
		const float text = (float)words_wide(p, font, said);
		const float arrow = 10.0f * k;
		const int32_t tall = (int32_t)lroundf(22.0f * k);
		const int32_t wide = (int32_t)lroundf(8.0f * k + arrow + 5.0f * k + text + 8.0f * k);
		if (edge.bottom - edge.top >= tall * 2 && edge.right - edge.left >= wide) /* a line of details has no room */
		{
			const ld_rect ground = {edge.left, edge.top, edge.left + wide, edge.top + tall};
			const draw_color dark = ui_color_draw(UINT32_C(0xFF101010));
			const float x = (float)ground.left + 8.0f * k;
			const float mid = (float)(ground.top + ground.bottom) * 0.5f;
			draw_list_fill_rect(p->rec, ground, ink);
			draw_list_fill_triangle(p->rec, (ld_pointf){x, mid - arrow * 0.5f}, (ld_pointf){x + arrow, mid},
			                        (ld_pointf){x, mid + arrow * 0.5f}, dark);
			ld_rect room = ground;
			room.left = (int32_t)lroundf(x + arrow + 5.0f * k);
			df_monitor_draw_text(p, font, DRAW_TEXT_SINGLE_LINE, said, df_text_on_capitals(p->text, font, room), dark,
			                     (draw_highlight_view){NULL, 0});
		}
	}
	if (map.width > 0.0f)
	{
		/* All of the line stays on the map, and all of the arrow beside it. */
		const float thick = 2.0f * k;
		const float mid = top + df_clamp_f32(playing_mark_y(t, &at) * k, thick, fmaxf(thick, map.height * k - thick));
		const float x = left + map.x * k;
		const float half = (float)PLAYING_MARK_ARROW * 0.75f * k;
		const float arrow = df_clamp_f32(mid, top + half, fmaxf(top + half, top + map.height * k - half));
		const ld_rect bar = {(int32_t)lroundf(x), (int32_t)lroundf(mid - 2.0f * k), p->pixels.right,
		                     (int32_t)lroundf(mid + 2.0f * k)};
		const ld_rect round = {bar.left, bar.top - 1, bar.right, bar.bottom + 1};
		draw_list_fill_rect(p->rec, round, ui_color_draw(UINT32_C(0xFF101010)));
		draw_list_fill_rect(p->rec, bar, ink);
		draw_list_fill_triangle(p->rec, (ld_pointf){x - (float)PLAYING_MARK_ARROW * k, arrow - half},
		                        (ld_pointf){x + 2.0f * k, mid},
		                        (ld_pointf){x - (float)PLAYING_MARK_ARROW * k, arrow + half}, ink);
	}
}

static uint32_t drag_edge(const ui_input* in)
{
	df_items_view_block* b = &state.block;
	const float room = b->items_split.control.bounds.width - b->edge.control.bounds.width;
	if (in->button == UI_POINTER_RIGHT)
	{
		return UI_DEFAULT;
	}
	if (in->kind == UI_IN_POINTER_DOWN && in->button == UI_POINTER_LEFT)
	{
		b->edge_grab = in->at.x;
		b->edge_dragged = true;
	}
	else if (in->kind == UI_IN_POINTER_MOVE && b->edge_dragged && room > 0.0f)
	{
		const float at = b->edge.control.bounds.x + in->at.x - b->edge_grab - b->items_split.control.bounds.x;
		b->items_split.position = df_clamp_f32(at / room, 0.05f, 0.95f);
		ui_update(&b->view, ID_ITEMS_SPLIT);
	}
	else if (in->kind == UI_IN_POINTER_UP && b->edge_dragged)
	{
		b->edge_dragged = false;
		b->items_split.position = b->media_scroll.control.bounds.width / fmaxf(room, 1.0f);
		df_setting()->item_splitter_pos = (int32_t)lroundf(b->items_split.position * DF_ITEM_SPLITTER_MAX);
		df_frame_invalidate_view(DF_VIEW_INVALID_OPTIONS_SAVE);
	}
	return UI_DONE;
}

static uint32_t items_view_fn(void* app, ui_view* view, const ui_event* e, ui_reply* reply)
{
	(void)app;
	(void)view;
	df_view_state* s = get_model();

	switch (e->type)
	{
	case UI_EV_OPENED:
		state.shown = true;
		state.block.edge.wants = UI_CANVAS_POINTER | UI_CANVAS_HOVER;
		state.block.edge.cursor = UI_CURSOR_SIZE_H;
		state.block.items_split.position = (float)df_setting()->item_splitter_pos / (float)DF_ITEM_SPLITTER_MAX;
		ui_update(&state.block.view, ID_ITEMS_SPLIT);
		(void)ui_view_timer(&state.block.view, DF_TIMER_FIRST_READ, 1000);
		(void)ui_view_timer(&state.block.view, DF_TIMER_THUMBNAIL_RETRY, 1500);
		(void)ui_view_timer(&state.block.view, DF_TIMER_PLAYBACK_TICK, 50);
		return UI_DONE;

	case UI_EV_CLOSED:
		state.shown = false;
		if (s != NULL && s->display != NULL)
		{
			s->display->comparing = false;
		}
		df_c64_picture_clear(&state.c64_picture, view, ID_MEDIA_C64_FRAME);
		df_media_monitor_clear(&state.monitor);
		state.staged_item = 0;
		state.minimap_pending_item = 0;
		state.minimap_picture_ready = false;
		/* The window goes with the tiles: its marks, the index's plan for it, and its memory. */
		clear_visible_window();
		if (s != NULL && s->item_index != NULL)
		{
			df_index_state_clear_visible_thumbnails(s->item_index, &state);
		}
		df_array_free(&state.visible_keys);
		df_array_free(&state.visible_scratch);
		state.window_model = NULL;
		df_view_state_clear_hover_codec(s);
		(void)df_cancel_begin(&state.notice_cancel);
		sync_verbose_rows(NULL);
		df_array_free(&state.verbose_rows);
		df_array_free(&state.verbose_bytes);
		ui_unbind(view, ID_COMPARISON_TABLE);
		df_array_free(&state.compare_rows);
		if (state.block.selection_props.items.binding.fields != NULL)
		{
			ui_unbind(view, ID_SELECTION_PROPS);
		}
		df_array_free(&state.sel_props);
		df_array_free(&state.tags);
		df_array_free(&state.menu_tags);
		df_tag_chips_free(&state.tag_chips);
		state.tag_item = 0;
		ui_show(view, ID_SELECTION_TAGS, false);
		clear_face_cells(s);
		state.faces_item = 0;
		ui_show(view, ID_FACES_SECTION, false);
		state.selection_folder_key = 0;
		for (uint32_t i = 0; i < DF_DESC_FIELDS; ++i)
		{
			ui_unbind(view, ID_DESC_BODY + i);
		}
		df_array_free(&state.block.desc_text);
		df_array_free(&state.block.desc_pending);
		df_array_free(&state.block.desc_links);
		state.block.desc_item = 0;
		ui_show(view, ID_DESC_SECTION, false);
		df_zoom_nav_clear(&state.zoom_nav, &state.block.zoom_viewer);
		return UI_DONE;

	case UI_EV_LINK:
		if (e->id >= ID_DESC_BODY && e->id < ID_DESC_BODY + DF_DESC_FIELDS)
		{
			for (size_t i = 0; i < state.block.desc_links.count; ++i)
			{
				const dd_string* url = df_array_at(&state.block.desc_links, i);
				if (dd_string_eq(*url, e->in.text))
				{
					open_description_link(*url, e->via);
					break;
				}
			}
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_Q_MENU:
		if (e->id == DF_MENU_DESCRIPTION_LINKS && e->in.value == DF_DYN_MENU_DESCRIPTION_LINKS &&
		    e->item == state.block.desc_generation)
		{
			const dd_status result = reply_link_choices(reply, &state.block.desc_links, DF_ICON_LINK, DF_DESC_OPEN_LINK,
			                                            state.block.desc_generation);
			if (result != DD_OK)
			{
				df_log(df_cs("description links menu"), dd_status_name(result));
			}
			return UI_ANSWERED;
		}
		if (e->id == DF_MENU_TAG && e->in.value == DF_DYN_MENU_TAG)
		{
			reply_tag_choices(reply);
			return UI_ANSWERED;
		}
		if (e->id == DF_MENU_FACE && e->in.value == DF_DYN_MENU_FACE)
		{
			reply_face_choices(reply);
			return UI_ANSWERED;
		}
		return df_frame_common_event(view, e, reply);

	case UI_EV_COMMAND:
		if (e->id >= DF_TAG_SHOW_CLIPS && e->id <= DF_TAG_COPY_ALL)
		{
			choose_from_tag_menu(s, e->id);
			return UI_DONE;
		}
		if (e->id >= DF_FACE_DO_NAME && e->id <= DF_FACE_DO_NOT_A_FACE)
		{
			choose_from_face_menu(s, e->id);
			return UI_DONE;
		}
		if (e->id == DF_DESC_OPEN_LINK)
		{
			const uint32_t index = (uint32_t)e->item;
			if ((e->item >> 32) == state.block.desc_generation && index > 0 && index <= state.block.desc_links.count)
			{
				const dd_string* url = df_array_at(&state.block.desc_links, index - 1);
				open_description_link(*url, e->via);
			}
			return UI_DONE;
		}
		return df_frame_common_event(view, e, reply);

	case UI_EV_TIMER:
		if (e->id == DF_TIMER_FIRST_READ || e->id == DF_TIMER_THUMBNAIL_RETRY)
		{
			df_view_items_tick(s, (double)df_now_ms() / 1000.0);
			return UI_DONE;
		}
		if (e->id == DF_TIMER_PLAYBACK_TICK)
		{
			df_tag_chips_settle(&state.tag_chips, view, ID_SELECTION_TAG_TEXT, &state.block.selection_tag_text);
			settle_selection_name();
			settle_comparison_columns();
			place_playing_marks(s);
			df_view_items_sync_face_hover();
			settle_face_outline(s);
			df_view_items_settle_faces_room();
			if (s != NULL && state.block.root_switch.shown == 1u)
			{
				df_zoom_nav_tick(&state.zoom_nav, &state.block.view, ID_ZOOM_VIEWER, &state.block.zoom_viewer, s);
			}
			if (s != NULL && s->display != NULL && df_view_state_selection_status(s).is_playing)
			{
				sync_media_pane(s);
			}
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_SELECT:
		if (looks_strip_event(s, e))
		{
			return UI_DONE;
		}
		if (e->id == ID_VERBOSE_TREE)
		{
			show_verbose_detail(e->in.selection.focus);
			return UI_DONE;
		}
		if (e->id == ID_COMPARISON_TABLE)
		{
			mark_differing_rows();
			ui_update(view, ID_COMPARISON_TABLE);
			return UI_DONE;
		}
		if (e->id == ID_ITEMS_TILES)
		{
			/* The list takes the Escape key itself while a clip is selected, and only says that nothing is now. */
			if (e->in.selection.count == 0 && e->via == UI_VIA_KEY && escape_to_duplicates(s))
			{
				return UI_DONE;
			}
			s->selection_anchor_key = e->in.selection.anchor;
			if (e->in.selection.focus != 0)
			{
				df_view_state_move_focus(s, e->in.selection.focus);
			}
			(void)df_view_state_update_selection(s);
			sync_gallery_rename(s);
			state.block.tiles.selection_pin = s->pin_item_key;
			df_view_state_stop_slideshow(s);
			df_frame_invalidate_view(DF_VIEW_INVALID_SELECTION_LIST | DF_VIEW_INVALID_COMMAND_STATE);
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_OPEN:
		if (e->id == ID_SELECTION_PROPS)
		{
			for (size_t i = 0; i < state.sel_props.count; ++i)
			{
				const df_selection_prop_record* rec = df_array_at(&state.sel_props, i);
				if (rec->key != e->item)
				{
					continue;
				}
				if (rec->has_link && !df_search_is_empty(&rec->link))
				{
					df_view_state_open(s, &rec->link, (dd_view_string){NULL, 0});
					return UI_DONE;
				}
				if (rec->interactive && !rec->has_link)
				{
					const df_command cmd = (df_command)rec->command;
					if (df_command_enabled(cmd))
					{
						df_frame_invoke(cmd);
					}
					return UI_DONE;
				}
				break;
			}
			return UI_DEFAULT;
		}
		if (e->id == ID_ITEMS_TILES)
		{
			const df_item* item = df_listing_find(&s->listing, e->item);
			df_view_state_open_item(s, e->item);
			if (item != NULL && df_item_is_media(item) && !s->is_full_screen)
			{
				df_frame_toggle_full_screen();
			}
			df_view_state_stop_slideshow(s);
			df_view_state_play_opened(s, e->item);
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_RENAME:
		if (e->id == ID_ITEMS_TILES)
		{
			df_item* item = df_listing_find(&s->listing, e->item);
			if (item != NULL)
			{
				/* The gallery submits a full title; the model appends the original file extension. */
				dd_string name = e->in.text;
				const dd_string extension = df_item_extension(item);
				if (extension.len != 0)
				{
					const dd_string edited_extension = sys_path_extension(name);
					if (df_text_ieq(edited_extension, extension))
					{
						name.len -= edited_extension.len;
					}
				}
				(void)df_item_rename(item, s->item_index, name);
				df_frame_invalidate_view(DF_VIEW_INVALID_REFRESH_ITEMS);
			}
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_RANGE:
		if (e->id == ID_ITEMS_TILES)
		{
			const uint32_t first = e->in.range.first;
			const uint32_t count = e->in.range.count;
			if (first != state.range_first)
			{
				state.scroll_direction = first > state.range_first ? 1 : -1;
			}
			const size_t moved = first > state.trim_first ? first - state.trim_first : state.trim_first - first;
			if (state.window_model != s || s->listing.generation != state.trim_generation ||
			    count != state.trim_count || moved > count / 2)
			{
				state.trim_due = true;
			}
			state.range_first = first;
			state.range_count = count;
			update_visible_window(s, first, count);
			if (s->item_index != NULL)
			{
				df_index_state_load_visible_thumbnails(s->item_index, &state, &state.visible_keys);
			}
			/* The window's surfaces are readied before its tiles scroll in; the shown ones ask for their own. */
			for (size_t i = 0; i < state.visible_keys.count; ++i)
			{
				df_item* item = df_listing_find(&s->listing, *(const uint64_t*)df_array_at(&state.visible_keys, i));
				if (item != NULL && df_item_tile_surface(item).needs_stage)
				{
					df_item_stage_thumbnail_surface(item, false);
				}
			}
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_POINTER:
		if (e->id == ID_ITEMS_EDGE)
		{
			return drag_edge(&e->in.input);
		}
		if (e->id == ID_MEDIA_MONITOR || e->id == ID_MEDIA_C64_CONTROLS)
		{
			ui_canvas_state* canvas = e->id == ID_MEDIA_MONITOR ? &state.block.media_monitor
			                                                    : &state.block.media_c64_controls;
			const uint32_t result = df_media_monitor_pointer(&state.monitor,
			                                                 (df_media_presentation_kind)state.active_monitor_kind, s,
			                                                 view, canvas, e->id, &e->in.input);
			if (e->id == ID_MEDIA_C64_CONTROLS && (s == NULL || s->display == NULL || s->display->c64 == NULL))
			{
				df_c64_picture_clear(&state.c64_picture, view, ID_MEDIA_C64_FRAME);
			}
			return result;
		}
		if (e->id == 0)
		{
			return items_picture_wheel(s, &e->in.input) ? UI_DONE : UI_DEFAULT;
		}
		if (e->id == ID_ZOOM_VIEWER &&
		    df_zoom_nav_pointer(&state.zoom_nav, view, ID_ZOOM_VIEWER, &state.block.zoom_viewer, s, &e->in.input))
		{
			return UI_DONE;
		}
		if (e->id == ID_MEDIA_VIEWER)
		{
			items_comparison_pointer(s, view, &e->in.input);
			return UI_DONE;
		}
		if (e->id == ID_SELECTION_TAG_TEXT)
		{
			const size_t clicked = df_tag_chips_pointer(&state.tag_chips, view, e->id, &e->in.input);
			if (clicked < state.tags.count && s != NULL)
			{
				const dd_string tag = *(const dd_string*)df_array_at(&state.tags, clicked);
				(void)ui_focus(view, ID_MEDIA_VIEWER); /* as a button does: the keys are for what plays */
				open_tag_search(s, tag);
			}
		}
		else if (e->id == ID_SORT_WHERE)
		{
			const dd_string folder = df_place_line_pointer(&state.place_line, &state.block.sort_where, view, e->id,
			                                               &e->in.input);
			if (folder.len != 0 && s != NULL)
			{
				df_frame_focus_view(); /* from the filter box too, which keeps its text while it has the keyboard */
				(void)ui_focus(view, ID_ITEMS_TILES);
				open_place(s, folder);
			}
		}
		else if (e->id == ID_VIDEO_TIMELINE)
		{
			timeline_input(s, view, &e->in.input);
		}
		else if (e->id == ID_ITEMS_TILES)
		{
			const df_item* item = df_listing_find(&s->listing, e->item);
			if (item != NULL && df_file_type_has_trait(item->ft, DF_FILE_TRAIT_PREVIEW_VIDEO))
			{
				const double percent = round(100.0 * (double)e->in.input.item_fraction);
				df_view_state_load_hover_thumb(s, item, percent, 100.0);
			}
			else if (s->hover_thumbnail_request.item_key != 0)
			{
				df_view_state_clear_hover_codec(s);
			}
		}
		return UI_DEFAULT;

	case UI_Q_PICTURE:
		if (e->id == ID_ITEMS_TILES)
		{
			return df_view_items_reply_thumbnail(s, e->item, reply, true);
		}
		return UI_DEFAULT;

	case UI_Q_CELL:
		if (e->id == ID_ITEMS_TILES)
		{
			const df_item* item = df_listing_find(&s->listing, e->item);
			if (item == NULL)
			{
				return UI_DEFAULT;
			}
			const df_item_display_info info = df_item_populate_info(item);
			char buf[256];
			if (e->in.value == 0)
			{
				const int64_t when = s->group_order == DF_GROUP_BY_DATE_CREATED ? info.file_created : info.created;
				if (when != 0)
				{
					(void)ui_reply_text(reply, df_format_date(when, dd_slice_of(buf, sizeof buf)));
					return UI_ANSWERED;
				}
			}
			else if (e->in.value == 1)
			{
				if (info.modified != 0)
				{
					(void)ui_reply_text(reply, df_format_date(info.modified, dd_slice_of(buf, sizeof buf)));
					return UI_ANSWERED;
				}
			}
			else if (e->in.value == 2)
			{
				if (!df_search_has_related(&s->search) && df_can_show_duplicates(&info))
				{
					snprintf(buf, sizeof buf, "%" PRId32, info.duplicates);
					(void)ui_reply_text(reply, df_cs(buf));
					return UI_ANSWERED;
				}
			}
			else if (e->in.value == 3)
			{
				if (info.rating < 0)
				{
					(void)ui_reply_text(reply, df_tt(DF_T_COMMAND_RATE_REJECTED));
					return UI_ANSWERED;
				}
				if (info.label.len > 0)
				{
					(void)ui_reply_text(reply, info.label);
					return UI_ANSWERED;
				}
			}
			return UI_DEFAULT;
		}
		return UI_DEFAULT;

	case UI_Q_TOOLTIP:
	{
		if (e->id == ID_ITEMS_TILES)
		{
			state.minimap_pending_item = 0;
			state.minimap_picture_ready = false;
			if (e->in.value == UI_TOOLTIP_MINIMAP_SECTION)
			{
				return gallery_minimap_tooltip(s, view, e->item, reply);
			}
		}
		if (e->id == ID_VIDEO_TIMELINE)
		{
			return df_media_timeline_tooltip(s, &state.block.video_scrubber, reply);
		}
		const df_text_id face_tip = e->id == ID_FACE_TICK && e->item < state.block.faces.count &&
		                                    state.block.face_cells[e->item].spot.has_frame_ms
		                                ? DF_T_FACES_TIP_TICK_VIDEO
		                                : face_button_tip(e->id);
		if (face_tip != (df_text_id)0)
		{
			(void)ui_reply_text(reply, face_button_name(e->id, e->item));
			(void)ui_reply_detail(reply, df_tt(face_tip));
			return UI_ANSWERED;
		}
		if (e->id == ID_LOOKS_MORE)
		{
			(void)ui_reply_text(reply, df_tt(DF_T_LOOKS_OPTIONS_HINT));
			return UI_ANSWERED;
		}
		if (e->id == ID_LOOKS_COMPARE)
		{
			(void)ui_reply_text(
				reply, df_tt(s != NULL && df_related_info_look_moment(&s->search.related) != NULL ? DF_T_LOOKS_TOOLTIP_MOMENT
				             : state.block.looks_compare.value == ID_LOOKS_WHOLE_CLIP ? DF_T_LOOKS_TOOLTIP_WHOLE
				                                                                      : DF_T_LOOKS_TOOLTIP_BEST));
			return UI_ANSWERED;
		}
		if (e->id == ID_SORT_NEW_FOLDER || e->id == ID_SORT_RECURSIVE || e->id == ID_SORT_DETAILS ||
		    e->id == ID_LOOKS_DETAILS)
		{
			(void)ui_reply_text(reply, e->id == ID_SORT_NEW_FOLDER  ? df_command_text(DF_CMD_TOOL_NEW_FOLDER)
			                           : e->id == ID_SORT_RECURSIVE ? df_command_text(DF_CMD_BROWSE_RECURSIVE)
			                                                        : df_tt(DF_T_COMMAND_TOGGLE_DETAILS));
			return UI_ANSWERED;
		}
		if (e->id == ID_SORT_WHERE)
		{
			const dd_string tip = df_place_line_tip(&state.place_line);
			const size_t hot = state.place_line.hot;
			if (tip.len == 0)
			{
				return UI_DEFAULT;
			}
			(void)ui_reply_text(reply, tip);
			if (hot != 0)
			{
				(void)ui_reply_detail(reply, df_tt(hot == state.place_line.folder.len ? DF_T_PLACE_ALL_HINT
				                                                                      : DF_T_PLACE_OPEN_HINT));
			}
			return UI_ANSWERED;
		}
		if (e->id == ID_SORT_FLIP)
		{
			(void)ui_reply_text(reply, df_tt(DF_T_SORTED_HINT));
			return UI_ANSWERED;
		}
		if (e->id == ID_PLAYING_MARK || e->id == ID_PLAYING_BACK)
		{
			(void)ui_reply_text(reply, df_tt(DF_T_BACK_TO_PLAYING_HINT));
			return UI_ANSWERED;
		}
		if (e->id == ID_LOOKS_LAYOUT)
		{
			(void)ui_reply_text(reply, df_tt(DF_T_LOOKS_TOOLTIP_LAYOUT));
			return UI_ANSWERED;
		}
		if (e->id == ID_VIDEO_OPTIONS)
		{
			(void)ui_reply_text(reply, df_tt(DF_T_COMMAND_PLAYBACK_MENU));
			return UI_ANSWERED;
		}
		if (e->id == ID_SELECTION_NAME)
		{
			(void)ui_reply_text(reply, state.selection_name);
			(void)ui_reply_detail(reply, df_tt(DF_T_NAME_LINK_HINT));
			return UI_ANSWERED;
		}
		if (e->id == ID_SELECTION_DETAILS || e->id == ID_SELECTION_MORE)
		{
			(void)ui_reply_text(reply, df_tt(e->id == ID_SELECTION_MORE ? DF_T_MORE_HINT : DF_T_DETAILS_HINT));
			return UI_ANSWERED;
		}
		const df_selection_action* selection = selection_action_at(e);
		if (selection != NULL)
		{
			(void)ui_reply_text(reply, df_command_text(selection->command));
			return UI_ANSWERED;
		}
		if (e->id == ID_ITEMS_TILES && e->item != 0)
		{
			const df_item* item = df_listing_find(&s->listing, e->item);
			if (item != NULL)
			{
				(void)ui_reply_text(reply, item->title.len > 0 ? item->title : item->name);
				char sbuf[128];
				const df_fmt_arg sarg = df_arg_size(item->size);
				const dd_string sz = df_format(df_cs("{}"), (df_fmt_args){&sarg, 1}, dd_slice_of(sbuf, sizeof sbuf));
				(void)ui_reply_detail(reply, sz);
				return UI_ANSWERED;
			}
			size_t group_index;
			gallery_action action;
			const ui_section_action* button = gallery_find_action(e->item, &group_index, &action);
			if (button != NULL)
			{
				(void)ui_reply_text(reply, action == GALLERY_DETAILS ? df_tt(DF_T_TOOLTIP_TOGGLE_DETAILS_SELECTED)
				                                                     : button->name);
				return UI_ANSWERED;
			}
		}
		return UI_DEFAULT;
	}

	case UI_Q_DRAG:
		if (e->id == ID_ITEMS_TILES)
		{
			for (size_t i = 0; i < df_item_set_count(&s->selected); ++i)
			{
				char buf[DF_PATH_CAP];
				const dd_string path = df_item_path(df_item_set_at(&s->selected, i), dd_slice_of(buf, sizeof buf));
				if (path.len == 0 || ui_reply_path(reply, path) != DD_OK)
				{
					df_log(df_cs("items"), df_cs("The complete selection could not be dragged."));
					return UI_DEFAULT;
				}
			}
			ui_reply_effect(reply, UI_EFFECT_COPY | UI_EFFECT_MOVE | UI_EFFECT_LINK);
			return UI_ANSWERED;
		}
		return UI_DEFAULT;

	case UI_Q_DROP:
	case UI_EV_DROP:
		if (e->id == ID_ITEMS_TILES)
		{
			ui_reply_effect(reply, items_folder_drop(s, e));
			return UI_ANSWERED;
		}
		return UI_DEFAULT;

	case UI_EV_CONTEXT:
	{
		if (open_tag_menu(e->in.point) || open_face_menu(e->in.point))
		{
			return UI_DONE;
		}
		const df_view_menu* menu = df_view_items_ops.context_menu(s, e->in.point);
		if (menu != NULL)
		{
			df_frame_track_view_menu(&state.block.view, e->in.point, menu);
			return UI_DONE;
		}
		return UI_DEFAULT;
	}

	case UI_EV_TOGGLE:
		if (e->id == ID_LOOKS_MORE)
		{
			state.looks_options_open = state.block.looks_more.checked != 0;
			show_looks_options();
			return UI_DONE;
		}
		if (looks_strip_event(s, e))
		{
			return UI_DONE;
		}
		if (e->id == ID_COMPARE_PIN_A || e->id == ID_COMPARE_PIN_B)
		{
			if (s != NULL && df_display_is_comparison(s->display))
			{
				const uint64_t key = e->id == ID_COMPARE_PIN_A ? s->display->item1_key : s->display->item2_key;
				s->pin_item_key = s->pin_item_key == key ? 0 : key;
				df_view_items_sync_selection(s);
				df_frame_invalidate_view(DF_VIEW_INVALID_VIEW_LAYOUT | DF_VIEW_INVALID_VIEW_REDRAW |
				                         DF_VIEW_INVALID_COMMAND_STATE);
			}
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_SORT:
	case UI_EV_COLUMN_RESIZE: return e->id == ID_ITEMS_TILES && gallery_detail_event(s, e) ? UI_DONE : UI_DEFAULT;

	case UI_EV_PRESS:
	{
		/* A button clicked keeps the keyboard, and the space bar would press it again rather than play or pause. */
		if ((e->via == UI_VIA_POINTER || e->via == UI_VIA_TOUCH) && !ui_focus(view, ID_ITEMS_TILES))
		{
			(void)ui_focus(view, ID_MEDIA_VIEWER);
		}
		if (e->id == ID_PLAYING_MARK || e->id == ID_PLAYING_BACK)
		{
			go_to_playing(s);
			return UI_DONE;
		}
		if (e->id == ID_SELECTION_FOLDER)
		{
			if (s != NULL && state.selection_folder_key != 0 && df_item_set_count(&s->selected) == 1)
			{
				const df_item* item = df_item_set_at(&s->selected, 0);
				if (item->key == state.selection_folder_key && selected_result_folder(s, item).len != 0)
				{
					uint8_t buf[DF_PATH_CAP];
					df_view_state_open_file(s, df_item_path(item, dd_slice_of(buf, sizeof buf)));
				}
			}
			return UI_DONE;
		}
		if (e->id == ID_SELECTION_NAME)
		{
			df_frame_invoke(DF_CMD_BROWSE_OPEN_IN_FILE_BROWSER);
			return UI_DONE;
		}
		if (e->id == ID_SELECTION_DETAILS && s != NULL)
		{
			df_settings* setting = df_setting();
			setting->item_details = !setting->item_details;
			sync_selection_properties(s);
			return UI_DONE;
		}
		if (e->id == ID_SELECTION_MORE)
		{
			const ld_rectf r = state.block.selection_more.control.bounds;
			const df_item* item = s != NULL && s->display != NULL
			                          ? df_listing_find(&s->listing, s->display->item1_key)
			                          : NULL;
			const bool photo = item != NULL && df_file_type_has_trait(item->ft, DF_FILE_TRAIT_BITMAP);
			const dd_status result = ui_menu_show(view, photo ? DF_MENU_PHOTO_MORE : DF_MENU_VIDEO_MORE, e->id, 0,
			                                      (ld_pointf){r.x, r.y + r.height});
			if (result != DD_OK)
			{
				df_log(df_cs("item menu"), dd_status_name(result));
			}
			return UI_DONE;
		}
		const bool unselect = e->id == ID_COMPARE_UNSELECT_A || e->id == ID_COMPARE_UNSELECT_B;
		const bool remove = e->id == ID_COMPARE_DELETE_A || e->id == ID_COMPARE_DELETE_B;
		if (unselect || remove)
		{
			if (s != NULL && df_display_is_comparison(s->display))
			{
				const bool first = e->id == ID_COMPARE_UNSELECT_A || e->id == ID_COMPARE_DELETE_A;
				const uint64_t key = first ? s->display->item1_key : s->display->item2_key;
				if (unselect)
				{
					if (s->pin_item_key == key) s->pin_item_key = 0;
					df_view_state_unselect_item(s, key);
				}
				else
				{
					const df_item* item = df_listing_find(&s->listing, key);
					if (item != NULL)
					{
						df_item_set items;
						df_item_set_init(&items);
						const dd_status result = df_item_set_add(&items, item);
						if (result == DD_OK) df_frame_delete_items(&items);
						else df_log(df_cs("delete comparison item"), dd_status_name(result));
						df_item_set_free(&items);
					}
				}
			}
			return UI_DONE;
		}
		if (e->id == ID_ITEMS_TILES && e->item != 0 && e->item == s->pin_item_key)
		{
			(void)df_commands_run(DF_CMD_PIN_ITEM, 0);
			return UI_DONE;
		}
		if (e->id == ID_ITEMS_TILES && gallery_press(s, e->item))
		{
			return UI_DONE;
		}
		const df_selection_action* action = selection_action_at(e);
		if (action != NULL)
		{
			const df_command cmd = action->command;
			if (df_command_enabled(cmd))
			{
				uint32_t menu = 0;
				if (cmd == DF_CMD_MENU_OPEN)
				{
					menu = DF_MENU_OPEN;
				}
				else if (cmd == DF_CMD_MENU_TOOLS_TOOLBAR)
				{
					menu = DF_MENU_TOOLS_TOOLBAR;
				}
				else if (cmd == DF_CMD_MENU_PLAYBACK)
				{
					menu = DF_MENU_PLAYBACK;
				}
				else if (cmd == DF_CMD_MENU_RATE_OR_LABEL)
				{
					menu = DF_MENU_RATE_OR_LABEL;
				}
				if (menu != 0)
				{
					const ld_rectf r = action->button.control.bounds;
					const dd_status result = ui_menu_show(view, menu, e->id, e->item, (ld_pointf){r.x, r.y + r.height});
					if (result != DD_OK)
					{
						df_log(df_cs("selection menu"), dd_status_name(result));
					}
				}
				else
				{
					df_frame_invoke(cmd);
				}
			}
			return UI_DONE;
		}
		if (e->id == ID_VIDEO_PLAY_PAUSE)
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
		if (e->id == ID_VERBOSE_COPY)
		{
			copy_verbose_metadata();
			return UI_DONE;
		}
		if (e->id == ID_DESC_COPY)
		{
			if (state.block.desc_item != 0)
			{
				const df_array* text = &state.block.desc_text;
				const pf_clip_data clip = {.text = dd_string_make(text->p, text->count)};
				const dd_status result = pf_clipboard_set(&clip);
				if (result != DD_OK)
				{
					df_log(df_cs("copy description"), dd_status_name(result));
				}
			}
			return UI_DONE;
		}
		if (e->id >= ID_DESC_TOGGLE && e->id < ID_DESC_TOGGLE + DF_DESC_FIELDS)
		{
			const uint32_t index = e->id - ID_DESC_TOGGLE;
			description_set_open(&state.block, index, state.block.desc_rows[index].toggle.icon != DF_ICON_DOWN);
			return UI_DONE;
		}
		if (e->id == ID_FACES_NAME_ALL || e->id == ID_FACES_CONFIRM_ALL)
		{
			if (s != NULL)
			{
				press_faces_button(s, e->id == ID_FACES_CONFIRM_ALL);
			}
			return UI_DONE;
		}
		if (e->id == ID_SORT_NEW_FOLDER || e->id == ID_SORT_RECURSIVE ||
		    e->id == ID_SORT_DETAILS || e->id == ID_LOOKS_DETAILS)
		{
			const ui_section* sec = s != NULL && state.sections.count == 1 ? df_array_at(&state.sections, 0) : NULL;
			if (sec != NULL)
			{
				const gallery_action wanted = e->id == ID_SORT_NEW_FOLDER   ? GALLERY_NEW_FOLDER
				                              : e->id == ID_SORT_RECURSIVE  ? GALLERY_RECURSIVE
				                                                            : GALLERY_DETAILS;
				(void)gallery_press(s, sec->actions[wanted].key);
			}
			return UI_DONE;
		}
		if (e->id == ID_SORT_FLIP)
		{
			if (s != NULL)
			{
				df_view_state_choose_sort(s, s->sort_order);
			}
			return UI_DONE;
		}
		if (e->id >= ID_FACES_ADD_PERSON && e->id <= ID_FACES_NAMED_REMOVE)
		{
			if (s != NULL)
			{
				press_named_button(s, e->id, e->item);
			}
			return UI_DONE;
		}
		if (e->id == ID_FACE_TICK)
		{
			pick_face(e->item, shift_for_test || df_platform_shift_down());
			go_to_face_clicked_twice(s, e->item);
			return UI_DONE;
		}
		if (e->id >= ID_FACE_CONFIRM && e->id <= ID_FACE_NOT_A_FACE)
		{
			if (s != NULL)
			{
				press_face_button(s, e->id, e->item);
			}
			return UI_DONE;
		}
		if (e->id == ID_DESC_URLS)
		{
			if (state.block.desc_links.count > 0)
			{
				const ld_rectf r = state.block.desc_urls.control.bounds;
				const dd_status result = ui_menu_show(view, DF_MENU_DESCRIPTION_LINKS, e->id,
				                                      state.block.desc_generation, (ld_pointf){r.x, r.y + r.height});
				if (result != DD_OK)
				{
					df_log(df_cs("description links menu"), dd_status_name(result));
				}
			}
			return UI_DONE;
		}
		if (e->id == ID_NOTICE_ACTION && !df_search_is_empty(&state.notice_action_search))
		{
			df_view_state_open(s, &state.notice_action_search, (dd_view_string){NULL, 0});
			return UI_DONE;
		}
		if (e->id == ID_FOOTER_COPIES_LINK && !df_search_is_empty(&state.footer_copies_search))
		{
			df_view_state_open(s, &state.footer_copies_search, (dd_view_string){NULL, 0});
			return UI_DONE;
		}
		if (e->id == ID_PLACES_HEADER)
		{
			state.breakdown_expanded = true;
			df_frame_invalidate_view(DF_VIEW_INVALID_GROUP_LAYOUT_COMPLETE);
			return UI_DONE;
		}
		if (e->id == ID_PLACES_CHIP_BTN && e->item < DF_MAX_PLACES_CHIPS)
		{
			df_view_state_open(s, &state.block.places_chip_items[e->item].search, (dd_view_string){NULL, 0});
			return UI_DONE;
		}
		if (e->id == ID_FOOTER_ACTION_BTN && e->item < state.block.footer_actions.count)
		{
			const df_footer_action_item* act = &state.block.footer_action_items[e->item];
			if (act->has_search)
			{
				df_view_state_open(s, &act->search, (dd_view_string){NULL, 0});
			}
			else if (act->command != 0)
			{
				df_frame_invoke((df_command)act->command);
			}
			return UI_DONE;
		}
		return UI_DEFAULT;
	}

	case UI_EV_CHANGE:
	case UI_EV_COMMIT:
		if (looks_strip_event(s, e))
		{
			return UI_DONE;
		}
		if (e->id == ID_ITEMS_SPLIT && e->type == UI_EV_COMMIT)
		{
			df_setting()->item_splitter_pos = (int32_t)lround(e->in.number * DF_ITEM_SPLITTER_MAX);
			return UI_DONE;
		}
		if (e->id == ID_VIDEO_SCRUBBER && s->display != NULL)
		{
			if (s->display->is_compare_video)
			{
				df_display_state_load_compare_preview(s->display, s, (int32_t)llround(e->in.number), 1000);
				double tracks[2];
				df_display_state_compare_video_durations(s->display, s, tracks);
				const double duration = fmax(tracks[0], tracks[1]);
				set_video_times(duration * s->display->compare_video_pos / 1000.0, duration);
				ui_update(view, ID_VIDEO_ELAPSED);
				ui_update(view, ID_VIDEO_DURATION);
				return UI_DONE;
			}
			const double dur = df_display_playback_duration(s->display);
			if (dur > 0.0 && s->display->session != NULL)
			{
				df_av_player_seek(s->player, s->display->session,
				                  df_display_state_media_start(s->display) + (e->in.number / 1000.0) * dur,
				                  e->type == UI_EV_CHANGE);
				df_frame_invalidate_view(DF_VIEW_INVALID_MEDIA_ELEMENTS);
			}
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_PAINT:
		if (e->id == ID_ITEMS_EDGE)
		{
			df_paint_edge(&e->in.paint);
			return UI_DONE;
		}
		if (e->id == ID_PLAYING_MARKS)
		{
			if (s != NULL && df_search_is_look(&s->search))
			{
				paint_look_words(&e->in.paint, s);
			}
			paint_playing_marks(&e->in.paint, s);
			return UI_DONE;
		}
		if (e->id == ID_PLAYING_BACK_GROUND)
		{
			const ui_paint_event* p = &e->in.paint;
			ui_theme theme;
			df_window_theme(&theme);
			draw_list_fill_rounded_rect(p->rec, p->pixels, (p->pixels.bottom - p->pixels.top) / 2,
			                            ui_color_draw(theme.accent));
			return UI_DONE;
		}
		if (e->id == ID_SORT_FLIP_GROUND)
		{
			const ui_paint_event* p = &e->in.paint;
			ui_theme theme;
			df_window_theme(&theme);
			draw_list_fill_rounded_rect(p->rec, p->pixels, (int32_t)lroundf(5.0f * p->scale), ui_color_draw(theme.accent));
			return UI_DONE;
		}
		if (e->id == ID_READING_NOTICE_BACKGROUND || e->id == ID_INDEXING_NOTICE_BACKGROUND)
		{
			paint_collection_notice(&e->in.paint);
			return UI_DONE;
		}
		if (e->id == ID_FACES_MARKS)
		{
			paint_face_marks(&e->in.paint, state.block.faces_marks.control.bounds);
			return UI_DONE;
		}
		if (e->id == ID_SELECTION_TAG_TEXT)
		{
			df_tag_chips_paint(&state.tag_chips, &e->in.paint);
			return UI_DONE;
		}
		if (e->id == ID_SORT_WHERE)
		{
			df_place_line_paint(&state.place_line, &e->in.paint);
			return UI_DONE;
		}
		if (e->id == ID_VIDEO_LOOK_MARK)
		{
			paint_face_moments(&e->in.paint, s);
			df_media_timeline_paint_look(s, &e->in.paint);
			return UI_DONE;
		}
		if (e->id == ID_MEDIA_VIEWER)
		{
			items_paint_compare_gap(view, &e->in.paint);
			return UI_DONE;
		}
		if (e->id == ID_ZOOM_VIEWER)
		{
			df_zoom_nav_paint(&state.zoom_nav, &e->in.paint, &state.block.zoom_viewer, s);
			return UI_DONE;
		}
		if (e->id == ID_MEDIA_VIDEO)
		{
			const ui_paint_event* p = &e->in.paint;
			paint_face_outline(p, s);
			df_display_state_draw_subtitles(s->display, p->rec, pf_textures(), p->pixels, p->now, p->scale);
			return UI_DONE;
		}
		if (e->id == ID_MEDIA_COLLAGE)
		{
			df_view_items_paint_collage(&e->in.paint, s);
			return UI_DONE;
		}
		if (e->id == ID_MEDIA_MONITOR || e->id == ID_MEDIA_C64_CONTROLS)
		{
			df_media_monitor_paint(&state.monitor, (df_media_presentation_kind)state.active_monitor_kind, s, view,
			                       &e->in.paint, true);
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_STEP:
		if (e->id == ID_MEDIA_C64_CONTROLS)
		{
			df_view_items_c64_frame_changed(s);
			return UI_DONE;
		}
		if (e->id == ID_MEDIA_MONITOR && state.block.root_switch.shown == 0 && state.block.media_switch.shown == 4u)
		{
			state.block.media_monitor.updates += 1;
			ui_update(&state.block.view, ID_MEDIA_MONITOR);
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_FOCUS:
		note_face_focus(e->in.value != 0 ? e->id : 0);
		/* The id is the control that has it, so another's is these losing it. */
		df_tag_chips_focus(&state.tag_chips, view, ID_SELECTION_TAG_TEXT,
		                   e->id == ID_SELECTION_TAG_TEXT && e->in.value != 0);
		if (e->id != ID_VIDEO_TIMELINE || e->in.value == 0)
		{
			state.block.video_timeline.wants &= ~(uint32_t)UI_CANVAS_KEYS;
		}
		return df_frame_common_event(view, e, reply);

	case UI_Q_SNAPSHOT:
		if (e->id == ID_SELECTION_TAG_TEXT)
		{
			df_tag_chips_snapshot(&state.tag_chips, reply);
			return UI_ANSWERED;
		}
		if (e->id == ID_SORT_WHERE)
		{
			df_place_line_snapshot(&state.place_line, reply);
			return UI_ANSWERED;
		}
		return df_frame_common_event(view, e, reply);

	case UI_EV_KEY:
		if (e->id == ID_SELECTION_TAG_TEXT && df_tag_chips_key(&state.tag_chips, view, e->id, &e->in.input))
		{
			return UI_DONE;
		}
		if (e->id == ID_VIDEO_TIMELINE && timeline_key(view, &e->in.input))
		{
			return UI_DONE;
		}
		if (e->in.input.key == UI_KEY_ESCAPE && e->in.input.kind == UI_IN_KEY_DOWN && items_cancel_comparison(s))
		{
			return UI_DONE;
		}
		if (e->id == ID_MEDIA_C64_CONTROLS && state.active_monitor_kind == DF_MEDIA_PRES_C64_RUNNING)
		{
			if (df_view_state_c64_key_down(s, e->in.input.key, e->in.input.mods))
			{
				return UI_DONE;
			}
		}
		return df_frame_common_event(view, e, reply);

	case UI_EV_VIEW:
		if (e->id == ID_ITEMS_TILES)
		{
			keep_gallery_zoom(e->in.number);
			return UI_DONE;
		}
		if ((e->id == ID_ZOOM_VIEWER || e->id == ID_MEDIA_VIEWER) && s != NULL && s->display != NULL)
		{
			df_display_state* d = s->display;
			if (d->comparing)
			{
				sync_pictures(s, d, true);
				return UI_DONE;
			}
			if (ui_viewer_inspecting(&state.block.view, e->id))
			{
				/* A press over the fitted photo inspects it: the zoom viewer takes the press and shows the photo
				   across the client area until it ends. The model's zoom stays as it was until then. */
				if (e->id == ID_MEDIA_VIEWER && !df_display_is_zoom_mode(d))
				{
					d->temporary_zoom = true;
					sync_media_pane(s);
					if (ui_viewer_hand_over(&state.block.view, ID_MEDIA_VIEWER, ID_ZOOM_VIEWER) == DD_OK)
					{
						df_frame_invalidate_view(DF_VIEW_INVALID_APP_LAYOUT | DF_VIEW_INVALID_COMMAND_STATE);
					}
					else
					{
						d->temporary_zoom = false;
						sync_media_pane(s);
					}
				}
				else
				{
					sync_pictures(s, d, df_display_is_zoom_mode(d));
				}
				return UI_DONE;
			}
			df_view_take_viewer(s, e->id == ID_ZOOM_VIEWER ? &state.block.zoom_viewer : &state.block.media_viewer);
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_RESIZED:
		if (state.block.root_switch.shown == 0u && state.block.media_switch.shown == 4u && fit_items_monitor())
		{
			ui_update(view, ID_MEDIA_MONITOR);
		}
		/* fall through */
	case UI_EV_SCALE: relayout_pictures(s); return df_frame_common_event(view, e, reply);

	default: return df_frame_common_event(view, e, reply);
	}
}

/* ---- df_view_ops implementation ------------------------------------------------------------------------------ */

static ui_view* items_view_ptr(void)
{
	return &state.block.view;
}

static void items_activate(df_view_state* s, ld_size extent)
{
	(void)extent;
	state.model = s;
	state.wheel = 0.0f;
	rebuild_sections_and_bind(s);
	update_places_and_related_rows(s);
	update_notices_and_footer(s);
	sync_media_pane(s);
	(void)ui_focus(&state.block.view, ID_ITEMS_TILES);
}

static void items_deactivate(df_view_state* s)
{
	if (s->display != NULL)
	{
		s->display->comparing = false;
	}
	df_c64_picture_clear(&state.c64_picture, &state.block.view, ID_MEDIA_C64_FRAME);
	for (size_t i = 0; i < s->listing.items.count; ++i)
	{
		df_item* item = (df_item*)df_array_at(&s->listing.items, i);
		df_item_set_visible(item, false);
	}
	clear_visible_window();
	state.window_model = NULL;
	if (s->item_index != NULL)
	{
		df_index_state_clear_visible_thumbnails(s->item_index, &state);
	}
}

static void items_refresh(df_view_state* s)
{
	df_view_state_open(s, &s->search, (dd_view_string){NULL, 0});
}

static void items_update_media_elements(df_view_state* s)
{
	state.model = s;
	sync_media_pane(s);
}

static bool items_key_down(df_view_state* s, uint16_t key, uint16_t mods)
{
	if (s == NULL || s->view_mode != DF_VIEW_TYPE_ITEMS || (mods & UI_MOD_ALT) != 0)
	{
		return false;
	}
	if (s->display != NULL && df_display_state_is_zoom_mode(s->display))
	{
		return false;
	}

	const bool primary = (mods & UI_MOD_CTRL) != 0;
	const bool shift = (mods & UI_MOD_SHIFT) != 0;
	const bool focus_only = primary && !shift;

	if (key == UI_KEY_LEFT)
	{
		if (focus_only)
		{
			df_view_state_focus_next(s, false);
		}
		else
		{
			df_view_state_select_next(s, false, primary, shift);
		}
		return true;
	}
	if (key == UI_KEY_RIGHT)
	{
		if (focus_only)
		{
			df_view_state_focus_next(s, true);
		}
		else
		{
			df_view_state_select_next(s, true, primary, shift);
		}
		return true;
	}
	if (key == UI_KEY_HOME)
	{
		if (focus_only)
		{
			df_view_state_focus_end(s, false);
		}
		else
		{
			df_view_state_select_end(s, false, primary, shift);
		}
		return true;
	}
	if (key == UI_KEY_END)
	{
		if (focus_only)
		{
			df_view_state_focus_end(s, true);
		}
		else
		{
			df_view_state_select_end(s, true, primary, shift);
		}
		return true;
	}
	if (key == UI_KEY_SPACE && primary && !shift)
	{
		df_view_state_toggle_focus(s);
		return true;
	}
	if (key == UI_KEY_UP)
	{
		df_view_state_stop_slideshow(s);
		df_view_items_line_up(primary, shift);
		df_frame_make_visible(s->focus_key);
		return true;
	}
	if (key == UI_KEY_DOWN)
	{
		df_view_state_stop_slideshow(s);
		df_view_items_line_down(primary, shift);
		df_frame_make_visible(s->focus_key);
		return true;
	}
	return false;
}

static void items_items_changed(df_view_state* s, bool path_changed)
{
	state.model = s;
	if (path_changed)
	{
		/* Another listing: nothing of the last one's window shows until the tiles say what does. */
		clear_visible_window();
		state.range_first = 0;
		state.range_count = 0;
		state.range_shown = 0;
		state.scroll_direction = 1;
	}
	rebuild_sections_and_bind(s);
	update_places_and_related_rows(s);
	update_notices_and_footer(s);
}

static void items_display_changed(df_view_state* s)
{
	state.model = s;
	state.block.media_scroll.scroll.offset = (ld_pointf){0.0f, 0.0f};
	ui_update(&state.block.view, ID_MEDIA_SCROLL);
	sync_media_pane(s);
}

static bool items_escape(df_view_state* s)
{
	return items_cancel_comparison(s) || escape_to_duplicates(s);
}

static const df_view_bars items_bars_def = {
	.navigation = true,
	.bottom =
		{
			{.control = DF_BAR_CONTROL_ITEM_SIZE},
			{.control = DF_BAR_CONTROL_ITEM_FILTER},
			{.command = DF_CMD_FILTER_PHOTOS},
			{.command = DF_CMD_FILTER_VIDEOS},
			{.command = DF_CMD_FILTER_AUDIO},
			{.command = DF_CMD_BROWSE_RECURSIVE},
			{.control = DF_BAR_CONTROL_ITEM_TOTALS},
			{.command = DF_CMD_MENU_GROUP_TOOLBAR},
		},
	.bottom_count = 8,
	.bottom_leading =
		{
			{.command = DF_CMD_VIEW_OTHER_SCREEN},
			{.command = DF_CMD_OPTIONS},
			{.command = DF_CMD_MENU_TOOLS},
			{.command = DF_CMD_PLAYBACK_MENU},
			{.command = DF_CMD_MENU_RECENT_CHANGES},
			{.command = DF_CMD_MENU_OPEN_STATUS},
		},
	.bottom_leading_count = 6,
};

static const df_view_bars* items_bars(df_view_state* s)
{
	(void)s;
	return &items_bars_def;
}

static const df_view_menu* items_context_menu(df_view_state* s, ld_pointf at)
{
	if (s == NULL)
	{
		return NULL;
	}
	/* A closed view keeps the bounds it was last laid out with, but no pane of it is under any point. */
	const ld_rectf media_b = state.block.media_scroll.control.bounds;
	if (state.shown && at.x >= media_b.x && at.x < media_b.x + media_b.width && at.y >= media_b.y &&
	    at.y < media_b.y + media_b.height)
	{
		const ld_rectf pic_b = state.block.media_switch.control.bounds;
		if (at.x >= pic_b.x && at.x < pic_b.x + pic_b.width && at.y >= pic_b.y && at.y < pic_b.y + pic_b.height)
		{
			return df_media_view_menu();
		}
		return df_media_details_menu();
	}

	if (s->selected.items.count > 0)
	{
		return &s_listing_menu;
	}
	return &s_listing_space_menu;
}

void df_view_items_video_frame_changed(const df_display_state* d)
{
	if (state.active_monitor_kind != DF_MEDIA_PRES_VIDEO)
	{
		return;
	}
	df_view_sync_video(&state.block.media_video, d);
	ui_update(&state.block.view, ID_MEDIA_VIDEO);
}

void df_view_items_c64_frame_changed(const df_view_state* s)
{
	if (s != NULL && state.model == s && s->view_mode == DF_VIEW_TYPE_ITEMS &&
	    state.active_monitor_kind == DF_MEDIA_PRES_C64_RUNNING && !df_display_is_zoom_mode(s->display) &&
	    df_c64_picture_sync(&state.c64_picture, &state.block.view, ID_MEDIA_C64_FRAME, s->display))
	{
		state.block.media_c64_controls.updates += 1;
		ui_update(&state.block.view, ID_MEDIA_C64_CONTROLS);
	}
}

void df_view_items_tick(df_view_state* s, double time_now)
{
	if (s == NULL || s->view_mode != DF_VIEW_TYPE_ITEMS)
	{
		return;
	}
	place_edge_cover();
	if (time_now >= state.next_first_read_check)
	{
		state.next_first_read_check = time_now + 1.0;
		if (is_first_read(s->item_index) != state.reading_line_active)
		{
			df_frame_invalidate_view(DF_VIEW_INVALID_GROUP_LAYOUT_COMPLETE);
		}
		else
		{
			(void)update_reading_line(s->item_index);
		}
	}

	if (df_search_is_look(&s->search) && s->item_index != NULL)
	{
		const df_look_options options = df_looks_options(df_index_state_looks(s->item_index));
		update_looks_status(s, &options);
	}

	if (time_now >= state.next_thumbnail_retry)
	{
		state.next_thumbnail_retry = time_now + 1.5;
		retry_visible_thumbnails(s);
	}
}

const df_view_ops df_view_items_ops = {
	.type = DF_VIEW_TYPE_ITEMS,
	.view = items_view_ptr,
	.fn = items_view_fn,
	.activate = items_activate,
	.deactivate = items_deactivate,
	.refresh = items_refresh,
	.update_media_elements = items_update_media_elements,
	.items_changed = items_items_changed,
	.display_changed = items_display_changed,
	.escape = items_escape,
	.key_down = items_key_down,
	.bars = items_bars,
	.context_menu = items_context_menu,
};

/* ---- Public queries, navigation, layout, and test hooks ------------------------------------------------------ */

void df_view_items_forget_model(const df_view_state* s)
{
	if (s == NULL)
	{
		return;
	}
	/* The textures go from the table they are in while it stands; a table already gone, or another's, took its own. */
	draw_textures* const textures = s->textures;
	thumb_cache_forget_all(textures != NULL && textures == state.thumb_cache_textures ? textures : NULL);
	look_pictures_forget(textures);
	forget_visible_window(s);
	df_view_items_unbind_listing(s);
	if (state.model == s)
	{
		df_c64_picture_clear(&state.c64_picture, &state.block.view, ID_MEDIA_C64_FRAME);
		df_media_monitor_clear(&state.monitor);
		state.model = NULL;
	}
}

const df_keyboard_region* df_view_items_keyboard_region(df_keyboard_area area)
{
	const df_view_state* s = get_model();
	if (s != NULL && df_display_is_zoom_mode(s->display))
	{
		return NULL;
	}

	static df_keyboard_region s_panel_region;
	static df_keyboard_region s_listing_region;

	switch (area)
	{
	case DF_KEYBOARD_AREA_NONE: return NULL;
	case DF_KEYBOARD_AREA_PANEL:
		s_panel_region.part_count = (s != NULL && !df_item_set_is_empty(&s->selected)) ? 1 : 0;
		return &s_panel_region;
	case DF_KEYBOARD_AREA_LISTING:
	{
		size_t count = state.sections.count;
		if (count == 0 && s != NULL && s->listing.groups.count > 0)
		{
			count = s->listing.groups.count;
		}
		if (count == 0)
		{
			count = 1;
		}
		s_listing_region.part_count = count;
		return &s_listing_region;
	}
	}
	return NULL;
}

int32_t df_layout_media_column(df_media_column_item* const* priority, size_t priority_count,
                               df_media_column_item* const* detail, size_t detail_count,
                               df_media_column_item* const* all, size_t all_count, ld_rect pane,
                               df_media_column_item* media)
{
	const int32_t pane_w = pane.right - pane.left;
	const int32_t pane_h = pane.bottom - pane.top;
	const int32_t gap = DF_PANEL_SPACING;

	if (priority_count == 0)
	{
		int32_t total_h = 0;
		for (size_t i = 0; i < all_count; ++i)
		{
			if (i > 0)
			{
				total_h += gap;
			}
			total_h += all[i]->desired.height;
		}
		if (total_h <= 0)
		{
			return 0;
		}
		const int32_t free_h = pane_h - total_h;
		const int32_t top = (free_h > 0 ? free_h : 0) / 2;
		int32_t y = pane.top + top;
		for (size_t i = 0; i < all_count; ++i)
		{
			const int32_t w = all[i]->desired.width < pane_w ? all[i]->desired.width : pane_w;
			const int32_t h = all[i]->desired.height;
			all[i]->bounds = (ld_rect){pane.left, y, pane.left + w, y + h};
			y += h + gap;
		}
		return top + total_h;
	}

	int32_t non_media_h = 0;
	for (size_t i = 0; i < priority_count; ++i)
	{
		if (i > 0)
		{
			non_media_h += gap;
		}
		if (priority[i] != media)
		{
			non_media_h += priority[i]->desired.height;
		}
	}

	int32_t media_h = media != NULL ? media->desired.height : 0;
	if (media != NULL && media_h + non_media_h > pane_h)
	{
		const int32_t half_pane = pane_h / 2;
		const int32_t floor_px = media->desired.height < half_pane ? media->desired.height : half_pane;
		const int32_t budget = pane_h - non_media_h;
		media_h = budget > floor_px ? budget : floor_px;
	}

	const int32_t block_h = media_h + non_media_h;

	int32_t detail_h = 0;
	for (size_t i = 0; i < detail_count; ++i)
	{
		if (i > 0)
		{
			detail_h += gap;
		}
		detail_h += detail[i]->desired.height;
	}

	const int32_t detail_gap = (block_h > 0 && detail_h > 0) ? gap : 0;
	const int32_t total_h = block_h + detail_gap + detail_h;
	const int32_t free_h = pane_h - total_h;
	const int32_t block_top = (free_h > 0 ? free_h : 0) / 2;

	int32_t y = pane.top + block_top;
	for (size_t i = 0; i < priority_count; ++i)
	{
		const int32_t w = priority[i]->desired.width < pane_w ? priority[i]->desired.width : pane_w;
		const int32_t h = (priority[i] == media) ? media_h : priority[i]->desired.height;
		priority[i]->bounds = (ld_rect){pane.left, y, pane.left + w, y + h};
		y += h + gap;
	}

	y = pane.top + block_top + block_h + detail_gap;
	for (size_t i = 0; i < detail_count; ++i)
	{
		const int32_t w = detail[i]->desired.width < pane_w ? detail[i]->desired.width : pane_w;
		const int32_t h = detail[i]->desired.height;
		detail[i]->bounds = (ld_rect){pane.left, y, pane.left + w, y + h};
		y += h + gap;
	}

	return block_top + total_h;
}

typedef struct df_items_pointer_gesture
{
	bool pressed;
	bool dragged;
	uint64_t key;
	int32_t drag_count;
} df_items_pointer_gesture;

static void items_gesture_press(df_items_pointer_gesture* g, uint64_t key)
{
	g->pressed = true;
	g->dragged = false;
	g->key = key;
}

static void items_gesture_move_outside(df_items_pointer_gesture* g, const df_view_state* vs)
{
	if (g->pressed && !g->dragged && vs != NULL && !df_item_set_is_empty(&vs->selected))
	{
		g->dragged = true;
		g->pressed = false;
		g->drag_count++;
	}
}

static void items_gesture_release(df_items_pointer_gesture* g, df_view_state* vs, uint64_t key)
{
	const bool had_press = g->pressed && !g->dragged && g->key == key;
	g->pressed = false;
	g->dragged = false;
	g->key = 0;
	if (had_press && vs != NULL && key != 0)
	{
		df_view_state_select_item(vs, key, false, false, false);
		(void)df_view_state_update_selection(vs);
	}
}

static void items_gesture_escape(df_items_pointer_gesture* g)
{
	g->pressed = false;
	g->dragged = false;
	g->key = 0;
}

dd_string df_view_items_reading_line_for_test(void)
{
	return state.reading_line_active ? df_cs(state.block.reading_line_buf) : df_string_empty();
}

const df_view_state* df_view_items_model_for_tests(void)
{
	return state.model;
}

void df_view_items_viewer_bounds_for_tests(ld_rectf* out_media, ld_rectf* out_zoom)
{
	if (out_media != NULL)
	{
		*out_media = state.block.media_viewer.control.bounds;
	}
	if (out_zoom != NULL)
	{
		*out_zoom = state.block.zoom_viewer.control.bounds;
	}
}

const ui_viewer_state* df_view_items_viewer_for_tests(bool zoom)
{
	return zoom ? &state.block.zoom_viewer : &state.block.media_viewer;
}

const df_zoom_nav* df_view_items_zoom_nav_for_tests(void)
{
	return &state.zoom_nav;
}

int32_t df_view_items_test_drag_for(df_view_state* vs, int32_t scenario)
{
	df_items_pointer_gesture g = {0};
	const uint64_t key = vs != NULL ? vs->focus_key : 1;

	switch (scenario)
	{
	case 0:
		items_gesture_press(&g, key);
		items_gesture_move_outside(&g, vs);
		return g.drag_count;
	case 1:
		items_gesture_press(&g, key);
		items_gesture_move_outside(&g, vs);
		items_gesture_move_outside(&g, vs);
		return g.drag_count;
	case 2:
		items_gesture_press(&g, key);
		items_gesture_release(&g, NULL, key);
		items_gesture_move_outside(&g, vs);
		return g.drag_count;
	case 3:
		items_gesture_press(&g, key);
		items_gesture_escape(&g);
		items_gesture_move_outside(&g, vs);
		return g.drag_count;
	default: return 0;
	}
}

void df_view_items_test_pointer_release(df_view_state* vs, uint64_t key, bool with_press)
{
	df_items_pointer_gesture g = {0};
	if (with_press)
	{
		items_gesture_press(&g, key);
	}
	items_gesture_release(&g, vs, key);
}

bool df_view_items_is_visible(uint64_t item_key)
{
	const df_view_state* s = get_model();
	if (s == NULL || item_key == 0 || state.window_model != s)
	{
		return false;
	}
	const df_listing* l = &s->listing;
	const size_t total = l->order.count;
	const size_t end = (size_t)state.range_first + state.range_count < total
	                       ? (size_t)state.range_first + state.range_count
	                       : total;
	for (size_t pos = shown_position(l, state.range_first, false); pos < end; pos = shown_position(l, pos + 1, false))
	{
		const df_item* item = df_listing_at_order(l, pos);
		if (item != NULL && item->key == item_key)
		{
			return true;
		}
	}
	return false;
}

void df_view_items_make_visible(uint64_t item_key)
{
	if (item_key != 0 && ui_view_shown(&state.block.view))
	{
		ui_reveal(&state.block.view, ID_ITEMS_TILES, item_key);
	}
}

void df_view_items_sync_selection(const df_view_state* s)
{
	state.block.tiles.items.focus = s->focus_key;
	state.block.tiles.items.anchor = s->selection_anchor_key;
	sync_gallery_rename(s);
	state.block.tiles.selection_pin = s->pin_item_key;
	state.block.tiles.stop_at_ends = df_setting()->stop_at_ends;
	if (ui_view_shown(&state.block.view))
	{
		ui_changed(&state.block.view, ID_ITEMS_TILES, 0);
	}
}

void df_view_items_stage_visible_thumbnails(void)
{
	df_view_state* s = get_model();
	if (s == NULL)
	{
		return;
	}
	/* Each surface the window and the display draw from is staged again where it went, its landing repainting. */
	if (state.window_model == s)
	{
		for (size_t i = 0; i < state.visible_keys.count; ++i)
		{
			df_item* item = df_listing_find(&s->listing, *(const uint64_t*)df_array_at(&state.visible_keys, i));
			if (item != NULL)
			{
				(void)df_item_request_tile_surface(item);
			}
		}
	}
	if (s->display != NULL)
	{
		const uint64_t keys[2] = {s->display->item1_key, s->display->item2_key};
		for (size_t k = 0; k < 2; ++k)
		{
			df_item* item = keys[k] != 0 ? df_listing_find(&s->listing, keys[k]) : NULL;
			if (item != NULL)
			{
				(void)df_item_request_tile_surface(item);
			}
		}
	}
}

bool df_view_items_note_thumbnail_stage(uint64_t key, bool has_surface)
{
	LD_CHECK(df_is_ui_thread());
	const df_view_state* s = state.bound_model;
	if (!state.shown || s == NULL || s != get_model() || s->view_mode != DF_VIEW_TYPE_ITEMS)
	{
		return false;
	}
	state.staged_item = key;
	if (has_surface && state.minimap_pending_item == key)
	{
		state.minimap_pending_item = 0;
		state.minimap_picture_ready = true;
	}
	return true;
}

bool df_view_items_paint_staged_thumbnails(bool paint_only)
{
	LD_CHECK(df_is_ui_thread());
	const uint64_t key = state.staged_item;
	const bool refresh_tooltip = state.minimap_picture_ready;
	state.staged_item = 0;
	state.minimap_picture_ready = false;
	if (!paint_only || key == 0)
	{
		return false;
	}
	/* A staged surface changes pixels, not geometry. A full relayout would dismiss the rail's tooltip. */
	ui_changed(&state.block.view, ID_ITEMS_TILES, key);
	if (refresh_tooltip)
	{
		ui_tooltip_refresh(&state.block.view, ID_ITEMS_TILES);
	}
	return true;
}

static void items_line_step(bool forward, bool primary, bool shift)
{
	df_view_state* s = get_model();
	if (s == NULL)
	{
		return;
	}
	const uint32_t cols = state.block.tiles.columns;
	if (cols > 1 && s->focus_key != 0 && s->listing.order.count > 0)
	{
		for (size_t pos = 0; pos < s->listing.order.count; ++pos)
		{
			const df_item* cur = df_listing_at_order(&s->listing, pos);
			if (cur != NULL && cur->key == s->focus_key)
			{
				const df_item* target = NULL;
				if (forward && pos + cols < s->listing.order.count)
				{
					target = df_listing_at_order(&s->listing, pos + cols);
				}
				else if (!forward && pos >= cols)
				{
					target = df_listing_at_order(&s->listing, pos - cols);
				}
				if (target != NULL)
				{
					df_view_state_stop_slideshow(s);
					if (primary && !shift)
					{
						df_view_state_move_focus(s, target->key);
					}
					else
					{
						df_view_state_select_item(s, target->key, primary, shift, false);
					}
					return;
				}
				break;
			}
		}
	}

	if (primary && !shift)
	{
		df_view_state_focus_next(s, forward);
	}
	else
	{
		df_view_state_select_next(s, forward, primary, shift);
	}
}

void df_view_items_line_up(bool primary, bool shift)
{
	items_line_step(false, primary, shift);
}

void df_view_items_line_down(bool primary, bool shift)
{
	items_line_step(true, primary, shift);
}

void df_view_items_hold_face_press_for_test(bool held)
{
	state.face_press_held_ms = held ? UINT64_C(3600000) : 0;
	state.face_pressed_at = held ? state.face_pressed_at : 0;
}
