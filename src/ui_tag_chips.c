// This file is part of the Diffractor photo and video organizer
// Copyright 2026  Zac Walker
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "ui_tag_chips.h"

#include "app_commands.h"
#include "ui_music.h"
#include "libdesktop/platform/app.h"
#include "libdesktop/platform/clipboard.h"
#include "libdesktop/platform/system.h"
#include "libdesktop/ui/snapshot.h"

#include <math.h>

static const float chip_pad_x = 8.0f;
static const float chip_pad_y = 2.0f;
static const float chip_gap_x = 6.0f;
static const float chip_gap_y = 5.0f;
static const float chip_radius = 6.0f;
static const float drag_least = 4.0f; /* dips a press moves before it is a drag */

typedef struct df_tag_chip
{
	dd_string text;  /* interned */
	ld_rectf bounds; /* dips, in the canvas */
} df_tag_chip;

/* The window's body face, which a label's text is set in: docs of pf_fonts, whose defaults the application keeps. */
draw_font df_window_font(draw_text_cache* cache, float pixels, uint16_t weight)
{
	draw_font_desc desc;
	memset(&desc, 0, sizeof desc);
	uint8_t family[256];
	size_t length = 0;
	desc.family = df_cs("sans-serif");
	if (draw_font_family_resolve(cache, df_cs("Calibri, Carlito, Segoe UI, Sans"), dd_slice_of(family, sizeof family),
	                             &length) == DD_OK &&
	    length != 0)
	{
		desc.family = dd_string_make(family, length);
	}
	desc.size = roundf(pixels);
	desc.weight = weight;
	draw_font font = 0;
	return draw_font_make(cache, &desc, &font) == DD_OK ? font : 0;
}

draw_font df_window_body_font(draw_text_cache* cache, float scale)
{
	return df_window_font(cache, 16.0f * scale, 400);
}

float df_window_text_width(dd_string text, float scale)
{
	draw_text_cache* cache = pf_text_cache();
	const draw_font font = cache != NULL ? df_window_body_font(cache, scale) : 0;
	return font != 0 ? ceilf((float)df_monitor_measure_text(cache, font, DRAW_TEXT_SINGLE_LINE, text, 0).width / scale)
	                 : 8.0f * (float)text.len;
}

void df_window_text_fit(dd_slice_u8 out, dd_string text, float width, float scale)
{
	static const char dots[] = "\xE2\x80\xA6";
	(void)df_text_copy(out, text);
	if (out.len < sizeof dots || df_window_text_width(text, scale) <= width)
	{
		return;
	}
	size_t fits = 0;
	size_t over = df_min_size(text.len, out.len - sizeof dots + 1);
	while (over - fits > 1)
	{
		const size_t middle = fits + (over - fits) / 2;
		memcpy(out.p + middle, dots, sizeof dots - 1);
		const bool fit = df_window_text_width(dd_string_make(out.p, middle + sizeof dots - 1), scale) <= width;
		memcpy(out.p + middle, text.p + middle, df_min_size(sizeof dots - 1, text.len - middle));
		fits = fit ? middle : fits;
		over = fit ? over : middle;
	}
	while (fits > 0 && (text.p[fits] & 0xC0u) == 0x80u)
	{
		--fits; /* not through the middle of a character */
	}
	memcpy(out.p + fits, dots, sizeof dots);
}

ld_rect df_text_on_capitals(draw_text_cache* cache, draw_font font, ld_rect bounds)
{
	draw_font_info info;
	if (font == 0 || draw_font_metrics(cache, font, &info) != DD_OK)
	{
		return bounds;
	}
	/* A capital is about a quarter taller than a "0" is wide in the faces this window uses. */
	const float middle = (float)info.ascent - (float)info.avg_char_width * 0.625f;
	const int32_t down = (int32_t)lroundf((float)info.height * 0.5f - middle);
	return (ld_rect){bounds.left, bounds.top + down, bounds.right, bounds.bottom + down};
}

