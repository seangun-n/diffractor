// This file is part of the Diffractor photo and video organizer
// Copyright 2026  Zac Walker
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Purpose: The Duplicate clips page. A worker compares the collection's clips when the page opens and as more of them
// are read; another reads the files of what looks to be one film, one at a time and never while something plays, to say
// whether it is. A card a set, with its clips at one moment of the film, its buttons, and the menu that asks which clip
// gets every tag.

#include "view_duplicates.h"

#include "app.h"
#include "app_command_ids.h"
#include "app_command_status.h"
#include "app_commands.h"
#include "app_icons.h"
#include "app_settings.h"
#include "app_sidebar.h"
#include "app_text.h"
#include "av_format.h"
#include "df_async.h"
#include "model_faces_search.h"
#include "model_index.h"
#include "model_items.h"
#include "model_search.h"
#include "model_tags.h"
#include "ui_dialog.h"
#include "ui_music.h"
#include "ui_tag_chips.h"
#include "view_movie.h"

#include "libdesktop/draw/color.h"
#include "libdesktop/draw/list.h"
#include "libdesktop/draw/textures.h"
#include "libdesktop/sys/atomic.h"
#include "libdesktop/sys/path.h"
#include "libdesktop/ui/controls.h"
#include "libdesktop/ui/theme.h"
#include "libdesktop/ui/window.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

enum
{
	ID_DUP_SCROLL = 1,
	ID_DUP_TITLE,
	ID_DUP_COUNT,
	ID_DUP_SAME, /* the three kinds, in the order of df_clip_likeness */
	ID_DUP_VERSION,
	ID_DUP_CUT,
	ID_DUP_NOTE,
	ID_DUP_OTHERS,
	ID_DUP_REPEAT,
	ID_DUP_CARD,
	ID_DUP_PILL,
	ID_DUP_PILL_TEXT,
	ID_DUP_DIFFERS,
	ID_DUP_COMPARE,
	ID_DUP_COMBINE,
	ID_DUP_NOT,
	ID_DUP_CELLS = 100, /* a cell's parts are CELL_IDS apart */
	CELL_IDS = 10,
	CELL_BOX = 0,
	CELL_PICTURE,
	CELL_NAME,
	CELL_NAME_TEXT,
	CELL_FACTS,
	CELL_TAGS,
	CELL_DELETE
};

enum
{
	MAX_CARDS = 300,
	CARDS_STEP = 20, /* how many more there are as the end is scrolled to */
	MAX_CELLS = 8,   /* as many as a search names files */
	CELL_WIDTH = 240,
	CELL_HEIGHT = 135,
	DELETE_HEIGHT = 36, /* the row keeps its height without its button, so that no card moves */
	MENU_NAME_WIDTH = 460,
	PICTURES = 256,
	PICTURE_SIDE = 400,
	PICTURE_READS = 2, /* at once, so a drive that seeks is not asked for a page of frames together */
	TIMER_TICK = 1,
	TICK_MS = 250,
	TIMER_OPEN = 2,
	OPEN_WAIT_MS = 300, /* a second click that comes later than this is a click of its own */
	FIND_AGAIN_MS = 3000,
	FACTS_MS = 1000,
	SAVE_EVERY = 20,
	SETTLED_MS = 500, /* a second click on what a first one just changed is not for what is there now */
	MENU_KEEP = 1,    /* the commands of the menus' rows; their item: 1 + set * MAX_CELLS + cell */
	MENU_OPEN,
	MENU_DELETE
};

typedef struct dup_cell
{
	ui_box_state box;
	ui_canvas_state picture;
	ui_button_state name;
	ui_label_state name_text;
	ui_label_state facts;
	ui_label_state tags;
	ui_button_state remove;
	char name_buf[128];
	char facts_buf[96];
	char tags_buf[256];
} dup_cell;

typedef struct dup_card
{
	ui_box_state box;
	ui_canvas_state pill;
	ui_label_state pill_text;
	ui_label_state differs;
	ui_button_state compare;
	ui_button_state combine;
	ui_button_state apart;
	char pill_buf[96];
	char differs_buf[128];
	char combine_buf[64];
	char apart_buf[64];
	dup_cell cells[MAX_CELLS];
} dup_card;

typedef struct dup_block
{
	ui_view view;
	ui_scroll_state scroll;
	ui_label_state title;
	ui_label_state count;
	ui_check_state kinds[DF_CLIP_LIKENESS_COUNT];
	ui_label_state note;
	ui_button_state others;
	ui_repeat_state repeat;
	char count_buf[128];
	char note_buf[256];
	dup_card cards[MAX_CARDS];
} dup_block;

#define IN_CARD(member) (offsetof(dup_block, cards) + offsetof(dup_card, member))
#define IN_CELL(n, member) ((uint32_t)(IN_CARD(cells) + (n) * sizeof(dup_cell) + offsetof(dup_cell, member)))
#define CELL_ID(n, part) (ID_DUP_CELLS + (n) * CELL_IDS + (part))

// clang-format off
#define DUP_CELL(n) \
	{.kind = UI_COLUMN, .children = 5, .id = CELL_ID(n, CELL_BOX), .width = CELL_WIDTH, .gap = 1, \
	 .state = IN_CELL(n, box)}, \
	{.kind = UI_CANVAS, .id = CELL_ID(n, CELL_PICTURE), .height = CELL_HEIGHT, .state = IN_CELL(n, picture), \
	 .flags = UI_TOOLTIP}, \
	{.kind = UI_DOCK, .children = 2}, \
	{.kind = UI_LABEL, .id = CELL_ID(n, CELL_NAME_TEXT), .dock = UI_FILL, .style = UI_TEXT_STRONG, \
	 .state = IN_CELL(n, name_text), .buffer = IN_CELL(n, name_buf), .capacity = sizeof(((dup_cell*)0)->name_buf), \
	 .flags = UI_DECORATIVE}, \
	{.kind = UI_BUTTON, .id = CELL_ID(n, CELL_NAME), .dock = UI_OVER, .style = UI_BUTTON_LINK, \
	 .state = IN_CELL(n, name), .buffer = IN_CELL(n, name_buf), .capacity = sizeof(((dup_cell*)0)->name_buf), \
	 .flags = UI_TOOLTIP | UI_BUTTON_ICON_ONLY}, \
	{.kind = UI_LABEL, .id = CELL_ID(n, CELL_FACTS), .style = UI_TEXT_SMALL, .pad_x = 2, .state = IN_CELL(n, facts), \
	 .buffer = IN_CELL(n, facts_buf), .capacity = sizeof(((dup_cell*)0)->facts_buf)}, \
	{.kind = UI_LABEL, .id = CELL_ID(n, CELL_TAGS), .pad_x = 2, .state = IN_CELL(n, tags), \
	 .buffer = IN_CELL(n, tags_buf), .capacity = sizeof(((dup_cell*)0)->tags_buf), .flags = UI_WRAP}, \
	{.kind = UI_ROW, .children = 1, .height = DELETE_HEIGHT, .pad_y = 4}, \
	{.kind = UI_BUTTON, .id = CELL_ID(n, CELL_DELETE), .icon = DF_ICON_DEL, .label = DF_T_DUPLICATE_DELETE, \
	 .state = IN_CELL(n, remove), .flags = UI_TOOLTIP}

static const ui_def duplicates_def[] = {
	{.kind = UI_SCROLL, .children = 1, .id = ID_DUP_SCROLL, .state = offsetof(dup_block, scroll),
	 .style = UI_SCROLL_VERTICAL},
	{.kind = UI_COLUMN, .children = 4, .pad = 16, .gap = 10},
	{.kind = UI_ROW, .children = 2, .gap = 14},
	{.kind = UI_LABEL, .id = ID_DUP_TITLE, .align = UI_ALIGN_CENTRE, .state = offsetof(dup_block, title),
	 .label = DF_T_DUPLICATE_CLIPS, .style = UI_TEXT_HEADING},
	{.kind = UI_LABEL, .id = ID_DUP_COUNT, .align = UI_ALIGN_CENTRE, .state = offsetof(dup_block, count),
	 .buffer = offsetof(dup_block, count_buf), .capacity = sizeof(((dup_block*)0)->count_buf),
	 .style = UI_TEXT_MUTED},
	{.kind = UI_ROW, .children = 4, .gap = 18, .flags = UI_WRAP},
	{.kind = UI_CHECK, .id = ID_DUP_SAME, .state = offsetof(dup_block, kinds), .label = DF_T_DUPLICATE_EXACT},
	{.kind = UI_CHECK, .id = ID_DUP_VERSION, .state = offsetof(dup_block, kinds) + sizeof(ui_check_state),
	 .label = DF_T_DUPLICATE_VERSION},
	{.kind = UI_CHECK, .id = ID_DUP_CUT, .state = offsetof(dup_block, kinds) + 2 * sizeof(ui_check_state),
	 .label = DF_T_DUPLICATE_CUT},
	{.kind = UI_BUTTON, .id = ID_DUP_OTHERS, .style = UI_BUTTON_LINK, .state = offsetof(dup_block, others),
	 .label = DF_T_DUPLICATE_OTHER_FILES},
	{.kind = UI_LABEL, .id = ID_DUP_NOTE, .state = offsetof(dup_block, note),
	 .buffer = offsetof(dup_block, note_buf), .capacity = sizeof(((dup_block*)0)->note_buf),
	 .style = UI_TEXT_MUTED, .flags = UI_WRAP},
	{.kind = UI_REPEAT, .children = 1, .id = ID_DUP_REPEAT, .gap = 12, .state = offsetof(dup_block, repeat),
	 .extra = offsetof(dup_block, cards), .extra_capacity = sizeof(((dup_block*)0)->cards),
	 .stride = sizeof(dup_card), .style = UI_REPEAT_COLUMN},
	{.kind = UI_COLUMN, .children = 2, .id = ID_DUP_CARD, .pad = 12, .gap = 10, .state = IN_CARD(box),
	 .flags = UI_PANEL},
	{.kind = UI_ROW, .children = 2, .gap = 10, .align = UI_JUSTIFY_BETWEEN, .flags = UI_WRAP},
	{.kind = UI_ROW, .children = 2, .gap = 10, .align = UI_ALIGN_CENTRE},
	{.kind = UI_DOCK, .children = 2, .align = UI_ALIGN_CENTRE},
	{.kind = UI_CANVAS, .id = ID_DUP_PILL, .dock = UI_OVER, .state = IN_CARD(pill), .flags = UI_DECORATIVE},
	{.kind = UI_ROW, .children = 1, .dock = UI_FILL, .pad_x = 12, .pad_y = 4},
	{.kind = UI_LABEL, .id = ID_DUP_PILL_TEXT, .state = IN_CARD(pill_text),
	 .buffer = IN_CARD(pill_buf), .capacity = sizeof(((dup_card*)0)->pill_buf), .style = UI_TEXT_STRONG},
	{.kind = UI_LABEL, .id = ID_DUP_DIFFERS, .align = UI_ALIGN_CENTRE, .state = IN_CARD(differs),
	 .buffer = IN_CARD(differs_buf), .capacity = sizeof(((dup_card*)0)->differs_buf), .style = UI_TEXT_MUTED},
	{.kind = UI_ROW, .children = 3, .gap = 8, .align = UI_ALIGN_CENTRE},
	/* These two keep their width whatever they say, so that the next click meets the button it was meant for. */
	{.kind = UI_BUTTON, .id = ID_DUP_COMPARE, .state = IN_CARD(compare), .label = DF_T_DUPLICATE_COMPARE,
	 .flags = UI_TOOLTIP},
	{.kind = UI_BUTTON, .id = ID_DUP_COMBINE, .min_width = 136, .state = IN_CARD(combine),
	 .buffer = IN_CARD(combine_buf), .capacity = sizeof(((dup_card*)0)->combine_buf), .flags = UI_TOOLTIP},
	{.kind = UI_BUTTON, .id = ID_DUP_NOT, .min_width = 120, .state = IN_CARD(apart),
	 .buffer = IN_CARD(apart_buf), .capacity = sizeof(((dup_card*)0)->apart_buf), .flags = UI_TOOLTIP},
	{.kind = UI_ROW, .children = MAX_CELLS, .gap = 14, .flags = UI_WRAP},
	DUP_CELL(0), DUP_CELL(1), DUP_CELL(2), DUP_CELL(3), DUP_CELL(4), DUP_CELL(5), DUP_CELL(6), DUP_CELL(7),
};
// clang-format on

