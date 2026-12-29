// This file is part of the Diffractor photo and video organizer
// Copyright 2026  Zac Walker
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Purpose: Tests for the Duplicate clips page - which clips are taken for one film, what is remembered of the user's
// answers, and the page itself. docs/collections.md owns the behaviour.

#include "av_format.h"
#include "df_base.h"
#include "libdesktop/sys/file.h"
#include "libdesktop/sys/path.h"
#include "libdesktop/sys/transfer.h"
#include "model_duplicates.h"
#include "test.h"
#include "test_fixtures.h"
#include "test_runner.h"

#include <stdio.h>
#include <string.h>

/* ---- Made-up clips ------------------------------------------------------------------------------------------- */

/* One moment of a made-up film: seed names the film, and the picture changes with at_ms. */
static df_look_frame film_frame(uint32_t seed, uint32_t at_ms, uint32_t shown_ms, int32_t noise)
{
	df_look_frame f;
	memset(&f, 0, sizeof f);
	f.time_ms = shown_ms;
	uint32_t r = seed * 2654435761u + (at_ms / 1000u) * 40503u + 7u;
	for (int32_t y = 0; y < DF_LOOK_GRID; ++y)
	{
		for (int32_t x = 0; x < DF_LOOK_GRID; ++x)
		{
			for (int32_t k = 0; k < 3; ++k)
			{
				/* Parts of 2 by 2, so the picture is the same in 6 by 6. */
				uint32_t v = r ^ ((uint32_t)(y / 2) * 73856093u) ^ ((uint32_t)(x / 2) * 19349663u) ^
				             ((uint32_t)k * 83492791u);
				v = (v ^ (v >> 13)) * 1274126177u;
				f.layout[y][x][k] = (uint8_t)(20u + seed * 7919u % 120u + (v >> 24) % 100u +
				                              (uint32_t)((x + y) % 2 != 0 ? noise : 0));
			}
		}
	}
	return f;
}

/* Adds a clip of film seed that lasts seconds and begins at from_ms of it, read at count moments. */
static df_seen_clip* add_clip(df_array* seen, const char* name, uint32_t seed, int32_t seconds, uint32_t from_ms,
                              uint32_t count, int32_t noise)
{
	df_seen_clip* c = (df_seen_clip*)df_array_push(seen);
	c->clip.path = df_intern(df_cs(name));
	c->clip.modified = 1;
	c->clip.size = 1000;
	c->clip.seconds = seconds;
	c->clip.width = 1920;
	c->clip.height = 1080;
	c->look.stamp = 1;
	c->look.has_layout = true;
	c->look.count = count;
	for (uint32_t i = 0; i < count; ++i)
	{
		const uint32_t at = (uint32_t)seconds * 1000u / count * i;
		c->look.frames[i] = film_frame(seed, from_ms + at, at, noise);
	}
	c->clip.look_key = df_look_key(&c->look);
	return c;
}

typedef struct sets_fixture
{
	df_array seen;
	df_clip_links links;
	df_clip_sets sets;
	df_duplicate_memory memory;
	bool shown[DF_CLIP_LIKENESS_COUNT];
} sets_fixture;

static void sets_open(sets_fixture* f)
{
	memset(f, 0, sizeof *f);
	df_array_init(&f->seen, sizeof(df_seen_clip));
	df_clip_links_init(&f->links);
	df_clip_sets_init(&f->sets);
	df_duplicate_memory_init(&f->memory);
	f->shown[DF_CLIP_SAME_FILM] = true;
	f->shown[DF_CLIP_VERSION] = true;
}

static void sets_find(dd_test* t, sets_fixture* f)
{
	DD_EXPECT(t, df_clip_links_find(&f->seen, true, NULL, 0, &f->links));
	df_clip_sets_find(&f->links, &f->memory, f->shown, &f->sets);
}

static void sets_close(sets_fixture* f)
{
	df_array_free(&f->seen);
	df_clip_links_free(&f->links);
	df_clip_sets_free(&f->sets);
	df_duplicate_memory_free(&f->memory);
}

static const df_clip_set* set_at(const sets_fixture* f, size_t i)
{
	return (const df_clip_set*)df_array_at(&f->sets.sets, i);
}