/* The colors the window is drawn in: the application's where it names them, else the ones that follow the system. */
void df_window_theme(ui_theme* out)
{
	const ui_app_def* app = df_ui_app();
	if (app != NULL && app->theme != NULL)
	{
		ui_theme_resolve(app->theme, out);
	}
	else
	{
		ui_theme_defaults(pf_system_appearance().dark, out);
	}
}

void df_paint_edge(const ui_paint_event* p)
{
	ui_theme theme;
	df_window_theme(&theme);
	draw_list_fill_rect(p->rec, p->pixels, ui_color_draw(theme.ground));
	const int32_t middle = (p->pixels.left + p->pixels.right) / 2;
	const ld_rect line = {middle, p->pixels.top, middle + df_max_i32(1, (int32_t)p->scale), p->pixels.bottom};
	draw_list_fill_rect(p->rec, line, ui_color_draw(theme.divider));
}

static const df_tag_chip* chip_at(const df_tag_chips* self, size_t i)
{
	return (const df_tag_chip*)self->boxes.p + i;
}

static float chip_width(draw_text_cache* cache, draw_font font, dd_string tag, float scale)
{
	const ld_size text = font != 0 ? df_monitor_measure_text(cache, font, DRAW_TEXT_SINGLE_LINE, tag, 0)
	                               : (ld_size){(int32_t)tag.len * 8, 16};
	return ceilf((float)text.width / scale) + chip_pad_x * 2.0f;
}

float df_tag_chips_line_width(dd_view_string tags, float scale)
{
	draw_text_cache* cache = pf_text_cache();
	const draw_font font = cache != NULL ? df_window_body_font(cache, scale) : 0;
	float width = 0.0f;
	for (size_t i = 0; i < tags.len; ++i)
	{
		width += (i != 0 ? chip_gap_x : 0.0f) + chip_width(cache, font, tags.p[i], scale);
	}
	return width;
}

/* Purpose: places the boxes in rows as wide as width, in dips. A tag wider than that is cut at its box. */
static void lay_out(df_tag_chips* self, float width, float scale)
{
	self->width = width;
	self->scale = scale;
	draw_text_cache* cache = pf_text_cache();
	const draw_font font = cache != NULL ? df_window_body_font(cache, scale) : 0;
	const float line = font != 0 ? (float)df_monitor_line_height(cache, font) / scale : 16.0f;
	const float height = line + chip_pad_y * 2.0f;
	float x = 0.0f;
	float y = 0.0f;
	for (size_t i = 0; i < self->boxes.count; ++i)
	{
		df_tag_chip* chip = (df_tag_chip*)df_array_at(&self->boxes, i);
		const float wanted = chip_width(cache, font, chip->text, scale);
		const float wide = fminf(wanted, fmaxf(width, chip_pad_x * 2.0f));
		if (x > 0.0f && x + wide > width)
		{
			x = 0.0f;
			y += height + chip_gap_y;
		}
		chip->bounds = (ld_rectf){x, y, wide, height};
		x += wide + chip_gap_x;
	}
	self->height = self->boxes.count != 0 ? y + height : 0.0f;
}

static void size_canvas(const df_tag_chips* self, ui_canvas_state* canvas)
{
	/* The canvas is as wide as it is given and, by its extra, as tall as the rows. */
	canvas->height_per_width = 0.0001f;
	canvas->height_extra = self->height;
}

void df_tag_chips_free(df_tag_chips* self)
{
	df_array_free(&self->boxes);
	*self = (df_tag_chips){0};
}

