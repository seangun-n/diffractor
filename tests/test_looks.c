// This file is part of the Diffractor photo and video organizer
// Copyright 2026  Zac Walker
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Purpose: Tests for Find similar looks - measuring frames, comparing clips, reading videos for them, what the index
// keeps of it, and the listing, options and playback of a search for them. docs/looks.md owns the behaviour.

#include "app.h"
#include "app_settings.h"
#include "app_text.h"
#include "app_text_ids.h"
#include "av_format.h"
#include "df_async.h"
#include "df_base.h"
#include "libdesktop/draw/surface.h"
#include "libdesktop/sys/atomic.h"
#include "libdesktop/sys/file.h"
#include "libdesktop/sys/path.h"
#include "libdesktop/sys/transfer.h"
#include "model.h"
#include "model_db.h"
#include "model_index.h"
#include "model_items.h"
#include "model_looks.h"
#include "model_search.h"
#include "test.h"
#include "test_fixtures.h"
#include "test_runner.h"

#include <stdio.h>
#include <string.h>

/* ---- Local helpers ------------------------------------------------------------------------------------------- */

enum
{
	RED = 0xc02020,
	BLUE = 0x2030c0,
	GREEN = 0x208030,
	SAND = 0xd0b080,
	GREY = 0x808080,
	BLACK = 0x000000
};

/* A measured picture of two halves, with bars rows of black above and below. */
static df_look_frame measure(dd_test* t, uint32_t left, uint32_t right, int32_t bars)
{
	df_look_frame out;
	memset(&out, 0, sizeof out);
	df_image* img = df_image_create(DD_PIXEL_BGRA8, 64, 48);
	if (!DD_EXPECT(t, img != NULL))
	{
		return out;
	}
	for (int32_t y = 0; y < 48; ++y)
	{
		for (int32_t x = 0; x < 64; ++x)
		{
			const uint32_t c = y < bars || y >= 48 - bars ? BLACK : x < 32 ? left : right;
			uint8_t* p = img->pixels.pixels + (ptrdiff_t)y * img->pixels.stride + (ptrdiff_t)x * 4;
			p[0] = (uint8_t)c;
			p[1] = (uint8_t)(c >> 8);
			p[2] = (uint8_t)(c >> 16);
			p[3] = 255;
		}
	}
	DD_EXPECT(t, df_look_measure(img, 0, &out));
	df_image_release(img);
	return out;
}

static df_look_options only(bool brightness, bool warmth, bool colors, bool contrast)
{
	df_look_options o = df_look_options_default();
	o.brightness = brightness;
	o.warmth = warmth;
	o.colors = colors;
	o.contrast = contrast;
	return o;
}

static dd_string sample_path(const char* name, dd_slice_u8 out)
{
	uint8_t folder_buf[DF_PATH_CAP];
	return df_path_combine(df_test_files_folder(dd_slice_of(folder_buf, sizeof folder_buf)), df_cs(name), out);
}

static bool write_clip(dd_test* t, dd_string path, const df_test_scene* scenes, size_t count)
{
	df_array bytes;
	df_array_init(&bytes, sizeof(uint8_t));
	const bool ok = DD_EXPECT_OK(t, df_make_test_clip(scenes, count, &bytes)) &&
	                DD_EXPECT(t, df_test_write_file(path, df_array_bytes(&bytes)));
	df_array_free(&bytes);
	return ok;
}

/* A collection of made-up clips, read for their looks by an index of its own. */
typedef struct looks_fixture
{
	df_test_fixture* fx;
	df_database db; /* not open: what is stored goes nowhere, and what is asked for is not there */
	dd_string root;
	uint8_t root_buf[DF_PATH_CAP];
	uint8_t path_buf[DF_PATH_CAP];
	bool prev_enabled;
	bool prev_beginning;
} looks_fixture;

static dd_string clip_path(looks_fixture* f, const char* name)
{
	return df_path_combine(f->root, df_cs(name), dd_slice_of(f->path_buf, sizeof f->path_buf));
}

static looks_fixture* looks_open(dd_test* t, const char* name)
{
	looks_fixture* f = (looks_fixture*)dd_alloc(t->alloc, sizeof *f);
	if (!DD_EXPECT(t, f != NULL))
	{
		return NULL;
	}
	memset(f, 0, sizeof *f);
	f->prev_enabled = df_setting()->looks.enabled;
	f->prev_beginning = df_setting()->looks.start_at_beginning;
	df_setting()->looks.enabled = false;
	df_setting()->looks.start_at_beginning = false;
	f->root = df_test_temps_next_folder(df_cs(name), dd_slice_of(f->root_buf, sizeof f->root_buf));
	(void)sys_dir_create_chain(f->root, NULL);

	/* The start is red then blue: "later" has the red only in its third second, "alike" is the same all through. */
	const df_test_scene start[] = {{RED, RED}, {BLUE, BLUE}};
	const df_test_scene alike[] = {{RED, RED}, {BLUE, BLUE}};
	const df_test_scene later[] = {{GREY, SAND}, {GREEN, SAND}, {0xbc2424, 0xbc2424}, {GREEN, GREY}};
	const df_test_scene other[] = {{0xb43030, 0xb43030}, {GREEN, SAND}};
	(void)write_clip(t, clip_path(f, "start.avi"), start, 2);
	(void)write_clip(t, clip_path(f, "alike.avi"), alike, 2);
	(void)write_clip(t, clip_path(f, "later.avi"), later, 4);
	(void)write_clip(t, clip_path(f, "other.avi"), other, 2);

	f->fx = df_test_fixture_create(t, DF_ASYNC_DEFERRED);
	if (!DD_EXPECT(t, f->fx != NULL))
	{
		dd_free(t->alloc, f, sizeof *f);
		return NULL;
	}
	df_index_state* index = &f->fx->index;
	df_database_init(&f->db, index);
	df_database_serve(&f->db);
	df_async_set_test_database(&f->db);
	df_index_roots roots;
	df_index_roots_init(&roots);
	const dd_string folder = df_intern(f->root);
	(void)df_array_append(&roots.folders, dd_view_of(&folder, sizeof folder));
	df_index_state_index_roots(index, &roots, (dd_view_string){NULL, 0});
	df_index_roots_free(&roots);
	df_index_state_cache_load_complete(index);
	df_index_state_index_folders(index, &df_test_cancel, df_test_cancel_gen, true);
	df_index_state_scan_uncached(index, &df_test_cancel, df_test_cancel_gen);
	(void)df_async_drain(1024);
	return f;
}

