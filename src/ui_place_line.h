// This file is part of the Diffractor photo and video organizer
// Copyright 2026  Zac Walker
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Purpose: where a listing is, on one line painted on a canvas: its folder, each part of the path a link to that folder,
// and after it what else describes the listing, muted. A path too long for the line loses its middle. UI thread.

#ifndef DF_UI_PLACE_LINE_H
#define DF_UI_PLACE_LINE_H

#include "df_base.h"
#include "libdesktop/ui/controls.h"
#include "libdesktop/ui/event.h"

enum
{
	DF_PLACE_LEVELS = 32, /* folders of a path that are links: of a deeper one, those nearest its end */
	DF_PLACE_PARTS = DF_PLACE_LEVELS * 2 + 3
};

typedef struct df_place_part
{
	dd_string text;
	size_t folder; /* the length of the path to the folder it is, or 0 for what is no folder */
	bool link;     /* drawn as part of the path */
	float x;       /* dips along the canvas */
	float width;
} df_place_part;

typedef struct df_place_line
{
	dd_string folder; /* interned */
	char more[DF_PATH_CAP];
	char more_fit[DF_PATH_CAP];
	char name_fit[DF_PATH_CAP]; /* the last folder, where even that is too long */
	char tip[DF_PATH_CAP];
	df_place_part parts[DF_PLACE_PARTS];
	size_t count;
	float width; /* dips it was laid out in */
	float scale;
	size_t hot; /* the length of the path under the pointer, or 0 */
	size_t pressed;
	bool cut;
} df_place_line;

/* What the line says: a folder, or none, and what follows it. */
void df_place_line_set(df_place_line* self, ui_canvas_state* canvas, dd_string folder, dd_string more, float scale);
void df_place_line_paint(df_place_line* self, const ui_paint_event* p);
/* Returns the folder that was clicked, interned, or empty. */
dd_string df_place_line_pointer(df_place_line* self, ui_canvas_state* canvas, ui_view* view, uint32_t id,
                                const ui_input* in);
void df_place_line_snapshot(const df_place_line* self, ui_reply* reply);
/* The folder under the pointer, else all the line says where it is cut, else empty. */
dd_string df_place_line_tip(df_place_line* self);

#endif
