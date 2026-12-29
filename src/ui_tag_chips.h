// This file is part of the Diffractor photo and video organizer
// Copyright 2026  Zac Walker
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Purpose: an item's tags beneath it, each in a rounded box of its own, painted on a canvas. A click is for the view to
// act on. A tag is what is selected: a drag takes the one it began on and those it passes, Shift the ones between,
// Ctrl+A all, and Ctrl+C copies them as text the Tags editor reads back, a tag that holds a space in quotes. UI thread.

#ifndef DF_UI_TAG_CHIPS_H
#define DF_UI_TAG_CHIPS_H

#include "df_base.h"
#include "libdesktop/ui/controls.h"
#include "libdesktop/ui/event.h"
#include "libdesktop/ui/window.h"

/* The window's body font and colors, for what is painted into a canvas in it. */
draw_font df_window_body_font(draw_text_cache* cache, float scale);
draw_font df_window_font(draw_text_cache* cache, float pixels, uint16_t weight);
/* The box a single line is drawn in for its capitals to be in the middle of bounds: a line's own middle is above that,
   for the room it keeps below for a "g". */
ld_rect df_text_on_capitals(draw_text_cache* cache, draw_font font, ld_rect bounds);
/* How wide a line of the window's own text is, in dips, rounded up. */
float df_window_text_width(dd_string text, float scale);
/* Puts as much of text as fits in width, in dips, into out, ended with an ellipsis where it is cut. */
void df_window_text_fit(dd_slice_u8 out, dd_string text, float width, float scale);
void df_window_theme(ui_theme* out);
/* The edge between two panes, dragged anywhere along it: a line, with no grip to be taken for a scroll bar. */
void df_paint_edge(const ui_paint_event* p);

/* No tag of those shown. */
#define DF_NO_TAG SIZE_MAX

typedef struct df_tag_chips
{
	df_array boxes; /* df_tag_chip */
	float width;    /* dips it was laid out in */
	float height;   /* dips it takes */
	float scale;
	size_t anchor; /* where a selection began, and where it is now */
	size_t caret;
	size_t hot;     /* the tag under the pointer, or DF_NO_TAG */
	ld_pointf from; /* where the press was */
	bool selected;
	bool pressed;
	bool click; /* the press has not become a drag, and was on a tag */
	bool stale; /* the canvas's height is to follow: df_tag_chips_settle */
} df_tag_chips;

/* How wide the tags are in one line, in dips. */
float df_tag_chips_line_width(dd_view_string tags, float scale);
void df_tag_chips_free(df_tag_chips* self);
/* The tags shown; the strings are interned. Nothing is selected after. */
dd_status df_tag_chips_set(df_tag_chips* self, ui_canvas_state* canvas, dd_view_string tags, float scale);
/* Gives the canvas the height the last paint found it takes. Called from the view's tick, as a paint lays nothing out. */
void df_tag_chips_settle(df_tag_chips* self, ui_view* view, uint32_t id, ui_canvas_state* canvas);
void df_tag_chips_paint(df_tag_chips* self, const ui_paint_event* p);
/* Returns the tag that was clicked, which a press that moved or came with Shift is not, or DF_NO_TAG. */
size_t df_tag_chips_pointer(df_tag_chips* self, ui_view* view, uint32_t id, const ui_input* in);
/* The tag at a point of the canvas, or DF_NO_TAG. */
size_t df_tag_chips_at(const df_tag_chips* self, ld_pointf at);
/* How many are selected, with the first of them, and whether one is. */
size_t df_tag_chips_selected(const df_tag_chips* self, size_t* first);
bool df_tag_chips_is_selected(const df_tag_chips* self, size_t tag);
/* The keyboard came to the canvas or left it: with nothing selected the first tag is, so that it can be seen. */
void df_tag_chips_focus(df_tag_chips* self, ui_view* view, uint32_t id, bool has);
/* Whether the key was the tags'. A plain arrow is not: it goes on to the next item. */
bool df_tag_chips_key(df_tag_chips* self, ui_view* view, uint32_t id, const ui_input* in);
void df_tag_chips_snapshot(const df_tag_chips* self, ui_reply* reply);
/* Appends the selected tags as text to out, an array of uint8_t. */
dd_status df_tag_chips_text(const df_tag_chips* self, df_array* out);
/* Puts tags on the clipboard as such text. */
void df_tags_copy(dd_view_string tags);
/* While sink, an array of uint8_t, is not NULL what is copied goes there and the clipboard is left alone. */
void df_tag_chips_copy_to_for_test(df_array* sink);

#endif