static void looks_close(dd_test* t, looks_fixture* f)
{
	df_test_fixture_destroy(f->fx);
	df_async_set_test_database(NULL);
	df_setting()->looks.enabled = f->prev_enabled;
	df_setting()->looks.start_at_beginning = f->prev_beginning;
	dd_free(t->alloc, f, sizeof *f);
}

static const df_item* named_item(const df_view_state* s, const char* name)
{
	for (size_t i = 0; i < s->listing.items.count; ++i)
	{
		const df_item* item = df_array_at(&s->listing.items, i);
		if (dd_string_eq(item->name, df_cs(name)))
		{
			return item;
		}
	}
	return NULL;
}

/* Lets the queues answer and the model's tick follow them, as the running program does. */
static void settle(looks_fixture* f, uint64_t* now)
{
	for (int i = 0; i < 6; ++i)
	{
		(void)df_async_drain(1024);
		*now += 2000;
		df_view_state_looks_tick(&f->fx->state, *now);
	}
	(void)df_async_drain(1024);
	df_view_state_update_item_groups(&f->fx->state);
	df_view_state_update_selection(&f->fx->state);
}

/* Browses the folder and finds what looks like name in it. */
static bool find_like(dd_test* t, looks_fixture* f, const char* name, uint64_t* now)
{
	df_view_state* s = &f->fx->state;
	const df_item* item = DD_EXPECT(t, df_test_fixture_browse(f->fx, f->root)) ? named_item(s, name) : NULL;
	if (!DD_EXPECT(t, item != NULL))
	{
		return false;
	}
	df_view_state_open_looks(s, item);
	settle(f, now);
	return DD_EXPECT(t, df_search_is_look(&s->search));
}

static dd_string shown_name(const df_view_state* s, size_t order)
{
	const df_item* item = order < s->listing.items.count ? df_listing_at_order(&s->listing, order) : NULL;
	return item != NULL ? item->name : df_string_empty();
}

/* ---- Measuring and comparing --------------------------------------------------------------------------------- */

// What the four switches go by is what an eye would say of the picture, and a film's black bars are no part of it.
static void should_measure_the_light_and_color_of_a_frame(dd_test* t)
{
	const df_look_frame red = measure(t, RED, RED, 0);
	const df_look_frame blue = measure(t, BLUE, BLUE, 0);
	const df_look_frame grey = measure(t, GREY, GREY, 0);
	const df_look_frame split = measure(t, 0x202020, 0xe0e0e0, 0);
	DD_EXPECT(t, red.warmth > grey.warmth && grey.warmth > blue.warmth);
	DD_EXPECT(t, grey.light_mean > blue.light_mean);
	DD_EXPECT(t, split.light_spread > 4 * (grey.light_spread + 1));
	df_expect_i32_eq(t, 128, grey.warmth, "grey is neither warm nor cold", __FILE__, __LINE__);
	DD_EXPECT(t, grey.color[DF_LOOK_HUES] > 240);
	DD_EXPECT(t, !grey.blank && measure(t, BLACK, BLACK, 0).blank);

	const df_look_frame barred = measure(t, SAND, GREEN, 6);
	const df_look_frame plain = measure(t, SAND, GREEN, 0);
	const df_look_options all = df_look_options_default();
	DD_EXPECT(t, df_look_frame_distance(&barred, &plain, &all) < 0.5f);
}

// Each switch turns its own measure on: a difference of another kind does not count while its switch is off.
static void should_compare_only_by_what_is_switched_on(dd_test* t)
{
	const df_look_frame dim = measure(t, 0x404040, 0x404040, 0);
	const df_look_frame bright = measure(t, 0xc0c0c0, 0xc0c0c0, 0);
	const df_look_frame split = measure(t, 0x404040, 0xc0c0c0, 0);
	const df_look_frame warm = measure(t, SAND, SAND, 0);
	const df_look_frame cold = measure(t, 0x9cbcf4, 0x9cbcf4, 0);
	const df_look_options brightness = only(true, false, false, false);
	const df_look_options warmth = only(false, true, false, false);
	const df_look_options colors = only(false, false, true, false);
	const df_look_options contrast = only(false, false, false, true);
	const df_look_options none = only(false, false, false, false);
	DD_EXPECT(t, df_look_frame_distance(&dim, &bright, &brightness) > 25.0f);
	DD_EXPECT(t, df_look_frame_distance(&dim, &bright, &warmth) < 1.0f);
	DD_EXPECT(t, df_look_frame_distance(&dim, &bright, &colors) < 1.0f);
	DD_EXPECT(t, df_look_frame_distance(&dim, &bright, &contrast) < 1.0f);
	DD_EXPECT(t, df_look_frame_distance(&dim, &split, &contrast) > 25.0f);
	/* Each switch has to match by itself: three that agree do not make up for one that is far off. */
	const df_look_options all = df_look_options_default();
	const float worst = df_look_frame_distance(&dim, &bright, &brightness);
	DD_EXPECT(t, df_look_frame_distance(&dim, &bright, &all) >= worst);
	DD_EXPECT(t, df_look_frame_distance(&warm, &cold, &warmth) > 25.0f);
	DD_EXPECT(t, df_look_frame_distance(&warm, &cold, &colors) > 25.0f);
	DD_EXPECT(t, df_look_frame_distance(&warm, &cold, &brightness) < 10.0f);
	df_expect_bool_eq(t, true, df_look_frame_distance(&warm, &cold, &none) == 0.0f, "nothing on, nothing apart",
	                  __FILE__, __LINE__);
}

