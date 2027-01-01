// This file is part of the Diffractor photo and video organizer
// Copyright 2026  Zac Walker
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Purpose: Tagging workflow view. Previews the resulting tags for every selected item and
// applies the add/remove actions using the shared run and progress model, completing each tag typed from the tags the
// collection holds, which the tag review's new name is completed from too. The Tag command's small window is here as
// well: it does the same over Items or Fullscreen, leaving what plays playing.

#include "view_tags.h"
#include "app.h"
#include "app_command_ids.h"
#include "app_command_status.h"
#include "app_commands.h"
#include "app_settings.h"
#include "app_text.h"
#include "files.h"
#include "model.h"
#include "model_index.h"
#include "model_tokenizer.h"
#include "platform_media_shell.h"
#include "ui_dialog.h"
#include "util_top.h"
#include "view_tag_review.h"
#include "libdesktop/draw/text.h"
#include "libdesktop/platform/window.h"
#include "libdesktop/text/compare.h"
#include "libdesktop/text/strings.h"
#include "libdesktop/ui/controls.h"

#include <stdio.h>

enum
{
	DF_TAGS_MAX_WORDS = 64,
	DF_TAGS_RECOMMENDED_LIMIT = 20,
	DF_TAGS_MAX_COMPLETIONS = 20,
	ID_TAGS_SPLIT = 1,
	ID_TAGS_SCROLL,
	ID_TAGS_INFO,
	ID_TAGS_SELECTED_INFO,
	ID_TAGS_EDIT,
	ID_TAGS_FAV_TITLE,
	ID_TAGS_FAV_REPEAT,
	ID_TAGS_FAV_BTN,
	ID_TAGS_FAV_CONFIG,
	ID_TAGS_COMMON_TITLE,
	ID_TAGS_COMMON_REPEAT,
	ID_TAGS_COMMON_BTN,
	ID_TAGS_EXISTING_TITLE,
	ID_TAGS_EXISTING_REPEAT,
	ID_TAGS_EXISTING_BTN,
	ID_TAGS_TABLE
};

typedef struct df_tag_word_chip
{
	ui_button_state btn;
	char label[DF_NAME_CAP];
} df_tag_word_chip;

typedef struct df_tags_view_block
{
	ui_view view;
	ui_split_state split;
	ui_scroll_state scroll;
	ui_label_state info;
	ui_label_state selected_info;
	char selected_info_buf[DF_LINE_CAP];
	ui_label_state add_remove_label;
	ui_text_area_state edit;
	char tags_buf[DF_TAGS_TEXT_CAP];
	char tags_undo[DF_TAGS_TEXT_CAP];
	ui_label_state add_remove_help;
	ui_label_state fav_title;
	ui_repeat_state fav_repeat;
	df_tag_word_chip fav_chips[DF_TAGS_MAX_WORDS];
	ui_button_state fav_config;
	ui_label_state common_title;
	ui_repeat_state common_repeat;
	df_tag_word_chip common_chips[DF_TAGS_MAX_WORDS];
	ui_label_state existing_title;
	ui_repeat_state existing_repeat;
	df_tag_word_chip existing_chips[DF_TAGS_MAX_WORDS];
	ui_separator_state sep1;
	ui_separator_state sep2;
	ui_label_state help_1;
	ui_label_state help_2;
	ui_table_state table;
} df_tags_view_block;

static const ui_def tags_view_def[] = {
	{.kind = UI_SPLIT,
     .children = 2,
     .id = ID_TAGS_SPLIT,
     .state = offsetof(df_tags_view_block, split),
     .style = UI_SPLIT_ROW,
     .flags = UI_SPLIT_RATIO},
	{.kind = UI_TABLE, .id = ID_TAGS_TABLE, .grow = 1, .state = offsetof(df_tags_view_block, table)},
	{.kind = UI_SCROLL,
     .children = 1,
     .id = ID_TAGS_SCROLL,
     .state = offsetof(df_tags_view_block, scroll),
     .style = UI_SCROLL_VERTICAL},
	{.kind = UI_COLUMN, .children = 16, .pad = 8, .gap = 6},
	{.kind = UI_LABEL,
     .id = ID_TAGS_INFO,
     .label = DF_T_TAG_INFO,
     .flags = UI_WRAP,
     .state = offsetof(df_tags_view_block, info)},
	{.kind = UI_LABEL,
     .id = ID_TAGS_SELECTED_INFO,
     .state = offsetof(df_tags_view_block, selected_info),
     .buffer = offsetof(df_tags_view_block, selected_info_buf),
     .capacity = sizeof(((df_tags_view_block*)0)->selected_info_buf),
     .flags = UI_WRAP},
	{.kind = UI_SEPARATOR, .state = offsetof(df_tags_view_block, sep1)},
	{.kind = UI_LABEL, .label = DF_T_TAG_ADD_OR_REMOVE_LABEL, .state = offsetof(df_tags_view_block, add_remove_label)},
	{.kind = UI_TEXT_AREA,
     .id = ID_TAGS_EDIT,
     .height = 110,
     .state = offsetof(df_tags_view_block, edit),
     .buffer = offsetof(df_tags_view_block, tags_buf),
     .capacity = sizeof(((df_tags_view_block*)0)->tags_buf),
     .extra = offsetof(df_tags_view_block, tags_undo),
     .extra_capacity = sizeof(((df_tags_view_block*)0)->tags_undo)},
	{.kind = UI_LABEL,
     .label = DF_T_HELP_TAG_ADD_REMOVE,
     .flags = UI_WRAP,
     .state = offsetof(df_tags_view_block, add_remove_help)},
	{.kind = UI_LABEL,
     .id = ID_TAGS_FAV_TITLE,
     .label = DF_T_TAGS_FAVORITE_LABEL,
     .state = offsetof(df_tags_view_block, fav_title)},
	{.kind = UI_REPEAT,
     .children = 1,
     .id = ID_TAGS_FAV_REPEAT,
     .state = offsetof(df_tags_view_block, fav_repeat),
     .extra = offsetof(df_tags_view_block, fav_chips),
     .extra_capacity = sizeof(((df_tags_view_block*)0)->fav_chips),
     .stride = sizeof(df_tag_word_chip),
     .style = UI_REPEAT_ROW,
     .flags = UI_WRAP,
     .gap = 4},
	{.kind = UI_BUTTON,
     .id = ID_TAGS_FAV_BTN,
     .state = offsetof(df_tags_view_block, fav_chips) + offsetof(df_tag_word_chip, btn),
     .buffer = offsetof(df_tags_view_block, fav_chips) + offsetof(df_tag_word_chip, label),
     .capacity = sizeof(((df_tag_word_chip*)0)->label),
     .style = UI_BUTTON_TOGGLE},
	{.kind = UI_BUTTON,
     .id = ID_TAGS_FAV_CONFIG,
     .label = DF_T_CONFIGURE_FAVORITE_TAGS,
     .command = DF_CMD_FAVORITE_TAGS,
     .state = offsetof(df_tags_view_block, fav_config),
     .style = UI_BUTTON_LINK},
	{.kind = UI_LABEL,
     .id = ID_TAGS_COMMON_TITLE,
     .label = DF_T_TAGS_COMMON_LABEL,
     .state = offsetof(df_tags_view_block, common_title)},
	{.kind = UI_REPEAT,
     .children = 1,
     .id = ID_TAGS_COMMON_REPEAT,
     .state = offsetof(df_tags_view_block, common_repeat),
     .extra = offsetof(df_tags_view_block, common_chips),
     .extra_capacity = sizeof(((df_tags_view_block*)0)->common_chips),
     .stride = sizeof(df_tag_word_chip),
     .style = UI_REPEAT_ROW,
     .flags = UI_WRAP,
     .gap = 4},
	{.kind = UI_BUTTON,
     .id = ID_TAGS_COMMON_BTN,
     .state = offsetof(df_tags_view_block, common_chips) + offsetof(df_tag_word_chip, btn),
     .buffer = offsetof(df_tags_view_block, common_chips) + offsetof(df_tag_word_chip, label),
     .capacity = sizeof(((df_tag_word_chip*)0)->label),
     .style = UI_BUTTON_TOGGLE},
	{.kind = UI_LABEL,
     .id = ID_TAGS_EXISTING_TITLE,
     .label = DF_T_TAGS_REMOVE_LABEL,
     .state = offsetof(df_tags_view_block, existing_title)},
	{.kind = UI_REPEAT,
     .children = 1,
     .id = ID_TAGS_EXISTING_REPEAT,
     .state = offsetof(df_tags_view_block, existing_repeat),
     .extra = offsetof(df_tags_view_block, existing_chips),
     .extra_capacity = sizeof(((df_tags_view_block*)0)->existing_chips),
     .stride = sizeof(df_tag_word_chip),
     .style = UI_REPEAT_ROW,
     .flags = UI_WRAP,
     .gap = 4},
	{.kind = UI_BUTTON,
     .id = ID_TAGS_EXISTING_BTN,
     .state = offsetof(df_tags_view_block, existing_chips) + offsetof(df_tag_word_chip, btn),
     .buffer = offsetof(df_tags_view_block, existing_chips) + offsetof(df_tag_word_chip, label),
     .capacity = sizeof(((df_tag_word_chip*)0)->label),
     .style = UI_BUTTON_TOGGLE},
	{.kind = UI_SEPARATOR, .state = offsetof(df_tags_view_block, sep2)},
	{.kind = UI_LABEL, .label = DF_T_HELP_TAG1, .flags = UI_WRAP, .state = offsetof(df_tags_view_block, help_1)},
	{.kind = UI_LABEL, .label = DF_T_HELP_TAG2, .flags = UI_WRAP, .state = offsetof(df_tags_view_block, help_2)},
};

typedef struct df_tags_state
{
	df_tags_view_block block;
	df_view_list list;
	df_array adds;    /* dd_string (interned) */
	df_array removes; /* dd_string (interned) */
	df_array vocab;   /* df_tag_vocab_entry */
	char title[DF_LINE_CAP];
	df_view_bars bars;
	df_view_menu context_menu;
} df_tags_state;

static df_tags_state state = {
	.block = {.view = {.def = tags_view_def,
                       .count = (uint32_t)(sizeof tags_view_def / sizeof tags_view_def[0]),
                       .size = sizeof(df_tags_view_block),
                       .name = DD_STR("tags")}},
};

static bool state_initialized = false;

static void ensure_init(void)
{
	if (state_initialized)
	{
		return;
	}
	state_initialized = true;
	df_view_list_init(&state.list, &state.block.view, ID_TAGS_TABLE, 3);
	static const df_text_id titles[DF_LIST_MAX_COLS] = {DF_T_TAGS_COLUMN_ITEM, DF_TEXT_EMPTY, DF_T_TAGS_COLUMN_RESULT,
	                                                    DF_TEXT_EMPTY, DF_TEXT_EMPTY};
	df_view_list_set_columns(&state.list, titles, NULL, DF_T_TAGS_VIEW_EMPTY_MESSAGE);
	df_array_init(&state.adds, sizeof(dd_string));
	df_array_init(&state.removes, sizeof(dd_string));
	df_array_init(&state.vocab, sizeof(df_tag_vocab_entry));
}

/* ---- Tag action parsing, serializing & completion ------------------------------------------------------------ */

static bool is_tag_sep(uint8_t c)
{
	return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == ',' || c == ';';
}

