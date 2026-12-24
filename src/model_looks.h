// This file is part of the Diffractor photo and video organizer
// Copyright 2026  Zac Walker
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Purpose: Find similar looks - what a video frame's light and color measure, how far apart two frames and two clips
// are, the store that keeps every clip's measures in memory, and the scan that reads the collection's videos for them.
// Owned by docs/looks.md.

#ifndef DF_MODEL_LOOKS_H
#define DF_MODEL_LOOKS_H

#include "df_base.h"
#include "libdesktop/sys/sync.h"

#ifdef __cplusplus
extern "C"
{
#endif

struct df_index_state;

/* ---- One frame's look ---------------------------------------------------------------------------------------- */

enum
{
	DF_LOOK_FRAMES = 12, /* the most frames kept of a clip */
	DF_LOOK_HUES = 12,   /* the parts the color wheel is divided in */
	DF_LOOK_COLORS = DF_LOOK_HUES + 1,
	/* Where light and color sit is kept in this many rows and columns, finer than they are compared in, so that can
	   change with no clip read again. */
	DF_LOOK_GRID = 12,
	/* A frame's packed bytes, and a record's before its frames. */
	DF_LOOK_FRAME_BYTES = 25 + DF_LOOK_GRID * DF_LOOK_GRID * 3,
	DF_LOOK_RECORD_HEADER = 2
};

/* What one frame's light and color measure, in CIE L*a*b*. */
typedef struct df_look_frame
{
	uint32_t time_ms;   /* when it is shown, on the timeline playback uses */
	uint8_t light_mean; /* L*, 0 to 100 scaled to 0 to 255, as the four after it */
	uint8_t light_median;
	uint8_t light_low;             /* the tenth percentile */
	uint8_t light_high;            /* the ninetieth */
	uint8_t light_spread;          /* the standard deviation, 0 to 50 scaled to 0 to 255 */
	uint8_t tint;                  /* mean a*, green to magenta: 128 is neutral */
	uint8_t warmth;                /* mean b*, blue to yellow: 128 is neutral */
	uint8_t color[DF_LOOK_COLORS]; /* the share of the frame of each hue, then of no hue; together 255 or so */
	bool blank;                    /* a fade's black or white: compared only where a clip has nothing else */
	uint8_t layout[DF_LOOK_GRID][DF_LOOK_GRID][3]; /* rows from the top, as shown: L*, a* and b*, scaled as above */
} df_look_frame;

/* Measures img, a packed 32-bit picture. False where it is empty or of another format. Any thread. */
bool df_look_measure(const df_image* img, uint32_t time_ms, df_look_frame* out);

/* The look of a clip: its frames in time order. */
typedef struct df_look_clip
{
	int64_t stamp; /* the file's modified time it was read at, UTC */
	uint32_t count;
	bool has_layout; /* false for what was read before the layout was kept: it is read again */
	df_look_frame frames[DF_LOOK_FRAMES];
} df_look_clip;

/* Packs clip's frames for the index into out (df_array of uint8_t), and reads them back; the stamp is stored apart. */
dd_status df_look_pack(const df_look_clip* clip, df_array* out);
dd_status df_look_unpack(dd_view_u8 bytes, df_look_clip* out);

/* ---- Comparing ----------------------------------------------------------------------------------------------- */

typedef struct df_look_options
{
	bool brightness;
	bool warmth;
	bool colors;
	bool contrast;
	bool layout;
	bool whole_clip;  /* compare all the frames kept of each clip, their order aside, not the closest pair */
	double looseness; /* the slider: 0 is very close, 100 loosely alike */
} df_look_options;

df_look_options df_look_options_default(void);
bool df_look_options_eq(const df_look_options* a, const df_look_options* b);

/* The greatest distance the slider at looseness lets in. */
float df_look_limit(double looseness);

/* How far apart two frames look by the measures switched on: 0 is the same, 100 as far as can be. With none on, 0. */
float df_look_frame_distance(const df_look_frame* a, const df_look_frame* b, const df_look_options* options);

/* How far clip's look is from start's: the closest pair of frames, with the times of both, or the clips' whole. A
   distance is negative where either holds no frame, or no layout to compare. */
typedef struct df_look_distance
{
	float distance;
	uint32_t time_ms;
	uint32_t start_ms;
} df_look_distance;
df_look_distance df_look_compare(const df_look_clip* start, const df_look_clip* clip, const df_look_options* options);

/* ---- Reading a clip ------------------------------------------------------------------------------------------ */

/* Reads up to DF_LOOK_FRAMES frames spread over the video at path. False where none can be read. Any thread. */
bool df_look_read_clip(dd_string path, int64_t stamp, df_look_clip* out);

/* The frame the video at path shows at time_ms, fitted within bound, as df_look_read_clip read it: refs 1, or null. */
const df_image* df_look_read_frame(dd_string path, uint32_t time_ms, ld_size bound);

/* ---- The store and the scan ---------------------------------------------------------------------------------- */

typedef struct df_look_progress
{
	uint32_t eligible; /* the collection's videos */
	uint32_t done;     /* those read, or found unreadable */
	bool running;
	bool held; /* stopped while something plays */
} df_look_progress;

typedef struct df_looks
{
	struct df_index_state* index;
	sys_event wake;      /* a waiting pass looks again */
	uint32_t enabled;    /* atomic: the user has asked for similar looks, so the collection is read for them */
	uint32_t loaded;     /* atomic: what the index holds has been read */
	uint32_t loading;    /* atomic */
	uint32_t held;       /* atomic: something plays, so nothing but the starting clip is read */
	uint32_t scanning;   /* atomic */
	uint32_t wanted;     /* atomic: a pass was asked for while one ran */
	uint32_t generation; /* atomic: changes whenever a query could answer differently */

	sys_mutex rw;
	df_array clips;     /* internal look_entry records */
	df_hash by_key;     /* df_item_key(path) -> index in clips */
	df_hash unreadable; /* df_item_key(path) -> the stamp it could not be read at */
	dd_string start;    /* interned: the starting clip */
	bool from_moment;   /* the search began with one moment of it, at moment_ms, whose look is moment once read */
	bool moment_failed;
	uint32_t moment_ms;
	df_look_clip moment;
	df_look_options options;
	df_look_progress progress;
} df_looks;

void df_looks_init(df_looks* self, struct df_index_state* index);
void df_looks_free(df_looks* self);

/* Turns reading on, as the user's settings say at the start. */
void df_looks_configure(df_looks* self, bool enabled);
bool df_looks_is_enabled(const df_looks* self);

/* Finds looks like path's, or like its frame at *moment_ms where that is given: turns reading on, and reads the frame, or
   path where the store does not hold it, before anything else. */
void df_looks_begin(df_looks* self, dd_string path, const uint32_t* moment_ms);

/* Whether what df_looks_begin was given has been read, so there is something to compare with. */
bool df_looks_start_is_read(const df_looks* self, dd_string path, const uint32_t* moment_ms);

/* What the next query compares by. Any thread; true when it changed. */
bool df_looks_set_options(df_looks* self, const df_look_options* options);
df_look_options df_looks_options(const df_looks* self);

/* Stops the scan while something plays, and starts it again after. */
void df_looks_hold(df_looks* self, bool held);

/* Reads what the index holds, then what is new or changed in the collection. Returns at once. Any thread. */
void df_looks_start_scan(df_looks* self);

df_look_progress df_looks_progress(const df_looks* self);
uint32_t df_looks_generation(const df_looks* self);

/* The database's thread gives back a stored record, then says that was all. */
void df_looks_load(df_looks* self, dd_string path, int64_t stamp, dd_view_u8 record);
void df_looks_loaded(df_looks* self);

/* Puts a clip's look in the store, replacing what it held. */
dd_status df_looks_add(df_looks* self, dd_string path, const df_look_clip* clip);
bool df_looks_find(const df_looks* self, dd_string path, df_look_clip* out);
size_t df_looks_count(const df_looks* self);

/* path's file was rewritten by a metadata change, its picture as it was: what was read of it at from holds for to. */
void df_looks_restamp(df_looks* self, dd_string path, int64_t from, int64_t to);
/* path's file is now at to. */
void df_looks_moved(df_looks* self, dd_string from, dd_string to);

/* One clip that looks like the starting clip. */
typedef struct df_look_match
{
	dd_string path; /* interned */
	float distance;
	uint32_t time_ms;
	uint32_t start_ms; /* the moment of the starting clip it is alike at */
} df_look_match;

/* Every clip within the options' limit of start, or of its frame at *moment_ms, in no order and without start itself: fills out (df_array of
   df_look_match). DD_NOT_FOUND until start has been read. Any thread. */
dd_status df_looks_query(const df_looks* self, dd_string start, const uint32_t* moment_ms, const df_cancel* cancel,
                         uint32_t cancel_gen, df_array* out);

/* ---- What the index's database keeps ------------------------------------------------------------------------- */

/* One change to the table of looks, for df_database_write_looks. */
typedef struct df_look_write
{
	dd_string path; /* interned */
	int64_t stamp;
	df_array record;    /* uint8_t; empty where restamped or moved */
	int64_t from;       /* restamped: the stamp it replaces */
	dd_string moved_to; /* interned; empty where not moved */
} df_look_write;

#ifdef __cplusplus
}
#endif

#endif