// A clip matches by its one closest moment, or as a whole, where every look of either must have its like in the other.
static void should_match_the_best_moment_or_the_whole_clip(dd_test* t)
{
	static df_look_clip start = {.count = 2};
	start.frames[0] = measure(t, RED, RED, 0);
	start.frames[1] = measure(t, BLUE, BLUE, 0);
	start.frames[1].time_ms = 5000;
	static df_look_clip moment = {.count = 3};
	moment.frames[0] = measure(t, GREEN, GREEN, 0);
	moment.frames[1] = measure(t, BLUE, BLUE, 0);
	moment.frames[1].time_ms = 14000;
	moment.frames[2] = measure(t, SAND, SAND, 0);
	static df_look_clip swapped = {.count = 2};
	swapped.frames[0] = start.frames[1];
	swapped.frames[1] = start.frames[0];

	df_look_options options = df_look_options_default();
	const df_look_distance best = df_look_compare(&start, &moment, &options);
	DD_EXPECT(t, best.distance >= 0.0f && best.distance < 0.5f);
	df_expect_u32_eq(t, 14000, best.time_ms, "the moment it matches at", __FILE__, __LINE__);
	df_expect_u32_eq(t, 5000, best.start_ms, "and the one it is compared with", __FILE__, __LINE__);
	options.whole_clip = true;
	DD_EXPECT(t, df_look_compare(&start, &moment, &options).distance > 10.0f);
	DD_EXPECT(t, df_look_compare(&start, &swapped, &options).distance < 0.5f);

	/* A fade to black is in most clips, and says nothing of how one looks. */
	static df_look_clip faded = {.count = 2};
	faded.frames[0] = measure(t, BLACK, BLACK, 0);
	faded.frames[1] = start.frames[0];
	static df_look_clip dark = {.count = 2};
	dark.frames[0] = faded.frames[0];
	dark.frames[1] = measure(t, GREEN, GREEN, 0);
	options.whole_clip = false;
	DD_EXPECT(t, df_look_compare(&faded, &dark, &options).distance > 10.0f);
	static const df_look_clip empty = {.count = 0};
	DD_EXPECT(t, df_look_compare(&start, &empty, &options).distance < 0.0f);
}

// Layout goes by where the light and color sit: the same picture mirrored is unlike it, and a darker one is not.
static void should_compare_where_the_light_sits(dd_test* t)
{
	df_look_options layout = only(false, false, false, false);
	layout.layout = true;
	const df_look_frame split = measure(t, 0x404040, 0xc0c0c0, 0);
	const df_look_frame mirrored = measure(t, 0xc0c0c0, 0x404040, 0);
	const df_look_frame darker = measure(t, 0x202020, 0x989898, 0);
	DD_EXPECT(t, df_look_frame_distance(&split, &mirrored, &layout) > 25.0f);
	DD_EXPECT(t, df_look_frame_distance(&split, &darker, &layout) < 10.0f);
	const df_look_options all = df_look_options_default();
	DD_EXPECT(t, df_look_frame_distance(&split, &mirrored, &all) < 0.5f);
	DD_EXPECT(t, !all.layout);

	/* A clip a phone stored turned is laid out as it is shown: dark at its left, shown a half turn round, is dark at its
	   right, and a quarter turn round, at its top. */
	df_image* img = df_image_create(DD_PIXEL_BGRA8, 64, 48);
	if (!DD_EXPECT(t, img != NULL))
	{
		return;
	}
	for (int32_t y = 0; y < 48; ++y)
	{
		for (int32_t x = 0; x < 64; ++x)
		{
			memset(img->pixels.pixels + (ptrdiff_t)y * img->pixels.stride + (ptrdiff_t)x * 4, x < 32 ? 0x40 : 0xc0, 4);
		}
	}
	df_look_frame turned;
	img->orientation = DD_ORIENTATION_BOTTOM_RIGHT;
	DD_EXPECT(t, df_look_measure(img, 0, &turned) && turned.layout[0][0][0] > turned.layout[0][11][0]);
	img->orientation = DD_ORIENTATION_RIGHT_TOP;
	DD_EXPECT(t, df_look_measure(img, 0, &turned) && turned.layout[0][0][0] < turned.layout[11][0][0] &&
	                 turned.layout[0][0][0] == turned.layout[0][11][0]);
	img->orientation = DD_ORIENTATION_LEFT_BOTTOM;
	DD_EXPECT(t, df_look_measure(img, 0, &turned) && turned.layout[0][0][0] > turned.layout[11][0][0]);
	df_image_release(img);

	/* A clip read before the layout was kept cannot be compared by it. */
	static df_look_clip start = {.count = 1, .has_layout = true};
	start.frames[0] = split;
	static df_look_clip old;
	old = start;
	old.has_layout = false;
	DD_EXPECT(t, df_look_compare(&start, &old, &layout).distance < 0.0f);
	DD_EXPECT(t, df_look_compare(&start, &old, &all).distance >= 0.0f);
}