dd_status df_parse_tag_actions(dd_string text, df_array* out_actions)
{
	size_t pos = 0;
	char tag_buf[DF_NAME_CAP];

	while (pos < text.len)
	{
		while (pos < text.len && is_tag_sep(text.p[pos]))
		{
			++pos;
		}
		if (pos >= text.len)
		{
			break;
		}

		bool positive = true;
		if (text.p[pos] == '-' || text.p[pos] == '!')
		{
			positive = false;
			++pos;
			while (pos < text.len && is_tag_sep(text.p[pos]))
			{
				++pos;
			}
		}

		if (pos < text.len && text.p[pos] == '#')
		{
			++pos;
		}

		size_t tag_len = 0;
		if (pos < text.len && (text.p[pos] == '"' || text.p[pos] == '\''))
		{
			uint8_t quote_char = text.p[pos++];
			while (pos < text.len)
			{
				uint8_t c = text.p[pos++];
				if (c == quote_char)
				{
					if (pos < text.len && text.p[pos] == quote_char)
					{
						if (tag_len + 1 < sizeof tag_buf)
						{
							tag_buf[tag_len++] = (char)c;
						}
						++pos;
					}
					else
					{
						break;
					}
				}
				else
				{
					if (tag_len + 1 < sizeof tag_buf)
					{
						tag_buf[tag_len++] = (char)c;
					}
				}
			}
		}
		else
		{
			while (pos < text.len && !is_tag_sep(text.p[pos]))
			{
				if (tag_len + 1 < sizeof tag_buf)
				{
					tag_buf[tag_len++] = (char)text.p[pos];
				}
				++pos;
			}
		}

		if (tag_len == 0)
		{
			continue;
		}

		dd_string tag = df_intern((dd_string){(const uint8_t*)tag_buf, tag_len});
		bool updated = false;
		for (size_t i = 0; i < out_actions->count; ++i)
		{
			df_tag_action* existing = (df_tag_action*)df_array_at(out_actions, i);
			if (txt_icmp(existing->tag, tag) == 0)
			{
				existing->positive = positive;
				updated = true;
				break;
			}
		}
		if (!updated)
		{
			df_tag_action* added = (df_tag_action*)df_array_push(out_actions);
			if (added == NULL)
			{
				return DD_NO_MEMORY;
			}
			added->tag = tag;
			added->positive = positive;
		}
	}

	return DD_OK;
}

static bool tag_action_needs_quote(dd_string tag)
{
	if (tag.len == 0)
	{
		return true;
	}
	if (tag.p[0] == '-' || tag.p[0] == '!')
	{
		return true;
	}
	if (txt_icmp(tag, df_cs("and")) == 0 || txt_icmp(tag, df_cs("or")) == 0 ||
	    txt_icmp(tag, df_tt(DF_T_QUERY_AND)) == 0 || txt_icmp(tag, df_tt(DF_T_QUERY_OR)) == 0)
	{
		return true;
	}

	for (size_t i = 0; i < tag.len; ++i)
	{
		uint8_t c = tag.p[i];
		if (is_tag_sep(c) || c == '\'' || c == '"' || df_tokenizer_is_delimiter_char(c))
		{
			return true;
		}
	}
	return false;
}

static dd_string quote_tag_action_literal(dd_string tag, dd_slice_u8 out)
{
	if (!tag_action_needs_quote(tag))
	{
		return df_text_copy(out, tag);
	}

	bool has_double = false;
	for (size_t i = 0; i < tag.len; ++i)
	{
		if (tag.p[i] == '"')
		{
			has_double = true;
			break;
		}
	}
	uint8_t quote_char = has_double ? '\'' : '"';

	size_t w = 0;
	if (w + 1 < out.len)
	{
		out.p[w++] = quote_char;
	}
	for (size_t i = 0; i < tag.len; ++i)
	{
		uint8_t c = tag.p[i];
		if (w + 1 < out.len)
		{
			out.p[w++] = c;
		}
		if (c == quote_char && w + 1 < out.len)
		{
			out.p[w++] = c;
		}
	}
	if (w + 1 < out.len)
	{
		out.p[w++] = quote_char;
	}
	if (out.len > 0)
	{
		out.p[w < out.len ? w : out.len - 1] = 0;
	}
	return df_text_of((dd_view_u8){out.p, out.len});
}

dd_string df_serialize_tag_actions(df_tag_action_view actions, dd_slice_u8 out)
{
	if (out.len == 0)
	{
		return (dd_string){NULL, 0};
	}
	out.p[0] = 0;

	char lit_buf[DF_NAME_CAP];
	for (size_t i = 0; i < actions.len; ++i)
	{
		if (i > 0)
		{
			(void)df_text_append(out, df_cs(" "));
		}
		if (!actions.p[i].positive)
		{
			(void)df_text_append(out, df_cs("-"));
		}
		dd_string lit = quote_tag_action_literal(actions.p[i].tag, dd_slice_of(lit_buf, sizeof lit_buf));
		(void)df_text_append(out, lit);
	}

	return df_text_of((dd_view_u8){out.p, out.len});
}

static dd_status add_vocab_entry(df_array* out_vocab, df_hash* map, dd_string leave_out, dd_string tag, uint64_t count)
{
	dd_string name = txt_str_trim(tag);
	if (name.len == 0 || (leave_out.len > 0 && df_same_tag(name, leave_out)))
	{
		return DD_OK;
	}
	dd_string interned = df_intern(name);
	uint64_t key = df_hash_string_nocase(interned);
	uint64_t idx_plus_one = 0;
	if (df_hash_get(map, key, &idx_plus_one) && idx_plus_one > 0)
	{
		df_tag_vocab_entry* entry = (df_tag_vocab_entry*)df_array_at(out_vocab, (size_t)(idx_plus_one - 1));
		entry->count += count;
		return DD_OK;
	}
	df_tag_vocab_entry* entry = (df_tag_vocab_entry*)df_array_push(out_vocab);
	if (entry == NULL)
	{
		return DD_NO_MEMORY;
	}
	entry->tag = interned;
	entry->count = count;
	return df_hash_put(map, key, (uint64_t)out_vocab->count);
}

static void add_split_tags_to_vocab(df_array* out_vocab, df_hash* map, dd_string leave_out, dd_string text)
{
	size_t i = 0;
	while (i < text.len)
	{
		while (i < text.len && is_tag_sep(text.p[i]))
		{
			++i;
		}
		size_t start = i;
		while (i < text.len && !is_tag_sep(text.p[i]))
		{
			++i;
		}
		if (i > start)
		{
			(void)add_vocab_entry(out_vocab, map, leave_out, (dd_string){text.p + start, i - start}, 0);
		}
	}
}

dd_status df_collection_tag_vocabulary(const df_view_state* s, dd_string leave_out, df_array* out_vocab)
{
	df_hash map;
	df_hash_init(&map);

	df_array distinct;
	df_array_init(&distinct, sizeof(df_prop_text_summary_entry));
	dd_status st = df_index_state_distinct_tags(s->item_index, &distinct);
	if (st == DD_OK)
	{
		for (size_t i = 0; i < distinct.count; ++i)
		{
			const df_prop_text_summary_entry* e = (const df_prop_text_summary_entry*)df_array_at(&distinct, i);
			st = add_vocab_entry(out_vocab, &map, leave_out, e->text,
			                     (uint64_t)df_file_group_histogram_total_items(&e->counts).count);
			if (st != DD_OK)
			{
				break;
			}
		}
	}
	df_array_free(&distinct);

	if (st == DD_OK)
	{
		add_split_tags_to_vocab(out_vocab, &map, leave_out, df_cs(df_setting()->favorite_tags));
		for (size_t i = 0; i < s->recent_tags.count; ++i)
		{
			dd_string tag = s->recent_tags.items[i];
			st = add_vocab_entry(out_vocab, &map, leave_out, tag, 0);
			if (st != DD_OK)
			{
				break;
			}
		}
	}

	df_hash_free(&map);
	return st;
}

static int32_t cmp_vocab_most_held(void* ctx, const void* a, const void* b)
{
	(void)ctx;
	const df_tag_vocab_entry* ea = *(const df_tag_vocab_entry* const*)a;
	const df_tag_vocab_entry* eb = *(const df_tag_vocab_entry* const*)b;
	if (ea->count != eb->count)
	{
		return ea->count > eb->count ? -1 : 1;
	}
	return txt_icmp(ea->tag, eb->tag);
}

static bool starts_with_nocase(dd_string text, dd_string prefix)
{
	if (prefix.len > text.len)
	{
		return false;
	}
	return txt_icmp((dd_string){text.p, prefix.len}, prefix) == 0;
}

dd_status df_tags_completing(dd_string typed, df_tag_vocab_view known, df_array* out_offers)
{
	if (typed.len == 0)
	{
		return DD_OK;
	}

	df_array leading;
	df_array later;
	df_array_init(&leading, sizeof(const df_tag_vocab_entry*));
	df_array_init(&later, sizeof(const df_tag_vocab_entry*));

	for (size_t i = 0; i < known.len; ++i)
	{
		const df_tag_vocab_entry* entry = &known.p[i];
		if (dd_string_eq(entry->tag, typed))
		{
			continue;
		}
		if (starts_with_nocase(entry->tag, typed))
		{
			const df_tag_vocab_entry** slot = (const df_tag_vocab_entry**)df_array_push(&leading);
			if (slot != NULL)
			{
				*slot = entry;
			}
			continue;
		}

		for (size_t j = 0; j < entry->tag.len; ++j)
		{
			if (entry->tag.p[j] == ' ' && j + 1 < entry->tag.len &&
			    starts_with_nocase((dd_string){entry->tag.p + j + 1, entry->tag.len - j - 1}, typed))
			{
				const df_tag_vocab_entry** slot = (const df_tag_vocab_entry**)df_array_push(&later);
				if (slot != NULL)
				{
					*slot = entry;
				}
				break;
			}
		}
	}

	(void)df_array_sort(&leading, cmp_vocab_most_held, NULL);
	(void)df_array_sort(&later, cmp_vocab_most_held, NULL);

	for (size_t i = 0; i < leading.count && out_offers->count < DF_TAGS_MAX_COMPLETIONS; ++i)
	{
		const df_tag_vocab_entry* e = *(const df_tag_vocab_entry* const*)df_array_at(&leading, i);
		dd_string* slot = (dd_string*)df_array_push(out_offers);
		if (slot != NULL)
		{
			*slot = e->tag;
		}
	}
	for (size_t i = 0; i < later.count && out_offers->count < DF_TAGS_MAX_COMPLETIONS; ++i)
	{
		const df_tag_vocab_entry* e = *(const df_tag_vocab_entry* const*)df_array_at(&later, i);
		dd_string* slot = (dd_string*)df_array_push(out_offers);
		if (slot != NULL)
		{
			*slot = e->tag;
		}
	}

	df_array_free(&leading);
	df_array_free(&later);
	return DD_OK;
}

