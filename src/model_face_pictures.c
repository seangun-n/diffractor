// This file is part of the Diffractor photo and video organizer
// Copyright 2026  Zac Walker
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Purpose: The pictures of faces kept on disk (model_face_pictures.h).

#include "model_face_pictures.h"

#include "libdesktop/sys/path.h"
#include "libdesktop/sys/thread.h"
#include "model_faces.h"
#include "model_items.h"
#include "model_tile_cache.h"

#include <inttypes.h>
#include <stdio.h>

enum
{
	KEPT_EDGE = 256,       /* what the lists and the panels show, at any scale a screen has */
	KEPT_LARGE_EDGE = 512, /* the largest tiles on a dense screen */
	UNUSED_DAYS = 365
};

static const int64_t MAX_BYTES = (int64_t)512 * 1024 * 1024;

static struct
{
	sys_mutex lock;
	df_tile_cache_db db;
	df_hash kept; /* the keys known to have a picture */
	bool open;
} pictures;

/* Purpose: the row a face's picture is under. Its place and time name it as they do in the face store, which finds the
   face elsewhere, or at another time, once its item's pixels change. */
static int64_t picture_key(const df_face_place* face, int32_t kept_edge)
{
	char text[192];
	const int n = snprintf(text, sizeof text, "%" PRIx64 "|%.4f,%.4f,%.4f,%.4f@%d:%" PRIu32 "|%d",
	                       df_item_key(face->path), face->area.x, face->area.y, face->area.width, face->area.height,
	                       face->has_frame_ms ? 1 : 0, face->has_frame_ms ? face->frame_ms : 0u, (int)kept_edge);
	const size_t len = n < 0 ? 0 : ((size_t)n < sizeof text ? (size_t)n : sizeof text - 1);
	const uint64_t hash = df_hash_string(dd_string_make((const uint8_t*)text, len));
	return (int64_t)(hash & (uint64_t)INT64_MAX);
}

void df_face_pictures_open(dd_string path)
{
	sys_mutex_lock_exclusive(&pictures.lock);
	if (!pictures.open)
	{
		df_tile_cache_db_init(&pictures.db);
		df_tile_cache_db_set_limits(&pictures.db, UNUSED_DAYS, MAX_BYTES);
		char buf[DF_PATH_CAP];
		dd_string file = path;
		if (file.len == 0)
		{
			file = df_resolve_cache_db_path(df_cs("face-pictures-cache.db"), dd_slice_of(buf, sizeof buf));
		}
		if (file.len > 0)
		{
			df_tile_cache_db_open(&pictures.db, file);
			df_hash_init(&pictures.kept);
			pictures.open = df_tile_cache_db_is_open(&pictures.db);
		}
	}
	sys_mutex_unlock_exclusive(&pictures.lock);
}

static void close_locked(void)
{
	if (pictures.open)
	{
		df_tile_cache_db_adopt(&pictures.db);
		df_tile_cache_db_close(&pictures.db);
		df_hash_free(&pictures.kept);
		pictures.open = false;
	}
}

void df_face_pictures_close(void)
{
	sys_mutex_lock_exclusive(&pictures.lock);
	close_locked();
	sys_mutex_unlock_exclusive(&pictures.lock);
}

void df_face_pictures_forget(void)
{
	char buf[DF_PATH_CAP];
	sys_mutex_lock_exclusive(&pictures.lock);
	const bool was_open = pictures.open;
	const dd_string path = was_open ? df_path_copy(dd_slice_of(buf, sizeof buf), df_tile_cache_db_path(&pictures.db))
	                                : df_string_empty();
	close_locked();
	if (was_open)
	{
		df_tile_cache_delete_files(path);
	}
	sys_mutex_unlock_exclusive(&pictures.lock);
	if (was_open)
	{
		df_face_pictures_open(path);
	}
}

int32_t df_face_pictures_kept_edge(int32_t edge)
{
	return edge <= KEPT_EDGE ? KEPT_EDGE : (edge <= KEPT_LARGE_EDGE ? KEPT_LARGE_EDGE : edge);
}