dd_status df_tag_chips_set(df_tag_chips* self, ui_canvas_state* canvas, dd_view_string tags, float scale)
{
	const float width = self->width > 0.0f ? self->width : 400.0f;
	df_tag_chips_free(self);
	df_array_init(&self->boxes, sizeof(df_tag_chip));
	for (size_t i = 0; i < tags.len; ++i)
	{
		const df_tag_chip chip = {.text = tags.p[i]};
		const dd_status status = df_array_append(&self->boxes, dd_view_of(&chip, sizeof chip));
		if (status != DD_OK)
		{
			df_tag_chips_free(self);
			return status;
		}
	}
	lay_out(self, width, scale > 0.0f ? scale : 1.0f);
	size_canvas(self, canvas);
	canvas->wants = UI_CANVAS_POINTER | UI_CANVAS_HOVER | UI_CANVAS_KEYS | UI_CANVAS_SNAPSHOT;
	canvas->cursor = UI_CURSOR_LINK;
	self->hot = DF_NO_TAG;
	return DD_OK;
}

void df_tag_chips_settle(df_tag_chips* self, ui_view* view, uint32_t id, ui_canvas_state* canvas)
{
	if (self->stale)
	{
		self->stale = false;
		size_canvas(self, canvas);
		ui_update(view, id);
	}
}

bool df_tag_chips_is_selected(const df_tag_chips* self, size_t i)
{
	return self->selected && i >= df_min_size(self->anchor, self->caret) && i <= df_max_size(self->anchor, self->caret);
}

size_t df_tag_chips_selected(const df_tag_chips* self, size_t* first)
{
	*first = df_min_size(self->anchor, self->caret);
	return self->selected && self->boxes.count != 0 ? df_max_size(self->anchor, self->caret) - *first + 1 : 0;
}

void df_tag_chips_paint(df_tag_chips* self, const ui_paint_event* p)
{
	const float scale = p->scale > 0.0f ? p->scale : 1.0f;
	const float width = (float)(p->pixels.right - p->pixels.left) / scale;
	if (width < 1.0f || self->boxes.count == 0)
	{
		return;
	}
	if (fabsf(width - self->width) >= 0.5f || scale != self->scale)
	{
		const float height = self->height;
		lay_out(self, width, scale);
		self->stale = self->stale || fabsf(height - self->height) >= 0.5f;
	}

	ui_theme theme;
	df_window_theme(&theme);
	const draw_font font = df_window_body_font(p->text, scale);
	const draw_color text = ui_color_draw(theme.text);
	const draw_color fill = ui_color_draw(theme.button);
	const draw_color edge = ui_color_draw(theme.border);
	const draw_color link = ui_color_draw(theme.link);
	const draw_color chosen = ui_color_draw(theme.selection);
	const draw_color chosen_text = ui_color_draw(theme.selection_text);
	const int32_t radius = (int32_t)lroundf(chip_radius * scale);
	const int32_t pad = (int32_t)lroundf(chip_pad_x * scale);
	for (size_t i = 0; i < self->boxes.count; ++i)
	{
		const df_tag_chip* chip = chip_at(self, i);
		const bool on = df_tag_chips_is_selected(self, i);
		const bool hot = i == self->hot && !on;
		ld_rect box;
		box.left = p->pixels.left + (int32_t)lroundf(chip->bounds.x * scale);
		box.top = p->pixels.top + (int32_t)lroundf(chip->bounds.y * scale);
		box.right = box.left + (int32_t)lroundf(chip->bounds.width * scale);
		box.bottom = box.top + (int32_t)lroundf(chip->bounds.height * scale);
		draw_list_fill_rounded_rect(p->rec, box, radius, on ? chosen : fill);
		draw_list_stroke_rounded_rect(p->rec, box, radius, fmaxf(1.0f, scale), on ? chosen : hot ? link : edge);
		const ld_rect inner = {box.left + pad, box.top, box.right - pad + 1, box.bottom};
		draw_list_clip_push(p->rec, inner);
		df_monitor_draw_text(p, font, DRAW_TEXT_SINGLE_LINE, chip->text, df_text_on_capitals(p->text, font, inner),
		                     on    ? chosen_text
		                     : hot ? link
		                           : text,
		                     (draw_highlight_view){NULL, 0});
		draw_list_clip_pop(p->rec);
	}
}