dd_status df_complete_tag_at(dd_string text, size_t caret, df_tag_vocab_view known, size_t* out_start,
                             df_array* out_offers)
{
	*out_start = 0;
	if (caret > text.len)
	{
		return DD_OK;
	}

	size_t pos = 0;
	while (pos < caret)
	{
		while (pos < text.len && is_tag_sep(text.p[pos]))
		{
			++pos;
		}
		if (pos >= caret)
		{
			return DD_OK;
		}

		if (text.p[pos] == '-' || text.p[pos] == '!')
		{
			++pos;
			while (pos < text.len && is_tag_sep(text.p[pos]))
			{
				++pos;
			}
		}

		if (pos < text.len && text.p[pos] == '#')
		{
			++pos;
		}

		size_t start = pos;
		bool quoted = false;
		bool closed = false;

		if (pos < text.len && (text.p[pos] == '"' || text.p[pos] == '\''))
		{
			uint8_t quote = text.p[pos++];
			quoted = true;
			while (pos < text.len && !closed)
			{
				uint8_t c = text.p[pos++];
				if (c != quote)
				{
					continue;
				}
				if (pos < text.len && text.p[pos] == quote)
				{
					++pos;
				}
				else
				{
					closed = true;
				}
			}
		}
		else
		{
			while (pos < text.len && !is_tag_sep(text.p[pos]))
			{
				++pos;
			}
		}

		if (start <= caret && caret <= pos)
		{
			if (caret != pos || closed)
			{
				return DD_OK;
			}
			size_t word_start = quoted ? start + 1 : start;
			*out_start = start;

			df_array raw_offers;
			df_array_init(&raw_offers, sizeof(dd_string));
			dd_status st = df_tags_completing((dd_string){text.p + word_start, caret - word_start}, known, &raw_offers);
			if (st == DD_OK)
			{
				char qbuf[DF_NAME_CAP];
				for (size_t i = 0; i < raw_offers.count; ++i)
				{
					dd_string raw = *(const dd_string*)df_array_at(&raw_offers, i);
					dd_string lit = quote_tag_action_literal(raw, dd_slice_of(qbuf, sizeof qbuf));
					dd_string* slot = (dd_string*)df_array_push(out_offers);
					if (slot != NULL)
					{
						*slot = df_intern(lit);
					}
				}
			}
			df_array_free(&raw_offers);
			return st;
		}
	}

	return DD_OK;
}

/* Where the words typed before the one at `start` begin, back to where the typing began: the nearest first. A comma, a
   quote or a mark ends the walk, as those end a tag. */
static size_t words_before(dd_string text, size_t start, size_t finished, size_t* out, size_t cap)
{
	size_t count = 0;
	size_t at = start;
	if (at > 0 && !is_tag_sep(text.p[at - 1]))
	{
		return 0; /* the word has a mark of its own */
	}
	while (count < cap)
	{
		size_t end = at;
		while (end > finished && (text.p[end - 1] == ' ' || text.p[end - 1] == '\t'))
		{
			--end;
		}
		size_t begin = end;
		while (begin > finished && !is_tag_sep(text.p[begin - 1]) && text.p[begin - 1] != '"' &&
		       text.p[begin - 1] != '\'')
		{
			--begin;
		}
		if (begin == end || (begin > 0 && !is_tag_sep(text.p[begin - 1])))
		{
			break;
		}
		const size_t word = begin;
		while (begin < end && (text.p[begin] == '-' || text.p[begin] == '!' || text.p[begin] == '#'))
		{
			++begin;
		}
		if (begin == end)
		{
			break;
		}
		out[count++] = begin;
		at = begin;
		if (begin != word)
		{
			break;
		}
	}
	return count;
}

static void offer_typed_tag(df_array* out, dd_string tag, size_t start)
{
	char qbuf[DF_NAME_CAP];
	const dd_string literal = quote_tag_action_literal(tag, dd_slice_of(qbuf, sizeof qbuf));
	for (size_t i = 0; i < out->count; ++i)
	{
		if (dd_string_eq(((const df_typed_tag*)df_array_at(out, i))->text, literal))
		{
			return;
		}
	}
	df_typed_tag* slot = out->count < DF_TAGS_MAX_COMPLETIONS ? (df_typed_tag*)df_array_push(out) : NULL;
	if (slot != NULL)
	{
		*slot = (df_typed_tag){df_intern(literal), start};
	}
}

dd_status df_complete_typed_tags(dd_string text, size_t caret, size_t finished, df_tag_vocab_view known,
                                 df_array* out_offers)
{
	enum
	{
		WORDS_MAX = 8
	};
	size_t start = 0;
	df_array found;
	df_array_init(&found, sizeof(dd_string));
	const dd_status st = df_complete_tag_at(text, caret, known, &start, &found);
	const bool word = caret <= text.len && start < caret && text.p[start] != '"' && text.p[start] != '\'' &&
	                  !is_tag_sep(text.p[caret - 1]) && (caret == text.len || is_tag_sep(text.p[caret]));
	size_t starts[WORDS_MAX];
	size_t count = word ? words_before(text, start, finished <= start ? finished : 0, starts, WORDS_MAX) : 0;
	while (count > 0)
	{
		/* The most words first, with one space between them, as a tag has. */
		char phrase[DF_NAME_CAP];
		size_t len = 0;
		const size_t from = starts[--count];
		for (size_t i = from; i < caret && len + 1 < sizeof phrase; ++i)
		{
			const char c = text.p[i] == '\t' ? ' ' : (char)text.p[i];
			if (c != ' ' || (len > 0 && phrase[len - 1] != ' '))
			{
				phrase[len++] = c;
			}
		}
		phrase[len] = 0;
		for (size_t i = 0; i < known.len; ++i)
		{
			if (txt_icmp(known.p[i].tag, df_cs(phrase)) == 0)
			{
				offer_typed_tag(out_offers, known.p[i].tag, from); /* as typed it would be several */
			}
		}
		df_array whole;
		df_array_init(&whole, sizeof(dd_string));
		(void)df_tags_completing(df_cs(phrase), known, &whole);
		for (size_t i = 0; i < whole.count; ++i)
		{
			offer_typed_tag(out_offers, *(const dd_string*)df_array_at(&whole, i), from);
		}
		df_array_free(&whole);
	}
	for (size_t i = 0; start < caret && i < found.count; ++i)
	{
		const dd_string literal = *(const dd_string*)df_array_at(&found, i);
		bool offered = false;
		for (size_t j = 0; j < out_offers->count && !offered; ++j)
		{
			offered = dd_string_eq(((const df_typed_tag*)df_array_at(out_offers, j))->text, literal);
		}
		df_typed_tag* slot = !offered && out_offers->count < DF_TAGS_MAX_COMPLETIONS
		                         ? (df_typed_tag*)df_array_push(out_offers)
		                         : NULL;
		if (slot != NULL)
		{
			*slot = (df_typed_tag){literal, start};
		}
	}
	df_array_free(&found);
	return st;
}

/* ---- Tags View Logic ----------------------------------------------------------------------------------------- */

static void tags_parse_actions(void)
{
	df_array_clear(&state.adds);
	df_array_clear(&state.removes);

	df_array actions;
	df_array_init(&actions, sizeof(df_tag_action));
	(void)df_parse_tag_actions(df_cs(state.block.tags_buf), &actions);

	for (size_t i = 0; i < actions.count; ++i)
	{
		const df_tag_action* a = (const df_tag_action*)df_array_at(&actions, i);
		dd_string* slot = (dd_string*)df_array_push(a->positive ? &state.adds : &state.removes);
		if (slot != NULL)
		{
			*slot = a->tag;
		}
	}

	df_array_free(&actions);
}

static bool tags_contains_action(dd_string tag, bool positive)
{
	const df_array* list = positive ? &state.adds : &state.removes;
	for (size_t i = 0; i < list->count; ++i)
	{
		dd_string t = *(const dd_string*)df_array_at(list, i);
		if (txt_icmp(t, tag) == 0)
		{
			return true;
		}
	}
	return false;
}

static void tags_sync_word_chips(void)
{
	for (uint32_t i = 0; i < state.block.fav_repeat.count; ++i)
	{
		state.block.fav_chips[i].btn.checked = tags_contains_action(df_cs(state.block.fav_chips[i].label), true) ? 1
		                                                                                                         : 0;
	}
	for (uint32_t i = 0; i < state.block.common_repeat.count; ++i)
	{
		state.block.common_chips[i].btn.checked = tags_contains_action(df_cs(state.block.common_chips[i].label), true)
		                                              ? 1
		                                              : 0;
	}
	for (uint32_t i = 0; i < state.block.existing_repeat.count; ++i)
	{
		state.block.existing_chips[i].btn.checked = tags_contains_action(df_cs(state.block.existing_chips[i].label),
		                                                                 false)
		                                                ? 1
		                                                : 0;
	}
}

/* The favourite tags, as chips. Returns how many. UI thread. */
static uint32_t fill_favorite_chips(df_tag_word_chip* chips)
{
	uint32_t count = 0;
	dd_string favs = df_cs(df_setting()->favorite_tags);
	size_t i = 0;
	while (i < favs.len && count < DF_TAGS_MAX_WORDS)
	{
		while (i < favs.len && is_tag_sep(favs.p[i]))
		{
			++i;
		}
		size_t start = i;
		while (i < favs.len && !is_tag_sep(favs.p[i]))
		{
			++i;
		}
		if (i > start)
		{
			dd_string part = df_intern((dd_string){favs.p + start, i - start});
			df_tag_word_chip* chip = &chips[count++];
			(void)df_text_copy(dd_slice_of(chip->label, sizeof chip->label), part);
		}
	}
	return count;
}

typedef struct tag_use
{
	dd_string tag; /* interned */
	int32_t files;
} tag_use;

static int32_t cmp_tag_use(void* ctx, const void* a, const void* b)
{
	(void)ctx;
	const tag_use* const l = (const tag_use*)a;
	const tag_use* const r = (const tag_use*)b;
	if (l->files != r->files)
	{
		return l->files > r->files ? -1 : 1;
	}
	return txt_icmp(l->tag, r->tag);
}

/* The tags most files have, whole as they were given, leaving out the favourites and any on no file. UI thread. */
static uint32_t fill_common_chips(const df_view_state* s, const df_tag_word_chip* favs, uint32_t fav_count,
                                  df_tag_word_chip* chips)
{
	df_array distinct;
	df_array_init(&distinct, sizeof(df_prop_text_summary_entry));
	(void)df_index_state_distinct_tags(s->item_index, &distinct);
	df_array uses;
	df_array_init(&uses, sizeof(tag_use));
	for (size_t j = 0; j < distinct.count; ++j)
	{
		const df_prop_text_summary_entry* e = (const df_prop_text_summary_entry*)df_array_at(&distinct, j);
		const int32_t files = (int32_t)df_file_group_histogram_total_items(&e->counts).count;
		tag_use* use = files > 0 ? (tag_use*)df_array_push(&uses) : NULL;
		if (use != NULL)
		{
			*use = (tag_use){e->text, files};
		}
	}
	df_array_free(&distinct);
	(void)df_array_sort(&uses, cmp_tag_use, NULL);

	uint32_t count = 0;
	for (size_t j = 0; j < uses.count && count < DF_TAGS_RECOMMENDED_LIMIT; ++j)
	{
		const dd_string w = ((const tag_use*)df_array_at(&uses, j))->tag;
		bool is_fav = false;
		for (uint32_t k = 0; k < fav_count; ++k)
		{
			if (txt_icmp(w, df_cs(favs[k].label)) == 0)
			{
				is_fav = true;
				break;
			}
		}
		if (!is_fav)
		{
			df_tag_word_chip* chip = &chips[count++];
			(void)df_text_copy(dd_slice_of(chip->label, sizeof chip->label), w);
		}
	}
	df_array_free(&uses);
	return count;
}