/* The frame a clip of a set shows, read when its card is painted and kept while it is among the last PICTURES used. */
typedef struct dup_picture
{
	uint64_t key;
	int64_t modified;
	uint32_t time_ms;
	uint64_t used;
	draw_texture_ref tex;
	ld_size size;
	bool pending;
	bool failed;
} dup_picture;

typedef struct dup_picture_read
{
	uint64_t key;
	dd_string path; /* interned */
	int64_t modified;
	uint32_t time_ms;
	const df_image* frame; /* the answer; null where it could not be read */
} dup_picture_read;

typedef struct dup_find
{
	df_index_state* index;
	uint32_t cancel_gen;
	bool cuts;
	bool finished;
	df_clip_links links;
} dup_find;

typedef struct dup_check
{
	df_looks* looks;
	dd_string path; /* interned */
	int64_t modified;
	uint32_t cancel_gen;
	uint64_t content; /* the answer; 0 where it was stopped or its file has gone */
} dup_check;

typedef enum dup_gone
{
	DUP_HERE = 0,
	DUP_IN_TRASH, /* deleted from this page */
	DUP_DELETED
} dup_gone;

/* A clip of a card, as its file was when its words were last written. */
typedef struct dup_member
{
	df_set_clip clip;
	uint32_t time_ms;
	dd_string tags;    /* interned */
	int64_t file_time; /* its file's, when it was last looked for */
	bool looked_for;
	bool there;
	dup_gone gone;
} dup_member;

/* A card. Its place, and its clips' places in it, stay as they are until the page is closed, whatever is done with it:
   a card that moved would put another clip under the pointer. */
typedef struct dup_set
{
	df_clip_set set; /* first and count are in state.members */
	bool apart;      /* the user said so here */
	uint64_t apart_ms;
	dd_string combining; /* interned: the clip that is being given every tag; empty: none */
} dup_set;

typedef struct dup_state
{
	dup_block block;
	df_view_state* s;
	bool is_ready;
	bool active;
	bool found;    /* once this session */
	bool finding;  /* a worker compares the clips */
	bool find_due; /* and again after */
	bool checking; /* a worker reads a file */
	uint32_t unsaved;
	uint32_t looks_seen; /* the looks' generation the last comparing began at */
	uint64_t found_ms;
	uint64_t facts_ms;
	df_cancel find_cancel;
	df_cancel check_cancel;
	df_duplicate_memory memory;
	df_clip_links links;
	df_clip_sets sets; /* as last found, in an order of their own */
	df_array cards;    /* dup_set */
	df_array members;  /* dup_member */
	df_search opened;  /* the listing last opened from here */
	bool has_opened;
	dd_string waiting; /* interned: the clip that was clicked and is about to open */
	float left_at;     /* how far down the page was when it was last left */
	df_hash skipped; /* files whose drive was not there when they were to be read: df_item_key -> 1 */
	uint32_t shown;  /* cards */
	dup_picture pictures[PICTURES];
	const draw_textures* textures;
	uint64_t clock;
	uint32_t reads;
	char title[DF_LINE_CAP];
	df_view_bars bars;
} dup_state;

static dup_state state = {
	.block = {.view = {.def = duplicates_def,
                       .count = (uint32_t)(sizeof duplicates_def / sizeof duplicates_def[0]),
                       .size = (uint32_t)sizeof(dup_block),
                       .name = DD_STR("duplicates")}},
};

static const ui_color PILL_COLORS[DF_CLIP_LIKENESS_COUNT] = {UINT32_C(0xFF3F7A1C), UINT32_C(0xFF005A8A),
                                                             UINT32_C(0xFF8A4A2C)};

static uint32_t clips_known; /* atomic: how many clips the sets hold + 1; 0 until they are found */

static void ensure_ready(void)
{
	if (state.is_ready)
	{
		return;
	}
	state.is_ready = true;
	df_duplicate_memory_init(&state.memory);
	df_clip_links_init(&state.links);
	df_clip_sets_init(&state.sets);
	df_array_init(&state.cards, sizeof(dup_set));
	df_array_init(&state.members, sizeof(dup_member));
	df_hash_init(&state.skipped);
	state.shown = CARDS_STEP;
	state.block.kinds[DF_CLIP_SAME_FILM].value = 1;
	state.block.kinds[DF_CLIP_VERSION].value = 1;
	char folder_buf[DF_PATH_CAP];
	char path_buf[DF_PATH_CAP];
	dd_string folder = {NULL, 0};
	if (df_app_data_folder(dd_slice_of(folder_buf, sizeof folder_buf), &folder) == DD_OK && folder.len > 0)
	{
		df_duplicate_memory_load(&state.memory, df_path_combine(folder, df_cs("diffractor-duplicates.txt"),
		                                                        dd_slice_of(path_buf, sizeof path_buf)));
	}
}

static dup_set* set_at(size_t i)
{
	return (dup_set*)df_array_at(&state.cards, i);
}

static dup_member* member_at(const dup_set* card, uint32_t i)
{
	return (dup_member*)df_array_at(&state.members, card->set.first + i);
}

static uint32_t cells_of(const dup_set* card)
{
	return card->set.count < MAX_CELLS ? card->set.count : MAX_CELLS;
}

static bool is_live(const dup_member* m)
{
	return m->there && m->gone == DUP_HERE;
}

static uint32_t live_cells(const dup_set* card)
{
	uint32_t live = 0;
	for (uint32_t i = 0; i < cells_of(card); ++i)
	{
		live += is_live(member_at(card, i)) ? 1u : 0u;
	}
	return live;
}

/* Whether something is left to do with a card: it has two clips still, and they are duplicates. */
static bool is_open_set(const dup_set* card)
{
	return !card->apart && live_cells(card) > 1;
}

/* The card and cell of the clip at path. */
static bool find_cell(dd_string path, size_t* set, uint32_t* cell)
{
	for (size_t i = 0; i < state.cards.count; ++i)
	{
		for (uint32_t c = 0; c < cells_of(set_at(i)); ++c)
		{
			if (df_text_ieq(member_at(set_at(i), c)->clip.path, path))
			{
				*set = i;
				*cell = c;
				return true;
			}
		}
	}
	return false;
}

static void forget_places(void)
{
	df_array_clear(&state.cards);
	df_array_clear(&state.members);
}

/* ---- What the cards say -------------------------------------------------------------------------------------- */

static dd_string tags_text(dd_string tags, dd_slice_u8 out)
{
	df_tag_set held;
	df_tag_set_init(&held);
	(void)df_tag_set_parse(&held, tags);
	const dd_string text = df_tag_set_to_string(&held, df_cs(", "), false, out);
	df_tag_set_free(&held);
	return text;
}

/* 0:09, 12:30, 1:02:03 */
static dd_string clock_text(int32_t seconds, dd_slice_u8 out)
{
	const int32_t h = seconds / 3600;
	const int n = h > 0 ? snprintf((char*)out.p, out.len, "%d:%02d:%02d", (int)h, (int)(seconds / 60 % 60),
	                               (int)(seconds % 60))
	                    : snprintf((char*)out.p, out.len, "%d:%02d", (int)(seconds / 60), (int)(seconds % 60));
	return dd_string_make(out.p, n > 0 && (size_t)n < out.len ? (size_t)n : 0u);
}

static void show_part(ui_control* control, bool shown)
{
	control->flags &= ~(uint32_t)UI_HIDDEN;
	control->flags |= shown ? 0u : UI_HIDDEN;
}

static void write_cell(dup_cell* cell, const dup_member* m, bool open, const ui_theme* theme)
{
	const df_set_clip* clip = &m->clip;
	const float scale = state.block.view.scale > 0.0f ? state.block.view.scale : 1.0f;
	/* Bold is wider than the text it is measured by. */
	df_window_text_fit(dd_slice_of(cell->name_buf, sizeof cell->name_buf), sys_path_file_name(clip->path),
	                   (float)CELL_WIDTH * 0.9f, scale);
	char length_buf[32];
	char size_buf[32];
	const df_fmt_arg bytes = df_arg_size(clip->size);
	const dd_string length = clock_text(clip->seconds, dd_slice_of(length_buf, sizeof length_buf));
	const dd_string size = df_format(df_cs("{0}"), (df_fmt_args){&bytes, 1}, dd_slice_of(size_buf, sizeof size_buf));
	(void)snprintf(cell->facts_buf, sizeof cell->facts_buf, "%.*s \xC2\xB7 %d\xC3\x97%d \xC2\xB7 %.*s", (int)length.len,
	               (const char*)length.p, (int)clip->width, (int)clip->height, (int)size.len, (const char*)size.p);
	const dd_string tags = tags_text(m->tags, dd_slice_of(cell->tags_buf, sizeof cell->tags_buf));
	if (tags.len == 0)
	{
		(void)df_text_copy(dd_slice_of(cell->tags_buf, sizeof cell->tags_buf), df_tt(DF_T_DUPLICATE_NO_TAGS));
	}
	const bool live = is_live(m);
	cell->tags.color = tags.len == 0 || !live ? theme->text_muted : theme->link;
	cell->name_text.color = live ? 0 : theme->text_muted;
	cell->facts.color = live ? 0 : theme->text_muted;
	cell->name.control.flags &= ~(uint32_t)UI_DISABLED;
	cell->name.control.flags |= live ? 0u : UI_DISABLED;
	cell->picture.wants = UI_CANVAS_POINTER;
	cell->picture.cursor = live ? UI_CURSOR_LINK : 0;
	show_part(&cell->remove.control, live && open);
}

static bool has_tags_to_combine(const dup_set* card);

/* What tells clips that are the same film apart. */
static df_text_id what_films_differ_in(const dup_set* card)
{
	dd_string name = {NULL, 0};
	bool names_differ = false;
	for (uint32_t i = 0; i < cells_of(card); ++i)
	{
		const dup_member* m = member_at(card, i);
		if (is_live(m))
		{
			const dd_string its = sys_path_file_name(m->clip.path);
			names_differ |= name.len > 0 && !dd_string_eq(name, its);
			name = its;
		}
	}
	const bool tags_differ = has_tags_to_combine(card);
	return names_differ || live_cells(card) < 2
	           ? (tags_differ ? DF_T_DUPLICATE_ONLY_NAMES : DF_T_DUPLICATE_ONLY_THE_NAME)
	           : (tags_differ ? DF_T_DUPLICATE_ONLY_FOLDERS : DF_T_DUPLICATE_ONLY_THE_FOLDER);
}