/* Purpose: the tag nearest at, by row and then along it, and whether at is on it. There is one at least. */
static size_t hit(const df_tag_chips* self, ld_pointf at, bool* on)
{
	size_t best = 0;
	float best_row = INFINITY;
	float best_along = INFINITY;
	for (size_t i = 0; i < self->boxes.count; ++i)
	{
		const ld_rectf b = chip_at(self, i)->bounds;
		const float row = fmaxf(0.0f, fmaxf(b.y - at.y, at.y - (b.y + b.height)));
		const float along = fmaxf(0.0f, fmaxf(b.x - at.x, at.x - (b.x + b.width)));
		if (row < best_row || (row == best_row && along < best_along))
		{
			best = i;
			best_row = row;
			best_along = along;
		}
	}
	*on = best_row == 0.0f && best_along == 0.0f;
	return best;
}

size_t df_tag_chips_at(const df_tag_chips* self, ld_pointf at)
{
	bool on = false;
	const size_t tag = self->boxes.count != 0 ? hit(self, at, &on) : 0;
	return on ? tag : DF_NO_TAG;
}

size_t df_tag_chips_pointer(df_tag_chips* self, ui_view* view, uint32_t id, const ui_input* in)
{
	if (self->boxes.count == 0)
	{
		return DF_NO_TAG;
	}
	bool on = false;
	const size_t at = hit(self, in->at, &on);
	switch (in->kind)
	{
	case UI_IN_POINTER_DOWN:
	{
		if (in->button != UI_POINTER_LEFT)
		{
			if (in->button != UI_POINTER_RIGHT || !on || df_tag_chips_is_selected(self, at))
			{
				return DF_NO_TAG;
			}
			/* Its menu is for the tag it was opened on, so that one shows as chosen. */
			self->anchor = at;
			self->caret = at;
			self->selected = true;
			break;
		}
		const bool extends = (in->mods & UI_MOD_SHIFT) != 0 && self->selected;
		self->anchor = extends ? self->anchor : at;
		self->caret = at;
		self->selected = extends;
		self->from = in->at;
		self->pressed = true;
		self->click = on && !extends && in->clicks < 2; /* the first click of two has already acted */
		break;
	}
	case UI_IN_POINTER_MOVE:
	{
		if (!self->pressed)
		{
			const size_t hot = on ? at : DF_NO_TAG;
			if (hot == self->hot)
			{
				return DF_NO_TAG;
			}
			self->hot = hot;
			break;
		}
		const bool moved = !self->click || at != self->anchor || !on ||
		                   hypotf(in->at.x - self->from.x, in->at.y - self->from.y) >= drag_least;
		if (!moved || (self->selected && self->caret == at) || (!self->selected && !on))
		{
			return DF_NO_TAG;
		}
		self->click = false;
		self->hot = DF_NO_TAG;
		self->caret = at;
		self->selected = true;
		break;
	}
	case UI_IN_POINTER_LEAVE:
		if (self->hot == DF_NO_TAG)
		{
			return DF_NO_TAG;
		}
		self->hot = DF_NO_TAG;
		break;
	case UI_IN_POINTER_UP:
	{
		const bool clicked = self->pressed && self->click && on && at == self->anchor && in->button == UI_POINTER_LEFT;
		self->pressed = false;
		self->click = false;
		return clicked ? at : DF_NO_TAG;
	}
	case UI_IN_CAPTURE_LOST:
		self->pressed = false;
		self->click = false;
		return DF_NO_TAG;
	default: return DF_NO_TAG;
	}
	ui_update(view, id);
	return DF_NO_TAG;
}

void df_tag_chips_focus(df_tag_chips* self, ui_view* view, uint32_t id, bool has)
{
	if (has && !self->selected && !self->pressed && self->boxes.count != 0)
	{
		self->anchor = 0;
		self->caret = 0;
		self->selected = true;
		ui_update(view, id);
	}
	else if (!has && self->selected)
	{
		self->selected = false;
		ui_update(view, id);
	}
}