/* The tags on the selected items. UI thread. */
static uint32_t fill_existing_chips(const df_view_state* s, df_tag_word_chip* chips)
{
	df_array existing_counts;
	df_array_init(&existing_counts, sizeof(df_text_word_count));
	(void)df_view_state_selected_tags(s, &existing_counts);
	uint32_t count = 0;
	for (size_t j = 0; j < existing_counts.count && count < DF_TAGS_MAX_WORDS; ++j)
	{
		const df_text_word_count* wc = (const df_text_word_count*)df_array_at(&existing_counts, j);
		df_tag_word_chip* chip = &chips[count++];
		(void)df_text_copy(dd_slice_of(chip->label, sizeof chip->label), wc->word);
	}
	df_array_free(&existing_counts);
	return count;
}

static void tags_populate_words(df_view_state* s)
{
	state.block.fav_repeat.count = fill_favorite_chips(state.block.fav_chips);
	ui_show(&state.block.view, ID_TAGS_FAV_TITLE, state.block.fav_repeat.count > 0);
	ui_show(&state.block.view, ID_TAGS_FAV_REPEAT, state.block.fav_repeat.count > 0);

	state.block.common_repeat.count = fill_common_chips(s, state.block.fav_chips, state.block.fav_repeat.count,
	                                                    state.block.common_chips);
	ui_show(&state.block.view, ID_TAGS_COMMON_TITLE, state.block.common_repeat.count > 0);
	ui_show(&state.block.view, ID_TAGS_COMMON_REPEAT, state.block.common_repeat.count > 0);

	state.block.existing_repeat.count = fill_existing_chips(s, state.block.existing_chips);
	ui_show(&state.block.view, ID_TAGS_EXISTING_TITLE, state.block.existing_repeat.count > 0);
	ui_show(&state.block.view, ID_TAGS_EXISTING_REPEAT, state.block.existing_repeat.count > 0);

	tags_sync_word_chips();
}

static void tags_refresh_inner(df_view_state* s)
{
	ensure_init();
	if (state.list.processing_active)
	{
		return;
	}
	state.list.showing_results = false;

	tags_parse_actions();

	df_tag_set add_tags;
	df_tag_set remove_tags;
	df_tag_set_init(&add_tags);
	df_tag_set_init(&remove_tags);
	(void)df_tag_set_append(&add_tags, (dd_view_string){(const dd_string*)state.adds.p, state.adds.count});
	(void)df_tag_set_append(&remove_tags, (dd_view_string){(const dd_string*)state.removes.p, state.removes.count});

	static const uint32_t unchanged_color = UINT32_C(0xFF888888);
	static const uint32_t changed_color = UINT32_C(0xFFD47800);

	const df_item_set* items = &s->selected;
	df_array rows;
	df_array_init(&rows, sizeof(df_list_row));
	(void)df_array_reserve(&rows, items->items.count);

	int32_t count = 0;
	int32_t changes = 0;
	char before_buf[DF_TAGS_TEXT_CAP];
	char after_buf[DF_TAGS_TEXT_CAP];

	for (size_t i = 0; i < items->items.count; ++i)
	{
		const df_item* item = (const df_item*)df_array_at(&items->items, i);
		const df_item_metadata* md = df_item_metadata_of(item);

		df_tag_set result;
		df_tag_set_init(&result);
		if (md != NULL && md->tags.len > 0)
		{
			(void)df_tag_set_parse(&result, md->tags);
		}
		dd_string before = df_tag_set_to_string(&result, df_cs(" "), false, dd_slice_of(before_buf, sizeof before_buf));

		(void)df_tag_set_remove(&result, &remove_tags);
		(void)df_tag_set_add(&result, &add_tags);
		(void)df_tag_set_make_unique(&result);

		dd_string after = df_tag_set_to_string(&result, df_cs(" "), false, dd_slice_of(after_buf, sizeof after_buf));
		bool changed = !dd_string_eq(before, after);

		df_list_row* row = (df_list_row*)df_array_push(&rows);
		if (row != NULL)
		{
			memset(row, 0, sizeof *row);
			(void)df_text_copy(dd_slice_of(row->col[0], sizeof row->col[0]), item->name);
			(void)df_text_copy(dd_slice_of(row->col[2], sizeof row->col[2]),
			                   changed ? after : df_tt(DF_T_TAGS_UNCHANGED));
			row->text_color[2] = changed ? changed_color : unchanged_color;
			if (changed)
			{
				row->icons[1] = DF_ICON_NEXT;
			}
			row->work_index = count++;
		}

		df_tag_set_free(&result);
		if (changed)
		{
			++changes;
		}
	}

	df_tag_set_free(&add_tags);
	df_tag_set_free(&remove_tags);

	(void)df_view_list_review_rows(&state.list, (df_list_row_view){(const df_list_row*)rows.p, rows.count});
	df_array_free(&rows);

	if (state.adds.count == 0 && state.removes.count == 0)
	{
		(void)df_text_copy(dd_slice_of(state.list.status, sizeof state.list.status), df_tt(DF_T_TAGS_NOTHING_TO_DO));
	}
	else
	{
		dd_string ch = df_tt(DF_T_CHANGES);
		snprintf(state.list.status, sizeof state.list.status, "%" PRId32 " %.*s", changes, (int)ch.len,
		         (const char*)ch.p);
	}

	(void)df_format_plural(DF_P_TAG_INFO_FMT, (int64_t)items->items.count, 0,
	                       dd_slice_of(state.block.selected_info_buf, sizeof state.block.selected_info_buf));
	tags_sync_word_chips();
	ui_update_view(&state.block.view);

	df_frame_invalidate_view(DF_VIEW_INVALID_VIEW_LAYOUT | DF_VIEW_INVALID_CONTROLLER | DF_VIEW_INVALID_STATUS |
	                         DF_VIEW_INVALID_COMMAND_STATE);
}

/* Puts the tag into the text as an add or a remove, or takes it out when the text already says so. */
static void toggle_action_text(dd_slice_u8 text, dd_string tag, bool positive)
{
	df_array actions;
	df_array_init(&actions, sizeof(df_tag_action));
	(void)df_parse_tag_actions(df_text_of((dd_view_u8){text.p, text.len}), &actions);

	size_t found_idx = actions.count;
	for (size_t i = 0; i < actions.count; ++i)
	{
		const df_tag_action* a = (const df_tag_action*)df_array_at(&actions, i);
		if (txt_icmp(a->tag, tag) == 0)
		{
			found_idx = i;
			break;
		}
	}

	if (found_idx == actions.count)
	{
		df_tag_action* a = (df_tag_action*)df_array_push(&actions);
		if (a != NULL)
		{
			a->tag = df_intern(tag);
			a->positive = positive;
		}
	}
	else
	{
		df_tag_action* a = (df_tag_action*)df_array_at(&actions, found_idx);
		if (a->positive == positive)
		{
			df_array_remove(&actions, found_idx);
		}
		else
		{
			a->positive = positive;
		}
	}

	(void)df_serialize_tag_actions((df_tag_action_view){(const df_tag_action*)actions.p, actions.count}, text);
	df_array_free(&actions);
}

static void tags_toggle_action(df_view_state* s, dd_string tag, bool positive)
{
	toggle_action_text(dd_slice_of(state.block.tags_buf, sizeof state.block.tags_buf), tag, positive);
	ui_update(&state.block.view, ID_TAGS_EDIT);
	tags_refresh_inner(s);
}

bool df_tags_can_run(void)
{
	if (df_tag_review_is_open())
	{
		return df_tag_review_can_run();
	}
	return !state.list.showing_results && state.list.rows.count > 0 &&
	       (state.adds.count > 0 || state.removes.count > 0);
}

void df_tags_run(df_view_state* s)
{
	if (df_tag_review_is_open())
	{
		df_tag_review_run(s);
		return;
	}
	if (!df_tags_can_run() || state.list.processing_active)
	{
		return;
	}

	const dd_allocator* alloc = df_alloc();
	df_metadata_edits* edits = dd_alloc(alloc, sizeof *edits);
	if (edits == NULL)
	{
		df_log(df_cs("Tags"), df_cs("could not allocate metadata edits"));
		return;
	}

	const df_item_set* items = &s->selected;
	df_view_list_begin_processing(&state.list, items->items.count);
	(void)df_text_copy(dd_slice_of(state.list.review_status, sizeof state.list.review_status),
	                   df_cs(state.list.status));
	(void)df_text_copy(dd_slice_of(state.list.status, sizeof state.list.status), df_tt(DF_T_PROCESSING));

	df_view_command_status* run_status = df_view_list_make_run_status(&state.list, state.list.processing_generation,
	                                                                  NULL, NULL);

	df_metadata_edits_init(edits);
	(void)df_tag_set_append(&edits->add_tags, (dd_view_string){(const dd_string*)state.adds.p, state.adds.count});
	(void)df_tag_set_append(&edits->remove_tags,
	                        (dd_view_string){(const dd_string*)state.removes.p, state.removes.count});

	const df_results results = df_view_command_status_results(run_status);
	df_view_state_modify_items(s, &results, DF_ICON_TAG, df_tt(DF_T_TAG_ADD_REMOVE), items, edits);
	df_view_command_status_release(run_status);
	df_metadata_edits_free(edits);
	dd_free(alloc, edits, sizeof *edits);

	for (size_t i = 0; i < state.adds.count; ++i)
	{
		dd_string tag = *(const dd_string*)df_array_at(&state.adds, i);
		df_recent_state_add(&s->recent_tags, tag);
	}
}

/* ---- View Callbacks & Ops (delegating to tag_review when open) ----------------------------------------------- */

static uint32_t tags_view_fn(void* app, ui_view* view, const ui_event* e, ui_reply* reply)
{
	if (df_tag_review_is_open())
	{
		return df_tag_review_fn(app, view, e, reply);
	}

	df_view_state* s = (df_view_state*)app;

	switch (e->type)
	{
	case UI_EV_OPENED:
		df_array_clear(&state.vocab);
		(void)df_collection_tag_vocabulary(s, (dd_string){NULL, 0}, &state.vocab);
		tags_populate_words(s);
		tags_refresh_inner(s);
		(void)ui_focus(view, ID_TAGS_EDIT);
		return UI_DONE;

	case UI_EV_CHANGE:
	case UI_EV_COMMIT:
		if (e->id == ID_TAGS_EDIT)
		{
			tags_refresh_inner(s);
			return UI_DONE;
		}
		break;

	case UI_EV_TOGGLE:
		if (e->id == ID_TAGS_FAV_BTN && e->item < state.block.fav_repeat.count)
		{
			tags_toggle_action(s, df_cs(state.block.fav_chips[e->item].label), true);
			return UI_DONE;
		}
		if (e->id == ID_TAGS_COMMON_BTN && e->item < state.block.common_repeat.count)
		{
			tags_toggle_action(s, df_cs(state.block.common_chips[e->item].label), true);
			return UI_DONE;
		}
		if (e->id == ID_TAGS_EXISTING_BTN && e->item < state.block.existing_repeat.count)
		{
			tags_toggle_action(s, df_cs(state.block.existing_chips[e->item].label), false);
			return UI_DONE;
		}
		break;

	case UI_Q_COMPLETIONS:
		if (e->id == ID_TAGS_EDIT)
		{
			size_t start = 0;
			df_array offers;
			df_array_init(&offers, sizeof(dd_string));
			size_t caret = state.block.edit.line.caret;
			if (caret > e->in.text.len)
			{
				caret = e->in.text.len;
			}
			(void)df_complete_tag_at(e->in.text, caret,
			                         (df_tag_vocab_view){(const df_tag_vocab_entry*)state.vocab.p, state.vocab.count},
			                         &start, &offers);
			for (size_t i = 0; i < offers.count; ++i)
			{
				ui_choice c = {.text = *(const dd_string*)df_array_at(&offers, i), .item = i + 1};
				(void)ui_reply_choice(reply, &c);
			}
			df_array_free(&offers);
			return UI_ANSWERED;
		}
		break;

	default: break;
	}

	return df_view_list_handle_event(&state.list, e, reply);
}