static const df_set_clip* member_clip(const sets_fixture* f, size_t set, uint32_t i)
{
	const df_set_member* m = (const df_set_member*)df_array_at(&f->sets.members, set_at(f, set)->first + i);
	return (const df_set_clip*)df_array_at(&f->links.clips, m->clip);
}

static uint32_t member_ms(const sets_fixture* f, size_t set, uint32_t i)
{
	return ((const df_set_member*)df_array_at(&f->sets.members, set_at(f, set)->first + i))->time_ms;
}

/* ---- Finding ------------------------------------------------------------------------------------------------- */

// Names and tags say nothing of what a clip shows, so clips are matched by their pictures alone; and until the files
// themselves have been compared, the page says so.
static void should_find_the_same_film_under_other_names(dd_test* t)
{
	sets_fixture f;
	sets_open(&f);
	(void)add_clip(&f.seen, "/v/beach.mp4", 1, 60, 0, 12, 0);
	(void)add_clip(&f.seen, "/v/holiday 7.mp4", 1, 60, 0, 12, 0);
	(void)add_clip(&f.seen, "/v/other.mp4", 2, 60, 0, 12, 0);
	add_clip(&f.seen, "/v/small.mp4", 3, 30, 0, 12, 0)->clip.size = 500;
	df_seen_clip* large = add_clip(&f.seen, "/v/large.mp4", 3, 30, 0, 12, 1);
	large->clip.width = 3840;
	large->clip.seconds = 31;
	sets_find(t, &f);
	if (DD_EXPECT(t, f.sets.sets.count == 2))
	{
		DD_EXPECT(t, set_at(&f, 0)->likeness == DF_CLIP_SAME_FILM && set_at(&f, 0)->unchecked);
		DD_EXPECT(t, !set_at(&f, 0)->pictures_differ && !set_at(&f, 0)->sizes_differ);
		DD_EXPECT(t, member_ms(&f, 0, 0) == member_ms(&f, 0, 1));
		DD_EXPECT(t, set_at(&f, 1)->likeness == DF_CLIP_VERSION && !set_at(&f, 1)->unchecked);
		DD_EXPECT(t, set_at(&f, 1)->pictures_differ && set_at(&f, 1)->sizes_differ && set_at(&f, 1)->lengths_differ);
		/* The largest picture leads. */
		DD_EXPECT(t, dd_string_eq(member_clip(&f, 1, 0)->path, df_cs("/v/large.mp4")));
	}

	/* The kinds are shown and hidden by themselves. */
	f.shown[DF_CLIP_VERSION] = false;
	df_clip_sets_find(&f.links, &f.memory, f.shown, &f.sets);
	DD_EXPECT(t, f.sets.sets.count == 1);
	sets_close(&f);
}

// "Exact same video" is a promise somebody deletes a file on: it holds only while the files' own video and sound agree,
// and what reads alike but is not the same is another version.
static void should_say_exact_only_of_the_same_video_and_sound(dd_test* t)
{
	sets_fixture f;
	sets_open(&f);
	(void)add_clip(&f.seen, "/v/a.mp4", 1, 60, 0, 12, 0);
	(void)add_clip(&f.seen, "/v/b.mp4", 1, 60, 0, 12, 0);
	df_duplicate_memory_set_content(&f.memory, df_cs("/v/a.mp4"), 1, 77);
	df_duplicate_memory_set_content(&f.memory, df_cs("/v/b.mp4"), 1, 77);
	sets_find(t, &f);
	DD_EXPECT(t, f.sets.sets.count == 1 && set_at(&f, 0)->likeness == DF_CLIP_SAME_FILM && !set_at(&f, 0)->unchecked);

	df_duplicate_memory_set_content(&f.memory, df_cs("/v/b.mp4"), 1, 78);
	df_clip_sets_find(&f.links, &f.memory, f.shown, &f.sets);
	DD_EXPECT(t, f.sets.sets.count == 1 && set_at(&f, 0)->likeness == DF_CLIP_VERSION && !set_at(&f, 0)->unchecked);

	/* A file changed since is read again. */
	df_duplicate_memory_set_content(&f.memory, df_cs("/v/b.mp4"), 2, 77);
	df_clip_sets_find(&f.links, &f.memory, f.shown, &f.sets);
	DD_EXPECT(t, f.sets.sets.count == 1 && set_at(&f, 0)->unchecked);
	sets_close(&f);
}