static dd_status text_of(dd_view_string tags, df_array* out)
{
	size_t length = 0;
	if (tags.len == 0)
	{
		return DD_OK;
	}
	(void)txt_str_combine(tags, df_cs(" "), true, (dd_slice_u8){NULL, 0}, &length);
	dd_status status = df_array_reserve(out, length);
	if (status == DD_OK && length != 0)
	{
		status = txt_str_combine(tags, df_cs(" "), true, (dd_slice_u8){out->p, length}, &length);
		out->count = status == DD_OK ? length : 0;
	}
	return status;
}

dd_status df_tag_chips_text(const df_tag_chips* self, df_array* out)
{
	df_array tags;
	df_array_init(&tags, sizeof(dd_string));
	size_t first = 0;
	const size_t count = df_tag_chips_selected(self, &first);
	dd_status status = DD_OK;
	for (size_t i = 0; status == DD_OK && i < count; ++i)
	{
		status = df_array_append(&tags, dd_view_of(&chip_at(self, first + i)->text, sizeof(dd_string)));
	}
	if (status == DD_OK)
	{
		status = text_of((dd_view_string){(const dd_string*)tags.p, tags.count}, out);
	}
	df_array_free(&tags);
	return status;
}

static df_array* copy_sink;

void df_tag_chips_copy_to_for_test(df_array* sink)
{
	copy_sink = sink;
}

static void copy_text(const df_array* text, dd_status status)
{
	if (status == DD_OK && text->count != 0)
	{
		const pf_clip_data clip = {.text = dd_string_make((const uint8_t*)text->p, text->count)};
		if (copy_sink != NULL)
		{
			df_array_clear(copy_sink);
			status = df_array_append(copy_sink, df_array_bytes(text));
		}
		else
		{
			status = pf_clipboard_set(&clip);
		}
	}
	if (status != DD_OK)
	{
		df_log(df_cs("copy tags"), dd_status_name(status));
	}
}

void df_tags_copy(dd_view_string tags)
{
	df_array text;
	df_array_init(&text, 1);
	copy_text(&text, text_of(tags, &text));
	df_array_free(&text);
}

bool df_tag_chips_key(df_tag_chips* self, ui_view* view, uint32_t id, const ui_input* in)
{
	if (in->kind != UI_IN_KEY_DOWN || self->boxes.count == 0)
	{
		return false;
	}
	const uint32_t mods = (uint32_t)in->mods & UI_MOD_MASK;
	const bool command = mods == UI_MOD_CTRL || mods == UI_MOD_META;
	const size_t last = self->boxes.count - 1;
	if (command && in->key == 'C' && self->selected)
	{
		df_array text;
		df_array_init(&text, 1);
		copy_text(&text, df_tag_chips_text(self, &text));
		df_array_free(&text);
		return true;
	}
	if (command && in->key == 'A')
	{
		self->anchor = 0;
		self->caret = last;
	}
	else if (mods == UI_MOD_SHIFT && self->selected && (in->key == UI_KEY_LEFT || in->key == UI_KEY_RIGHT))
	{
		self->caret = in->key == UI_KEY_LEFT ? (self->caret > 0 ? self->caret - 1 : 0)
		                                     : df_min_size(self->caret + 1, last);
	}
	else
	{
		return false;
	}
	self->selected = true;
	ui_update(view, id);
	return true;
}

void df_tag_chips_snapshot(const df_tag_chips* self, ui_reply* reply)
{
	for (size_t i = 0; i < self->boxes.count; ++i)
	{
		const df_tag_chip* chip = chip_at(self, i);
		const ui_access_node node = {.key = (uint64_t)i + 1,
		                             .state = df_tag_chips_is_selected(self, i) ? UI_STATE_SELECTED : 0,
		                             .name = chip->text,
		                             .bounds = chip->bounds,
		                             .role = UI_ROLE_TEXT,
		                             .parent = UINT32_MAX};
		if (ui_reply_node(reply, &node) != DD_OK)
		{
			break;
		}
	}
}
