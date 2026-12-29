// This file is part of the Diffractor photo and video organizer
// Copyright 2026  Zac Walker
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "ui_place_line.h"

#include "app_commands.h"
#include "ui_music.h"
#include "ui_tag_chips.h"
#include "libdesktop/platform/app.h"
#include "libdesktop/ui/snapshot.h"
#include "libdesktop/sys/path.h"

#include <math.h>

static const char line_dots[] = "\xE2\x80\xA6";

static bool is_separator(uint8_t c)
{
	return c == '/' || c == '\\';
}

/* Whether path is a server alone, as in \\server: its shares are folders and it is not. */
static bool is_server(dd_string path)
{
	if (path.len < 2 || !is_separator(path.p[0]) || !is_separator(path.p[1]))
	{
		return false;
	}
	for (size_t i = 2; i < path.len; ++i)
	{
		if (is_separator(path.p[i]))
		{
			return false;
		}
	}
	return true;
}

/* Purpose: the lengths of the paths to folder and to those it is in, the longest first. */
static size_t find_levels(dd_string folder, size_t ends[DF_PLACE_LEVELS])
{
	size_t count = 0;
	dd_string path = folder;
	while (path.len != 0 && count < DF_PLACE_LEVELS && !is_server(path))
	{
		ends[count++] = path.len;
		const dd_string parent = sys_path_folder(path);
		if (parent.len >= path.len)
		{
			break;
		}
		path = parent;
	}
	return count;
}

static float text_width(dd_string text, float scale)
{
	return text.len != 0 ? df_window_text_width(text, scale) : 0.0f;
}

static void add_part(df_place_line* self, dd_string text, size_t folder, bool link, float* x)
{
	if (text.len == 0 || self->count == DF_PLACE_PARTS)
	{
		return;
	}
	const float width = text_width(text, self->scale);
	self->parts[self->count++] = (df_place_part){.text = text, .folder = folder, .link = link, .x = *x, .width = width};
	*x += width;
}

/* What a level of the path is called, and the separator before it, which a root has none of nor needs after it. */
static dd_string level_name(dd_string folder, const size_t* ends, size_t count, size_t level, dd_string* before)
{
	size_t first = 0;
	*before = (dd_string){0};
	if (level + 1 < count)
	{
		first = ends[level + 1];
		if (!is_separator(folder.p[first - 1]))
		{
			*before = dd_string_make(folder.p + first, 1);
			++first;
		}
	}
	return dd_string_make(folder.p + first, ends[level] - first);
}

/* Purpose: places the parts in width, in dips. What follows the path keeps two fifths of the line at the most where both
   want more than there is. The path then keeps its first folder and as many of its last as there is room for. */
static void lay_out(df_place_line* self, float width, float scale)
{
	self->width = width;
	self->scale = scale;
	self->count = 0;
	self->cut = false;
	size_t ends[DF_PLACE_LEVELS];
	const size_t levels = find_levels(self->folder, ends);
	const float dots = text_width(df_cs(line_dots), scale);
	float widths[DF_PLACE_LEVELS]; /* each with the separator before it */
	float path = 0.0f;
	for (size_t i = 0; i < levels; ++i)
	{
		dd_string before;
		const dd_string name = level_name(self->folder, ends, levels, i, &before);
		widths[i] = text_width(before, scale) + text_width(name, scale);
		path += widths[i];
	}
	const float wanted = text_width(df_cs(self->more), scale);
	const float more = fminf(wanted, fmaxf(width - path, levels != 0 ? width * 0.4f : width));
	const float room = width - more;
	self->cut = more < wanted || path > room;

	size_t last = levels; /* how many of the last ones are shown */
	bool first = false;   /* and the first before them */
	if (path > room && levels != 0)
	{
		first = levels > 2 && widths[levels - 1] + dots + widths[0] <= room;
		float taken = dots + (first ? widths[levels - 1] : 0.0f) + widths[0];
		last = 1;
		while (last + 1 < levels && taken + widths[last] <= room)
		{
			taken += widths[last++];
		}
	}
	float x = 0.0f;
	if (first)
	{
		dd_string before;
		add_part(self, level_name(self->folder, ends, levels, levels - 1, &before), ends[levels - 1], true, &x);
	}
	if (last < levels)
	{
		add_part(self, df_cs(line_dots), 0, true, &x);
	}
	for (size_t i = last; i-- > 0;)
	{
		dd_string before;
		dd_string name = level_name(self->folder, ends, levels, i, &before);
		add_part(self, before, 0, true, &x);
		if (i == 0 && x + text_width(name, scale) > room + 1.0f)
		{
			df_window_text_fit(dd_slice_of(self->name_fit, sizeof self->name_fit), name, fmaxf(room - x, 0.0f), scale);
			name = df_cs(self->name_fit);
		}
		add_part(self, name, ends[i], true, &x);
	}
	df_window_text_fit(dd_slice_of(self->more_fit, sizeof self->more_fit), df_cs(self->more), more, scale);
	add_part(self, df_cs(self->more_fit), 0, false, &x);
}