static ui_view* tags_view_get(void)
{
	if (df_tag_review_is_open())
	{
		return df_tag_review_view();
	}
	return &state.block.view;
}

static void tags_activate(df_view_state* s, ld_size extent)
{
	(void)extent;
	if (df_tag_review_is_open())
	{
		df_tag_review_activate(s, extent);
		return;
	}
	ensure_init();
	df_view_list_activate(&state.list);
	tags_populate_words(s);
	tags_refresh_inner(s);
}

static void tags_deactivate(df_view_state* s)
{
	if (df_tag_review_is_open())
	{
		df_tag_review_deactivate(s);
		return;
	}
	(void)s;
	df_view_list_abandon_processing(&state.list);
	(void)df_view_list_review_rows(&state.list, (df_list_row_view){NULL, 0});
	df_array_clear(&state.adds);
	df_array_clear(&state.removes);
	state.list.status[0] = 0;
}

static void tags_refresh(df_view_state* s)
{
	if (df_tag_review_is_open())
	{
		df_tag_review_refresh(s);
		return;
	}
	tags_refresh_inner(s);
}

static void tags_refresh_from_source(df_view_state* s)
{
	if (df_tag_review_is_open())
	{
		df_tag_review_refresh(s);
		return;
	}
	if (df_view_list_should_refresh_from_source(&state.list))
	{
		tags_refresh_inner(s);
	}
}

static bool tags_can_exit(df_view_state* s)
{
	(void)s;
	if (df_tag_review_is_open())
	{
		return df_tag_review_can_exit();
	}
	return !state.list.processing_active;
}

static void on_tags_confirm_exit_done(void* ctx, uint32_t button)
{
	(void)ctx;
	if (button == DF_DIALOG_OK)
	{
		(void)df_view_list_cancel_processing(&state.list);
		df_view_state_set_view_mode(df_view_state_instance(), DF_VIEW_TYPE_ITEMS);
	}
}

static bool tags_confirm_exit(df_view_state* s)
{
	(void)s;
	if (df_tag_review_is_open())
	{
		return df_tag_review_confirm_exit();
	}
	if (!state.list.processing_active)
	{
		return true;
	}
	df_view_list_confirm_exit_while_processing(&state.list, df_tt(DF_T_TAG_ADD_REMOVE), on_tags_confirm_exit_done,
	                                           NULL);
	return false;
}

static void tags_exit(df_view_state* s)
{
	if (df_tag_review_is_open())
	{
		df_tag_review_exit(s);
		return;
	}
	if (!tags_confirm_exit(s))
	{
		return;
	}
	df_view_state_set_view_mode(s, DF_VIEW_TYPE_ITEMS);
}

static void tags_cancel_operation(df_view_state* s)
{
	(void)s;
	if (df_tag_review_is_open())
	{
		df_tag_review_cancel_operation();
		return;
	}
	(void)df_view_list_cancel_processing(&state.list);
}

static dd_string tags_operation_name(df_view_state* s)
{
	(void)s;
	if (df_tag_review_is_open())
	{
		return df_tag_review_operation_name();
	}
	return df_tt(DF_T_TAG_ADD_REMOVE);
}

static dd_string tags_title(df_view_state* s)
{
	(void)s;
	if (df_tag_review_is_open())
	{
		return df_tag_review_title();
	}
	const dd_string cmd = df_tt(DF_T_TAG_ADD_REMOVE);
	const int n = snprintf(state.title, sizeof state.title, "Diffractor: %.*s", (int)cmd.len, (const char*)cmd.p);
	return n > 0 ? dd_string_make((const uint8_t*)state.title, (size_t)n) : cmd;
}

static dd_string tags_status(df_view_state* s)
{
	(void)s;
	if (df_tag_review_is_open())
	{
		return df_tag_review_status();
	}
	return df_cs(state.list.status);
}

static df_view_progress tags_progress(df_view_state* s)
{
	(void)s;
	if (df_tag_review_is_open())
	{
		return df_tag_review_progress();
	}
	return df_view_list_progress(&state.list);
}

static bool tags_reviewing(df_view_state* s)
{
	(void)s;
	if (df_tag_review_is_open())
	{
		return df_tag_review_reviewing();
	}
	return false;
}

static const df_view_bars* tags_bars(df_view_state* s)
{
	if (df_tag_review_is_open())
	{
		return df_tag_review_bars(s);
	}
	const df_bar_entry bottom[1] = {df_bar_cmd(DF_CMD_TAGS_RUN)};
	state.bars = df_task_view_bars((df_bar_entry_view){bottom, 1});
	return &state.bars;
}

static const df_view_menu* tags_context_menu(df_view_state* s, ld_pointf at)
{
	(void)at;
	state.context_menu = df_view_default_context_menu(tags_bars(s));
	return &state.context_menu;
}

const df_view_ops df_view_tags_ops = {
	.type = DF_VIEW_TYPE_TAGS,
	.view = tags_view_get,
	.fn = tags_view_fn,
	.activate = tags_activate,
	.deactivate = tags_deactivate,
	.refresh = tags_refresh,
	.refresh_from_source = tags_refresh_from_source,
	.can_exit = tags_can_exit,
	.confirm_exit = tags_confirm_exit,
	.exit = tags_exit,
	.cancel_operation = tags_cancel_operation,
	.operation_name = tags_operation_name,
	.title = tags_title,
	.status = tags_status,
	.progress = tags_progress,
	.reviewing = tags_reviewing,
	.bars = tags_bars,
	.context_menu = tags_context_menu,
};

/* ---- Tag window ---------------------------------------------------------------------------------------------- */

/* Old Diffractor's Add or remove tags: a small window over Items or Fullscreen. The view beneath stays as it is, so a
   video goes on playing in sight while it is tagged. */

enum
{
	TW_ID_ROOT = 1,
	TW_ID_ICON,
	TW_ID_TITLE,
	TW_ID_INFO,
	TW_ID_EDIT_LABEL,
	TW_ID_EDIT,
	TW_ID_AREA,
	TW_ID_MATCHES,
	TW_ID_MATCH_BTN,
	TW_ID_MATCH_HINT,
	TW_ID_HELP,
	TW_ID_SCROLL,
	TW_ID_FAV_TITLE,
	TW_ID_FAV_REPEAT,
	TW_ID_FAV_BTN,
	TW_ID_COMMON_TITLE,
	TW_ID_COMMON_REPEAT,
	TW_ID_COMMON_BTN,
	TW_ID_EXISTING_TITLE,
	TW_ID_EXISTING_REPEAT,
	TW_ID_EXISTING_BTN,
	TW_ID_ROOM,
	TW_ID_ACCEPT,
	TW_ID_CANCEL,
	TW_ID_CLOSE
};

enum
{
	TW_WIDTH = 640, /* dips, or what the main window has room for */
	TW_LEAST_WIDTH = 440,
	TW_EDGE = 40,             /* kept free either side of the dialog */
	TW_FIXED_HEIGHT = 210,    /* all but the chips: title, edit, help and buttons */
	TW_LEAST_CHIPS = 260,     /* what the chips may take however small the main window */
	TW_OFFERS_HEIGHT = 56,    /* what one row of offered tags takes with the line under it */
	TW_HELP_HEIGHT = 20,
	TW_AREA_LEAST_HEIGHT = 46, /* two lines */
	TW_AREA_MAX_HEIGHT = 150, /* a box of about seven lines; past that it scrolls */
	TW_EDIT_PADDING = 24,
	TW_FONT = 14,
	TW_CORNER_MARGIN = 12,
	TW_MATCHES_MAX = 6
};

typedef struct tw_block
{
	ui_view view;
	ui_box_state root;
	ui_icon_state icon;
	ui_label_state title;
	ui_label_state info;
	char info_buf[DF_LINE_CAP];
	ui_label_state edit_label;
	ui_edit_state edit;
	char edit_buf[DF_TAGS_TEXT_CAP];
	char edit_undo[DF_TAGS_TEXT_CAP];
	ui_text_area_state area;
	char area_undo[DF_TAGS_TEXT_CAP];
	ui_repeat_state matches;
	df_tag_word_chip match_chips[TW_MATCHES_MAX];
	ui_label_state match_hint;
	ui_label_state help;
	ui_scroll_state scroll;
	ui_label_state fav_title;
	ui_repeat_state fav_repeat;
	df_tag_word_chip fav_chips[DF_TAGS_MAX_WORDS];
	ui_label_state common_title;
	ui_repeat_state common_repeat;
	df_tag_word_chip common_chips[DF_TAGS_MAX_WORDS];
	ui_label_state existing_title;
	ui_repeat_state existing_repeat;
	df_tag_word_chip existing_chips[DF_TAGS_MAX_WORDS];
	ui_control room;
	ui_button_state accept_btn;
	ui_button_state cancel_btn;
	ui_button_state close_btn;
} tw_block;

#define TW_CHIPS(title_id, repeat_id, button_id, label_text, title_member, repeat_member, chips_member)                \
	{.kind = UI_LABEL, .id = (title_id), .label = (label_text), .state = offsetof(tw_block, title_member)},            \
		{.kind = UI_REPEAT,                                                                                            \
	     .children = 1,                                                                                                \
	     .id = (repeat_id),                                                                                            \
	     .state = offsetof(tw_block, repeat_member),                                                                   \
	     .extra = offsetof(tw_block, chips_member),                                                                    \
	     .extra_capacity = sizeof(((tw_block*)0)->chips_member),                                                       \
	     .stride = sizeof(df_tag_word_chip),                                                                           \
	     .style = UI_REPEAT_ROW,                                                                                       \
	     .flags = UI_WRAP,                                                                                             \
	     .gap = 4},                                                                                                    \
	{                                                                                                                  \
		.kind = UI_BUTTON, .id = (button_id),                                                                          \
		.state = offsetof(tw_block, chips_member) + offsetof(df_tag_word_chip, btn),                                   \
		.buffer = offsetof(tw_block, chips_member) + offsetof(df_tag_word_chip, label),                                \
		.capacity = sizeof(((df_tag_word_chip*)0)->label), .style = UI_BUTTON_TOGGLE                                   \
	}