// A dark clip is like every other dark clip, and a black one like every black one: neither says they are one film.
static void should_not_take_dark_or_black_clips_for_one_film(dd_test* t)
{
	sets_fixture f;
	sets_open(&f);
	for (int32_t i = 0; i < 4; ++i)
	{
		char name[32];
		(void)snprintf(name, sizeof name, "/v/dark %d.mp4", i);
		df_seen_clip* c = add_clip(&f.seen, name, 1, 60, 0, 12, 0);
		for (uint32_t k = 0; k < c->look.count; ++k)
		{
			memset(c->look.frames[k].layout, i < 2 ? 0 : 20, sizeof c->look.frames[k].layout);
			c->look.frames[k].layout[i][k % DF_LOOK_GRID][0] = 24;
			c->look.frames[k].blank = i < 2;
		}
		c->clip.look_key = df_look_key(&c->look);
	}
	f.shown[DF_CLIP_CUT] = true;
	sets_find(t, &f);
	DD_EXPECT(t, f.sets.sets.count == 0);
	sets_close(&f);
}

// A is like B and B like C, while A and C are not: C is no part of A's set, however the clips are listed.
static void should_compare_every_clip_of_a_set_with_its_first(dd_test* t)
{
	sets_fixture f;
	sets_open(&f);
	add_clip(&f.seen, "/v/a.mp4", 1, 60, 0, 12, 0)->clip.size = 3000;
	add_clip(&f.seen, "/v/b.mp4", 1, 60, 0, 12, 3)->clip.size = 2000;
	add_clip(&f.seen, "/v/c.mp4", 1, 60, 0, 12, 6)->clip.size = 1000;
	sets_find(t, &f);
	DD_EXPECT(t, f.links.links.count == 2);
	DD_EXPECT(t, f.sets.sets.count == 1 && set_at(&f, 0)->count == 2);
	sets_close(&f);
}

// A part cut from a longer clip shows the same moments at one distance in time. A clip that stands still shows the same
// at any, so it is not one.
static void should_find_a_shorter_cut_only_when_asked(dd_test* t)
{
	sets_fixture f;
	sets_open(&f);
	(void)add_clip(&f.seen, "/v/whole.mp4", 1, 60, 0, 12, 0);
	(void)add_clip(&f.seen, "/v/part.mp4", 1, 25, 20000, 5, 1);
	df_seen_clip* still = add_clip(&f.seen, "/v/still.mp4", 5, 60, 0, 12, 0);
	df_seen_clip* also = add_clip(&f.seen, "/v/still too.mp4", 5, 30, 0, 12, 0);
	for (uint32_t i = 0; i < 12; ++i)
	{
		memcpy(still->look.frames[i].layout, still->look.frames[0].layout, sizeof still->look.frames[0].layout);
		memcpy(also->look.frames[i].layout, still->look.frames[0].layout, sizeof still->look.frames[0].layout);
	}
	sets_find(t, &f);
	DD_EXPECT(t, f.sets.sets.count == 0);
	f.shown[DF_CLIP_CUT] = true;
	df_clip_sets_find(&f.links, &f.memory, f.shown, &f.sets);
	if (DD_EXPECT(t, f.sets.sets.count == 1))
	{
		DD_EXPECT(t, set_at(&f, 0)->likeness == DF_CLIP_CUT && set_at(&f, 0)->lengths_differ);
		DD_EXPECT(t, dd_string_eq(member_clip(&f, 0, 0)->path, df_cs("/v/whole.mp4")));
		/* Both show the same moment, which the part reaches 20 seconds sooner. */
		DD_EXPECT(t, member_ms(&f, 0, 0) == member_ms(&f, 0, 1) + 20000u);
	}
	sets_close(&f);
}

// The page opens on a whole collection, so comparing every clip with every other takes moments and not minutes.
static void should_compare_a_whole_collection_in_moments(dd_test* t)
{
	sets_fixture f;
	sets_open(&f);
	for (uint32_t i = 0; i < 3000; ++i)
	{
		char name[32];
		(void)snprintf(name, sizeof name, "/v/%05u.mp4", (unsigned)i);
		(void)add_clip(&f.seen, name, i % 2990, 10 + (int32_t)(i % 2990 % 170), 0, 12, i >= 2990 ? 1 : 0);
	}
	const uint64_t before = df_now_ms();
	sets_find(t, &f);
	const uint64_t took = df_now_ms() - before;
	DD_EXPECT(t, f.sets.sets.count == 10);
	if (!DD_EXPECT(t, took < 15000)) /* unoptimized */
	{
		(void)fprintf(stderr, "%u ms\n", (unsigned)took);
	}
	sets_close(&f);
}

