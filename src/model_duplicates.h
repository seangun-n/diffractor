// This file is part of the Diffractor photo and video organizer
// Copyright 2026  Zac Walker
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Purpose: The sets of duplicate clips the Duplicate clips page lists - which videos of the collection are the same
// film, found from the frames Find similar looks has read, whatever their names and tags - and what the user has said
// are not duplicates. Owned by docs/collections.md.

#ifndef DF_MODEL_DUPLICATES_H
#define DF_MODEL_DUPLICATES_H

#include "df_base.h"
#include "model_looks.h"

#ifdef __cplusplus
extern "C"
{
#endif

struct df_index_state;

/* Why two clips are taken for the same, the surest first. */
typedef enum df_clip_likeness
{
	DF_CLIP_SAME_FILM, /* the same video and sound, though the files' names and tags may differ */
	DF_CLIP_VERSION,   /* the same video saved otherwise: another size, another quality */
	DF_CLIP_CUT        /* one is part of the other */
} df_clip_likeness;

enum
{
	DF_CLIP_LIKENESS_COUNT = 3
};

/* A clip that may be one of a set. */
typedef struct df_set_clip
{
	dd_string path;    /* interned */
	int64_t modified;  /* sys time, UTC */
	uint64_t size;     /* bytes */
	uint64_t look_key; /* names what was read of its picture, whatever its file is called; never 0 */
	int32_t seconds;
	int32_t width;
	int32_t height;
} df_set_clip;

/* Two clips that look the same, and the moments of each that do. */
typedef struct df_clip_link
{
	uint32_t a; /* in df_clip_links.clips; a < b */
	uint32_t b;
	bool alike;     /* every frame read is the very same: the same film, once the files' video and sound agree */
	bool version;   /* the same film saved otherwise, whatever the files hold */
	bool cut;       /* the one is part of the other */
	uint32_t count; /* moments, never those of a black or white frame unless there is no other */
	uint32_t a_ms[DF_LOOK_FRAMES];
	uint32_t b_ms[DF_LOOK_FRAMES];
} df_clip_link;

typedef struct df_clip_links
{
	df_array clips; /* df_set_clip: those with a link */
	df_array links; /* df_clip_link */
	uint32_t compared;
	bool has_cuts; /* the shorter cuts were looked for */
} df_clip_links;

void df_clip_links_init(df_clip_links* self);
void df_clip_links_free(df_clip_links* self);

/* One clip and what was read of it, for df_clip_links_find. */
typedef struct df_seen_clip
{
	df_set_clip clip;
	df_look_clip look;
} df_seen_clip;

/* The collection's videos whose looks have been read (df_array of df_seen_clip, by path). Not the UI thread. */
void df_seen_clips_gather(struct df_index_state* index, df_array* out);

uint64_t df_look_key(const df_look_clip* look);

/* Compares every clip with every other: fills out. The shorter cuts take far the longest, so they are looked for only
   where cuts is given. False where it was cancelled. Any thread. */
bool df_clip_links_find(const df_array* seen, bool cuts, const df_cancel* cancel, uint32_t cancel_gen,
                        df_clip_links* out);

/* ---- What is remembered -------------------------------------------------------------------------------------- */

/* What the user has said are not duplicates, which sets' tags they combined, and what the files' video and sound were
   found to be. It is kept beside the
   settings and not in the index, which can be made again. UI thread. */
typedef struct df_duplicate_memory
{
	dd_string path;   /* interned: the file it is kept in; empty: nothing is kept */
	df_array apart;   /* internal */
	df_array content; /* internal */
	df_hash by_file;  /* a file's key -> index in content */
	df_array combined; /* uint64_t */
} df_duplicate_memory;

void df_duplicate_memory_init(df_duplicate_memory* self);
void df_duplicate_memory_free(df_duplicate_memory* self);
/* Reads what is kept at path, which need not be there. */
void df_duplicate_memory_load(df_duplicate_memory* self, dd_string path);
/* Writes it. False where it could not be, with why in the log. */
bool df_duplicate_memory_save(const df_duplicate_memory* self);

/* The file at path, as it was at modified, holds this video and sound; content is never 0. */
void df_duplicate_memory_set_content(df_duplicate_memory* self, dd_string path, int64_t modified, uint64_t content);
/* 0 where it is not known. */
uint64_t df_duplicate_memory_content(const df_duplicate_memory* self, dd_string path, int64_t modified);

/* The tags of a set of clips were combined; key names the clips with the tags they then had. */
void df_duplicate_memory_set_combined(df_duplicate_memory* self, uint64_t key);
bool df_duplicate_memory_is_combined(const df_duplicate_memory* self, uint64_t key);

/* ---- The sets ------------------------------------------------------------------------------------------------ */

typedef struct df_set_member
{
	uint32_t clip; /* in df_clip_links.clips */
	uint32_t time_ms;
} df_set_member;

typedef struct df_clip_set
{
	df_clip_likeness likeness; /* the least sure of its members to the first */
	bool unchecked;            /* some files' video and sound have not been compared yet */
	bool pictures_differ;      /* in size */
	bool sizes_differ;
	bool lengths_differ;
	uint32_t first; /* in df_clip_sets.members */
	uint32_t count;
} df_clip_set;

typedef struct df_clip_sets
{
	df_array sets;    /* df_clip_set, the surest first, then by name */
	df_array members; /* df_set_member: the largest picture first, then the largest file */
} df_clip_sets;

void df_clip_sets_init(df_clip_sets* self);
void df_clip_sets_free(df_clip_sets* self);

/* Groups what links holds, by the kinds shown (indexed by df_clip_likeness) and without what the user said is not one.
   Every clip of a set was compared with its first, so a set never grows by one clip resembling the next. */
void df_clip_sets_find(const df_clip_links* links, const df_duplicate_memory* memory,
                       const bool shown[DF_CLIP_LIKENESS_COUNT], df_clip_sets* out);

/* The user says the clips with these looks are not duplicates of one another, or with apart false takes that back. */
void df_duplicate_memory_set_apart(df_duplicate_memory* self, dd_view_u64 looks, bool apart);

#ifdef __cplusplus
}
#endif

#endif
