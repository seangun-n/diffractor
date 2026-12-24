// This file is part of the Diffractor photo and video organizer
// Copyright 2026  Zac Walker
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Purpose: People review commands, the popup that names faces, undoable face placements, deleting the pictures
// faces are in, saving names to files, CSV, scan controls, and opening Faces on a folder's faces with the folder's
// name it can offer. Owned by docs/faces.md#9-the-faces-view.

#ifndef DF_VIEW_FACES_ACTIONS_H
#define DF_VIEW_FACES_ACTIONS_H

#include "view_faces.h"

#ifdef __cplusplus
extern "C"
{
#endif

/* ---- Pictures of faces ----------------------------------------------------------------------------------------- */

enum
{
	DF_FACE_TILES_MAX = 9 /* the faces one call cuts */
};

/* Where a face is: in a photo, or in the frame of a video at frame_ms. */
typedef struct df_face_spot
{
	dd_string path; /* interned */
	df_rectd area;
	bool has_frame_ms;
	uint32_t frame_ms;
} df_face_spot;

/* Where the store found face. Any thread. */
df_face_spot df_face_spot_of(const df_face_store* store, uint32_t face);

/* A tile for each spot in order, NULL where none could be cut: retain one to keep it. UI thread. */
typedef void df_cut_tiles_done_fn(void* ctx, const df_image* const* tiles, size_t count);

/* Cuts a square tile of edge pixels round each of up to DF_FACE_TILES_MAX faces, upright, and answers done - at once
   where all are kept from before, else once a worker has read them. turn may be NULL; where it no longer holds what it
   did, as the faces are no longer shown, the worker stops reading. It must outlive the program's workers. UI thread. */
void df_cut_face_tiles(df_view_state* s, const df_face_spot* spots, size_t count, int32_t edge,
                       df_cut_tiles_done_fn* done, void* ctx, uint32_t* turn);

/* Posted-message tokens for file dialogs opened by export/import face data. */
enum
{
	DF_POST_TOKEN_FACE_EXPORT_DIALOG = 0x44464645,
	DF_POST_TOKEN_FACE_IMPORT_DIALOG = 0x44464649,
	DF_POST_TOKEN_FACE_PLACE_DIALOG = 0x44464650
};

/* Handles UI_EV_POSTED for face action file dialogs on view. Returns true if handled. UI thread. */
bool df_view_faces_actions_handle_post(df_view_state* s, ui_view* view, const ui_posted* posted);

/* Whether cell i can be dropped on row. Reads view_faces state. UI thread. */
bool df_view_faces_can_drop_cell(const df_view_state* s, int32_t cell, int32_t row);

/* Whether items from pane `from` can be dropped on `target`. Reads view_faces state. UI thread. */
bool df_view_faces_can_drop(const df_view_state* s, df_face_pane from, dd_view_i32 items, df_face_drop_target target);

/* Resets module-local action state (session names, tile cache, placement undo state) for tests. UI thread. */
void df_view_faces_actions_reset(void);

/* A view state about to be freed: a Name face dialog open over it is cancelled, and none keeps it. UI thread. */
void df_view_faces_actions_forget_model(const df_view_state* s);

typedef struct df_person_picker_test_result
{
	dd_string names[32];
	size_t count;
	dd_string first_label;
	bool auto_select_first;
} df_person_picker_test_result;

bool df_make_person_picker_for_test(df_view_state* s, const df_person_word* collection, size_t collection_count,
                                    dd_view_string likely, dd_string recent, dd_string folder_name,
                                    df_person_picker_test_result* out);

#ifdef __cplusplus
}
#endif

#endif