static dd_string what_differs(const dup_set* card)
{
	const df_clip_set* set = &card->set;
	return df_tt(card->apart            ? DF_T_DUPLICATE_APART
	             : set->unchecked       ? DF_T_DUPLICATE_CHECKING
	             : set->lengths_differ  ? DF_T_DUPLICATE_LENGTHS
	             : set->pictures_differ ? DF_T_DUPLICATE_SMALLER_PICTURE
	             : set->likeness != DF_CLIP_SAME_FILM
	                 ? (set->sizes_differ ? DF_T_DUPLICATE_SMALLER_FILE : DF_T_DUPLICATE_SAVED_OTHERWISE)
	                 : what_films_differ_in(card));
}

/* Puts in missing the tags that the clips from (bits by cell) have and none of the clips to has. */
static void missing_tags(const dup_set* card, uint32_t from, uint32_t to, df_tag_set* missing)
{
	df_tag_set has;
	df_tag_set_init(&has);
	for (uint32_t i = 0; i < cells_of(card); ++i)
	{
		df_tag_set its;
		df_tag_set_init(&its);
		(void)df_tag_set_parse(&its, (to >> i & 1u) != 0 ? member_at(card, i)->tags : df_string_empty());
		for (size_t t = 0; t < df_tag_set_size(&its); ++t)
		{
			(void)df_tag_set_add_one(&has, df_tag_set_at(&its, t));
		}
		df_tag_set_free(&its);
	}
	for (uint32_t i = 0; i < cells_of(card); ++i)
	{
		df_tag_set its;
		df_tag_set_init(&its);
		(void)df_tag_set_parse(&its, (from >> i & 1u) != 0 ? member_at(card, i)->tags : df_string_empty());
		for (size_t t = 0; t < df_tag_set_size(&its); ++t)
		{
			const dd_string tag = df_tag_set_at(&its, t);
			bool known = false;
			for (size_t h = 0; h < df_tag_set_size(&has) && !known; ++h)
			{
				known = df_same_tag(df_tag_set_at(&has, h), tag);
			}
			if (!known)
			{
				(void)df_tag_set_add_one(&has, tag);
				(void)df_tag_set_add_one(missing, tag);
			}
		}
		df_tag_set_free(&its);
	}
	df_tag_set_free(&has);
}

/* The clips of a card that are still there, but for one, as bits by cell. */
static uint32_t live_but(const dup_set* card, uint32_t cell)
{
	uint32_t bits = 0;
	for (uint32_t i = 0; i < cells_of(card); ++i)
	{
		bits |= i != cell && is_live(member_at(card, i)) ? 1u << i : 0u;
	}
	return bits;
}

static bool lacks_tags(const dup_set* card, uint32_t cell)
{
	df_tag_set missing;
	df_tag_set_init(&missing);
	missing_tags(card, live_but(card, cell), 1u << cell, &missing);
	const bool any = df_tag_set_size(&missing) > 0;
	df_tag_set_free(&missing);
	return any;
}

static bool has_tags_to_combine(const dup_set* card)
{
	for (uint32_t i = 0; i < cells_of(card); ++i)
	{
		if (is_live(member_at(card, i)) && lacks_tags(card, i))
		{
			return true;
		}
	}
	return false;
}

/* Names the clips of a card with the tags each now has, whatever their order. */
static uint64_t tags_key(const dup_set* card)
{
	uint64_t key = 0;
	for (uint32_t i = 0; i < cells_of(card); ++i)
	{
		const dup_member* m = member_at(card, i);
		if (is_live(m))
		{
			key += df_hash_combine(df_item_key(m->clip.path), df_hash_string(m->tags));
		}
	}
	return key;
}

static uint32_t clips_in_sets(uint32_t* sets)
{
	uint32_t clips = 0;
	*sets = 0;
	for (size_t i = 0; i < state.cards.count; ++i)
	{
		const dup_set* card = set_at(i);
		if (is_open_set(card))
		{
			++*sets;
			clips += live_cells(card) + card->set.count - cells_of(card);
		}
	}
	return clips;
}

static void write_note(void)
{
	const dd_slice_u8 note = dd_slice_of(state.block.note_buf, sizeof state.block.note_buf);
	const df_index_state* index = state.s != NULL ? state.s->item_index : NULL;
	const df_look_progress read = index != NULL && index->looks != NULL ? df_looks_progress(index->looks)
	                                                                    : (df_look_progress){0};
	dd_string text = {NULL, 0};
	if (!state.found)
	{
		text = df_text_copy(note, df_tt(DF_T_DUPLICATE_LOOKING));
	}
	else if (read.eligible > read.done)
	{
		text = df_format_plural(DF_P_DUPLICATE_UNREAD_FMT, (int64_t)read.eligible - read.done, 0, note);
	}
	else if (state.cards.count == 0)
	{
		text = df_text_copy(note, df_tt(DF_T_DUPLICATE_NONE));
	}
	else
	{
		state.block.note_buf[0] = '\0';
	}
	show_part(&state.block.note.control, text.len > 0);

	state.block.count_buf[0] = '\0';
	if (state.found)
	{
		char sets_buf[64];
		char clips_buf[64];
		uint32_t set_count = 0;
		const uint32_t clip_count = clips_in_sets(&set_count);
		const dd_string sets = df_format_plural(DF_P_DUPLICATE_SETS_FMT, set_count, 0,
		                                        dd_slice_of(sets_buf, sizeof sets_buf));
		const dd_string clips = df_format_plural(DF_P_FACES_CLIPS_FMT, clip_count, 0,
		                                         dd_slice_of(clips_buf, sizeof clips_buf));
		(void)snprintf(state.block.count_buf, sizeof state.block.count_buf, "%.*s, %.*s", (int)sets.len,
		               (const char*)sets.p, (int)clips.len, (const char*)clips.p);
	}
}

static void enable_part(ui_control* control, bool enabled)
{
	control->flags &= ~(uint32_t)UI_DISABLED;
	control->flags |= enabled ? 0u : UI_DISABLED;
}

/* Remembers a set as combined once the clip chosen has every tag. */
static void settle_combining(dup_set* card)
{
	size_t set = 0;
	uint32_t cell = 0;
	if (card->combining.len > 0 && find_cell(card->combining, &set, &cell) && set_at(set) == card &&
	    !lacks_tags(card, cell))
	{
		df_duplicate_memory_set_combined(&state.memory, tags_key(card));
		++state.unsaved;
		card->combining = df_string_empty();
	}
}

/* Writes every card shown from the sets and what the files now hold, then lays the page out again. */
static void write_cards(void)
{
	ui_theme theme;
	df_window_theme(&theme);
	const size_t sets = state.cards.count < MAX_CARDS ? state.cards.count : MAX_CARDS;
	const uint32_t count = sets < state.shown ? (uint32_t)sets : state.shown;
	for (uint32_t i = 0; i < count; ++i)
	{
		dup_set* set = set_at(i);
		dup_card* card = &state.block.cards[i];
		static const df_text_id names[DF_CLIP_LIKENESS_COUNT] = {DF_T_DUPLICATE_EXACT, DF_T_DUPLICATE_VERSION,
		                                                         DF_T_DUPLICATE_CUT};
		(void)df_text_copy(dd_slice_of(card->pill_buf, sizeof card->pill_buf), df_tt(names[set->set.likeness]));
		card->pill_text.color = UINT32_C(0xFFFFFFFF);
		(void)df_text_copy(dd_slice_of(card->differs_buf, sizeof card->differs_buf), what_differs(set));
		settle_combining(set);
		const bool open = is_open_set(set);
		const bool combined = df_duplicate_memory_is_combined(&state.memory, tags_key(set));
		(void)df_text_copy(dd_slice_of(card->combine_buf, sizeof card->combine_buf),
		                   df_tt(combined ? DF_T_DUPLICATE_COMBINED : DF_T_DUPLICATE_COMBINE));
		card->combine.icon = combined ? DF_ICON_CHECK : 0;
		(void)df_text_copy(dd_slice_of(card->apart_buf, sizeof card->apart_buf),
		                   df_tt(set->apart ? DF_T_DUPLICATE_APART_UNDO : DF_T_DUPLICATE_NOT));
		enable_part(&card->compare.control, open);
		enable_part(&card->combine.control, open && !combined && has_tags_to_combine(set));
		enable_part(&card->apart.control, set->apart || open);
		for (uint32_t c = 0; c < MAX_CELLS; ++c)
		{
			const bool shown = c < cells_of(set);
			show_part(&card->cells[c].box.control, shown);
			if (shown)
			{
				write_cell(&card->cells[c], member_at(set, c), open, &theme);
			}
		}
	}
	state.block.repeat.count = count;
	write_note();
	if (ui_view_shown(&state.block.view))
	{
		ui_update_view(&state.block.view);
	}
}

/* The file of m changed. True where only what Diffractor writes in it did, so that it holds the film it did. */
static bool is_same_film(df_index_state* index, dup_member* m, const df_index_file* file)
{
	/* Diffractor's own change of metadata moves the look's time on with the file's; anything else reads the clip anew,
	   and until then it may be another film. */
	df_look_clip look;
	if (!df_looks_find(index->looks, m->clip.path, &look) || look.stamp != file->file_modified ||
	    df_look_key(&look) != m->clip.look_key)
	{
		return false;
	}
	const uint64_t content = df_duplicate_memory_content(&state.memory, m->clip.path, m->clip.modified);
	if (content != 0)
	{
		df_duplicate_memory_set_content(&state.memory, m->clip.path, file->file_modified, content);
		++state.unsaved;
	}
	m->clip.modified = file->file_modified;
	m->clip.size = file->size;
	for (size_t i = 0; i < state.links.clips.count; ++i)
	{
		df_set_clip* clip = (df_set_clip*)df_array_at(&state.links.clips, i);
		if (dd_string_eq(clip->path, m->clip.path))
		{
			*clip = m->clip;
		}
	}
	return true;
}

/* Reads again what the index holds of the clips shown. Answers whether anything the cards say changed; *moved where a
   file has just left the collection, or become another than was compared. */
static bool read_facts(bool* moved)
{
	bool changed = false;
	*moved = false;
	if (state.s == NULL || state.s->item_index == NULL)
	{
		return false;
	}
	df_index_state* index = state.s->item_index;
	for (size_t i = 0; i < state.members.count; ++i)
	{
		dup_member* m = (dup_member*)df_array_at(&state.members, i);
		df_index_file file;
		const bool there = df_index_state_find_item(index, m->clip.path, &file);
		if (there && file.file_modified != m->clip.modified)
		{
			if (is_same_film(index, m, &file))
			{
				changed = true;
			}
			else
			{
				*moved = *moved || m->file_time != file.file_modified;
			}
		}
		m->file_time = there ? file.file_modified : 0;
		*moved = *moved || (!there && (m->there || !m->looked_for));
		/* What a clip that has gone had is still said. */
		const dd_string tags = !there ? m->tags : file.has_metadata ? file.metadata.tags : df_string_empty();
		changed = changed || !m->looked_for || there != m->there || !dd_string_eq(tags, m->tags);
		m->looked_for = true;
		m->there = there;
		m->tags = tags;
	}
	return changed;
}

static uint64_t path_key(dd_string path)
{
	return df_item_key(path);
}

/* Adds to members the clips card had, in the places they had, then those found with them now. found: the set they are
   in as last found, or null. */
