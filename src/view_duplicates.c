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
#include "model_index.h"
#include "model_items.h"
#include "model_search.h"
#include "model_tags.h"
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
	CELL_TAGS
};

enum
{
	MAX_CARDS = 300,
	CARDS_STEP = 20, /* how many more there are as the end is scrolled to */
	MAX_CELLS = 8,   /* as many as a search names files */
	CELL_WIDTH = 240,
	CELL_HEIGHT = 135,
	MENU_NAME_WIDTH = 460,
	PICTURES = 256,
	PICTURE_SIDE = 400,
	PICTURE_READS = 2, /* at once, so a drive that seeks is not asked for a page of frames together */
	TIMER_TICK = 1,
	TICK_MS = 250,
	FIND_AGAIN_MS = 3000,
	FACTS_MS = 1000,
	SAVE_EVERY = 20,
	MENU_KEEP = 1 /* the command of the menu's rows; their item: 1 + set * MAX_CELLS + cell */
};

typedef struct dup_cell
{
	ui_box_state box;
	ui_canvas_state picture;
	ui_button_state name;
	ui_label_state name_text;
	ui_label_state facts;
	ui_label_state tags;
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
	{.kind = UI_COLUMN, .children = 4, .id = CELL_ID(n, CELL_BOX), .width = CELL_WIDTH, .gap = 1, \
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
	 .buffer = IN_CELL(n, tags_buf), .capacity = sizeof(((dup_cell*)0)->tags_buf), .flags = UI_WRAP}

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
	{.kind = UI_BUTTON, .id = ID_DUP_COMPARE, .state = IN_CARD(compare), .label = DF_T_DUPLICATE_COMPARE,
	 .flags = UI_TOOLTIP},
	{.kind = UI_BUTTON, .id = ID_DUP_COMBINE, .state = IN_CARD(combine), .label = DF_T_DUPLICATE_COMBINE,
	 .flags = UI_TOOLTIP},
	{.kind = UI_BUTTON, .id = ID_DUP_NOT, .state = IN_CARD(apart), .label = DF_T_DUPLICATE_NOT,
	 .flags = UI_TOOLTIP},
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

/* A clip shown, as its file was when its words were last written. */
typedef struct dup_fact
{
	int64_t modified;
	dd_string tags; /* interned */
	bool there;
} dup_fact;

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
	df_clip_sets sets;
	df_array facts;  /* dup_fact for each of sets.members */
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
	df_array_init(&state.facts, sizeof(dup_fact));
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

static const df_clip_set* set_at(size_t i)
{
	return (const df_clip_set*)df_array_at(&state.sets.sets, i);
}

static const df_set_member* member_at(const df_clip_set* set, uint32_t i)
{
	return (const df_set_member*)df_array_at(&state.sets.members, set->first + i);
}

static df_set_clip* clip_of(const df_set_member* m)
{
	return (df_set_clip*)df_array_at(&state.links.clips, m->clip);
}

static uint32_t cells_of(const df_clip_set* set)
{
	return set->count < MAX_CELLS ? set->count : MAX_CELLS;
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

static void write_cell(dup_cell* cell, const df_set_member* m, const dup_fact* fact, const ui_theme* theme)
{
	const df_set_clip* clip = clip_of(m);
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
	const dd_string tags = tags_text(fact->tags, dd_slice_of(cell->tags_buf, sizeof cell->tags_buf));
	if (tags.len == 0)
	{
		(void)df_text_copy(dd_slice_of(cell->tags_buf, sizeof cell->tags_buf), df_tt(DF_T_DUPLICATE_NO_TAGS));
	}
	cell->tags.color = tags.len == 0 ? theme->text_muted : theme->link;
	cell->picture.wants = UI_CANVAS_POINTER;
	cell->picture.cursor = UI_CURSOR_LINK;
}

static dd_string what_differs(const df_clip_set* set)
{
	return df_tt(set->unchecked         ? DF_T_DUPLICATE_CHECKING
	             : set->lengths_differ  ? DF_T_DUPLICATE_LENGTHS
	             : set->pictures_differ ? DF_T_DUPLICATE_SMALLER_PICTURE
	             : set->likeness != DF_CLIP_SAME_FILM
	                 ? (set->sizes_differ ? DF_T_DUPLICATE_SMALLER_FILE : DF_T_DUPLICATE_SAVED_OTHERWISE)
	                 : DF_T_DUPLICATE_ONLY_NAMES);
}

/* Puts in missing the tags the other clips of set have and the keep'th has not. */
static void missing_tags(const df_clip_set* set, uint32_t keep, df_tag_set* missing)
{
	df_tag_set has;
	df_tag_set_init(&has);
	(void)df_tag_set_parse(&has, ((const dup_fact*)df_array_at(&state.facts, set->first + keep))->tags);
	for (uint32_t i = 0; i < cells_of(set); ++i)
	{
		df_tag_set its;
		df_tag_set_init(&its);
		(void)df_tag_set_parse(&its, ((const dup_fact*)df_array_at(&state.facts, set->first + i))->tags);
		for (size_t t = 0; i != keep && t < df_tag_set_size(&its); ++t)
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

static bool has_tags_to_combine(const df_clip_set* set)
{
	bool any = false;
	for (uint32_t i = 0; i < cells_of(set) && !any; ++i)
	{
		df_tag_set missing;
		df_tag_set_init(&missing);
		missing_tags(set, i, &missing);
		any = df_tag_set_size(&missing) > 0;
		df_tag_set_free(&missing);
	}
	return any;
}

static uint32_t clips_in_sets(void)
{
	return (uint32_t)state.sets.members.count;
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
	else if (state.sets.sets.count == 0)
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
		const dd_string sets = df_format_plural(DF_P_DUPLICATE_SETS_FMT, (int64_t)state.sets.sets.count, 0,
		                                        dd_slice_of(sets_buf, sizeof sets_buf));
		const dd_string clips = df_format_plural(DF_P_FACES_CLIPS_FMT, clips_in_sets(), 0,
		                                         dd_slice_of(clips_buf, sizeof clips_buf));
		(void)snprintf(state.block.count_buf, sizeof state.block.count_buf, "%.*s, %.*s", (int)sets.len,
		               (const char*)sets.p, (int)clips.len, (const char*)clips.p);
	}
}

/* Writes every card shown from the sets and what the files now hold, then lays the page out again. */
static void write_cards(void)
{
	ui_theme theme;
	df_window_theme(&theme);
	const size_t sets = state.sets.sets.count < MAX_CARDS ? state.sets.sets.count : MAX_CARDS;
	const uint32_t count = sets < state.shown ? (uint32_t)sets : state.shown;
	for (uint32_t i = 0; i < count; ++i)
	{
		const df_clip_set* set = set_at(i);
		dup_card* card = &state.block.cards[i];
		static const df_text_id names[DF_CLIP_LIKENESS_COUNT] = {DF_T_DUPLICATE_EXACT, DF_T_DUPLICATE_VERSION,
		                                                         DF_T_DUPLICATE_CUT};
		(void)df_text_copy(dd_slice_of(card->pill_buf, sizeof card->pill_buf), df_tt(names[set->likeness]));
		card->pill_text.color = UINT32_C(0xFFFFFFFF);
		(void)df_text_copy(dd_slice_of(card->differs_buf, sizeof card->differs_buf), what_differs(set));
		card->combine.control.flags &= ~(uint32_t)UI_DISABLED;
		card->combine.control.flags |= has_tags_to_combine(set) ? 0u : UI_DISABLED;
		for (uint32_t c = 0; c < MAX_CELLS; ++c)
		{
			const bool shown = c < cells_of(set);
			show_part(&card->cells[c].box.control, shown);
			if (shown)
			{
				write_cell(&card->cells[c], member_at(set, c),
				           (const dup_fact*)df_array_at(&state.facts, set->first + c), &theme);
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

/* Reads again what the index holds of the clips shown. Answers whether anything the cards say changed; *gone where a
   file is no longer in the collection, or is another than was compared. */
static bool read_facts(bool* gone)
{
	bool changed = false;
	*gone = false;
	if (state.s == NULL || state.s->item_index == NULL)
	{
		return false;
	}
	df_index_state* index = state.s->item_index;
	for (size_t i = 0; i < state.sets.members.count; ++i)
	{
		df_set_clip* clip = clip_of((const df_set_member*)df_array_at(&state.sets.members, i));
		dup_fact* fact = (dup_fact*)df_array_at(&state.facts, i);
		df_index_file file;
		const bool there = df_index_state_find_item(index, clip->path, &file);
		if (there && file.file_modified != clip->modified)
		{
			/* Diffractor's own change of metadata moves the look's time on with the file's; anything else reads the
			   clip anew, and until then it may be another film. */
			df_look_clip look;
			if (df_looks_find(index->looks, clip->path, &look) && look.stamp == file.file_modified &&
			    df_look_key(&look) == clip->look_key)
			{
				clip->modified = file.file_modified;
				clip->size = file.size;
			}
			else
			{
				*gone = true;
			}
		}
		const dd_string tags = there && file.has_metadata ? file.metadata.tags : df_string_empty();
		if (there != fact->there || clip->modified != fact->modified || !dd_string_eq(tags, fact->tags))
		{
			changed = true;
			*fact = (dup_fact){clip->modified, tags, there};
		}
		*gone = *gone || !there;
	}
	return changed;
}

static void group(void)
{
	bool shown[DF_CLIP_LIKENESS_COUNT];
	for (size_t i = 0; i < DF_CLIP_LIKENESS_COUNT; ++i)
	{
		shown[i] = state.block.kinds[i].value != 0;
	}
	df_clip_sets_find(&state.links, &state.memory, shown, &state.sets);
	df_array_clear(&state.facts);
	for (size_t i = 0; i < state.sets.members.count; ++i)
	{
		(void)df_array_push(&state.facts);
	}
	if (state.facts.count != state.sets.members.count)
	{
		df_array_clear(&state.sets.sets); /* no memory for them */
		df_array_clear(&state.sets.members);
	}
	sys_atomic_store_u32(&clips_known, state.found ? clips_in_sets() + 1u : 0u);
	bool gone = false;
	(void)read_facts(&gone);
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
	for (size_t i = 0; i < state.sets.sets.count; ++i)
	{
		const df_clip_set* set = set_at(i);
		for (uint32_t m = 0; set->unchecked && m < set->count; ++m)
		{
			const df_set_clip* clip = clip_of(member_at(set, m));
			if (df_duplicate_memory_content(&state.memory, clip->path, clip->modified) != 0 ||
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

static void paint_cell(const ui_paint_event* p, const df_set_member* m)
{
	const float k = p->scale;
	const int32_t radius = (int32_t)lroundf(4.0f * k);
	const df_set_clip* clip = clip_of(m);
	draw_list_fill_rounded_rect(p->rec, p->pixels, radius, ui_color_draw(UINT32_C(0xFF202020)));
	const dup_picture* picture = picture_for(clip, m->time_ms);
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
	if (state.s != NULL && df_view_state_open(state.s, search, selected))
	{
		state.s->view_mode = DF_VIEW_TYPE_ITEMS;
		df_frame_view_changed(DF_VIEW_TYPE_ITEMS);
	}
}

/* Lists the clips of the set'th card, with those of select (bits by cell) selected. */
static void open_clips(size_t set_index, uint32_t select)
{
	const df_clip_set* set = set_at(set_index);
	df_search search;
	df_search_init(&search);
	dd_string paths[MAX_CELLS];
	size_t count = 0;
	for (uint32_t i = 0; i < cells_of(set); ++i)
	{
		const dd_string path = clip_of(member_at(set, i))->path;
		const df_item_selector one = df_item_selector_make(sys_path_folder(path), false, sys_path_file_name(path));
		(void)df_search_add_selector(&search, &one);
		if ((select >> i & 1u) != 0)
		{
			paths[count++] = path;
		}
	}
	open_listing(&search, (dd_view_string){paths, count});
}

/* Writes to one clip every tag the others of its set have and it does not. */
static void combine(size_t set_index, uint32_t keep)
{
	const df_clip_set* set = set_at(set_index);
	if (keep >= cells_of(set) || state.s == NULL)
	{
		return;
	}
	const dd_allocator* alloc = df_alloc();
	df_metadata_edits* edits = (df_metadata_edits*)dd_alloc(alloc, sizeof *edits);
	if (edits == NULL)
	{
		return;
	}
	df_metadata_edits_init(edits);
	missing_tags(set, keep, &edits->add_tags);

	df_item item;
	memset(&item, 0, sizeof item);
	if (df_tag_set_size(&edits->add_tags) > 0 &&
	    df_index_find_item_record(state.s->item_index, clip_of(member_at(set, keep))->path, &item))
	{
		df_item_set items;
		df_item_set_init(&items);
		(void)df_item_set_add(&items, &item);
		const dd_string title = df_tt(DF_T_DUPLICATE_COMBINE);
		df_command_status* status = df_command_status_create(DF_ICON_TAG, title, 1, df_string_empty(), NULL, NULL);
		const df_results results = df_command_status_results(status);
		df_view_state_modify_items(state.s, status != NULL ? &results : NULL, DF_ICON_TAG, title, &items, edits);
		df_command_status_release(status);
		df_item_set_free(&items);
		df_index_folder_release(item.folder);
	}
	df_metadata_edits_free(edits);
	dd_free(alloc, edits, sizeof *edits);
}

static void set_apart(size_t set_index)
{
	df_duplicate_memory_set_apart(&state.memory, &state.links, &state.sets, set_at(set_index));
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
	const size_t sets = state.sets.sets.count < MAX_CARDS ? state.sets.sets.count : MAX_CARDS;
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

static uint32_t duplicates_fn(void* app, ui_view* view, const ui_event* e, ui_reply* reply)
{
	(void)app;
	uint32_t cell = 0;
	const bool on_card = e->item < state.block.repeat.count && e->item < state.sets.sets.count;
	switch (e->type)
	{
	case UI_EV_OPENED:
		(void)ui_view_timer(view, TIMER_TICK, TICK_MS);
		(void)ui_focus(view, 0);
		return UI_DONE;

	case UI_EV_TIMER:
		if (e->id == TIMER_TICK)
		{
			tick();
			return UI_DONE;
		}
		break;

	case UI_EV_PAINT:
		if (e->id == ID_DUP_PILL)
		{
			const ui_paint_event* p = &e->in.paint;
			const size_t card = painted_card(p, offsetof(dup_card, pill));
			if (card >= state.sets.sets.count)
			{
				return UI_DONE;
			}
			draw_list_fill_rounded_rect(p->rec, p->pixels, (p->pixels.bottom - p->pixels.top) / 2,
			                            ui_color_draw(PILL_COLORS[set_at(card)->likeness]));
			return UI_DONE;
		}
		if (is_cell_part(e->id, CELL_PICTURE, &cell))
		{
			const size_t card = painted_card(&e->in.paint, offsetof(dup_card, cells) + cell * sizeof(dup_cell) +
			                                                   offsetof(dup_cell, picture));
			if (card < state.sets.sets.count && cell < cells_of(set_at(card)))
			{
				paint_cell(&e->in.paint, member_at(set_at(card), cell));
			}
			return UI_DONE;
		}
		break;

	case UI_EV_POINTER:
		if (on_card && is_cell_part(e->id, CELL_PICTURE, &cell) && e->in.input.kind == UI_IN_POINTER_UP &&
		    e->in.input.button == UI_POINTER_LEFT && cell < cells_of(set_at((size_t)e->item)) &&
		    state.block.cards[e->item].cells[cell].picture.inside)
		{
			open_clips((size_t)e->item, 1u << cell);
			return UI_DONE;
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
			open_clips((size_t)e->item, 1u << cell);
			return UI_DONE;
		}
		if (e->id == ID_DUP_COMPARE)
		{
			open_clips((size_t)e->item, 3u);
			return UI_DONE;
		}
		if (e->id == ID_DUP_COMBINE)
		{
			open_keep_menu(view, (size_t)e->item);
			return UI_DONE;
		}
		if (e->id == ID_DUP_NOT)
		{
			set_apart((size_t)e->item);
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
			const df_clip_set* set = set_at((size_t)e->item);
			for (uint32_t i = 0; i < cells_of(set); ++i)
			{
				char name_buf[256];
				const dd_slice_u8 name = dd_slice_of(name_buf, sizeof name_buf);
				df_window_text_fit(name, sys_path_file_name(clip_of(member_at(set, i))->path), (float)MENU_NAME_WIDTH,
				                   view->scale > 0.0f ? view->scale : 1.0f);
				const ui_choice c = {.text = df_cs(name_buf),
				                     .item = 1u + e->item * MAX_CELLS + i,
				                     .command = MENU_KEEP};
				(void)ui_reply_choice(reply, &c);
			}
			return UI_ANSWERED;
		}
		break;

	case UI_EV_COMMAND:
		if (e->id == MENU_KEEP && e->item > 0 && (e->item - 1u) / MAX_CELLS < state.sets.sets.count)
		{
			combine((size_t)((e->item - 1u) / MAX_CELLS), (uint32_t)((e->item - 1u) % MAX_CELLS));
			return UI_DONE;
		}
		break;

	case UI_Q_TOOLTIP:
		if (on_card)
		{
			dd_string text = {NULL, 0};
			if (is_cell_part(e->id, CELL_NAME, &cell) || is_cell_part(e->id, CELL_PICTURE, &cell))
			{
				if (cell < cells_of(set_at((size_t)e->item)))
				{
					(void)ui_reply_text(reply,
					                    sys_path_file_name(clip_of(member_at(set_at((size_t)e->item), cell))->path));
					(void)ui_reply_detail(reply, df_tt(DF_T_DUPLICATE_OPEN_HINT));
					return UI_ANSWERED;
				}
			}
			else if (e->id == ID_DUP_COMPARE)
			{
				text = df_tt(DF_T_DUPLICATE_COMPARE_HINT);
			}
			else if (e->id == ID_DUP_COMBINE)
			{
				text = df_tt(DF_T_DUPLICATE_COMBINE_HINT);
			}
			else if (e->id == ID_DUP_NOT)
			{
				text = df_tt(DF_T_DUPLICATE_NOT_HINT);
			}
			if (text.len > 0)
			{
				(void)ui_reply_text(reply, text);
				return UI_ANSWERED;
			}
		}
		break;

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
	bool gone = false;
	(void)read_facts(&gone);
	write_cards();
	if (ui_view_shown(&state.block.view))
	{
		(void)ui_view_timer(&state.block.view, TIMER_TICK, TICK_MS);
	}
	df_sidebar_update_current_search(s);
}

static void duplicates_deactivate(df_view_state* s)
{
	state.active = false;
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
	df_view_state_open_in_history(s, DF_VIEW_TYPE_DUPLICATES, NULL);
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
	df_array_free(&state.facts);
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
	return state.sets.sets.count;
}

const df_clip_set* df_duplicates_set_for_test(size_t i)
{
	return set_at(i);
}

dd_string df_duplicates_cell_text_for_test(size_t set, size_t clip, uint32_t line)
{
	const dup_cell* cell = &state.block.cards[set].cells[clip];
	return df_cs(line == 0 ? cell->name_buf : line == 1 ? cell->facts_buf : cell->tags_buf);
}

void df_duplicates_combine_for_test(size_t set, size_t clip)
{
	combine(set, (uint32_t)clip);
}