// The slider only ever lets more in as it moves to Loosely alike.
static void should_let_more_in_as_the_slider_moves_to_loosely_alike(dd_test* t)
{
	for (int i = 0; i < 100; ++i)
	{
		DD_EXPECT(t, df_look_limit(i) < df_look_limit(i + 1));
	}
	DD_EXPECT(t, df_look_limit(0) > 0.0f);
	DD_EXPECT(t, df_look_limit(-5) == df_look_limit(0) && df_look_limit(500) == df_look_limit(100));
}

static void should_pack_a_clips_look_and_refuse_a_damaged_one(dd_test* t)
{
	static df_look_clip clip = {.count = 2, .has_layout = true};
	clip.frames[0] = measure(t, RED, SAND, 0);
	clip.frames[1] = measure(t, BLACK, BLACK, 0);
	clip.frames[1].time_ms = 3723004;
	df_array bytes;
	df_array_init(&bytes, sizeof(uint8_t));
	static df_look_clip read;
	if (DD_EXPECT_OK(t, df_look_pack(&clip, &bytes)))
	{
		df_expect_u64_eq(t, DF_LOOK_RECORD_HEADER + 2 * DF_LOOK_FRAME_BYTES, bytes.count, "bytes", __FILE__, __LINE__);
		if (DD_EXPECT_OK(t, df_look_unpack(df_array_bytes(&bytes), &read)))
		{
			df_expect_u32_eq(t, 2, read.count, "frames", __FILE__, __LINE__);
			df_expect_u32_eq(t, 3723004, read.frames[1].time_ms, "time", __FILE__, __LINE__);
			DD_EXPECT(t, read.frames[1].blank && !read.frames[0].blank);
			DD_EXPECT(t, memcmp(read.frames[0].color, clip.frames[0].color, DF_LOOK_COLORS) == 0);
			df_expect_i32_eq(t, clip.frames[0].warmth, read.frames[0].warmth, "warmth", __FILE__, __LINE__);
			DD_EXPECT(t, read.has_layout &&
			                 memcmp(read.frames[1].layout, clip.frames[1].layout, sizeof read.frames[1].layout) == 0);
		}
		for (size_t len = 0; len < bytes.count; ++len)
		{
			DD_EXPECT(t, df_look_unpack(dd_view_u8_make(bytes.p, len), &read) != DD_OK);
		}
		bytes.p[1] = 200;
		DD_EXPECT(t, df_look_unpack(df_array_bytes(&bytes), &read) != DD_OK);

		/* What the version before kept, with no layout, is still read. */
		bytes.p[0] = 1;
		bytes.p[1] = 1;
		if (DD_EXPECT_OK(t, df_look_unpack(dd_view_u8_make(bytes.p, DF_LOOK_RECORD_HEADER + 25), &read)))
		{
			DD_EXPECT(t, read.count == 1 && !read.has_layout);
			df_expect_i32_eq(t, clip.frames[0].warmth, read.frames[0].warmth, "warmth", __FILE__, __LINE__);
		}
	}
	df_array_free(&bytes);
}

/* ---- Reading ------------------------------------------------------------------------------------------------- */

// A clip is read over its whole length, and the frame its look names is the one it shows at that time.
static void should_read_frames_over_the_whole_clip(dd_test* t)
{
	uint8_t buf[DF_PATH_CAP];
	const dd_string path = df_test_temps_next_path(df_cs(".avi"), dd_slice_of(buf, sizeof buf));
	const df_test_scene scenes[] = {{RED, RED}, {GREEN, GREEN}, {GREY, GREY}, {BLUE, BLUE}};
	static df_look_clip clip;
	if (!write_clip(t, path, scenes, 4) || !DD_EXPECT(t, df_look_read_clip(path, 77, &clip)))
	{
		return;
	}
	df_expect_bool_eq(t, true, clip.stamp == 77 && clip.count >= 4, "a frame of each second or more", __FILE__,
	                  __LINE__);
	const df_look_frame blue = measure(t, BLUE, BLUE, 0);
	static df_look_clip wanted = {.count = 1};
	wanted.frames[0] = blue;
	const df_look_options all = df_look_options_default();
	const df_look_distance at = df_look_compare(&wanted, &clip, &all);
	DD_EXPECT(t, at.distance >= 0.0f && at.distance < 1.5f);
	DD_EXPECT(t, at.time_ms >= 3000 && at.time_ms < 4000);

	const df_image* img = df_look_read_frame(path, at.time_ms, (ld_size){64, 64});
	df_look_frame shown;
	if (DD_EXPECT(t, img != NULL) && DD_EXPECT(t, df_look_measure(img, 0, &shown)))
	{
		DD_EXPECT(t, df_look_frame_distance(&shown, &blue, &all) < 1.5f);
	}
	df_image_release(img);

	const dd_string junk = df_test_temps_next_path(df_cs(".mp4"), dd_slice_of(buf, sizeof buf));
	(void)df_test_write_file(junk, dd_view_u8_make((const uint8_t*)"not a video", 11));
	DD_EXPECT(t, !df_look_read_clip(junk, 1, &clip));
	DD_EXPECT(t, df_look_read_frame(junk, 0, (ld_size){64, 64}) == NULL);
}