static void keep_card(const dup_set* card, const df_clip_set* found, const df_hash* linked, df_array* cards,
                      df_array* members)
{
	dup_set kept = *card;
	kept.set.first = (uint32_t)members->count;
	bool joined = false;
	for (uint32_t i = 0; i < card->set.count; ++i)
	{
		dup_member m = *(const dup_member*)df_array_at(&state.members, card->set.first + i);
		bool is_one = found == NULL || m.gone != DUP_HERE || !df_hash_get(linked, path_key(m.clip.path), NULL);
		for (uint32_t k = 0; found != NULL && k < found->count; ++k)
		{
			const df_set_member* f = (const df_set_member*)df_array_at(&state.sets.members, found->first + k);
			const df_set_clip* clip = (const df_set_clip*)df_array_at(&state.links.clips, f->clip);
			if (dd_string_eq(clip->path, m.clip.path))
			{
				m.clip = *clip;
				is_one = true;
			}
		}
		if (is_one)
		{
			(void)df_array_append(members, dd_view_of(&m, sizeof m));
		}
	}
	const size_t old = members->count;
	for (uint32_t k = 0; found != NULL && k < found->count; ++k)
	{
		const df_set_member* f = (const df_set_member*)df_array_at(&state.sets.members, found->first + k);
		const df_set_clip* clip = (const df_set_clip*)df_array_at(&state.links.clips, f->clip);
		bool known = false;
		for (size_t i = kept.set.first; i < old && !known; ++i)
		{
			known = dd_string_eq(((const dup_member*)df_array_at(members, i))->clip.path, clip->path);
		}
		if (!known)
		{
			const dup_member m = {.clip = *clip, .time_ms = f->time_ms, .there = true};
			(void)df_array_append(members, dd_view_of(&m, sizeof m));
			joined = true;
		}
	}
	/* The moment shown is one all of them share, and another joined. */
	for (uint32_t k = 0; joined && k < found->count; ++k)
	{
		const df_set_member* f = (const df_set_member*)df_array_at(&state.sets.members, found->first + k);
		const df_set_clip* clip = (const df_set_clip*)df_array_at(&state.links.clips, f->clip);
		for (size_t i = kept.set.first; i < members->count; ++i)
		{
			dup_member* m = (dup_member*)df_array_at(members, i);
			if (dd_string_eq(m->clip.path, clip->path))
			{
				m->time_ms = f->time_ms;
			}
		}
	}
	if (found != NULL)
	{
		const uint32_t first = kept.set.first;
		kept.set = *found;
		kept.set.first = first;
		kept.apart = false;
	}
	kept.set.count = (uint32_t)members->count - kept.set.first;
	(void)df_array_append(cards, dd_view_of(&kept, sizeof kept));
}

/* Whether a card no set was found for stays: the user settled it, or a file of it cannot be judged now - it is being
   written, or has gone. Else its clips turned out not to be the same. */
static bool outlives_its_set(const dup_set* card, const df_hash* linked)
{
	bool stays = card->apart;
	for (uint32_t i = 0; i < card->set.count && !stays; ++i)
	{
		const dup_member* m = member_at(card, i);
		stays = !is_live(m) || !df_hash_get(linked, path_key(m->clip.path), NULL);
	}
	return stays;
}

/* Makes the cards of the sets found: those there already where they were, new ones after them. */
static void arrange(void)
{
	df_hash linked; /* a clip in state.links -> 1 */
	df_hash in_set; /* a clip in a set found -> that set */
	df_array used;
	df_array cards;
	df_array members;
	df_hash_init(&linked);
	df_hash_init(&in_set);
	df_array_init(&used, sizeof(bool));
	df_array_init(&cards, sizeof(dup_set));
	df_array_init(&members, sizeof(dup_member));
	for (size_t i = 0; i < state.links.clips.count; ++i)
	{
		(void)df_hash_put(&linked, path_key(((const df_set_clip*)df_array_at(&state.links.clips, i))->path), 1);
	}
	for (size_t i = 0; i < state.sets.sets.count; ++i)
	{
		const bool no = false;
		(void)df_array_append(&used, dd_view_of(&no, sizeof no));
		const df_clip_set* set = (const df_clip_set*)df_array_at(&state.sets.sets, i);
		for (uint32_t k = 0; k < set->count; ++k)
		{
			const df_set_member* m = (const df_set_member*)df_array_at(&state.sets.members, set->first + k);
			(void)df_hash_put(&in_set, path_key(((const df_set_clip*)df_array_at(&state.links.clips, m->clip))->path),
			                  i);
		}
	}
	for (size_t i = 0; i < state.cards.count && used.count == state.sets.sets.count; ++i)
	{
		const dup_set* card = set_at(i);
		const df_clip_set* found = NULL;
		for (uint32_t k = 0; k < card->set.count && found == NULL; ++k)
		{
			uint64_t at = 0;
			const dd_string path = ((const dup_member*)df_array_at(&state.members, card->set.first + k))->clip.path;
			if (df_hash_get(&in_set, path_key(path), &at) && !*(const bool*)df_array_at(&used, (size_t)at))
			{
				*(bool*)df_array_at(&used, (size_t)at) = true;
				found = (const df_clip_set*)df_array_at(&state.sets.sets, (size_t)at);
			}
		}
		if (found != NULL || outlives_its_set(card, &linked))
		{
			keep_card(card, found, &linked, &cards, &members);
		}
	}
	const dup_set fresh = {.combining = {NULL, 0}};
	for (size_t i = 0; i < used.count; ++i)
	{
		if (!*(const bool*)df_array_at(&used, i))
		{
			keep_card(&fresh, (const df_clip_set*)df_array_at(&state.sets.sets, i), &linked, &cards, &members);
		}
	}
	df_array_free(&state.cards);
	df_array_free(&state.members);
	state.cards = cards;
	state.members = members;
	df_array_free(&used);
	df_hash_free(&linked);
	df_hash_free(&in_set);
}

static void group(void)
{
	bool shown[DF_CLIP_LIKENESS_COUNT];
	for (size_t i = 0; i < DF_CLIP_LIKENESS_COUNT; ++i)
	{
		shown[i] = state.block.kinds[i].value != 0;
	}
	df_clip_sets_find(&state.links, &state.memory, shown, &state.sets);
	arrange();
	bool moved = false;
	(void)read_facts(&moved);
	uint32_t sets = 0;
	const uint32_t clips = clips_in_sets(&sets);
	sys_atomic_store_u32(&clips_known, state.found ? clips + 1u : 0u);
	write_cards();
}

/* ---- Finding ------------------------------------------------------------------------------------------------- */

static void find_free(void* block)
{
	dup_find* job = (dup_find*)block;
	df_clip_links_free(&job->links);
	dd_free(df_alloc(), job, sizeof *job);
}

static void start_find(void);

static void find_done(void* block)
{
	dup_find* job = (dup_find*)block;
	state.finding = false;
	if (job->finished && job->cancel_gen == df_cancel_current(&state.find_cancel) && state.is_ready)
	{
		const df_clip_links old = state.links;
		state.links = job->links;
		job->links = old;
		state.found = true;
		state.found_ms = df_now_ms();
		group();
		df_frame_invalidate_view(DF_VIEW_INVALID_SIDEBAR);
	}
	find_free(job);
	if (state.find_due && state.active)
	{
		start_find();
	}
}

static void find_worker(void* block)
{
	dup_find* job = (dup_find*)block;
	df_array seen;
	df_array_init(&seen, sizeof(df_seen_clip));
	df_seen_clips_gather(job->index, &seen);
	job->finished = df_clip_links_find(&seen, job->cuts, &state.find_cancel, job->cancel_gen, &job->links) &&
	                !df_app_is_closing();
	df_array_free(&seen);
	(void)df_ui_post_owned(find_done, job, find_free);
}

static void start_find(void)
{
	if (state.s == NULL || state.s->item_index == NULL || state.s->item_index->looks == NULL)
	{
		return;
	}
	if (state.finding)
	{
		state.find_due = true;
		return;
	}
	state.find_due = false;
	dup_find* job = (dup_find*)dd_alloc(df_alloc(), sizeof *job);
	if (job == NULL)
	{
		return;
	}
	memset(job, 0, sizeof *job);
	job->index = state.s->item_index;
	job->cuts = state.block.kinds[DF_CLIP_CUT].value != 0;
	job->cancel_gen = df_cancel_current(&state.find_cancel);
	df_clip_links_init(&job->links);
	state.looks_seen = df_looks_generation(job->index->looks);
	state.found_ms = df_now_ms();
	state.finding = true;
	if (df_async_post_owned(DF_QUEUE_WORK, find_worker, job, find_free) != DD_OK)
	{
		state.finding = false;
	}
}

/* ---- Whether the files hold the same ------------------------------------------------------------------------- */

static void check_free(void* block)
{
	dd_free(df_alloc(), block, sizeof(dup_check));
}

static bool check_may_go_on(void* ctx)
{
	const dup_check* job = (const dup_check*)ctx;
	return !df_app_is_closing() && !df_cancelled(&state.check_cancel, job->cancel_gen) &&
	       sys_atomic_load_u32(&job->looks->held) == 0;
}

static void save_memory(void)
{
	if (state.unsaved > 0 && df_duplicate_memory_save(&state.memory))
	{
		state.unsaved = 0;
	}
}

static bool start_check(void);

static void check_done(void* block)
{
	dup_check* job = (dup_check*)block;
	state.checking = false;
	if (state.is_ready && job->content != 0)
	{
		df_duplicate_memory_set_content(&state.memory, job->path, job->modified, job->content);
		++state.unsaved;
		if (state.unsaved >= SAVE_EVERY)
		{
			save_memory();
		}
		if (!start_check())
		{
			save_memory();
		}
		group();
	}
	else if (state.is_ready && job->cancel_gen == df_cancel_current(&state.check_cancel) &&
	         sys_atomic_load_u32(&job->looks->held) == 0)
	{
		(void)df_hash_put(&state.skipped, df_item_key(job->path), 1);
	}
	check_free(job);
}

static void check_worker(void* block)
{
	dup_check* job = (dup_check*)block;
	sys_file_info info;
	if (check_may_go_on(job) && sys_path_info(job->path, &info, NULL) == DD_OK)
	{
		job->content = df_av_content_key(job->path, check_may_go_on, job);
		if (job->content == 0 && check_may_go_on(job) && sys_path_info(job->path, &info, NULL) == DD_OK)
		{
			/* It cannot be read to its end, so it is not known to be the same as any other. */
			job->content = df_item_key(job->path);
		}
	}
	(void)df_ui_post_owned(check_done, job, check_free);
}

/* Reads the next file whose set waits for it. Answers whether one is being read. */
static bool start_check(void)
{
	if (state.checking || !state.active || state.s == NULL || state.s->item_index == NULL)
	{
		return state.checking;
	}
	df_looks* looks = state.s->item_index->looks;
	if (looks == NULL || sys_atomic_load_u32(&looks->held) != 0)
	{
		return false;
	}
	for (size_t i = 0; i < state.cards.count; ++i)
	{
		const dup_set* card = set_at(i);
		for (uint32_t m = 0; card->set.unchecked && !card->apart && m < card->set.count; ++m)
		{
			const df_set_clip* clip = &member_at(card, m)->clip;
			if (!is_live(member_at(card, m)) ||
			    df_duplicate_memory_content(&state.memory, clip->path, clip->modified) != 0 ||
			    df_hash_get(&state.skipped, df_item_key(clip->path), NULL))
			{
				continue;
			}
			dup_check* job = (dup_check*)dd_alloc(df_alloc(), sizeof *job);
			if (job == NULL)
			{
				return false;
			}
			*job = (dup_check){.looks = looks,
			                   .path = clip->path,
			                   .modified = clip->modified,
			                   .cancel_gen = df_cancel_current(&state.check_cancel)};
			state.checking = true;
			/* The looks' own queue: one reader of the drive at a time. */
			if (df_async_post_owned(DF_QUEUE_LOOKS, check_worker, job, check_free) != DD_OK)
			{
				state.checking = false;
			}
			return state.checking;
		}
	}
	return false;
}

/* ---- Pictures ------------------------------------------------------------------------------------------------ */

