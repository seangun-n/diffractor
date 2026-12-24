// This file is part of the Diffractor photo and video organizer
// Copyright 2026  Zac Walker
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Purpose: The small pictures of faces, kept on disk once they are cut, so that a face is read from its photo or video
// the first time it shows and never again. They sit in face-pictures-cache.db beside the index, apart from it: the file
// can be deleted at any time, and is made again as faces show. Owned by docs/faces.md#97-kept-face-pictures.

#ifndef DF_MODEL_FACE_PICTURES_H
#define DF_MODEL_FACE_PICTURES_H

#include "df_base.h"
#include "files.h"

/* Where a face lies: its item, its place there, and for a video the time of its frame. */
typedef struct df_face_place
{
	dd_string path;
	df_rectd area;
	bool has_frame_ms;
	uint32_t frame_ms;
} df_face_place;

/* Opens the pictures kept in the app's cache folder, or in path where it is not empty. Until then, and where the file
   cannot be opened, nothing is kept and every load finds nothing. Any thread; the calls below too. */
void df_face_pictures_open(dd_string path);
void df_face_pictures_close(void);

/* Forgets every picture and deletes the file, as when the user deletes what face search found. */
void df_face_pictures_forget(void);

/* The edge a picture asked for at edge is kept at: the least size a face is worth decoding at. */
int32_t df_face_pictures_kept_edge(int32_t edge);

/* The picture kept of a face, square and edge pixels wide, or NULL where none that large is kept. The caller releases
   it. ff decodes it. */
df_image* df_face_pictures_load(df_files* ff, const df_face_place* face, int32_t edge);

/* Whether a picture for edge is kept, without decoding it. */
bool df_face_pictures_has(const df_face_place* face, int32_t edge);

/* Cuts the face from decoded, its photo or frame, keeps it, and answers it edge pixels wide. */
df_image* df_face_pictures_cut(df_files* ff, const df_face_place* face, const df_image* decoded, int32_t edge);

/* Writes what was kept since the last time: once a worker is done with its faces. */
void df_face_pictures_flush(void);

#endif