static const df_bytes* load_bytes(const df_face_place* face, int32_t edge)
{
	const df_bytes* bytes = NULL;
	sys_mutex_lock_exclusive(&pictures.lock);
	if (pictures.open && edge <= KEPT_LARGE_EDGE)
	{
		df_tile_cache_db_adopt(&pictures.db);
		if (edge <= KEPT_EDGE)
		{
			bytes = df_tile_cache_db_load(&pictures.db, picture_key(face, KEPT_EDGE));
		}
		if (bytes == NULL)
		{
			bytes = df_tile_cache_db_load(&pictures.db, picture_key(face, KEPT_LARGE_EDGE));
			if (bytes != NULL)
			{
				(void)df_hash_put(&pictures.kept, (uint64_t)picture_key(face, KEPT_LARGE_EDGE), 1);
			}
		}
		else
		{
			(void)df_hash_put(&pictures.kept, (uint64_t)picture_key(face, KEPT_EDGE), 1);
		}
	}
	sys_mutex_unlock_exclusive(&pictures.lock);
	return bytes;
}

bool df_face_pictures_has(const df_face_place* face, int32_t edge)
{
	bool found = false;
	uint64_t at = 0;
	sys_mutex_lock_exclusive(&pictures.lock);
	if (pictures.open)
	{
		found = (edge <= KEPT_EDGE && df_hash_get(&pictures.kept, (uint64_t)picture_key(face, KEPT_EDGE), &at)) ||
		        df_hash_get(&pictures.kept, (uint64_t)picture_key(face, KEPT_LARGE_EDGE), &at);
	}
	sys_mutex_unlock_exclusive(&pictures.lock);
	if (!found)
	{
		const df_bytes* bytes = load_bytes(face, edge);
		found = bytes != NULL;
		df_bytes_release(bytes);
	}
	return found;
}

df_image* df_face_pictures_load(df_files* ff, const df_face_place* face, int32_t edge)
{
	const df_bytes* bytes = load_bytes(face, edge);
	if (bytes == NULL)
	{
		return NULL;
	}
	df_image* kept = df_files_bytes_to_surface(ff, df_bytes_view(bytes), (ld_size){0, 0}, false,
	                                           DF_DECODE_INTENT_THUMBNAIL);
	df_bytes_release(bytes);
	df_image* tile = df_faces_cut_tile(kept, (df_rectd){0}, edge);
	df_image_release(kept);
	return tile;
}

df_image* df_face_pictures_cut(df_files* ff, const df_face_place* face, const df_image* decoded, int32_t edge)
{
	const int32_t kept_edge = df_face_pictures_kept_edge(edge);
	sys_mutex_lock_exclusive(&pictures.lock);
	const bool keeps = pictures.open && kept_edge <= KEPT_LARGE_EDGE && decoded != NULL;
	sys_mutex_unlock_exclusive(&pictures.lock);
	if (!keeps)
	{
		return df_faces_cut_tile(decoded, face->area, edge);
	}
	df_image* kept = df_faces_cut_tile(decoded, face->area, kept_edge);
	const df_encoded_image* encoded = kept != NULL
	                                      ? df_files_surface_to_image(ff, kept, NULL, NULL, DF_IMAGE_FORMAT_JPEG, NULL)
	                                      : NULL;
	if (df_encoded_image_is_valid(encoded))
	{
		sys_mutex_lock_exclusive(&pictures.lock);
		if (pictures.open)
		{
			df_tile_cache_db_adopt(&pictures.db);
			df_tile_cache_db_store(&pictures.db, picture_key(face, kept_edge), df_encoded_image_data(encoded));
			(void)df_hash_put(&pictures.kept, (uint64_t)picture_key(face, kept_edge), 1);
		}
		sys_mutex_unlock_exclusive(&pictures.lock);
	}
	df_encoded_image_release(encoded);
	if (kept == NULL || kept_edge == edge)
	{
		return kept;
	}
	df_image* tile = df_faces_cut_tile(kept, (df_rectd){0}, edge);
	df_image_release(kept);
	return tile;
}

void df_face_pictures_flush(void)
{
	sys_mutex_lock_exclusive(&pictures.lock);
	if (pictures.open)
	{
		df_tile_cache_db_adopt(&pictures.db);
		df_tile_cache_db_flush(&pictures.db);
	}
	sys_mutex_unlock_exclusive(&pictures.lock);
}