static void forget_pictures(draw_textures* textures)
{
	for (size_t i = 0; i < PICTURES; ++i)
	{
		dup_picture* p = &state.pictures[i];
		if (p->tex.generation != 0 && textures != NULL && textures == state.textures)
		{
			draw_textures_remove(textures, p->tex);
		}
		memset(p, 0, sizeof *p);
	}
	state.textures = NULL;
}

static dup_picture* find_picture(uint64_t key, uint32_t time_ms, int64_t modified)
{
	for (size_t i = 0; i < PICTURES; ++i)
	{
		dup_picture* p = &state.pictures[i];
		if (p->key == key && p->time_ms == time_ms && p->modified == modified)
		{
			return p;
		}
	}
	return NULL;
}

static void picture_free(void* block)
{
	dup_picture_read* read = (dup_picture_read*)block;
	df_image_release(read->frame);
	dd_free(df_alloc(), read, sizeof *read);
}

static void picture_done(void* block)
{
	dup_picture_read* read = (dup_picture_read*)block;
	if (state.reads > 0)
	{
		--state.reads;
	}
	dup_picture* p = find_picture(read->key, read->time_ms, read->modified);
	draw_textures* const textures = df_ui_textures();
	if (p != NULL && p->pending)
	{
		p->pending = false;
		p->failed = read->frame == NULL || textures == NULL || textures != state.textures ||
		            draw_textures_put(textures, dd_image_slice_view(read->frame->pixels), &p->tex) != DD_OK;
		if (!p->failed)
		{
			p->size = (ld_size){read->frame->pixels.width, read->frame->pixels.height};
		}
	}
	if (ui_view_shown(&state.block.view))
	{
		ui_update_view(&state.block.view); /* the others waiting for a read ask again */
	}
	picture_free(read);
}

static void picture_worker(void* block)
{
	dup_picture_read* read = (dup_picture_read*)block;
	const ld_size bound = {PICTURE_SIDE, PICTURE_SIDE};
	const df_image* frame = df_look_read_frame(read->path, read->time_ms, bound);
	read->frame = df_upright_movie_frame(frame); /* a phone's clip is stored turned */
	df_image_release(frame);
	(void)df_ui_post_owned(picture_done, read, picture_free);
}

/* The picture of clip at time_ms, or null, having asked for it where a read is free. */
static const dup_picture* picture_for(const df_set_clip* clip, uint32_t time_ms)
{
	draw_textures* const textures = df_ui_textures();
	if (textures == NULL)
	{
		return NULL;
	}
	if (state.textures != textures)
	{
		forget_pictures(NULL);
		state.textures = textures;
	}
	const uint64_t key = df_item_key(clip->path);
	dup_picture* p = find_picture(key, time_ms, clip->modified);
	if (p != NULL)
	{
		p->used = ++state.clock;
		return p->pending || p->failed || draw_textures_get(textures, p->tex) == NULL ? NULL : p;
	}
	dup_picture_read* read = state.reads < PICTURE_READS ? (dup_picture_read*)dd_alloc(df_alloc(), sizeof *read) : NULL;
	if (read == NULL)
	{
		return NULL;
	}
	*read = (dup_picture_read){.key = key, .path = clip->path, .modified = clip->modified, .time_ms = time_ms};
	p = &state.pictures[0];
	for (size_t i = 1; i < PICTURES; ++i)
	{
		if (!state.pictures[i].pending && (p->pending || state.pictures[i].used < p->used))
		{
			p = &state.pictures[i];
		}
	}
	if (p->tex.generation != 0)
	{
		draw_textures_remove(textures, p->tex);
	}
	*p = (dup_picture){.key = key,
	                   .time_ms = time_ms,
	                   .modified = clip->modified,
	                   .used = ++state.clock,
	                   .pending = true};
	++state.reads;
	if (df_async_post_owned(DF_QUEUE_THUMBNAIL_DECODE, picture_worker, read, picture_free) != DD_OK)
	{
		--state.reads;
		memset(p, 0, sizeof *p); /* the next paint asks again */
	}
	return NULL;
}

static void paint_cell(const ui_paint_event* p, const dup_member* m)
{
	const float k = p->scale;
	const int32_t radius = (int32_t)lroundf(4.0f * k);
	const df_set_clip* clip = &m->clip;
	const bool live = is_live(m);
	draw_list_fill_rounded_rect(p->rec, p->pixels, radius, ui_color_draw(UINT32_C(0xFF202020)));
	const dup_picture* picture = live ? picture_for(clip, m->time_ms)
	                                  : find_picture(df_item_key(clip->path), m->time_ms, clip->modified);
	if (picture != NULL && (picture->pending || picture->failed || state.textures != df_ui_textures()))
	{
		picture = NULL;
	}
	if (picture != NULL && picture->size.width > 0 && picture->size.height > 0)
	{
		/* Whole, so that a tall clip and a wide one of the same film show the same. */
		const float wide = (float)(p->pixels.right - p->pixels.left);
		const float tall = (float)(p->pixels.bottom - p->pixels.top);
		const float fit = fminf(wide / (float)picture->size.width, tall / (float)picture->size.height);
		const int32_t w = (int32_t)lroundf((float)picture->size.width * fit);
		const int32_t h = (int32_t)lroundf((float)picture->size.height * fit);
		const int32_t x = (p->pixels.left + p->pixels.right - w) / 2;
		const int32_t y = (p->pixels.top + p->pixels.bottom - h) / 2;
		draw_list_image(p->rec, picture->tex, (ld_rect){x, y, x + w, y + h}, (ld_rect){0, 0, 0, 0}, 0, 1.0f,
		                DRAW_SAMPLER_BILINEAR);
	}
	if (!live)
	{
		/* Dimmed, and said what became of it. */
		draw_list_fill_rounded_rect(p->rec, p->pixels, radius, ui_color_draw(UINT32_C(0xC0202020)));
		const dd_string says = df_tt(m->gone == DUP_IN_TRASH
		                                 ? df_wastebasket_text(DF_T_DUPLICATE_IN_RECYCLE_BIN, DF_T_DUPLICATE_IN_TRASH)
		                             : m->gone == DUP_DELETED ? DF_T_DUPLICATE_DELETED
		                                                      : DF_T_DUPLICATE_NOT_THERE);
		const draw_font bold = df_window_font(p->text, 14.0f * k, 600);
		const int32_t middle = (p->pixels.top + p->pixels.bottom) / 2;
		const int32_t half = (int32_t)lroundf(10.0f * k);
		const ld_rect line = {p->pixels.left, middle - half, p->pixels.right, middle + half};
		df_monitor_draw_text(p, bold, DRAW_TEXT_SINGLE_LINE_CENTRE, says, df_text_on_capitals(p->text, bold, line),
		                     ui_color_draw(UINT32_C(0xFFFFFFFF)), (draw_highlight_view){NULL, 0});
		return;
	}
	char at_buf[32];
	const dd_string at = clock_text((int32_t)(m->time_ms / 1000u), dd_slice_of(at_buf, sizeof at_buf));
	const draw_font font = df_window_font(p->text, 12.0f * k, 400);
	const int32_t wide = (int32_t)lroundf((df_window_text_width(at, k) + 10.0f) * k);
	const ld_rect badge = {p->pixels.right - wide - (int32_t)lroundf(6.0f * k),
	                       p->pixels.bottom - (int32_t)lroundf(24.0f * k), p->pixels.right - (int32_t)lroundf(6.0f * k),
	                       p->pixels.bottom - (int32_t)lroundf(6.0f * k)};
	draw_list_fill_rounded_rect(p->rec, badge, radius / 2, ui_color_draw(UINT32_C(0xC8101010)));
	ld_rect room = badge;
	room.left += (int32_t)lroundf(5.0f * k);
	df_monitor_draw_text(p, font, DRAW_TEXT_SINGLE_LINE, at, df_text_on_capitals(p->text, font, room),
	                     ui_color_draw(UINT32_C(0xFFFFFFFF)), (draw_highlight_view){NULL, 0});
}

/* ---- What the buttons do ------------------------------------------------------------------------------------- */

/* Leaves the page for a listing. Back comes back to it. */
static void open_listing(const df_search* search, dd_view_string selected)
{
	if (state.s != NULL && df_search_eq(&state.s->search, search))
	{
		/* The clips are still listed from the last time, so opening them adds no step to go back from. */
		df_history_state_return_to_items(&state.s->history, search, (dd_view_string){NULL, 0},
		                                 (dd_view_string){NULL, 0});
	}
	if (state.s != NULL && df_view_state_open(state.s, search, selected))
	{
		state.opened = *search;
		state.has_opened = true;
		state.s->view_mode = DF_VIEW_TYPE_ITEMS;
		df_frame_view_changed(DF_VIEW_TYPE_ITEMS);
	}
}

/* Lists the clips of the set'th card, with those of select (bits by cell) selected. */
static void open_clips(size_t set_index, uint32_t select)
{
	const dup_set* set = set_at(set_index);
	df_search search;
	df_search_init(&search);
	dd_string paths[MAX_CELLS];
	size_t count = 0;
	for (uint32_t i = 0; i < cells_of(set); ++i)
	{
		const dup_member* m = member_at(set, i);
		if (!is_live(m))
		{
			continue;
		}
		const dd_string path = m->clip.path;
		const df_item_selector one = df_item_selector_make(sys_path_folder(path), false, sys_path_file_name(path));
		(void)df_search_add_selector(&search, &one);
		if ((select >> i & 1u) != 0)
		{
			paths[count++] = path;
		}
	}
	open_listing(&search, (dd_view_string){paths, count});
}

static void delete_clip(dd_string path);

/* A clip being given every tag, and what is to be done once it has them. */
typedef struct dup_combine
{
	df_command_status* status;
	dd_string keep;        /* interned */
	dd_string then_delete; /* interned; empty: nothing */
} dup_combine;

static void on_combined(void* ctx)
{
	dup_combine* c = (dup_combine*)ctx;
	const df_command_status* st = c->status;
	const bool ok = !st->dialog_cancelled && st->processed_count == 1 && st->failed_count == 0 &&
	                st->canceled_count == 0 && st->error_message[0] == '\0';
	size_t set = 0;
	uint32_t cell = 0;
	if (!ok && find_cell(c->keep, &set, &cell))
	{
		set_at(set)->combining = df_string_empty();
	}
	if (ok && c->then_delete.len > 0)
	{
		delete_clip(c->then_delete);
	}
	dd_free(df_alloc(), c, sizeof *c);
}

/* Two at most are set side by side. */
static uint32_t first_two(const dup_set* card)
{
	uint32_t bits = 0;
	uint32_t count = 0;
	for (uint32_t i = 0; i < cells_of(card) && count < 2; ++i)
	{
		if (is_live(member_at(card, i)))
		{
			bits |= 1u << i;
			++count;
		}
	}
	return bits;
}

/* Writes to one clip every tag the others of its set have and it does not, then deletes the clip at then_delete where
   there is one and the tags were written. */