// Phones and cameras write few key frames: a short clip has one, and its parts are read all the same.
static void should_read_a_clip_of_few_key_frames(dd_test* t)
{
	uint8_t buf[DF_PATH_CAP];
	const char* const names[] = {"gizmo.mp4", "ipod.mov", "indy.mp4", "anamorphic.mp4", "tagged.mkv", "gen.wmv"};
	for (size_t i = 0; i < sizeof names / sizeof names[0]; ++i)
	{
		const dd_string path = sample_path(names[i], dd_slice_of(buf, sizeof buf));
		df_look_clip clip;
		if (!df_expect_bool_eq(t, true, df_look_read_clip(path, 1, &clip), names[i], __FILE__, __LINE__))
		{
			continue;
		}
		df_expect_bool_eq(t, true, clip.count > 1 && clip.count <= DF_LOOK_FRAMES, names[i], __FILE__, __LINE__);
		for (uint32_t k = 1; k < clip.count; ++k)
		{
			df_expect_bool_eq(t, true, clip.frames[k].time_ms > clip.frames[k - 1].time_ms, names[i], __FILE__,
			                  __LINE__);
		}
		const df_image* img = df_look_read_frame(path, clip.frames[clip.count - 1].time_ms, (ld_size){128, 128});
		df_look_frame shown;
		const df_look_options all = df_look_options_default();
		if (df_expect_bool_eq(t, true, img != NULL && df_look_measure(img, 0, &shown), names[i], __FILE__, __LINE__))
		{
			df_expect_bool_eq(t, true, df_look_frame_distance(&shown, &clip.frames[clip.count - 1], &all) < 1.0f,
			                  names[i], __FILE__, __LINE__);
		}
		df_image_release(img);
	}
}

/* ---- What the index keeps ------------------------------------------------------------------------------------ */

// What was read of a clip is kept for the next session, follows the file, and goes with it: a clip is read once.
static void should_keep_what_was_read_in_the_index(dd_test* t)
{
	uint8_t buf[DF_PATH_CAP];
	const dd_string db_folder = df_test_temps_next_folder(df_cs("looks-db"), dd_slice_of(buf, sizeof buf));
	df_index_state* index = (df_index_state*)dd_alloc(t->alloc, sizeof *index);
	if (!DD_EXPECT(t, index != NULL))
	{
		return;
	}
	df_index_state_init(index, df_test_locations());
	df_database db;
	df_database_init(&db, index);
	(void)sys_dir_create_chain(db_folder, NULL);
	DD_EXPECT_OK(t, df_database_open(&db, db_folder, df_cs("looks"), NULL));

	const dd_string a = df_intern(df_cs("/clips/a.mp4"));
	const dd_string b = df_intern(df_cs("/clips/b.mp4"));
	const dd_string c = df_intern(df_cs("/other/c.mp4"));
	static df_look_clip clip = {.count = 1};
	clip.frames[0] = measure(t, RED, SAND, 0);
	df_look_write writes[2] = {{.path = a, .stamp = 5}, {.path = b, .stamp = 6}};
	for (size_t i = 0; i < 2; ++i)
	{
		df_array_init(&writes[i].record, sizeof(uint8_t));
		(void)df_look_pack(&clip, &writes[i].record);
	}
	df_database_write_looks(&db, writes, 2);
	const df_look_write changes[] = {{.path = a, .stamp = 9, .from = 5},
	                                 {.path = b, .stamp = 10, .from = 5}, /* another file than was read */
	                                 {.path = b, .moved_to = c}};
	df_database_write_looks(&db, changes, 3);

	df_looks* looks = df_index_state_looks(index);
	df_database_load_looks(&db, looks);
	df_expect_u64_eq(t, 2, df_looks_count(looks), "clips kept", __FILE__, __LINE__);
	static df_look_clip read;
	DD_EXPECT(t, df_looks_find(looks, a, &read) && read.stamp == 9);
	DD_EXPECT(t, df_looks_find(looks, c, &read) && read.stamp == 6 && read.count == 1);
	DD_EXPECT(t, memcmp(read.frames[0].color, clip.frames[0].color, DF_LOOK_COLORS) == 0);
	DD_EXPECT(t, !df_looks_find(looks, b, NULL));

	for (size_t i = 0; i < 2; ++i)
	{
		df_array_free(&writes[i].record);
	}
	df_database_destroy(&db);
	df_index_state_free(index);
	dd_free(t->alloc, index, sizeof *index);
}

/* ---- The search ---------------------------------------------------------------------------------------------- */

// Find similar looks lists the clip it began with, then one entry per clip that matches, closest first, each saying
// where it matches.
static void should_list_the_clips_that_look_alike_closest_first(dd_test* t)
{
	looks_fixture* f = looks_open(t, "looks-list");
	uint64_t now = 10000;
	if (f == NULL)
	{
		return;
	}
	if (find_like(t, f, "start.avi", &now))
	{
		const df_view_state* s = &f->fx->state;
		df_expect_u64_eq(t, 3, s->listing.items.count, "the start and two matches", __FILE__, __LINE__);
		df_expect_text_eq(t, df_cs("start.avi"), shown_name(s, 0), "the clip it began with is first", __FILE__,
		                  __LINE__);
		df_expect_text_eq(t, df_cs("alike.avi"), shown_name(s, 1), "then the closest", __FILE__, __LINE__);
		df_expect_text_eq(t, df_cs("later.avi"), shown_name(s, 2), "then the next", __FILE__, __LINE__);
		const df_item* first = named_item(s, "start.avi");
		const df_item* later = named_item(s, "later.avi");
		if (DD_EXPECT(t, first != NULL && later != NULL))
		{
			df_expect_text_eq(t, df_tt(DF_T_LOOKS_STARTING_CLIP), first->look_text, "says what it is", __FILE__,
			                  __LINE__);
			df_expect_text_eq(t, df_cs("Matches at 0:02"), later->look_text, "says where", __FILE__, __LINE__);
			char said[DF_SHORT_TEXT_CAP];
			df_expect_text_eq(t, df_cs("at 0:02"), df_item_look_label(later, dd_slice_of(said, sizeof said)),
			                  "in short", __FILE__, __LINE__);
			DD_EXPECT(t, strncmp((const char*)df_item_look_moments(later, dd_slice_of(said, sizeof said)).p,
			                     "Matches at 0:02, starting clip at 0:0", 37) == 0);
			df_expect_text_eq(t, df_cs("Starting clip at 0:00"), later->look_with_text, "and with what", __FILE__,
			                  __LINE__);
			DD_EXPECT(t, later->look == DF_ITEM_LOOK_MOMENT && later->look_ms >= 2000 && later->look_ms < 3000);
		}
	}
	looks_close(t, f);
}