static const ui_def tw_def[] = {
	{.kind = UI_DOCK,
     .id = TW_ID_ROOT,
     .children = 2,
     .pad = 12,
     .gap = 8,
     .flags = UI_CAPTION,
     .state = offsetof(tw_block, root)},
	DF_DIALOG_CONTENT(6, 8),
	{.kind = UI_LABEL,
     .id = TW_ID_INFO,
     .flags = UI_WRAP,
     .state = offsetof(tw_block, info),
     .buffer = offsetof(tw_block, info_buf),
     .capacity = sizeof(((tw_block*)0)->info_buf)},
	{.kind = UI_LABEL,
     .id = TW_ID_EDIT_LABEL,
     .label = DF_T_TAG_ADD_OR_REMOVE_LABEL,
     .state = offsetof(tw_block, edit_label)},
	{.kind = UI_EDIT,
     .id = TW_ID_EDIT,
     .style = UI_EDIT_PLAIN,
     .flags = UI_FOCUSABLE,
     .state = offsetof(tw_block, edit),
     .buffer = offsetof(tw_block, edit_buf),
     .capacity = sizeof(((tw_block*)0)->edit_buf),
     .extra = offsetof(tw_block, edit_undo),
     .extra_capacity = sizeof(((tw_block*)0)->edit_undo)},
	/* The same text, once it is too long for one line: UI_EDIT cannot wrap. The row after both offers the tags the one
       being typed may be. */
	{.kind = UI_TEXT_AREA,
     .id = TW_ID_AREA,
     .max_height = TW_AREA_MAX_HEIGHT,
     .flags = UI_FOCUSABLE | UI_HIDDEN,
     .state = offsetof(tw_block, area),
     .buffer = offsetof(tw_block, edit_buf),
     .capacity = sizeof(((tw_block*)0)->edit_buf),
     .extra = offsetof(tw_block, area_undo),
     .extra_capacity = sizeof(((tw_block*)0)->area_undo)},
	{.kind = UI_SCROLL,
     .id = TW_ID_SCROLL,
     .children = 1,
     .max_height = TW_LEAST_CHIPS, /* or what the main window has room for: df_tag_window_invoke */
     .grow = 1,
     .style = UI_SCROLL_VERTICAL,
     .state = offsetof(tw_block, scroll)},
	{.kind = UI_COLUMN, .children = 10, .gap = 6},
	{.kind = UI_REPEAT,
     .children = 1,
     .id = TW_ID_MATCHES,
     .state = offsetof(tw_block, matches),
     .extra = offsetof(tw_block, match_chips),
     .extra_capacity = sizeof(((tw_block*)0)->match_chips),
     .stride = sizeof(df_tag_word_chip),
     .style = UI_REPEAT_ROW,
     .flags = UI_WRAP | UI_HIDDEN,
     .gap = 4},
	{.kind = UI_BUTTON,
     .id = TW_ID_MATCH_BTN,
     .icon = DF_ICON_ADD,
     .style = UI_BUTTON_TOGGLE, /* down: the one Enter takes */
     .flags = UI_FOCUSABLE,
     .state = offsetof(tw_block, match_chips) + offsetof(df_tag_word_chip, btn),
     .buffer = offsetof(tw_block, match_chips) + offsetof(df_tag_word_chip, label),
     .capacity = sizeof(((df_tag_word_chip*)0)->label)},
	{.kind = UI_LABEL,
     .id = TW_ID_MATCH_HINT,
     .label = DF_T_TAGS_SUGGESTED_HINT,
     .style = UI_TEXT_SMALL,
     .flags = UI_WRAP | UI_HIDDEN,
     .state = offsetof(tw_block, match_hint)},
	{.kind = UI_LABEL,
     .id = TW_ID_HELP,
     .label = DF_T_HELP_TAG_ADD_REMOVE,
     .flags = UI_WRAP,
     .state = offsetof(tw_block, help)},
	TW_CHIPS(TW_ID_EXISTING_TITLE, TW_ID_EXISTING_REPEAT, TW_ID_EXISTING_BTN, DF_T_TAGS_REMOVE_LABEL, existing_title,
             existing_repeat, existing_chips),
	TW_CHIPS(TW_ID_COMMON_TITLE, TW_ID_COMMON_REPEAT, TW_ID_COMMON_BTN, DF_T_TAGS_COMMON_LABEL, common_title,
             common_repeat, common_chips),
	TW_CHIPS(TW_ID_FAV_TITLE, TW_ID_FAV_REPEAT, TW_ID_FAV_BTN, DF_T_TAGS_FAVORITE_LABEL, fav_title, fav_repeat,
             fav_chips),
	{.kind = UI_SPACER, .id = TW_ID_ROOM, .height = TW_OFFERS_HEIGHT - TW_HELP_HEIGHT, .state = offsetof(tw_block, room)},
	{.kind = UI_ROW, .children = 3, .gap = 8, .align = UI_JUSTIFY_END},
	{.kind = UI_SPACER, .grow = 1},
	{.kind = UI_BUTTON,
     .id = TW_ID_ACCEPT,
     .label = DF_T_BUTTON_TAG,
     .flags = UI_FOCUSABLE | UI_PRIMARY,
     .state = offsetof(tw_block, accept_btn)},
	{.kind = UI_BUTTON,
     .id = TW_ID_CANCEL,
     .label = DF_T_BUTTON_CANCEL,
     .flags = UI_FOCUSABLE | UI_CANCEL,
     .state = offsetof(tw_block, cancel_btn)},
	/* The title and the labelled Close share a line, which the dock places above the content: after it in the keyboard's
       order, as Close is in every dialog. */
	{.kind = UI_ROW, .children = 3, .dock = UI_TOP, .gap = 10, .align = UI_ALIGN_CENTRE},
	{.kind = UI_ICON,
     .id = TW_ID_ICON,
     .icon = DF_ICON_TAG,
     .width = 24,
     .height = 24,
     .state = offsetof(tw_block, icon)},
	{.kind = UI_LABEL,
     .id = TW_ID_TITLE,
     .label = DF_T_TAG_ADD_REMOVE,
     .grow = 1,
     .style = UI_TEXT_HEADING,
     .state = offsetof(tw_block, title)},
	{.kind = UI_BUTTON,
     .id = TW_ID_CLOSE,
     .icon = DF_ICON_CLOSE,
     .label = DF_T_BUTTON_CLOSE,
     .min_width = 88,
     .state = offsetof(tw_block, close_btn)},
};

/* UI thread. items is what was selected as the window opened: what plays next may select something else before the
   tags are accepted, and they are meant for what was on screen when they were asked for. */
static struct
{
	bool open;
	df_view_state* s;
	df_item_set items;
	df_array vocab;                   /* df_tag_vocab_entry */
	char last_tags[DF_TAGS_TEXT_CAP]; /* as last accepted, offered again the next time */
	char before[DF_TAGS_TEXT_CAP];    /* the box's text before the change being heard: Enter in it adds nothing */
	char typed[DF_TAGS_TEXT_CAP];     /* the box's text as typed, while an offered tag stands in it */
	size_t typed_caret;
	size_t typed_finished;
	size_t finished; /* what the box holds before this is whole tags: no more words of the next one */
	size_t match_start[TW_MATCHES_MAX]; /* where in the typed text each offered tag goes */
	int32_t match_at;                   /* the offered tag that stands in the box, or -1 */
	bool typing;                        /* a tag is being typed: only those offered show under the box */
	bool tabbed;                        /* Tab put it there: Enter then accepts, and after an arrow only keeps it */
	bool offered_last;                  /* the box holds the last tags, all selected and untouched */
	uint32_t keyboard;                /* the control that has the keyboard */
	bool tall;                        /* the text is too long for one line: the box is the text area */
	float width;                      /* the dialog's, in dips */
	ui_def def[sizeof tw_def / sizeof tw_def[0]];
	tw_block block;
} tw;

/* Whether the text adds the tag (positive) or takes it off. */
static bool tw_says(const df_array* actions, dd_string tag, bool positive)
{
	for (size_t i = 0; i < actions->count; ++i)
	{
		const df_tag_action* a = (const df_tag_action*)df_array_at(actions, i);
		if (a->positive == positive && txt_icmp(a->tag, tag) == 0)
		{
			return true;
		}
	}
	return false;
}

/* Presses in the chips whose tags the text holds. */
static void tw_sync_chips(void)
{
	df_array actions;
	df_array_init(&actions, sizeof(df_tag_action));
	(void)df_parse_tag_actions(df_cs(tw.block.edit_buf), &actions);
	for (uint32_t i = 0; i < tw.block.fav_repeat.count; ++i)
	{
		df_tag_word_chip* chip = &tw.block.fav_chips[i];
		chip->btn.checked = tw_says(&actions, df_cs(chip->label), true) ? 1 : 0;
	}
	for (uint32_t i = 0; i < tw.block.common_repeat.count; ++i)
	{
		df_tag_word_chip* chip = &tw.block.common_chips[i];
		chip->btn.checked = tw_says(&actions, df_cs(chip->label), true) ? 1 : 0;
	}
	for (uint32_t i = 0; i < tw.block.existing_repeat.count; ++i)
	{
		df_tag_word_chip* chip = &tw.block.existing_chips[i];
		chip->btn.checked = tw_says(&actions, df_cs(chip->label), false) ? 1 : 0;
	}
	df_array_free(&actions);
	ui_update_view(&tw.block.view);
}

static uint32_t tw_box(void)
{
	return tw.tall ? TW_ID_AREA : TW_ID_EDIT;
}

static ui_line* tw_line(void)
{
	return tw.tall ? &tw.block.area.line : &tw.block.edit.line;
}

/* The text's width on one line, in dips. */
static float tw_text_width(dd_string text)
{
	draw_text_cache* cache = pf_text_cache();
	const draw_font_desc desc = {.family = DD_STR("sans-serif"), .size = (float)TW_FONT, .weight = 400};
	draw_font font = 0;
	ld_size size = {0, 0};
	if (cache == NULL || draw_font_make(cache, &desc, &font) != DD_OK ||
	    draw_text_measure(cache, font, DRAW_TEXT_SINGLE_LINE, text, INT32_MAX, 0, &size) != DD_OK)
	{
		return (float)text.len * (float)TW_FONT * 0.55f;
	}
	return (float)size.width;
}

/* Marks the offered tag at `at`, the one Enter takes; -1 marks none. */
static void tw_mark_match(int32_t at)
{
	tw.match_at = at;
	for (uint32_t i = 0; i < tw.block.matches.count; ++i)
	{
		tw.block.match_chips[i].btn.checked = (int32_t)i == at ? 1 : 0;
	}
	ui_update(&tw.block.view, TW_ID_MATCHES);
}

/* Offers the tags the one at the caret may be, under the box. */
static void tw_show_matches(void)
{
	uint32_t count = 0;
	const dd_string text = df_cs(tw.block.edit_buf);
	const size_t caret = tw_line()->caret;
	if (caret <= text.len)
	{
		df_array offers;
		df_array_init(&offers, sizeof(df_typed_tag));
		(void)df_complete_typed_tags(text, caret, tw.finished,
		                             (df_tag_vocab_view){(const df_tag_vocab_entry*)tw.vocab.p, tw.vocab.count},
		                             &offers);
		for (size_t i = 0; i < offers.count && count < TW_MATCHES_MAX; ++i)
		{
			const df_typed_tag* offer = (const df_typed_tag*)df_array_at(&offers, i);
			df_tag_word_chip* chip = &tw.block.match_chips[count];
			tw.match_start[count++] = offer->start;
			(void)df_text_copy(dd_slice_of(chip->label, sizeof chip->label), offer->text);
		}
		df_array_free(&offers);
	}
	tw.block.matches.count = count;
	ui_view* view = &tw.block.view;
	ui_show(view, TW_ID_MATCHES, count > 0);
	ui_show(view, TW_ID_MATCH_HINT, count > 0);
	tw_mark_match(-1);
	/* They take the place of all under the box while a tag is being typed, as the window is no taller for them. */
	const bool typing = count > 0 || (caret > tw.finished && caret <= text.len && !is_tag_sep(text.p[caret - 1]));
	if (typing != tw.typing)
	{
		tw.typing = typing;
		ui_show(view, TW_ID_HELP, !typing);
		ui_show(view, TW_ID_ROOM, !typing && tw.block.existing_repeat.count + tw.block.common_repeat.count +
		                                             tw.block.fav_repeat.count == 0);
		const struct
		{
			uint32_t title;
			uint32_t repeat;
			uint32_t count;
		} lists[] = {
			{TW_ID_EXISTING_TITLE, TW_ID_EXISTING_REPEAT, tw.block.existing_repeat.count},
			{TW_ID_COMMON_TITLE, TW_ID_COMMON_REPEAT, tw.block.common_repeat.count},
			{TW_ID_FAV_TITLE, TW_ID_FAV_REPEAT, tw.block.fav_repeat.count},
		};
		for (size_t i = 0; i < sizeof lists / sizeof lists[0]; ++i)
		{
			ui_show(view, lists[i].title, !typing && lists[i].count > 0);
			ui_show(view, lists[i].repeat, !typing && lists[i].count > 0);
		}
		tw.block.scroll.scroll.offset.y = 0.0f;
		ui_update(view, TW_ID_SCROLL);
	}
}