static void combine(size_t set_index, uint32_t keep, dd_string then_delete)
{
	dup_set* set = set_at(set_index);
	if (keep >= cells_of(set) || state.s == NULL || !is_live(member_at(set, keep)))
	{
		return;
	}
	set->combining = member_at(set, keep)->clip.path;
	if (!lacks_tags(set, keep))
	{
		write_cards();
		save_memory();
		if (then_delete.len > 0)
		{
			delete_clip(then_delete);
		}
		return;
	}
	const dd_allocator* alloc = df_alloc();
	df_metadata_edits* edits = (df_metadata_edits*)dd_alloc(alloc, sizeof *edits);
	dup_combine* ctx = (dup_combine*)dd_alloc(alloc, sizeof *ctx);
	df_item item;
	memset(&item, 0, sizeof item);
	const dd_string title = df_tt(DF_T_DUPLICATE_COMBINE);
	if (edits != NULL && ctx != NULL && df_index_find_item_record(state.s->item_index, set->combining, &item))
	{
		df_metadata_edits_init(edits);
		missing_tags(set, live_but(set, keep), 1u << keep, &edits->add_tags);
		df_item_set items;
		df_item_set_init(&items);
		(void)df_item_set_add(&items, &item);
		*ctx = (dup_combine){.keep = set->combining, .then_delete = then_delete};
		df_command_status* status = df_command_status_create(DF_ICON_TAG, title, 1, df_string_empty(), on_combined,
		                                                     ctx);
		if (status != NULL)
		{
			ctx->status = status;
			ctx = NULL; /* on_combined's */
			const df_results results = df_command_status_results(status);
			df_view_state_modify_items(state.s, &results, DF_ICON_TAG, title, &items, edits);
			df_command_status_release(status);
		}
		df_item_set_free(&items);
		df_index_folder_release(item.folder);
		df_metadata_edits_free(edits);
	}
	if (edits != NULL)
	{
		dd_free(alloc, edits, sizeof *edits);
	}
	if (ctx != NULL)
	{
		dd_free(alloc, ctx, sizeof *ctx);
	}
}

/* ---- Deleting a copy ----------------------------------------------------------------------------------------- */

typedef struct dup_delete
{
	dd_string path;  /* interned */
	dd_string other; /* interned: the copy that stays, and is given what only this one has */
	bool recycles;
} dup_delete;

static void on_deleted(void* ctx, bool deleted)
{
	dup_delete* d = (dup_delete*)ctx;
	size_t set = 0;
	uint32_t cell = 0;
	if (deleted && state.is_ready && find_cell(d->path, &set, &cell))
	{
		member_at(set_at(set), cell)->gone = d->recycles ? DUP_IN_TRASH : DUP_DELETED;
		uint32_t sets = 0;
		const uint32_t clips = clips_in_sets(&sets);
		sys_atomic_store_u32(&clips_known, state.found ? clips + 1u : 0u);
		write_cards();
		df_frame_invalidate_view(DF_VIEW_INVALID_SIDEBAR);
	}
	dd_free(df_alloc(), d, sizeof *d);
}

/* Whether another copy of the clip is where it was, by its file and not by the index. */
static bool another_is_left(const dup_set* card, uint32_t cell)
{
	for (uint32_t i = 0; i < cells_of(card); ++i)
	{
		sys_file_info info;
		if (i != cell && is_live(member_at(card, i)) &&
		    sys_path_info(member_at(card, i)->clip.path, &info, NULL) == DD_OK)
		{
			return true;
		}
	}
	return false;
}

/* Deletes the clip at path, as the user agreed, unless it is by now the only one of its set. */
static void delete_clip(dd_string path)
{
	size_t set = 0;
	uint32_t cell = 0;
	df_item item;
	memset(&item, 0, sizeof item);
	if (state.s == NULL || !find_cell(path, &set, &cell) || !is_live(member_at(set_at(set), cell)) ||
	    !another_is_left(set_at(set), cell) || !df_index_find_item_record(state.s->item_index, path, &item))
	{
		return;
	}
	dup_delete* d = (dup_delete*)dd_alloc(df_alloc(), sizeof *d);
	if (d != NULL)
	{
		*d = (dup_delete){.path = path, .recycles = df_frame_can_recycle(path)};
		df_item_set items;
		df_item_set_init(&items);
		(void)df_item_set_add(&items, &item);
		df_frame_delete_items_agreed(&items, d->recycles, on_deleted, d);
		df_item_set_free(&items);
	}
	df_index_folder_release(item.folder);
}

static bool holds_name(const df_array* names, dd_string name)
{
	for (size_t i = 0; i < names->count; ++i)
	{
		if (df_text_ieq(*(const dd_string*)df_array_at(names, i), name))
		{
			return true;
		}
	}
	return false;
}

/* Puts in missing the people confirmed in the clip of cell, or added to it, who are in none of the others. */
static void missing_people(const dup_set* card, uint32_t cell, df_array* missing)
{
	df_face_search* fs = state.s->item_index->faces;
	df_array its;
	df_array others;
	df_array_init(&its, sizeof(dd_string));
	df_array_init(&others, sizeof(dd_string));
	for (uint32_t i = 0; fs != NULL && i < cells_of(card); ++i)
	{
		if (is_live(member_at(card, i)))
		{
			df_array* names = i == cell ? &its : &others;
			(void)df_faces_people_in(member_at(card, i)->clip.path, names);
			(void)df_face_book_file_names(&fs->book, member_at(card, i)->clip.path, names);
		}
	}
	for (size_t i = 0; i < its.count; ++i)
	{
		const dd_string name = *(const dd_string*)df_array_at(&its, i);
		if (!holds_name(&others, name) && !holds_name(missing, name))
		{
			(void)df_array_append(missing, dd_view_of(&name, sizeof name));
		}
	}
	df_array_free(&its);
	df_array_free(&others);
}

static void on_delete_answer(void* ctx, uint32_t button)
{
	dup_delete* d = (dup_delete*)ctx;
	size_t set = 0;
	uint32_t cell = 0;
	uint32_t keep = 0;
	if (button == DF_DIALOG_CUSTOM2)
	{
		delete_clip(d->path);
	}
	else if (button == DF_DIALOG_CUSTOM1 && find_cell(d->other, &set, &keep) && find_cell(d->path, &set, &cell))
	{
		df_array people;
		df_array_init(&people, sizeof(dd_string));
		missing_people(set_at(set), cell, &people);
		for (size_t i = 0; i < people.count; ++i)
		{
			df_book_edit edit;
			df_book_edit_init(&edit);
			(void)df_face_book_name_file(&state.s->item_index->faces->book, d->other,
			                             *(const dd_string*)df_array_at(&people, i), true, &edit);
			df_book_edit_free(&edit);
		}
		df_array_free(&people);
		combine(set, keep, d->path);
	}
	dd_free(df_alloc(), d, sizeof *d);
}

/* Appends text so that none of it is taken for Markdown: a clip's name may hold any of its marks. */
static void append_plain(dd_slice_u8 out, dd_string text)
{
	for (size_t i = 0; i < text.len; ++i)
	{
		const uint8_t c = text.p[i];
		if (c == '\\' || c == '*' || c == '_' || c == '`' || c == '[' || c == ']' || c == '<' || c == '>' || c == '#' ||
		    c == '~' || c == '|')
		{
			(void)df_text_append(out, df_cs("\\"));
		}
		(void)df_text_append(out, dd_string_make(text.p + i, 1));
	}
}

static void append_line(dd_slice_u8 out, df_text_id fmt, dd_string arg)
{
	char* line = (char*)dd_alloc(df_alloc(), DF_MESSAGE_CAP);
	if (line != NULL)
	{
		const dd_string text = df_format1(df_tt(fmt), arg, dd_slice_of(line, DF_MESSAGE_CAP));
		if (out.p[0] != '\0')
		{
			(void)df_text_append(out, df_cs("\n\n"));
		}
		append_plain(out, text);
		dd_free(df_alloc(), line, DF_MESSAGE_CAP);
	}
}

/* Asks before a copy is deleted, and says what only it has. */
static void ask_to_delete(size_t set_index, uint32_t cell)
{
	const dup_set* card = set_at(set_index);
	if (cell >= cells_of(card) || state.s == NULL || !is_open_set(card) || !is_live(member_at(card, cell)))
	{
		return;
	}
	const uint32_t others = live_but(card, cell);
	uint32_t keep = 0;
	while ((others >> keep & 1u) == 0)
	{
		++keep;
	}
	char* text = (char*)dd_alloc(df_alloc(), DF_MESSAGE_CAP);
	dup_delete* d = (dup_delete*)dd_alloc(df_alloc(), sizeof *d);
	if (text == NULL || d == NULL)
	{
		if (text != NULL)
		{
			dd_free(df_alloc(), text, DF_MESSAGE_CAP);
		}
		if (d != NULL)
		{
			dd_free(df_alloc(), d, sizeof *d);
		}
		return;
	}
	const dd_slice_u8 out = dd_slice_of(text, DF_MESSAGE_CAP);
	text[0] = '\0';
	*d = (dup_delete){.path = member_at(card, cell)->clip.path, .other = member_at(card, keep)->clip.path};
	d->recycles = df_frame_can_recycle(d->path);

	df_tag_set tags;
	df_array people;
	df_tag_set_init(&tags);
	df_array_init(&people, sizeof(dd_string));
	missing_tags(card, 1u << cell, others, &tags);
	missing_people(card, cell, &people);
	const bool alone = df_tag_set_size(&tags) > 0 || people.count > 0;
	char list[DF_LINE_CAP];
	if (alone)
	{
		append_line(out, live_cells(card) > 2 ? DF_T_DUPLICATE_LACKS_MANY : DF_T_DUPLICATE_LACKS_ONE,
		            df_string_empty());
	}
	if (df_tag_set_size(&tags) > 0)
	{
		append_line(out, DF_T_DUPLICATE_LACKS_TAGS_FMT,
		            df_tag_set_to_string(&tags, df_cs(", "), false, dd_slice_of(list, sizeof list)));
	}
	if (people.count > 0)
	{
		(void)df_text_copy(dd_slice_of(list, sizeof list), df_string_empty());
		for (size_t i = 0; i < people.count; ++i)
		{
			(void)df_text_append(dd_slice_of(list, sizeof list), i > 0 ? df_cs(", ") : df_string_empty());
			(void)df_text_append(dd_slice_of(list, sizeof list), *(const dd_string*)df_array_at(&people, i));
		}
		append_line(out, DF_T_DUPLICATE_LACKS_PEOPLE_FMT, df_cs(list));
	}
	append_line(out, alone ? DF_T_DUPLICATE_COMBINE_ADDS_FMT : DF_T_DUPLICATE_OTHER_STAYS_FMT,
	            sys_path_file_name(d->other));
	append_line(out,
	            d->recycles ? df_wastebasket_text(DF_T_DUPLICATE_TO_RECYCLE_BIN, DF_T_DUPLICATE_TO_TRASH)
	                        : df_wastebasket_text(DF_T_DUPLICATE_FOR_GOOD_BIN, DF_T_DUPLICATE_FOR_GOOD_TRASH),
	            df_string_empty());
	df_tag_set_free(&tags);
	df_array_free(&people);

	char title_buf[DF_LINE_CAP];
	df_dialog_spec spec;
	memset(&spec, 0, sizeof spec);
	spec.title = df_format1(df_tt(DF_T_DUPLICATE_DELETE_TITLE_FMT), sys_path_file_name(d->path),
	                        dd_slice_of(title_buf, sizeof title_buf));
	spec.icon = DF_ICON_DEL;
	spec.text = df_cs(text);
	uint32_t n = 0;
	if (alone)
	{
		spec.buttons[n] = DF_DIALOG_CUSTOM1;
		spec.button_text[n++] = df_tt(DF_T_DUPLICATE_COMBINE_DELETE);
	}
	spec.buttons[n] = DF_DIALOG_CUSTOM2;
	spec.button_text[n++] = df_tt(alone ? DF_T_DUPLICATE_DELETE_ONLY : DF_T_BUTTON_DELETE);
	spec.buttons[n] = DF_DIALOG_CANCEL;
	spec.default_button = alone ? DF_DIALOG_CUSTOM1 : DF_DIALOG_CANCEL;
	spec.width = 520.0f;
	if (df_dialog_show(&spec, on_delete_answer, d) != DD_OK)
	{
		dd_free(df_alloc(), d, sizeof *d);
	}
	dd_free(df_alloc(), text, DF_MESSAGE_CAP);
}