// The slider, the switches and Compare each change the list at once, and what was selected stays so.
static void should_list_again_as_the_options_change(dd_test* t)
{
	looks_fixture* f = looks_open(t, "looks-options");
	uint64_t now = 10000;
	if (f == NULL)
	{
		return;
	}
	if (find_like(t, f, "start.avi", &now))
	{
		df_view_state* s = &f->fx->state;
		df_looks* looks = df_index_state_looks(&f->fx->index);
		df_view_state_select_by_name(s, df_cs("alike.avi"), false);
		df_view_state_update_selection(s);

		df_look_options options = df_looks_options(looks);
		options.looseness = 100.0;
		DD_EXPECT(t, df_looks_set_options(looks, &options));
		df_view_state_looks_changed(s);
		(void)df_async_drain(1024);
		df_expect_u64_eq(t, 4, s->listing.items.count, "loosely, all are alike", __FILE__, __LINE__);

		options.looseness = 0.0;
		(void)df_looks_set_options(looks, &options);
		df_view_state_looks_changed(s);
		options.looseness = 35.0;
		options.whole_clip = true;
		(void)df_looks_set_options(looks, &options);
		df_view_state_looks_changed(s); /* before the first has answered */
		settle(f, &now);
		df_expect_u64_eq(t, 2, s->listing.items.count, "as a whole, one is", __FILE__, __LINE__);
		const df_item* alike = named_item(s, "alike.avi");
		if (DD_EXPECT(t, alike != NULL))
		{
			df_expect_i32_eq(t, DF_ITEM_LOOK_WHOLE, alike->look, "a match of the whole", __FILE__, __LINE__);
			df_expect_text_eq(t, df_tt(DF_T_LOOKS_WHOLE_MATCHES), alike->look_text, "says so", __FILE__, __LINE__);
		}
		DD_EXPECT(t, df_item_set_count(&s->selected) == 1 &&
		                 dd_string_eq(df_item_set_at(&s->selected, 0)->name, df_cs("alike.avi")));
	}
	looks_close(t, f);
}

// Back goes to the folder the search began in, and a second search from a match begins again from that match.
static void should_go_back_to_where_the_search_began(dd_test* t)
{
	looks_fixture* f = looks_open(t, "looks-back");
	uint64_t now = 10000;
	if (f == NULL)
	{
		return;
	}
	if (find_like(t, f, "start.avi", &now))
	{
		df_view_state* s = &f->fx->state;
		df_view_state_open_looks(s, named_item(s, "later.avi"));
		settle(f, &now);
		df_expect_text_eq(t, df_cs("later.avi"), shown_name(s, 0), "begins from the match", __FILE__, __LINE__);
		df_view_state_browse_back(s);
		settle(f, &now);
		df_expect_text_eq(t, df_cs("start.avi"), shown_name(s, 0), "one step back", __FILE__, __LINE__);
		df_view_state_browse_back(s);
		settle(f, &now);
		DD_EXPECT(t, !df_search_is_look(&s->search));
		df_expect_u64_eq(t, 4, s->listing.items.count, "the whole folder again", __FILE__, __LINE__);
		const df_item* item = named_item(s, "alike.avi");
		DD_EXPECT(t, item != NULL && item->look == DF_ITEM_LOOK_NONE);
	}
	looks_close(t, f);
}

// A search that began with one moment lists what is like that frame alone, says which it was, and is kept as text.
static void should_find_what_looks_like_one_moment(dd_test* t)
{
	looks_fixture* f = looks_open(t, "looks-moment");
	uint64_t now = 10000;
	if (f == NULL)
	{
		return;
	}
	df_view_state* s = &f->fx->state;
	df_look_options options = df_look_options_default();
	options.whole_clip = true; /* a moment has no whole, so this does not count */
	(void)df_looks_set_options(df_index_state_looks(&f->fx->index), &options);
	static df_search search;
	df_search_init(&search);
	uint8_t text_buf[DF_PATH_CAP * 2];
	(void)snprintf((char*)text_buf, sizeof text_buf, "looks:\"%s\" moment:1500",
	               (const char*)clip_path(f, "start.avi").p);
	DD_EXPECT_OK(t, df_search_parse(df_cs((const char*)text_buf), &search));
	if (DD_EXPECT(t, df_related_info_look_moment(&search.related) != NULL))
	{
		df_expect_u32_eq(t, 1500, search.related.look_ms, "the moment", __FILE__, __LINE__);
	}
	(void)df_view_state_open(s, &search, (dd_view_string){NULL, 0});
	settle(f, &now);
	/* At 1.5 seconds it is blue: "later" has the red of its first second and no blue. */
	df_expect_u64_eq(t, 2, s->listing.items.count, "the start and one match", __FILE__, __LINE__);
	const df_item* first = named_item(s, "start.avi");
	const df_item* alike = named_item(s, "alike.avi");
	if (DD_EXPECT(t, first != NULL && alike != NULL))
	{
		df_expect_text_eq(t, df_cs("Starting clip, at 0:01"), first->look_text, "says which moment", __FILE__,
		                  __LINE__);
		DD_EXPECT(t, first->look_has_moment && first->look_ms == 1500);
		DD_EXPECT(t, alike->look == DF_ITEM_LOOK_MOMENT && alike->look_ms >= 1000);
		df_expect_text_eq(t, df_cs("Starting clip at 0:01"), alike->look_with_text, "compared with it", __FILE__,
		                  __LINE__);
	}
	static df_search again;
	df_search_init(&again);
	(void)df_search_parse(df_search_text(&s->search, dd_slice_of(text_buf, sizeof text_buf)), &again);
	DD_EXPECT(t, df_search_eq(&again, &s->search) && df_related_info_look_moment(&again.related) != NULL);
	looks_close(t, f);
}