/* Shows the text in a box of one line, or in one that wraps and grows once it is too long for that, with the caret and
   the selection where they were. A little is kept free, so that a letter more or less does not switch the two. */
static void tw_fit_box(void)
{
	const float room = tw.width - 2.0f * 12.0f - (float)TW_EDIT_PADDING;
	const float width = tw_text_width(df_cs(tw.block.edit_buf));
	const bool tall = width > (tw.tall ? room * 0.85f : room);
	if (tall != tw.tall)
	{
		/* The box grows into what is under it, which scrolls, and leaves a row of it: the buttons stay in sight. */
		const float spare = tw.block.scroll.control.bounds.height - (float)TW_OFFERS_HEIGHT;
		const float most = tw.block.edit.control.bounds.height + (spare > 0.0f ? spare : 0.0f);
		for (size_t row = 0; tall && row < sizeof tw.def / sizeof tw.def[0]; ++row)
		{
			if (tw.def[row].id == TW_ID_AREA)
			{
				tw.def[row].max_height = (int16_t)df_clamp_f32(most, (float)TW_AREA_LEAST_HEIGHT,
				                                               (float)TW_AREA_MAX_HEIGHT);
			}
		}
		const ui_line was = *tw_line();
		char text[DF_TAGS_TEXT_CAP];
		(void)df_text_copy(dd_slice_of(text, sizeof text), df_cs(tw.block.edit_buf));
		ui_view* view = &tw.block.view;
		tw.tall = tall;
		ui_show(view, tw_box(), true);
		(void)ui_set_text(view, tw_box(), df_cs(text));
		(void)ui_focus(view, tw_box());
		ui_show(view, tall ? TW_ID_EDIT : TW_ID_AREA, false);
		ui_line* line = tw_line();
		line->caret = was.caret <= line->len ? was.caret : line->len;
		line->anchor = was.anchor <= line->len ? was.anchor : line->len;
	}
}

/* Puts text in the box with the caret at caret. */
static void tw_put_text(dd_string text, size_t caret)
{
	tw.offered_last = false;
	(void)ui_set_text(&tw.block.view, tw_box(), text);
	ui_line* line = tw_line();
	line->caret = (uint32_t)(caret < text.len ? caret : text.len);
	line->anchor = line->caret;
	(void)df_text_copy(dd_slice_of(tw.before, sizeof tw.before), df_cs(tw.block.edit_buf));
	tw_fit_box();
	tw_sync_chips();
}

/* The same, offering the tags the one at the caret may be. */
static void tw_set_text(dd_string text, size_t caret)
{
	tw_put_text(text, caret);
	tw_show_matches();
}

/* A box of several lines puts Enter in its text. Whether that is what was typed: the tags are then taken as they were
   before it. Lines pasted in become one, as tags are parted by spaces. */
static bool tw_typed_enter(void)
{
	char text[DF_TAGS_TEXT_CAP];
	(void)df_text_copy(dd_slice_of(text, sizeof text), df_cs(tw.block.edit_buf));
	const size_t len = df_cs(text).len;
	const size_t caret = tw_line()->caret;
	size_t breaks = 0;
	for (size_t i = 0; i < len; ++i)
	{
		if (text[i] == '\n' || text[i] == '\r')
		{
			text[i] = ' ';
			++breaks;
		}
	}
	if (breaks == 0)
	{
		return false;
	}
	if (breaks == 1 && caret > 0 && caret <= len && tw.block.edit_buf[caret - 1] == '\n' &&
	    len <= df_cs(tw.before).len + 1)
	{
		(void)df_text_copy(dd_slice_of(tw.block.edit_buf, sizeof tw.block.edit_buf), df_cs(tw.before));
		return true;
	}
	tw_set_text(df_cs(text), caret);
	return false;
}

/* Puts the offered tag at `at` in the box, in place of what was typed for it; -1 gives back what was typed. The offers
   stay, for the next one. */
static void tw_fill_match(int32_t at)
{
	if (tw.match_at < 0)
	{
		(void)df_text_copy(dd_slice_of(tw.typed, sizeof tw.typed), df_cs(tw.block.edit_buf));
		tw.typed_caret = tw_line()->caret;
		tw.typed_finished = tw.finished;
	}
	const dd_string typed = df_cs(tw.typed);
	const size_t caret = tw.typed_caret < typed.len ? tw.typed_caret : typed.len;
	if (at < 0 || (uint32_t)at >= tw.block.matches.count || tw.match_start[at] > caret)
	{
		tw.finished = tw.typed_finished;
		tw_put_text(typed, caret);
		tw_mark_match(-1);
		return;
	}
	char whole[DF_TAGS_TEXT_CAP];
	const dd_slice_u8 out = dd_slice_of(whole, sizeof whole);
	(void)df_text_copy(out, (dd_string){typed.p, tw.match_start[at]});
	(void)df_text_append(out, df_cs(tw.block.match_chips[at].label));
	(void)df_text_append(out, df_cs(" "));
	tw.finished = df_cs(whole).len;
	(void)df_text_append(out, (dd_string){typed.p + caret, typed.len - caret});
	tw_put_text(df_cs(whole), tw.finished);
	tw_mark_match(at);
}

/* The offered tag in the box is the one meant: the next is typed after it. */
static void tw_keep_match(void)
{
	tw_show_matches();
	(void)ui_focus(&tw.block.view, tw_box());
}

/* A tag offered under the box, pressed. */
static void tw_take_match(uint32_t at)
{
	(void)ui_focus(&tw.block.view, tw_box()); /* first, as the box selects all it holds when a key brings it */
	tw_fill_match((int32_t)at);
	tw_keep_match();
}

/* A chip pressed: its tag goes into the edit or out of it, and the keyboard returns there for the next one. The first
   replaces the last tags where they stand untouched, as typing does. */
static void tw_toggle(dd_string tag, bool positive)
{
	char text[DF_TAGS_TEXT_CAP];
	(void)df_text_copy(dd_slice_of(text, sizeof text), tw.offered_last ? df_string_empty() : df_cs(tw.block.edit_buf));
	toggle_action_text(dd_slice_of(text, sizeof text), tag, positive);
	if (text[0] != 0)
	{
		(void)df_text_append(dd_slice_of(text, sizeof text), df_cs(" ")); /* the next tag typed is one of its own */
	}
	tw.finished = df_cs(text).len;
	tw_set_text(df_cs(text), df_cs(text).len);
	(void)ui_focus(&tw.block.view, tw_box());
}

/* Up and Down put the offered tags in the box one after another, and Up from the first gives back what was typed. */
static bool tw_step_match(const ui_event* e)
{
	const ui_input* in = &e->in.input;
	if (e->id != tw_box() || tw.block.matches.count == 0 || in->kind != (uint16_t)UI_IN_KEY_DOWN ||
	    (in->mods & UI_MOD_MASK) != 0 || (in->key != UI_KEY_DOWN && in->key != UI_KEY_UP))
	{
		return false;
	}
	const int32_t last = (int32_t)tw.block.matches.count - 1;
	const int32_t to = tw.match_at + (in->key == UI_KEY_DOWN ? 1 : -1);
	if (to >= -1 && to <= last && to != tw.match_at)
	{
		tw_fill_match(to);
	}
	tw.tabbed = false;
	return true;
}

static void tw_release(void)
{
	if (tw.s != NULL)
	{
		tw.s->stop_at_end = false;
	}
	tw.open = false;
	tw.s = NULL;
	df_item_set_free(&tw.items);
	df_array_free(&tw.vocab);
}

/* Writes the tags to the items the window opened for. A failure is told once the write ends. */
static void tw_apply(df_view_state* s, const df_item_set* items, const df_array* actions)
{
	const dd_allocator* alloc = df_alloc();
	df_metadata_edits* edits = dd_alloc(alloc, sizeof *edits);
	if (edits == NULL)
	{
		df_log(df_cs("Tags"), df_cs("could not allocate metadata edits"));
		return;
	}
	df_metadata_edits_init(edits);
	for (size_t i = 0; i < actions->count; ++i)
	{
		const df_tag_action* a = (const df_tag_action*)df_array_at(actions, i);
		(void)df_tag_set_append(a->positive ? &edits->add_tags : &edits->remove_tags, (dd_view_string){&a->tag, 1});
	}

	const dd_string title = df_tt(DF_T_TAG_ADD_REMOVE);
	df_command_status* status = df_command_status_create(DF_ICON_TAG, title, df_item_set_count(items),
	                                                     df_string_empty(), NULL, NULL);
	const df_results results = df_command_status_results(status);
	df_view_state_modify_items(s, status != NULL ? &results : NULL, DF_ICON_TAG, title, items, edits);
	df_command_status_release(status);
	df_metadata_edits_free(edits);
	dd_free(alloc, edits, sizeof *edits);

	for (size_t i = 0; i < actions->count; ++i)
	{
		const df_tag_action* a = (const df_tag_action*)df_array_at(actions, i);
		if (a->positive)
		{
			df_recent_state_add(&s->recent_tags, a->tag);
		}
	}
}

static void tw_accept(void)
{
	if (!tw.open)
	{
		return;
	}
	df_array actions;
	df_array_init(&actions, sizeof(df_tag_action));
	(void)df_parse_tag_actions(df_cs(tw.block.edit_buf), &actions);
	(void)df_text_copy(dd_slice_of(tw.last_tags, sizeof tw.last_tags), txt_str_trim(df_cs(tw.block.edit_buf)));

	/* The window goes first, as closing it frees what it holds and the write shows a window of its own. */
	df_view_state* s = tw.s;
	df_item_set items = tw.items;
	df_item_set_init(&tw.items);
	ui_view_close(&tw.block.view);
	if (actions.count > 0)
	{
		tw_apply(s, &items, &actions);
	}
	df_item_set_free(&items);
	df_array_free(&actions);
}

/* Tab from the box: the next tag offered, as in a command line. Past the last the keyboard has the box again with none
   offered, and Tab moves on as ever. */