/* The user says the clips of a card are not duplicates, or takes that back. The card stays either way. */
static void set_apart(size_t set_index, bool apart)
{
	dup_set* card = set_at(set_index);
	const uint64_t now = df_now_ms();
	if (now - card->apart_ms < SETTLED_MS)
	{
		return;
	}
	df_array looks;
	df_array_init(&looks, sizeof(uint64_t));
	for (uint32_t i = 0; i < card->set.count; ++i)
	{
		const dup_member* m = (const dup_member*)df_array_at(&state.members, card->set.first + i);
		if (m->gone == DUP_HERE)
		{
			(void)df_array_append(&looks, dd_view_of(&m->clip.look_key, sizeof m->clip.look_key));
		}
	}
	df_duplicate_memory_set_apart(&state.memory, (dd_view_u64){(const uint64_t*)looks.p, looks.count}, apart);
	df_array_free(&looks);
	card->apart = apart;
	card->apart_ms = now;
	++state.unsaved;
	save_memory();
	group();
	df_frame_invalidate_view(DF_VIEW_INVALID_SIDEBAR);
}

static void open_keep_menu(ui_view* view, size_t set_index)
{
	const ld_rectf at = state.block.cards[set_index].combine.control.bounds;
	const dd_status st = ui_menu_show(view, DF_MENU_KEEP_CLIP, ID_DUP_COMBINE, set_index,
	                                  (ld_pointf){at.x, at.y + at.height});
	if (st != DD_OK)
	{
		df_log(df_cs("duplicate clips menu"), dd_status_name(st));
	}
}

/* The cell at a point of the view. */
static bool cell_at(ld_pointf at, size_t* set, uint32_t* cell)
{
	for (size_t i = 0; i < state.block.repeat.count && i < state.cards.count; ++i)
	{
		for (uint32_t c = 0; c < cells_of(set_at(i)); ++c)
		{
			const ld_rectf b = state.block.cards[i].cells[c].box.control.bounds;
			if (at.x >= b.x && at.x < b.x + b.width && at.y >= b.y && at.y < b.y + b.height)
			{
				*set = i;
				*cell = c;
				return true;
			}
		}
	}
	return false;
}

/* The cell whose picture the pointer is over: a repeat's canvas is not told which card it is in. */
static bool pointed_cell(size_t* set, uint32_t* cell)
{
	for (size_t i = 0; i < state.block.repeat.count && i < state.cards.count; ++i)
	{
		for (uint32_t c = 0; c < cells_of(set_at(i)); ++c)
		{
			if (state.block.cards[i].cells[c].picture.inside != 0)
			{
				*set = i;
				*cell = c;
				return true;
			}
		}
	}
	return false;
}

/* The cell a menu's row names, or false where the cards have changed since. */
static bool cell_of_row(uint64_t item, size_t* set, uint32_t* cell)
{
	*set = item > 0 ? (size_t)((item - 1u) / MAX_CELLS) : SIZE_MAX;
	*cell = item > 0 ? (uint32_t)((item - 1u) % MAX_CELLS) : 0u;
	return *set < state.cards.count && *cell < cells_of(set_at(*set)) && is_live(member_at(set_at(*set), *cell));
}

/* Which card a canvas being painted is in, as a paint is told its bounds alone; control: where its state is in a card.*/
static size_t painted_card(const ui_paint_event* p, size_t control)
{
	for (size_t i = 0; i < state.block.repeat.count; ++i)
	{
		const ld_rectf b = ((const ui_control*)((const uint8_t*)&state.block.cards[i] + control))->bounds;
		if (fabsf(b.y * p->scale - (float)p->pixels.top) < 1.5f && fabsf(b.x * p->scale - (float)p->pixels.left) < 1.5f)
		{
			return i;
		}
	}
	return SIZE_MAX;
}

/* ---- The view ------------------------------------------------------------------------------------------------ */

static void show_more_near_the_end(void)
{
	const ui_scroller* scroll = &state.block.scroll.scroll;
	const size_t sets = state.cards.count < MAX_CARDS ? state.cards.count : MAX_CARDS;
	if (state.shown < sets && scroll->viewport.height > 0.0f &&
	    scroll->offset.y + scroll->viewport.height * 2.0f >= scroll->content.height)
	{
		state.shown += CARDS_STEP;
		write_cards();
	}
}

static void tick(void)
{
	if (!state.active || state.s == NULL || state.s->item_index == NULL || state.s->item_index->looks == NULL)
	{
		return;
	}
	const uint64_t now = df_now_ms();
	if (!state.finding && df_looks_generation(state.s->item_index->looks) != state.looks_seen &&
	    now - state.found_ms >= FIND_AGAIN_MS)
	{
		start_find();
	}
	(void)start_check();
	if (now - state.facts_ms >= FACTS_MS)
	{
		state.facts_ms = now;
		bool gone = false;
		if (read_facts(&gone))
		{
			group();
			save_memory();
		}
		if (gone && !state.finding && now - state.found_ms >= FIND_AGAIN_MS)
		{
			start_find();
		}
		char said[sizeof state.block.note_buf];
		memcpy(said, state.block.note_buf, sizeof said);
		write_note();
		if (strcmp(said, state.block.note_buf) != 0 && ui_view_shown(&state.block.view))
		{
			ui_update_view(&state.block.view);
		}
	}
	show_more_near_the_end();
}

static bool is_cell_part(uint32_t id, uint32_t part, uint32_t* cell)
{
	if (id < ID_DUP_CELLS || id >= CELL_ID(MAX_CELLS, 0) || (id - ID_DUP_CELLS) % CELL_IDS != part)
	{
		return false;
	}
	*cell = (id - ID_DUP_CELLS) / CELL_IDS;
	return true;
}

/* Opens the clip that was clicked, unless it has gone in the meantime. */
static void open_waiting(void)
{
	const dd_string path = state.waiting;
	state.waiting = df_string_empty();
	(void)ui_view_timer(&state.block.view, TIMER_OPEN, 0);
	for (size_t set = 0; path.len > 0 && set < state.cards.count; ++set)
	{
		for (uint32_t i = 0; i < cells_of(set_at(set)); ++i)
		{
			if (is_live(member_at(set_at(set), i)) && dd_string_eq(member_at(set_at(set), i)->clip.path, path))
			{
				open_clips(set, 1u << i);
				return;
			}
		}
	}
}

/* One click opens a clip, and people double-click too. Opening waits for the second click, which would otherwise land on
   whatever the clips' own page has in that place. */
static void open_clicked(size_t set, uint32_t cell)
{
	const dd_string path = member_at(set_at(set), cell)->clip.path;
	const bool second = state.waiting.len > 0 && dd_string_eq(state.waiting, path);
	state.waiting = path;
	if (second)
	{
		open_waiting();
		return;
	}
	(void)ui_view_timer(&state.block.view, TIMER_OPEN, OPEN_WAIT_MS);
}

void df_duplicates_open_waiting_for_test(void)
{
	open_waiting();
}