// Closing goes past every search for looks that followed another, to what was listed before the first.
static void should_close_similar_looks_in_one_step(dd_test* t)
{
	looks_fixture* f = looks_open(t, "looks-close");
	uint64_t now = 10000;
	if (f == NULL)
	{
		return;
	}
	if (find_like(t, f, "start.avi", &now))
	{
		df_view_state* s = &f->fx->state;
		df_view_state_open_looks(s, named_item(s, "later.avi"));
		settle(f, &now);
		df_expect_text_eq(t, df_cs("later.avi"), shown_name(s, 0), "a second search", __FILE__, __LINE__);
		df_view_state_leave_looks(s);
		settle(f, &now);
		DD_EXPECT(t, !df_search_is_look(&s->search));
		df_expect_u64_eq(t, 4, s->listing.items.count, "the whole folder again", __FILE__, __LINE__);

		/* As when the program opened with the search: nothing came before it. */
		df_view_state_open_looks(s, named_item(s, "start.avi"));
		settle(f, &now);
		df_history_state_free(&s->history);
		df_history_state_init(&s->history);
		df_view_state_leave_looks(s);
		settle(f, &now);
		DD_EXPECT(t, !df_search_is_look(&s->search));
		df_expect_u64_eq(t, 4, s->listing.items.count, "its folder", __FILE__, __LINE__);
	}
	looks_close(t, f);
}

// Parent leaves a search for looks for the folder of the clip it began with, and lists that folder: not only the address
// changes. So it does from a folder.
static void should_list_the_folder_parent_goes_to(dd_test* t)
{
	looks_fixture* f = looks_open(t, "looks-parent");
	uint64_t now = 10000;
	if (f == NULL)
	{
		return;
	}
	df_view_state* s = &f->fx->state;
	if (find_like(t, f, "start.avi", &now) && DD_EXPECT(t, s->parent_search.has_parent))
	{
		/* As the command does it: with the state's own note of the parent. */
		const dd_string file = s->parent_search.selection_file;
		(void)df_view_state_open(s, &s->parent_search.parent, (dd_view_string){&file, 1});
		settle(f, &now);
		DD_EXPECT(t, !df_search_is_look(&s->search));
		df_expect_u64_eq(t, 4, s->listing.items.count, "the whole folder", __FILE__, __LINE__);
		if (DD_EXPECT(t, s->selected.items.count == 1))
		{
			df_expect_text_eq(t, df_cs("start.avi"), df_item_set_at(&s->selected, 0)->name, "its clip chosen", __FILE__,
			                  __LINE__);
		}
	}
	looks_close(t, f);
}

// Nothing but the starting clip is read while a video plays: the drive is the player's.
static void should_not_read_the_collection_while_something_plays(dd_test* t)
{
	looks_fixture* f = looks_open(t, "looks-held");
	if (f == NULL)
	{
		return;
	}
	df_looks* looks = df_index_state_looks(&f->fx->index);
	df_looks_hold(looks, true);
	df_looks_begin(looks, clip_path(f, "start.avi"), NULL);
	(void)df_async_drain(1024);
	df_expect_u64_eq(t, 1, df_looks_count(looks), "only the starting clip is read", __FILE__, __LINE__);
	const df_look_progress waiting = df_looks_progress(looks);
	DD_EXPECT(t, waiting.held && waiting.done == 1 && waiting.eligible == 4);
	df_looks_hold(looks, false);
	(void)df_async_drain(1024);
	df_expect_u64_eq(t, 4, df_looks_count(looks), "and the rest after", __FILE__, __LINE__);
	const df_look_progress progress = df_looks_progress(looks);
	DD_EXPECT(t, progress.done == 4 && progress.eligible == 4 && !progress.running);

	/* Nothing is read twice; a file that changed is. */
	const uint32_t generation = df_looks_generation(looks);
	static df_look_clip clip;
	(void)df_looks_find(looks, clip_path(f, "other.avi"), &clip);
	clip.stamp -= 1;
	clip.count = 1;
	(void)df_looks_add(looks, clip_path(f, "other.avi"), &clip);
	df_looks_start_scan(looks);
	(void)df_async_drain(1024);
	DD_EXPECT(t, df_looks_find(looks, clip_path(f, "other.avi"), &clip) && clip.count > 1);

	/* One read before the layout was kept is of use until it is read once more. */
	clip.has_layout = false;
	(void)df_looks_add(looks, clip_path(f, "other.avi"), &clip);
	df_looks_start_scan(looks);
	(void)df_async_drain(1024);
	DD_EXPECT(t, df_looks_find(looks, clip_path(f, "other.avi"), &clip) && clip.has_layout);
	DD_EXPECT(t, df_looks_generation(looks) != generation);
	looks_close(t, f);
}