void df_place_line_set(df_place_line* self, ui_canvas_state* canvas, dd_string folder, dd_string more, float scale)
{
	const dd_string kept = df_intern(folder);
	if (!dd_string_eq(kept, self->folder))
	{
		self->hot = 0;
		self->pressed = 0;
	}
	self->folder = kept;
	(void)df_text_copy(dd_slice_of(self->more, sizeof self->more), more);
	lay_out(self, self->width > 0.0f ? self->width : 400.0f, scale > 0.0f ? scale : 1.0f);
	canvas->wants = UI_CANVAS_POINTER | UI_CANVAS_HOVER | UI_CANVAS_SNAPSHOT;
	canvas->cursor = self->hot != 0 ? UI_CURSOR_LINK : UI_CURSOR_ARROW;
}

void df_place_line_paint(df_place_line* self, const ui_paint_event* p)
{
	const float scale = p->scale > 0.0f ? p->scale : 1.0f;
	const float width = (float)(p->pixels.right - p->pixels.left) / scale;
	if (width < 1.0f)
	{
		return;
	}
	if (fabsf(width - self->width) >= 0.5f || scale != self->scale)
	{
		lay_out(self, width, scale);
	}
	ui_theme theme;
	df_window_theme(&theme);
	const draw_font font = df_window_body_font(p->text, scale);
	const draw_color link = ui_color_draw(theme.link);
	const draw_color muted = ui_color_draw(theme.text_muted);
	const int32_t line = font != 0 ? df_monitor_line_height(p->text, font) : (int32_t)lroundf(16.0f * scale);
	const int32_t top = p->pixels.top + (p->pixels.bottom - p->pixels.top - line) / 2;
	for (size_t i = 0; i < self->count; ++i)
	{
		const df_place_part* part = &self->parts[i];
		const int32_t left = p->pixels.left + (int32_t)lroundf(part->x * scale);
		const int32_t right = p->pixels.left + (int32_t)lroundf((part->x + part->width) * scale);
		df_monitor_draw_text(p, font, DRAW_TEXT_SINGLE_LINE, part->text, (ld_rect){left, top, right + 1, top + line},
		                     part->link ? link : muted, (draw_highlight_view){NULL, 0});
		if (part->folder != 0 && part->folder == self->hot)
		{
			const int32_t thick = df_max_i32(1, (int32_t)scale);
			draw_list_fill_rect(p->rec, (ld_rect){left, top + line - thick, right, top + line}, link);
		}
	}
}

/* The length of the path to the folder at a point, or 0. */
static size_t folder_at(const df_place_line* self, ld_pointf at)
{
	for (size_t i = 0; i < self->count; ++i)
	{
		const df_place_part* part = &self->parts[i];
		if (part->folder != 0 && at.x >= part->x && at.x < part->x + part->width)
		{
			return part->folder;
		}
	}
	return 0;
}

dd_string df_place_line_pointer(df_place_line* self, ui_canvas_state* canvas, ui_view* view, uint32_t id,
                                const ui_input* in)
{
	const size_t was = self->hot;
	const size_t at = canvas->inside != 0 ? folder_at(self, in->at) : 0;
	size_t clicked = 0;
	switch (in->kind)
	{
	case UI_IN_POINTER_DOWN:
		self->pressed = in->button == UI_POINTER_LEFT ? at : 0;
		self->hot = at;
		break;
	case UI_IN_POINTER_MOVE: self->hot = at; break;
	case UI_IN_POINTER_UP:
		clicked = in->button == UI_POINTER_LEFT && at == self->pressed ? at : 0;
		self->pressed = 0;
		break;
	case UI_IN_CAPTURE_LOST: self->pressed = 0; break;
	case UI_IN_POINTER_LEAVE: self->hot = 0; break;
	default: break;
	}
	if (self->hot != was)
	{
		canvas->cursor = self->hot != 0 ? UI_CURSOR_LINK : UI_CURSOR_ARROW;
		ui_update(view, id);
	}
	return clicked != 0 ? df_intern(dd_string_make(self->folder.p, clicked)) : (dd_string){0};
}

void df_place_line_snapshot(const df_place_line* self, ui_reply* reply)
{
	for (size_t i = 0; i < self->count; ++i)
	{
		const df_place_part* part = &self->parts[i];
		const ui_access_node node = {.key = (uint64_t)i + 1,
		                             .name = part->text,
		                             .value = dd_string_make(self->folder.p, part->folder),
		                             .bounds = {part->x, 0.0f, part->width, 20.0f},
		                             .role = part->folder != 0 ? UI_ROLE_LINK : UI_ROLE_TEXT,
		                             .parent = UINT32_MAX};
		if ((part->folder != 0 || !part->link) && ui_reply_node(reply, &node) != DD_OK)
		{
			break;
		}
	}
}

dd_string df_place_line_tip(df_place_line* self)
{
	const dd_slice_u8 out = dd_slice_of(self->tip, sizeof self->tip);
	if (self->hot != 0)
	{
		return dd_string_make(self->folder.p, self->hot);
	}
	if (!self->cut)
	{
		return (dd_string){0};
	}
	(void)df_text_copy(out, self->folder);
	(void)df_text_append(out, df_cs(self->more));
	return df_cs(self->tip);
}