static uint32_t duplicates_fn(void* app, ui_view* view, const ui_event* e, ui_reply* reply)
{
	(void)app;
	static dd_string pressed_path; /* interned: the clip whose picture the button went down on */
	uint32_t cell = 0;
	const bool on_card = e->item < state.block.repeat.count && e->item < state.cards.count;
	switch (e->type)
	{
	case UI_EV_OPENED:
		(void)ui_view_timer(view, TIMER_TICK, TICK_MS);
		(void)ui_focus(view, 0);
		/* The keyboard goes to the page's first control, and the page with it: back to where it was left. */
		state.block.scroll.scroll.offset.y = state.left_at;
		ui_update(view, ID_DUP_SCROLL);
		return UI_DONE;

	case UI_EV_TIMER:
		if (e->id == TIMER_TICK)
		{
			tick();
			return UI_DONE;
		}
		if (e->id == TIMER_OPEN)
		{
			open_waiting();
			return UI_DONE;
		}
		break;

	case UI_EV_PAINT:
		if (e->id == ID_DUP_PILL)
		{
			const ui_paint_event* p = &e->in.paint;
			const size_t card = painted_card(p, offsetof(dup_card, pill));
			if (card >= state.cards.count)
			{
				return UI_DONE;
			}
			draw_list_fill_rounded_rect(p->rec, p->pixels, (p->pixels.bottom - p->pixels.top) / 2,
			                            ui_color_draw(PILL_COLORS[set_at(card)->set.likeness]));
			return UI_DONE;
		}
		if (is_cell_part(e->id, CELL_PICTURE, &cell))
		{
			const size_t card = painted_card(&e->in.paint, offsetof(dup_card, cells) + cell * sizeof(dup_cell) +
			                                                   offsetof(dup_cell, picture));
			if (card < state.cards.count && cell < cells_of(set_at(card)))
			{
				paint_cell(&e->in.paint, member_at(set_at(card), cell));
			}
			return UI_DONE;
		}
		break;

	case UI_EV_POINTER:
		if (is_cell_part(e->id, CELL_PICTURE, &cell))
		{
			size_t set = 0;
			if (e->in.input.button != UI_POINTER_LEFT || !pointed_cell(&set, &cell) ||
			    !is_live(member_at(set_at(set), cell)))
			{
				break;
			}
			if (e->in.input.kind == UI_IN_POINTER_DOWN)
			{
				pressed_path = member_at(set_at(set), cell)->clip.path;
			}
			else if (e->in.input.kind == UI_IN_POINTER_UP &&
			         dd_string_eq(pressed_path, member_at(set_at(set), cell)->clip.path))
			{
				pressed_path = df_string_empty();
				open_clicked(set, cell);
				return UI_DONE;
			}
		}
		break;

	case UI_EV_PRESS:
		if (e->id == ID_DUP_OTHERS && state.s != NULL)
		{
			df_search search;
			df_search_init(&search);
			(void)df_search_parse(df_cs("@duplicates"), &search);
			open_listing(&search, (dd_view_string){NULL, 0});
			return UI_DONE;
		}
		if (!on_card)
		{
			break;
		}
		if (is_cell_part(e->id, CELL_NAME, &cell))
		{
			open_clicked((size_t)e->item, cell);
			return UI_DONE;
		}
		if (is_cell_part(e->id, CELL_DELETE, &cell))
		{
			ask_to_delete((size_t)e->item, cell);
			return UI_DONE;
		}
		if (e->id == ID_DUP_COMPARE)
		{
			open_clips((size_t)e->item, first_two(set_at((size_t)e->item)));
			return UI_DONE;
		}
		if (e->id == ID_DUP_COMBINE)
		{
			open_keep_menu(view, (size_t)e->item);
			return UI_DONE;
		}
		if (e->id == ID_DUP_NOT)
		{
			set_apart((size_t)e->item, !set_at((size_t)e->item)->apart);
			return UI_DONE;
		}
		break;

	case UI_EV_TOGGLE:
		if (e->id >= ID_DUP_SAME && e->id <= ID_DUP_CUT)
		{
			state.block.kinds[e->id - ID_DUP_SAME].value = e->in.value != 0;
			if (e->id == ID_DUP_CUT && e->in.value != 0 && !state.links.has_cuts)
			{
				start_find();
			}
			forget_places();
			group();
			df_frame_invalidate_view(DF_VIEW_INVALID_SIDEBAR);
			return UI_DONE;
		}
		break;

	case UI_Q_MENU:
		if (e->id == DF_MENU_KEEP_CLIP && e->in.value == DF_DYN_MENU_KEEP_CLIP && on_card)
		{
			const ui_choice heading = {.text = df_tt(DF_T_DUPLICATE_KEEP_WHICH), .flags = UI_CHOICE_HEADING};
			(void)ui_reply_choice(reply, &heading);
			const dup_set* set = set_at((size_t)e->item);
			for (uint32_t i = 0; i < cells_of(set); ++i)
			{
				if (!is_live(member_at(set, i)))
				{
					continue;
				}
				char name_buf[256];
				const dd_slice_u8 name = dd_slice_of(name_buf, sizeof name_buf);
				df_window_text_fit(name, sys_path_file_name(member_at(set, i)->clip.path), (float)MENU_NAME_WIDTH,
				                   view->scale > 0.0f ? view->scale : 1.0f);
				const ui_choice c = {.text = df_cs(name_buf),
				                     .item = 1u + e->item * MAX_CELLS + i,
				                     .command = MENU_KEEP};
				(void)ui_reply_choice(reply, &c);
			}
			return UI_ANSWERED;
		}
		if (e->id == DF_MENU_DUPLICATE_CLIP && e->in.value == DF_DYN_MENU_DUPLICATE_CLIP)
		{
			size_t set = 0;
			if (cell_of_row(e->item, &set, &cell))
			{
				const ui_choice open = {.text = df_tt(DF_T_DUPLICATE_OPEN), .item = e->item, .command = MENU_OPEN};
				(void)ui_reply_choice(reply, &open);
				const ui_choice remove = {.text = df_tt(DF_T_DUPLICATE_DELETE),
				                          .icon = DF_ICON_DEL,
				                          .item = e->item,
				                          .command = MENU_DELETE};
				if (is_open_set(set_at(set)))
				{
					(void)ui_reply_choice(reply, &remove);
				}
			}
			return UI_ANSWERED;
		}
		break;

	case UI_EV_CONTEXT:
	{
		size_t set = 0;
		if (cell_at(e->in.point, &set, &cell) && is_live(member_at(set_at(set), cell)))
		{
			const dd_status st = ui_menu_show(view, DF_MENU_DUPLICATE_CLIP, e->id, 1u + set * MAX_CELLS + cell,
			                                  e->in.point);
			if (st != DD_OK)
			{
				df_log(df_cs("duplicate clip menu"), dd_status_name(st));
			}
			return UI_DONE;
		}
		break;
	}

	case UI_EV_COMMAND:
		if (e->id >= MENU_KEEP && e->id <= MENU_DELETE)
		{
			size_t set = 0;
			if (cell_of_row(e->item, &set, &cell))
			{
				if (e->id == MENU_KEEP)
				{
					combine(set, cell, df_string_empty());
				}
				else if (e->id == MENU_OPEN)
				{
					open_clips(set, 1u << cell);
				}
				else
				{
					ask_to_delete(set, cell);
				}
			}
			return UI_DONE;
		}
		break;

	case UI_Q_TOOLTIP:
	{
		size_t set = (size_t)e->item;
		const bool on_picture = is_cell_part(e->id, CELL_PICTURE, &cell) && pointed_cell(&set, &cell);
		if (on_picture || (on_card && is_cell_part(e->id, CELL_NAME, &cell)))
		{
			const dup_member* m = cell < cells_of(set_at(set)) ? member_at(set_at(set), cell) : NULL;
			if (m == NULL)
			{
				break;
			}
			(void)ui_reply_text(reply, sys_path_file_name(m->clip.path));
			if (is_live(m))
			{
				(void)ui_reply_detail(reply, df_tt(DF_T_DUPLICATE_OPEN_HINT));
			}
			return UI_ANSWERED;
		}
		if (on_card)
		{
			dd_string text = {NULL, 0};
			if (is_cell_part(e->id, CELL_DELETE, &cell))
			{
				text = df_tt(DF_T_DUPLICATE_DELETE_HINT);
			}
			else if (e->id == ID_DUP_COMPARE)
			{
				text = df_tt(DF_T_DUPLICATE_COMPARE_HINT);
			}
			else if (e->id == ID_DUP_COMBINE)
			{
				text = df_tt(df_duplicate_memory_is_combined(&state.memory, tags_key(set_at((size_t)e->item)))
				                 ? DF_T_DUPLICATE_COMBINED_HINT
				                 : DF_T_DUPLICATE_COMBINE_HINT);
			}
			else if (e->id == ID_DUP_NOT)
			{
				text = df_tt(set_at((size_t)e->item)->apart ? DF_T_DUPLICATE_APART_UNDO_HINT : DF_T_DUPLICATE_NOT_HINT);
			}
			if (text.len > 0)
			{
				(void)ui_reply_text(reply, text);
				return UI_ANSWERED;
			}
		}
		break;
	}

	default: break;
	}
	return df_frame_common_event(view, e, reply);
}

static ui_view* duplicates_view(void)
{
	return &state.block.view;
}

static void duplicates_activate(df_view_state* s, ld_size extent)
{
	(void)extent;
	ensure_ready();
	state.s = s;
	state.active = true;
	df_hash_clear(&state.skipped);
	df_looks* looks = s->item_index != NULL ? s->item_index->looks : NULL;
	if (looks != NULL)
	{
		if (!df_looks_is_enabled(looks))
		{
			/* The page goes by the same frames as Find similar looks, so it has the collection read for them too. */
			df_setting()->looks.enabled = true;
			df_frame_invalidate_view(DF_VIEW_INVALID_OPTIONS_SAVE);
			df_looks_configure(looks, true);
		}
		df_looks_start_scan(looks);
		start_find();
	}
	for (size_t i = 0; i < MAX_CARDS; ++i)
	{
		for (size_t c = 0; c < MAX_CELLS; ++c)
		{
			state.block.cards[i].cells[c].picture.inside = 0; /* the page was left while it was over one */
		}
	}
	if (state.found)
	{
		group(); /* where they were, on the way back from one of its clips */
	}
	else
	{
		write_cards();
	}
	if (ui_view_shown(&state.block.view))
	{
		(void)ui_view_timer(&state.block.view, TIMER_TICK, TICK_MS);
	}
	df_sidebar_update_current_search(s);
}

static void duplicates_deactivate(df_view_state* s)
{
	state.active = false;
	state.left_at = state.block.scroll.scroll.offset.y;
	state.find_due = false;
	(void)df_cancel_begin(&state.check_cancel);
	save_memory();
	forget_pictures(df_ui_textures());
	df_sidebar_update_current_search(s);
}

static void duplicates_refresh(df_view_state* s)
{
	state.s = s;
	if (state.active)
	{
		start_find();
	}
}

static void duplicates_exit(df_view_state* s)
{
	forget_places();
	if (s != NULL)
	{
		s->view_mode = DF_VIEW_TYPE_ITEMS;
	}
	df_frame_view_changed(DF_VIEW_TYPE_ITEMS);
}

static dd_string duplicates_title(df_view_state* s)
{
	(void)s;
	const dd_string name = df_tt(DF_T_DUPLICATE_CLIPS);
	(void)snprintf(state.title, sizeof state.title, "Diffractor: %.*s", (int)name.len, (const char*)name.p);
	return df_cs(state.title);
}

static const df_view_bars* duplicates_bars(df_view_state* s)
{
	(void)s;
	state.bars = df_task_view_bars((df_bar_entry_view){NULL, 0});
	return &state.bars;
}

const df_view_ops df_view_duplicates_ops = {
	.type = DF_VIEW_TYPE_DUPLICATES,
	.view = duplicates_view,
	.fn = duplicates_fn,
	.activate = duplicates_activate,
	.deactivate = duplicates_deactivate,
	.refresh = duplicates_refresh,
	.exit = duplicates_exit,
	.title = duplicates_title,
	.bars = duplicates_bars,
};

/* ---- Public -------------------------------------------------------------------------------------------------- */

void df_duplicates_open(df_view_state* s)
{
	ensure_ready();
	forget_places();
	state.left_at = 0.0f;
	df_view_state_open_in_history(s, DF_VIEW_TYPE_DUPLICATES, NULL);
}

bool df_duplicates_return(df_view_state* s)
{
	const df_history_entry* before = NULL;
	if (!state.has_opened || s->view_mode != DF_VIEW_TYPE_ITEMS || !df_search_eq(&state.opened, &s->search) ||
	    !df_history_state_entry_at(&s->history, -1, &before) || before->view != DF_VIEW_TYPE_DUPLICATES)
	{
		return false;
	}
	df_view_state_stop(s);
	df_view_state_browse_back(s);
	return s->view_mode == DF_VIEW_TYPE_DUPLICATES;
}

bool df_duplicates_clip_count(uint32_t* out)
{
	const uint32_t known = sys_atomic_load_u32(&clips_known);
	*out = known > 0 ? known - 1u : 0u;
	return known > 0;
}

void df_duplicates_reset(void)
{
	if (!state.is_ready)
	{
		return;
	}
	(void)df_cancel_begin(&state.find_cancel);
	(void)df_cancel_begin(&state.check_cancel);
	forget_pictures(df_ui_textures());
	df_duplicate_memory_free(&state.memory);
	df_clip_links_free(&state.links);
	df_clip_sets_free(&state.sets);
	df_array_free(&state.cards);
	df_array_free(&state.members);
	df_hash_free(&state.skipped);
	sys_atomic_store_u32(&clips_known, 0u);
	const df_cancel find = state.find_cancel;
	const df_cancel check = state.check_cancel;
	memset(&state, 0, sizeof state);
	state.find_cancel = find;
	state.check_cancel = check;
	state.block.view.def = duplicates_def;
	state.block.view.count = (uint32_t)(sizeof duplicates_def / sizeof duplicates_def[0]);
	state.block.view.size = (uint32_t)sizeof(dup_block);
	state.block.view.name = df_cs("duplicates");
}

void df_duplicates_remember_in_for_test(dd_string path)
{
	df_duplicates_reset();
	ensure_ready();
	df_duplicate_memory_free(&state.memory);
	df_duplicate_memory_init(&state.memory);
	df_duplicate_memory_load(&state.memory, path);
}

void df_duplicates_tick_for_test(void)
{
	state.facts_ms = 0;
	state.found_ms = 0;
	tick();
}

size_t df_duplicates_set_count_for_test(void)
{
	size_t open = 0;
	for (size_t i = 0; i < state.cards.count; ++i)
	{
		open += is_open_set(set_at(i)) ? 1u : 0u;
	}
	return open;
}

const df_clip_set* df_duplicates_set_for_test(size_t i)
{
	return &set_at(i)->set;
}

dd_string df_duplicates_cell_text_for_test(size_t set, size_t clip, uint32_t line)
{
	const dup_cell* cell = &state.block.cards[set].cells[clip];
	return df_cs(line == 0 ? cell->name_buf : line == 1 ? cell->facts_buf : cell->tags_buf);
}

void df_duplicates_combine_for_test(size_t set, size_t clip)
{
	combine(set, (uint32_t)clip, df_string_empty());
}

void df_duplicates_delete_for_test(size_t set, size_t clip)
{
	ask_to_delete(set, (uint32_t)clip);
}

ld_rectf df_duplicates_picture_for_test(size_t set, size_t clip)
{
	return state.block.cards[set].cells[clip].picture.control.bounds;
}

void df_duplicates_apart_for_test(size_t set, bool at_once)
{
	set_at(set)->apart_ms = at_once ? df_now_ms() : 0;
	set_apart(set, !set_at(set)->apart);
}

dd_string df_duplicates_differs_for_test(size_t set)
{
	return set < state.block.repeat.count ? df_cs(state.block.cards[set].differs_buf) : df_string_empty();
}