// A tag saved to a clip changes its file and not its picture: it is not read again, and a clip that was renamed keeps
// what was read of it.
static void should_not_read_a_tagged_or_renamed_clip_again(dd_test* t)
{
	looks_fixture* f = looks_open(t, "looks-stamp");
	if (f == NULL)
	{
		return;
	}
	df_looks* looks = df_index_state_looks(&f->fx->index);
	const dd_string path = df_intern(clip_path(f, "start.avi"));
	static df_look_clip clip = {.stamp = 100, .count = 1};
	clip.frames[0] = measure(t, RED, RED, 0);
	(void)df_looks_add(looks, path, &clip);
	df_looks_restamp(looks, path, 100, 200);
	DD_EXPECT(t, df_looks_find(looks, path, &clip) && clip.stamp == 200);
	df_looks_restamp(looks, path, 100, 300);
	DD_EXPECT(t, df_looks_find(looks, path, &clip) && clip.stamp == 200);
	const dd_string moved = df_intern(clip_path(f, "renamed.avi"));
	df_looks_moved(looks, path, moved);
	DD_EXPECT(t, !df_looks_find(looks, path, NULL));
	DD_EXPECT(t, df_looks_find(looks, moved, &clip) && clip.stamp == 200);
	looks_close(t, f);
}

// A search for looks is kept in the history and between sessions as text.
static void should_write_and_read_a_search_for_looks(dd_test* t)
{
	looks_fixture* f = looks_open(t, "looks-text");
	uint64_t now = 10000;
	if (f == NULL)
	{
		return;
	}
	if (find_like(t, f, "start.avi", &now))
	{
		uint8_t buf[DF_PATH_CAP * 2];
		df_search again;
		df_search_init(&again);
		(void)df_search_parse(df_search_text(&f->fx->state.search, dd_slice_of(buf, sizeof buf)), &again);
		DD_EXPECT(t, df_search_is_look(&again));
		df_expect_text_ieq(t, f->fx->state.search.related.path, again.related.path, "of the same clip", __FILE__,
		                   __LINE__);
	}
	looks_close(t, f);
}

// Thousands of clips are compared in the time of a drag of the slider.
static void should_compare_thousands_of_clips_at_once(dd_test* t)
{
	looks_fixture* f = looks_open(t, "looks-many");
	if (f == NULL)
	{
		return;
	}
	df_looks* looks = df_index_state_looks(&f->fx->index);
	df_look_clip clip = {.stamp = 1, .count = DF_LOOK_FRAMES, .has_layout = true};
	for (uint32_t i = 0; i < DF_LOOK_FRAMES; ++i)
	{
		clip.frames[i] = measure(t, i % 2 ? RED : BLUE, 0x101010u * i, 0);
	}
	char name[64];
	for (int i = 0; i < 10000; ++i)
	{
		(void)snprintf(name, sizeof name, "/many/%05d.mp4", i);
		clip.frames[i % DF_LOOK_FRAMES].warmth = (uint8_t)i;
		(void)df_looks_add(looks, df_cs(name), &clip);
	}
	df_look_options options = df_look_options_default();
	options.layout = true; /* the most there is to compare */
	(void)df_looks_set_options(looks, &options);
	df_array matches;
	df_array_init(&matches, sizeof(df_look_match));
	const uint64_t before = df_now_ms();
	DD_EXPECT_OK(t, df_looks_query(looks, df_cs("/many/00000.mp4"), NULL, NULL, 0, &matches));
	const uint64_t took = df_now_ms() - before;
	df_expect_bool_eq(t, true, took < 2000, "within two seconds, even unoptimized", __FILE__, __LINE__);
	DD_EXPECT(t, matches.count > 0 && matches.count < 10000);
	df_array_free(&matches);
	looks_close(t, f);
}

static const dd_test_case looks_cases[] = {
	{"Should measure the light and color of a frame", should_measure_the_light_and_color_of_a_frame},
	{"Should compare only by what is switched on", should_compare_only_by_what_is_switched_on},
	{"Should match the best moment or the whole clip", should_match_the_best_moment_or_the_whole_clip},
	{"Should compare where the light sits", should_compare_where_the_light_sits},
	{"Should let more in as the slider moves to loosely alike",
     should_let_more_in_as_the_slider_moves_to_loosely_alike},
	{"Should pack a clip's look and refuse a damaged one", should_pack_a_clips_look_and_refuse_a_damaged_one},
	{"Should read frames over the whole clip", should_read_frames_over_the_whole_clip},
	{"Should read a clip of few key frames", should_read_a_clip_of_few_key_frames},
	{"Should keep what was read in the index", should_keep_what_was_read_in_the_index},
	{"Should list the clips that look alike closest first", should_list_the_clips_that_look_alike_closest_first},
	{"Should list again as the options change", should_list_again_as_the_options_change},
	{"Should go back to where the search began", should_go_back_to_where_the_search_began},
	{"Should find what looks like one moment", should_find_what_looks_like_one_moment},
	{"Should close similar looks in one step", should_close_similar_looks_in_one_step},
	{"Should list the folder Parent goes to", should_list_the_folder_parent_goes_to},
	{"Should not read the collection while something plays", should_not_read_the_collection_while_something_plays},
	{"Should not read a tagged or renamed clip again", should_not_read_a_tagged_or_renamed_clip_again},
	{"Should write and read a search for looks", should_write_and_read_a_search_for_looks},
	{"Should compare thousands of clips at once", should_compare_thousands_of_clips_at_once},
};

const dd_test_suite df_test_looks_suite = {
	"looks",
	looks_cases,
	sizeof looks_cases / sizeof looks_cases[0],
};