static void tw_take_tabbed(dd_view_u8 payload)
{
	(void)payload;
	if (!tw.open || tw.keyboard != TW_ID_MATCH_BTN)
	{
		return;
	}
	for (uint32_t i = 0; i < tw.block.matches.count; ++i)
	{
		if ((tw.block.match_chips[i].btn.control.live & UI_PRESSED) != 0)
		{
			return; /* the pointer brought the keyboard: the one it presses is taken as it lets go */
		}
	}
	(void)ui_focus(&tw.block.view, tw_box());
	if (tw.match_at + 1 >= (int32_t)tw.block.matches.count)
	{
		tw_line()->anchor = tw_line()->caret = (uint32_t)tw.finished;
		tw_keep_match();
		return;
	}
	tw_fill_match(tw.match_at + 1);
	tw.tabbed = true;
}

static uint32_t tw_fn(void* app, ui_view* view, const ui_event* e, ui_reply* reply)
{
	(void)app;
	(void)reply;
	switch (e->type)
	{
	case UI_EV_CHANGE:
		if (e->id == tw_box())
		{
			if (tw.tall && tw_typed_enter())
			{
				if (tw.match_at >= 0 && !tw.tabbed)
				{
					const size_t at = tw.finished;
					char kept[DF_TAGS_TEXT_CAP];
					(void)df_text_copy(dd_slice_of(kept, sizeof kept), df_cs(tw.block.edit_buf));
					tw_set_text(df_cs(kept), at);
					return UI_DONE;
				}
				tw_accept();
				return UI_DONE;
			}
			/* Whole tags stay so while what is typed comes after them. */
			tw.offered_last = false;
			if (df_cs(tw.block.edit_buf).len < tw.finished || memcmp(tw.block.edit_buf, tw.before, tw.finished) != 0)
			{
				tw.finished = 0;
			}
			(void)df_text_copy(dd_slice_of(tw.before, sizeof tw.before), df_cs(tw.block.edit_buf));
			tw_fit_box();
			tw_show_matches();
			tw_sync_chips();
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_COMMIT:
		/* Not the edit's commit as the keyboard leaves it (via none): only Enter accepts. */
		if (e->id == tw_box() && e->via != UI_VIA_NONE)
		{
			if (tw.match_at >= 0 && !tw.tabbed)
			{
				tw_keep_match();
				return UI_DONE;
			}
			tw_accept();
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_KEY: return tw_step_match(e) ? UI_DONE : UI_DEFAULT;

	case UI_EV_FOCUS:
	{
		/* Tab from the box goes to the first tag offered. */
		const uint32_t from = tw.keyboard;
		tw.keyboard = e->in.value != 0 ? e->id : 0;
		if (tw.keyboard == TW_ID_MATCH_BTN && from == tw_box() && tw.block.matches.count > 0)
		{
			(void)df_ui_post(tw_take_tabbed, df_bytes_empty()); /* the keyboard is still on its way there */
		}
		return UI_DEFAULT;
	}

	case UI_EV_TOGGLE:
		if (e->id == TW_ID_MATCH_BTN && e->item < tw.block.matches.count)
		{
			tw_take_match((uint32_t)e->item);
			return UI_DONE;
		}
		if (e->id == TW_ID_FAV_BTN && e->item < tw.block.fav_repeat.count)
		{
			tw_toggle(df_cs(tw.block.fav_chips[e->item].label), true);
			return UI_DONE;
		}
		if (e->id == TW_ID_COMMON_BTN && e->item < tw.block.common_repeat.count)
		{
			tw_toggle(df_cs(tw.block.common_chips[e->item].label), true);
			return UI_DONE;
		}
		if (e->id == TW_ID_EXISTING_BTN && e->item < tw.block.existing_repeat.count)
		{
			tw_toggle(df_cs(tw.block.existing_chips[e->item].label), false);
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_PRESS:
		if (e->id == TW_ID_ACCEPT)
		{
			tw_accept();
			return UI_DONE;
		}
		if (e->id == TW_ID_CANCEL || e->id == TW_ID_CLOSE)
		{
			ui_view_close(view);
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_CANCEL: ui_view_close(view); return UI_DONE;

	case UI_EV_CLOSED:
		df_dialog_untrack(view);
		tw_release();
		df_frame_invalidate_view(DF_VIEW_INVALID_COMMAND_STATE); /* the commands were off while it showed */
		return UI_DONE;

	default: return UI_DEFAULT;
	}
}

/* The dialog is measured as it is shown and keeps that height, so what it has no tags for is hidden first, and its chips
   may take what the main window has room for. Over a video filling the screen it says nothing twice. */
static void tw_size(bool over_screen)
{
	pf_window_info info;
	float width = (float)TW_WIDTH;
	float chips = (float)TW_LEAST_CHIPS;
	if (pf_window_get(DF_WINDOW_MAIN, &info) == DD_OK && info.scale > 0.0)
	{
		const float room = (float)((double)info.size.width / info.scale) - 2.0f * (float)TW_EDGE;
		width = room < width ? room : width;
		width = width > (float)TW_LEAST_WIDTH ? width : (float)TW_LEAST_WIDTH;
		const float height = (float)((double)info.size.height / info.scale) - (float)(TW_FIXED_HEIGHT + 2 * TW_EDGE);
		chips = height > chips ? height : chips;
	}
	tw.width = width;
	const struct
	{
		uint32_t title;
		uint32_t repeat;
		uint32_t count;
	} sections[] = {
		{TW_ID_EXISTING_TITLE, TW_ID_EXISTING_REPEAT, tw.block.existing_repeat.count},
		{TW_ID_COMMON_TITLE, TW_ID_COMMON_REPEAT, tw.block.common_repeat.count},
		{TW_ID_FAV_TITLE, TW_ID_FAV_REPEAT, tw.block.fav_repeat.count},
	};
	const bool listed = sections[0].count + sections[1].count + sections[2].count > 0;
	for (size_t row = 0; row < sizeof tw_def / sizeof tw_def[0]; ++row)
	{
		ui_def* d = &tw.def[row];
		if (d->id == TW_ID_SCROLL)
		{
			d->max_height = (int16_t)(chips < 2000.0f ? chips : 2000.0f);
		}
		if ((d->id == TW_ID_EDIT_LABEL && over_screen) ||
		    (d->id == TW_ID_INFO && over_screen && df_item_set_count(&tw.items) < 2) ||
		    (d->id == TW_ID_ROOM && listed))
		{
			d->flags |= UI_HIDDEN;
		}
		for (size_t i = 0; i < sizeof sections / sizeof sections[0]; ++i)
		{
			if ((d->id == sections[i].title || d->id == sections[i].repeat) && sections[i].count == 0)
			{
				d->flags |= UI_HIDDEN;
			}
		}
	}
}

void df_tag_window_invoke(df_view_state* s)
{
	if (s == NULL)
	{
		return;
	}
	if (tw.open)
	{
		(void)ui_focus(&tw.block.view, tw_box());
		return;
	}
	const df_item_set* selected = df_view_state_selected_items(s);
	const df_process_result can = df_view_state_can_process_items_and_mark_errors(s, selected,
	                                                                              DF_PROCESS_CAN_SAVE_METADATA);
	const dd_string title = df_tt(DF_T_TAG_ADD_REMOVE);
	if (df_process_result_fail(&can))
	{
		char text[DF_MESSAGE_CAP];
		(void)df_dialog_message(DF_ICON_ERROR, title, df_process_result_to_string(&can, dd_slice_of(text, sizeof text)),
		                        NULL, NULL);
		return;
	}
	ui_window* w = df_dialog_window();
	if (w == NULL)
	{
		return;
	}

	df_item_set_init(&tw.items);
	if (df_item_set_copy(&tw.items, selected) != DD_OK)
	{
		df_item_set_free(&tw.items);
		df_log(df_cs("Tags"), df_cs("could not hold the selection"));
		return;
	}
	df_array_init(&tw.vocab, sizeof(df_tag_vocab_entry));
	(void)df_collection_tag_vocabulary(s, df_string_empty(), &tw.vocab);

	memset(&tw.block, 0, sizeof tw.block);
	memcpy(tw.def, tw_def, sizeof tw.def);
	tw.tall = false;
	tw.before[0] = 0;
	tw.block.view.def = tw.def;
	tw.block.view.count = (uint32_t)(sizeof tw_def / sizeof tw_def[0]);
	tw.block.view.size = (uint32_t)sizeof tw.block;
	tw.block.view.name = df_cs("tag_window");
	tw.s = s;
	tw.open = true;
	tw.match_at = -1;
	tw.tabbed = false;
	tw.typing = false;
	tw.finished = df_cs(tw.last_tags).len;
	tw.offered_last = tw.last_tags[0] != 0;
	tw.keyboard = 0;
	s->stop_at_end = true;
	(void)df_format_plural_named(DF_P_TAG_INFO_FMT, df_item_set_first_name(&tw.items),
	                             (int64_t)df_item_set_count(&tw.items), 0, 0,
	                             dd_slice_of(tw.block.info_buf, sizeof tw.block.info_buf));
	(void)df_text_copy(dd_slice_of(tw.block.edit_buf, sizeof tw.block.edit_buf), df_cs(tw.last_tags));
	tw.block.fav_repeat.count = fill_favorite_chips(tw.block.fav_chips);
	tw.block.common_repeat.count = fill_common_chips(s, tw.block.fav_chips, tw.block.fav_repeat.count,
	                                                 tw.block.common_chips);
	tw.block.existing_repeat.count = fill_existing_chips(s, tw.block.existing_chips);

	tw_size(s->view_mode == DF_VIEW_TYPE_MEDIA || df_frame_is_full_screen());

	const ui_dialog_desc desc = {
		.title = title,
		.size = {tw.width, 0.0f},
		.flags = UI_DIALOG_MODAL | UI_DIALOG_DRAWN_CAPTION,
	};
	if (ui_dialog_show(w, &tw.block.view, tw_fn, NULL, &desc) != DD_OK)
	{
		tw_release();
		return;
	}
	df_dialog_track(&tw.block.view, false);
	/* Over as little of what plays as it can be. */
	pf_window_info info;
	if (pf_window_get(DF_WINDOW_MAIN, &info) == DD_OK)
	{
		df_platform_dialog_to_corner(DF_WINDOW_MAIN, (int32_t)((double)TW_CORNER_MARGIN * info.scale));
	}
	ui_view* view = &tw.block.view;
	tw_sync_chips();
	(void)ui_focus(view, TW_ID_EDIT);
	tw.block.edit.line.anchor = 0; /* the last tags are selected: typing replaces them, Enter uses them again */
	tw.block.edit.line.caret = tw.block.edit.line.len;
	(void)df_text_copy(dd_slice_of(tw.before, sizeof tw.before), df_cs(tw.block.edit_buf));
	tw_fit_box();
}

/* ---- For tests ------------------------------------------------------------------------------------------------ */

void df_tags_reset(void)
{
	df_array_free(&state.adds);
	df_array_init(&state.adds, sizeof(dd_string));
	df_array_free(&state.removes);
	df_array_init(&state.removes, sizeof(dd_string));
	df_array_free(&state.vocab);
	df_array_init(&state.vocab, sizeof(df_tag_vocab_entry));
	df_view_list_free(&state.list);
	state_initialized = false;
	state.block.tags_buf[0] = 0;
	state.block.tags_undo[0] = 0;
	state.title[0] = 0;
	tw.last_tags[0] = 0;
	df_tag_review_reset();
}

bool df_tags_showing_results(void)
{
	return state.list.showing_results;
}