/* ---- What is remembered -------------------------------------------------------------------------------------- */

static void say_apart(sets_fixture* f, size_t i, bool apart)
{
	const df_clip_set* set = set_at(f, i);
	uint64_t looks[4];
	size_t n = 0;
	for (uint32_t k = 0; k < set->count && n < 4; ++k)
	{
		const df_set_member* m = (const df_set_member*)df_array_at(&f->sets.members, set->first + k);
		looks[n++] = ((const df_set_clip*)df_array_at(&f->links.clips, m->clip))->look_key;
	}
	df_duplicate_memory_set_apart(&f->memory, (dd_view_u64){looks, n}, apart);
}

// Not duplicates is an answer for good: it holds after the program starts again, and after the clips are renamed and
// tagged. One more copy than was answered for is asked about.
static void should_keep_what_is_not_a_duplicate(dd_test* t)
{
	uint8_t folder_buf[DF_PATH_CAP];
	uint8_t path_buf[DF_PATH_CAP];
	const dd_string folder = df_test_temps_next_folder(df_cs("apart"), dd_slice_of(folder_buf, sizeof folder_buf));
	(void)sys_dir_create_chain(folder, NULL);
	const dd_string path = df_path_combine(folder, df_cs("choices.txt"), dd_slice_of(path_buf, sizeof path_buf));

	sets_fixture f;
	sets_open(&f);
	df_duplicate_memory_load(&f.memory, path);
	(void)add_clip(&f.seen, "/v/a.mp4", 1, 60, 0, 12, 0);
	(void)add_clip(&f.seen, "/v/b.mp4", 1, 60, 0, 12, 0);
	(void)add_clip(&f.seen, "/v/c.mp4", 2, 60, 0, 12, 0);
	(void)add_clip(&f.seen, "/v/d.mp4", 2, 60, 0, 12, 1);
	df_duplicate_memory_set_content(&f.memory, df_cs("/v/a.mp4"), 1, 77);
	sets_find(t, &f);
	if (DD_EXPECT(t, f.sets.sets.count == 2))
	{
		say_apart(&f, 0, true);
		say_apart(&f, 0, false); /* and thought better of it */
		sets_find(t, &f);
		DD_EXPECT(t, f.sets.sets.count == 2);
		say_apart(&f, 0, true);
		say_apart(&f, 1, true);
	}
	df_duplicate_memory_set_combined(&f.memory, UINT64_C(0xFEDCBA9876543210));
	DD_EXPECT(t, !df_duplicate_memory_is_combined(&f.memory, 1));
	DD_EXPECT(t, df_duplicate_memory_save(&f.memory));
	sets_close(&f);

	sets_open(&f);
	df_duplicate_memory_load(&f.memory, path);
	DD_EXPECT(t, df_duplicate_memory_content(&f.memory, df_cs("/v/a.mp4"), 1) == 77);
	DD_EXPECT(t, df_duplicate_memory_is_combined(&f.memory, UINT64_C(0xFEDCBA9876543210)));
	(void)add_clip(&f.seen, "/w/renamed.mp4", 1, 60, 0, 12, 0);
	add_clip(&f.seen, "/w/tagged.mp4", 1, 60, 0, 12, 0)->clip.modified = 9;
	(void)add_clip(&f.seen, "/v/c.mp4", 2, 60, 0, 12, 0);
	(void)add_clip(&f.seen, "/v/d.mp4", 2, 60, 0, 12, 1);
	sets_find(t, &f);
	DD_EXPECT(t, f.sets.sets.count == 0);
	(void)add_clip(&f.seen, "/w/third.mp4", 1, 60, 0, 12, 0);
	sets_find(t, &f);
	DD_EXPECT(t, f.sets.sets.count == 1 && set_at(&f, 0)->count == 3);
	sets_close(&f);
}

static bool stop_at_once(void* ctx)
{
	(void)ctx;
	return false;
}

// The film is what a file holds beside its name and tags: a copy with other tags is the same, and one other frame is not.
static void should_know_the_same_film_in_two_files(dd_test* t)
{
	uint8_t folder_buf[DF_PATH_CAP];
	uint8_t path_buf[DF_PATH_CAP];
	dd_string path = {NULL, 0};
	const dd_string folder = df_test_temps_next_folder(df_cs("content"), dd_slice_of(folder_buf, sizeof folder_buf));
	(void)sys_dir_create_chain(folder, NULL);
	const df_test_scene scenes[][2] = {{{0xc02020, 0xc02020}, {0x2030c0, 0x2030c0}},
	                                   {{0xc02020, 0xc02020}, {0x2030c0, 0x2030c1}}};
	uint64_t keys[3] = {0};
	for (size_t i = 0; i < 3; ++i)
	{
		static const char* const names[] = {"one.avi", "two.avi", "three.avi"};
		path = df_path_combine(folder, df_cs(names[i]), dd_slice_of(path_buf, sizeof path_buf));
		df_array bytes;
		df_array_init(&bytes, sizeof(uint8_t));
		DD_EXPECT_OK(t, df_make_test_clip(scenes[i / 2], 2, &bytes));
		if (i == 1)
		{
			/* What follows the film, as a tag written after it. */
			static const uint8_t junk[] = {'J', 'U', 'N', 'K', 4, 0, 0, 0, 1, 2, 3, 4};
			DD_EXPECT_OK(t, df_array_append(&bytes, dd_view_of(junk, sizeof junk)));
		}
		DD_EXPECT(t, df_test_write_file(path, df_array_bytes(&bytes)));
		df_array_free(&bytes);
		keys[i] = df_av_content_key(path, NULL, NULL);
	}
	DD_EXPECT(t, keys[0] != 0 && keys[0] == keys[1]);
	DD_EXPECT(t, keys[2] != 0 && keys[0] != keys[2]);
	DD_EXPECT(t, df_av_content_key(path, stop_at_once, NULL) == 0);
}

// Another program puts its key frames elsewhere, so hardly a frame of the two is of the same moment. In a film that
// holds still between them the nearest in time are alike, and that is enough; another film's are not.
static void should_find_a_copy_with_key_frames_at_other_moments(dd_test* t)
{
	sets_fixture f;
	sets_open(&f);
	df_seen_clip* clips[3];
	(void)add_clip(&f.seen, "/v/film.mp4", 1, 60, 0, 12, 0);
	(void)add_clip(&f.seen, "/v/saved-again.mp4", 1, 60, 0, 12, 0);
	(void)add_clip(&f.seen, "/v/another.mp4", 2, 60, 0, 12, 0);
	for (size_t i = 0; i < 3; ++i)
	{
		clips[i] = (df_seen_clip*)df_array_at(&f.seen, i);
		for (uint32_t k = 0; k < clips[i]->look.count; ++k)
		{
			const df_look_frame scene = film_frame(i < 2 ? 1u : 2u, k / 3u * 1000u, 0, i == 1 ? 2 : 0);
			clips[i]->look.frames[k] = scene;
			/* The first is of the same moment in both, as a clip's first always is. */
			clips[i]->look.frames[k].time_ms = k * 5000u + (i == 1 && k > 0 ? 1200u : 0u);
		}
	}
	sets_find(t, &f);
	if (DD_EXPECT(t, f.sets.sets.count == 1))
	{
		DD_EXPECT(t, set_at(&f, 0)->count == 2);
	}
	sets_close(&f);
}

static const dd_test_case duplicates_cases[] = {
	{"Should find the same film under other names", should_find_the_same_film_under_other_names},
	{"Should say exact only of the same video and sound", should_say_exact_only_of_the_same_video_and_sound},
	{"Should not take dark or black clips for one film", should_not_take_dark_or_black_clips_for_one_film},
	{"Should compare every clip of a set with its first", should_compare_every_clip_of_a_set_with_its_first},
	{"Should find a shorter cut only when asked", should_find_a_shorter_cut_only_when_asked},
	{"Should find a copy with key frames at other moments", should_find_a_copy_with_key_frames_at_other_moments},
	{"Should compare a whole collection in moments", should_compare_a_whole_collection_in_moments},
	{"Should keep what is not a duplicate", should_keep_what_is_not_a_duplicate},
	{"Should know the same film in two files", should_know_the_same_film_in_two_files},
};

const dd_test_suite df_test_duplicates_suite = {
	"duplicates",
	duplicates_cases,
	sizeof duplicates_cases / sizeof duplicates_cases[0],
};
