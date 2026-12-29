// This file is part of the Diffractor photo and video organizer
// Copyright 2026  Zac Walker
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Purpose: Finds the clips of the collection that are the same film. Three passes over the frames model_looks.c keeps
// compare the clips of one length, frame by frame; then, for the shorter cuts, every frame with those as light as it.
// The limits were set on a collection of 6,900 clips, where the same film saved twice was under 3 and nothing else
// came near it.

#include "model_duplicates.h"

#include "app_util.h"
#include "model_index.h"
#include "model_items.h"

#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum
{
	GRID_VALUES = DF_LOOK_GRID * DF_LOOK_GRID * 3,
	SAME_LENGTH_SECONDS = 2, /* another program's copy rounds its length, or drops a last frame */
	SAME_MOMENT_MS = 300,
	LEAST_MOMENTS = 3, /* that a cut has to share, or a clip read at other moments by itself */
	COARSE = 6,
	COARSE_VALUES = COARSE * COARSE * 3,
	MEMORY_MAX_BYTES = 16 * 1024 * 1024
};

/* On the bytes' own scale, 0 to 255: the root mean square difference of the frames' grids. */
static const double VERSION_LIMIT = 3.0;
static const double CUT_LIMIT = 4.0;
/* A frame has to hold this much more light and shade than two are let differ by, or anything dark is alike. */
static const double LEAST_CONTRAST = 10.0;
/* Two programs that save one film put its key frames at other moments, so few of the frames read may be of the same: then
   each has to be this like the nearest in time of the other clip, in a film with this much light and shade. */
static const double NEAREST_LIMIT = 10.0;
static const double NEAREST_CONTRAST = 25.0;

void df_clip_links_init(df_clip_links* self)
{
	df_array_init(&self->clips, sizeof(df_set_clip));
	df_array_init(&self->links, sizeof(df_clip_link));
	self->compared = 0;
	self->has_cuts = false;
}

void df_clip_links_free(df_clip_links* self)
{
	df_array_free(&self->clips);
	df_array_free(&self->links);
}

void df_clip_sets_init(df_clip_sets* self)
{
	df_array_init(&self->sets, sizeof(df_clip_set));
	df_array_init(&self->members, sizeof(df_set_member));
}

void df_clip_sets_free(df_clip_sets* self)
{
	df_array_free(&self->sets);
	df_array_free(&self->members);
}

uint64_t df_look_key(const df_look_clip* look)
{
	df_array bytes;
	df_array_init(&bytes, sizeof(uint8_t));
	(void)df_look_pack(look, &bytes);
	const uint64_t key = df_hash_bytes(df_array_bytes(&bytes));
	df_array_free(&bytes);
	return key;
}

/* ---- Gathering ----------------------------------------------------------------------------------------------- */

static void visit_seen(void* ctx, dd_string path, const df_index_file* file, bool video)
{
	df_array* out = (df_array*)ctx;
	if (!video)
	{
		return;
	}
	df_seen_clip* seen = (df_seen_clip*)df_array_push(out);
	if (seen == NULL)
	{
		return;
	}
	seen->clip = (df_set_clip){.path = path,
	                           .modified = file->file_modified,
	                           .size = file->size,
	                           .seconds = file->metadata.duration,
	                           .width = file->metadata.width,
	                           .height = file->metadata.height};
}

static int32_t cmp_seen_path(void* ctx, const void* a, const void* b)
{
	(void)ctx;
	return txt_icmp(((const df_seen_clip*)a)->clip.path, ((const df_seen_clip*)b)->clip.path);
}

void df_seen_clips_gather(df_index_state* index, df_array* out)
{
	df_array_clear(out);
	df_index_state_visit_collection_pictures(index, false, true, visit_seen, out);
	size_t kept = 0;
	for (size_t i = 0; i < out->count; ++i)
	{
		df_seen_clip* seen = (df_seen_clip*)df_array_at(out, i);
		if (df_looks_find(index->looks, seen->clip.path, &seen->look) && seen->look.has_layout && seen->look.count > 0)
		{
			seen->clip.look_key = df_look_key(&seen->look);
			if (kept != i)
			{
				*(df_seen_clip*)df_array_at(out, kept) = *seen;
			}
			++kept;
		}
	}
	df_array_remove_range(out, kept, out->count - kept);
	(void)df_array_sort(out, cmp_seen_path, NULL);
}

/* ---- Comparing ----------------------------------------------------------------------------------------------- */

/* The sum of the squared differences of two frames' grids. */
static uint32_t grid_difference(const df_look_frame* a, const df_look_frame* b)
{
	const uint8_t* pa = &a->layout[0][0][0];
	const uint8_t* pb = &b->layout[0][0][0];
	uint32_t sum = 0;
	for (int32_t i = 0; i < GRID_VALUES; ++i)
	{
		const int32_t d = (int32_t)pa[i] - (int32_t)pb[i];
		sum += (uint32_t)(d * d);
	}
	return sum;
}

/* How much light and shade a frame's grid holds, as the variance of its lightness. */
static double grid_variance(const df_look_frame* f)
{
	double sum = 0.0;
	double squares = 0.0;
	const double cells = DF_LOOK_GRID * DF_LOOK_GRID;
	for (int32_t y = 0; y < DF_LOOK_GRID; ++y)
	{
		for (int32_t x = 0; x < DF_LOOK_GRID; ++x)
		{
			const double v = f->layout[y][x][0];
			sum += v;
			squares += v * v;
		}
	}
	return squares / cells - (sum / cells) * (sum / cells);
}

static bool is_all_blank(const df_look_clip* clip)
{
	for (uint32_t i = 0; i < clip->count; ++i)
	{
		if (!clip->frames[i].blank)
		{
			return false;
		}
	}
	return true;
}

static void add_moment(df_clip_link* link, const df_look_frame* a, const df_look_frame* b)
{
	if (link->count < DF_LOOK_FRAMES)
	{
		link->a_ms[link->count] = a->time_ms;
		link->b_ms[link->count] = b->time_ms;
		++link->count;
	}
}

/* Whether the pairs of frames given are of one film, and holds enough to tell by; the moments go in link. */
static bool frames_agree(const df_look_clip* a, const df_look_clip* b, const uint8_t* of_a, const uint8_t* of_b,
                         uint32_t pairs, df_clip_link* link)
{
	const double limit = VERSION_LIMIT * VERSION_LIMIT * GRID_VALUES * pairs;
	double sum = 0.0;
	double variance = 0.0;
	uint32_t seen = 0;
	for (uint32_t i = 0; i < pairs; ++i)
	{
		const df_look_frame* fa = &a->frames[of_a[i]];
		const df_look_frame* fb = &b->frames[of_b[i]];
		sum += grid_difference(fa, fb);
		if (sum >= limit)
		{
			return false;
		}
		if (!fa->blank && !fb->blank)
		{
			variance += grid_variance(fa);
			++seen;
		}
	}
	if (seen == 0 || variance < LEAST_CONTRAST * LEAST_CONTRAST * seen)
	{
		return false;
	}
	link->count = 0;
	for (uint32_t i = 0; i < pairs; ++i)
	{
		const df_look_frame* fa = &a->frames[of_a[i]];
		const df_look_frame* fb = &b->frames[of_b[i]];
		if (!fa->blank && !fb->blank)
		{
			add_moment(link, fa, fb);
		}
	}
	return true;
}

/* Whether every frame of a is like the one of b nearest to it in time. */
static bool nearest_agree(const df_look_clip* a, const df_look_clip* b)
{
	double sum = 0.0;
	double variance = 0.0;
	for (uint32_t i = 0; i < a->count; ++i)
	{
		const df_look_frame* f = &a->frames[i];
		const df_look_frame* nearest = NULL;
		uint32_t nearest_off = UINT32_MAX;
		for (uint32_t j = 0; j < b->count; ++j)
		{
			const uint32_t at = b->frames[j].time_ms;
			const uint32_t off = at > f->time_ms ? at - f->time_ms : f->time_ms - at;
			if (off < nearest_off)
			{
				nearest_off = off;
				nearest = &b->frames[j];
			}
		}
		if (nearest == NULL)
		{
			return false;
		}
		sum += sqrt((double)grid_difference(f, nearest) / GRID_VALUES);
		variance += grid_variance(f);
		if (sum >= NEAREST_LIMIT * a->count)
		{
			return false;
		}
	}
	return variance >= NEAREST_CONTRAST * NEAREST_CONTRAST * a->count;
}

/* Whether two clips of one length are one film: by their frames in order where both have as many, or by those read at the
   same moments, which all have to agree. */
static bool is_version(const df_look_clip* a, const df_look_clip* b, df_clip_link* link)
{
	uint8_t of_a[DF_LOOK_FRAMES];
	uint8_t of_b[DF_LOOK_FRAMES];
	if (a->count == b->count)
	{
		for (uint32_t i = 0; i < a->count; ++i)
		{
			of_a[i] = (uint8_t)i;
			of_b[i] = (uint8_t)i;
		}
		if (frames_agree(a, b, of_a, of_b, a->count, link))
		{
			return true;
		}
	}
	uint32_t pairs = 0;
	uint32_t j = 0;
	for (uint32_t i = 0; i < a->count; ++i)
	{
		const int64_t at = a->frames[i].time_ms;
		while (j < b->count && (int64_t)b->frames[j].time_ms < at - SAME_MOMENT_MS)
		{
			++j;
		}
		if (j < b->count && (int64_t)b->frames[j].time_ms <= at + SAME_MOMENT_MS)
		{
			of_a[pairs] = (uint8_t)i;
			of_b[pairs] = (uint8_t)j;
			++pairs;
			++j;
		}
	}
	const uint32_t fewest = a->count < b->count ? a->count : b->count;
	return pairs > 0 && frames_agree(a, b, of_a, of_b, pairs, link) &&
	       ((pairs >= LEAST_MOMENTS && pairs * 2u >= fewest) || (nearest_agree(a, b) && nearest_agree(b, a)));
}

/* ---- Shorter cuts -------------------------------------------------------------------------------------------- */

/* A frame as the cuts are looked for by: its light and color in 6 by 6 parts, and the means that rule most out. */
typedef struct cut_frame
{
	uint32_t clip;
	uint32_t time_ms;
	int32_t mean[3];
	uint8_t cells[COARSE_VALUES];
} cut_frame;

typedef struct cut_hit
{
	uint32_t whole; /* the longer clip */
	uint32_t part;
	int32_t offset_ms; /* the part's beginning on the whole's timeline */
	uint32_t whole_frame;
	uint32_t part_frame;
} cut_hit;

static void add_cut_frames(const df_seen_clip* seen, uint32_t clip, df_array* out)
{
	for (uint32_t f = 0; f < seen->look.count; ++f)
	{
		const df_look_frame* frame = &seen->look.frames[f];
		if (frame->blank || grid_variance(frame) < LEAST_CONTRAST * LEAST_CONTRAST)
		{
			continue;
		}
		cut_frame* c = (cut_frame*)df_array_push(out);
		if (c == NULL)
		{
			return;
		}
		memset(c, 0, sizeof *c);
		c->clip = clip;
		c->time_ms = frame->time_ms;
		enum
		{
			PER = DF_LOOK_GRID / COARSE
		};
		for (int32_t i = 0; i < COARSE_VALUES; ++i)
		{
			const int32_t row = i / (COARSE * 3);
			const int32_t col = i / 3 % COARSE;
			int32_t sum = 0;
			for (int32_t k = 0; k < PER * PER; ++k)
			{
				sum += frame->layout[row * PER + k / PER][col * PER + k % PER][i % 3];
			}
			c->cells[i] = (uint8_t)((sum + PER * PER / 2) / (PER * PER));
			c->mean[i % 3] += c->cells[i];
		}
		for (int32_t k = 0; k < 3; ++k)
		{
			c->mean[k] /= COARSE * COARSE;
		}
	}
}

static uint32_t coarse_difference(const cut_frame* a, const cut_frame* b, uint32_t limit)
{
	uint32_t sum = 0;
	for (int32_t i = 0; i < COARSE_VALUES; i += COARSE * 3)
	{
		for (int32_t k = i; k < i + COARSE * 3; ++k)
		{
			const int32_t d = (int32_t)a->cells[k] - (int32_t)b->cells[k];
			sum += (uint32_t)(d * d);
		}
		if (sum >= limit)
		{
			break;
		}
	}
	return sum;
}

static int32_t cmp_cut_frame(void* ctx, const void* a, const void* b)
{
	(void)ctx;
	const cut_frame* l = (const cut_frame*)a;
	const cut_frame* r = (const cut_frame*)b;
	if (l->mean[0] != r->mean[0])
	{
		return l->mean[0] < r->mean[0] ? -1 : 1;
	}
	if (l->clip != r->clip)
	{
		return l->clip < r->clip ? -1 : 1;
	}
	return l->time_ms < r->time_ms ? -1 : l->time_ms > r->time_ms ? 1 : 0;
}

static int32_t cmp_cut_hit(void* ctx, const void* a, const void* b)
{
	(void)ctx;
	const cut_hit* l = (const cut_hit*)a;
	const cut_hit* r = (const cut_hit*)b;
	if (l->whole != r->whole)
	{
		return l->whole < r->whole ? -1 : 1;
	}
	if (l->part != r->part)
	{
		return l->part < r->part ? -1 : 1;
	}
	if (l->offset_ms != r->offset_ms)
	{
		return l->offset_ms < r->offset_ms ? -1 : 1;
	}
	return l->part_frame < r->part_frame ? -1 : l->part_frame > r->part_frame ? 1 : 0;
}

/* Whether the hits, all of one pair of clips at one offset, are enough moments that also differ among themselves: a
   clip that stands still is alike at any offset. */
static bool hits_are_a_cut(const df_array* frames, const cut_hit* hits, size_t count, df_clip_link* link)
{
	const uint32_t moved = (uint32_t)(4.0 * CUT_LIMIT * CUT_LIMIT * COARSE_VALUES);
	uint32_t kept[DF_LOOK_FRAMES];
	uint32_t distinct = 0;
	link->count = 0;
	for (size_t i = 0; i < count && link->count < DF_LOOK_FRAMES; ++i)
	{
		const cut_frame* part = (const cut_frame*)df_array_at(frames, hits[i].part_frame);
		const cut_frame* whole = (const cut_frame*)df_array_at(frames, hits[i].whole_frame);
		bool is_new = true;
		for (uint32_t k = 0; k < distinct && is_new; ++k)
		{
			is_new = coarse_difference(part, (const cut_frame*)df_array_at(frames, kept[k]), moved) >= moved;
		}
		if (is_new)
		{
			kept[distinct++] = hits[i].part_frame;
			const bool whole_first = hits[i].whole < hits[i].part;
			link->a_ms[link->count] = whole_first ? whole->time_ms : part->time_ms;
			link->b_ms[link->count] = whole_first ? part->time_ms : whole->time_ms;
			++link->count;
		}
	}
	return distinct >= LEAST_MOMENTS;
}

static bool find_cuts(const df_array* seen, const df_cancel* cancel, uint32_t cancel_gen, df_array* links)
{
	df_array frames;
	df_array hits;
	df_array_init(&frames, sizeof(cut_frame));
	df_array_init(&hits, sizeof(cut_hit));
	for (size_t i = 0; i < seen->count; ++i)
	{
		add_cut_frames((const df_seen_clip*)df_array_at(seen, i), (uint32_t)i, &frames);
	}
	(void)df_array_sort(&frames, cmp_cut_frame, NULL);

	/* The mean of 36 differences is at most their root mean square over the three channels, times the root of 3. */
	const int32_t reach = (int32_t)(CUT_LIMIT * 1.7321) + 1;
	const uint32_t limit = (uint32_t)(CUT_LIMIT * CUT_LIMIT * COARSE_VALUES);
	bool going = true;
	for (size_t i = 0; i < frames.count && going; ++i)
	{
		const cut_frame* a = (const cut_frame*)df_array_at(&frames, i);
		const df_seen_clip* sa = (const df_seen_clip*)df_array_at(seen, a->clip);
		for (size_t j = i + 1; j < frames.count; ++j)
		{
			const cut_frame* b = (const cut_frame*)df_array_at(&frames, j);
			if (b->mean[0] - a->mean[0] > reach)
			{
				break;
			}
			if (a->clip == b->clip || b->mean[1] - a->mean[1] > reach || a->mean[1] - b->mean[1] > reach ||
			    b->mean[2] - a->mean[2] > reach || a->mean[2] - b->mean[2] > reach)
			{
				continue;
			}
			const df_seen_clip* sb = (const df_seen_clip*)df_array_at(seen, b->clip);
			const int32_t longer = sa->clip.seconds - sb->clip.seconds;
			if ((longer <= SAME_LENGTH_SECONDS && longer >= -SAME_LENGTH_SECONDS) ||
			    coarse_difference(a, b, limit) >= limit)
			{
				continue;
			}
			const bool a_whole = longer > 0;
			const cut_frame* whole = a_whole ? a : b;
			const cut_frame* part = a_whole ? b : a;
			cut_hit* hit = (cut_hit*)df_array_push(&hits);
			if (hit != NULL)
			{
				*hit = (cut_hit){whole->clip, part->clip, (int32_t)whole->time_ms - (int32_t)part->time_ms,
				                 (uint32_t)(a_whole ? i : j), (uint32_t)(a_whole ? j : i)};
			}
		}
		going = (i & 255u) != 0 || cancel == NULL || !df_cancelled(cancel, cancel_gen);
	}

	(void)df_array_sort(&hits, cmp_cut_hit, NULL);
	const cut_hit* h = (const cut_hit*)hits.p;
	for (size_t i = 0; i < hits.count && going;)
	{
		size_t pair_end = i;
		while (pair_end < hits.count && h[pair_end].whole == h[i].whole && h[pair_end].part == h[i].part)
		{
			++pair_end;
		}
		df_clip_link link;
		memset(&link, 0, sizeof link);
		link.a = h[i].whole < h[i].part ? h[i].whole : h[i].part;
		link.b = h[i].whole < h[i].part ? h[i].part : h[i].whole;
		link.cut = true;
		for (size_t from = i, to = i; from < pair_end; ++from)
		{
			while (to < pair_end && h[to].offset_ms <= h[from].offset_ms + SAME_MOMENT_MS)
			{
				++to;
			}
			if (to - from >= LEAST_MOMENTS && hits_are_a_cut(&frames, h + from, to - from, &link))
			{
				(void)df_array_append(links, dd_view_of(&link, sizeof link));
				break;
			}
		}
		i = pair_end;
	}
	df_array_free(&frames);
	df_array_free(&hits);
	return going;
}

/* ---- Every pair ---------------------------------------------------------------------------------------------- */

typedef struct by_length
{
	int32_t seconds;
	uint32_t clip;
} by_length;

static int32_t cmp_by_length(void* ctx, const void* a, const void* b)
{
	(void)ctx;
	const by_length* l = (const by_length*)a;
	const by_length* r = (const by_length*)b;
	return l->seconds != r->seconds ? (l->seconds < r->seconds ? -1 : 1)
	       : l->clip != r->clip     ? (l->clip < r->clip ? -1 : 1)
	                                : 0;
}

/* Keeps the clips with a link, and names them in the links by where they now are. */
static void keep_linked(const df_array* seen, df_clip_links* out)
{
	df_hash moved;
	df_hash_init(&moved);
	for (size_t i = 0; i < out->links.count; ++i)
	{
		df_clip_link* link = (df_clip_link*)df_array_at(&out->links, i);
		uint32_t* const ends[] = {&link->a, &link->b};
		for (size_t e = 0; e < 2; ++e)
		{
			uint64_t at = 0;
			if (!df_hash_get(&moved, (uint64_t)*ends[e] + 1u, &at))
			{
				at = out->clips.count;
				const df_seen_clip* clip = (const df_seen_clip*)df_array_at(seen, *ends[e]);
				(void)df_array_append(&out->clips, dd_view_of(&clip->clip, sizeof clip->clip));
				(void)df_hash_put(&moved, (uint64_t)*ends[e] + 1u, at);
			}
			*ends[e] = (uint32_t)at;
		}
	}
	df_hash_free(&moved);
}

bool df_clip_links_find(const df_array* seen, bool cuts, const df_cancel* cancel, uint32_t cancel_gen,
                        df_clip_links* out)
{
	df_array_clear(&out->clips);
	df_array_clear(&out->links);
	out->compared = (uint32_t)seen->count;
	out->has_cuts = cuts;

	df_array order;
	df_array_init(&order, sizeof(by_length));
	for (size_t i = 0; i < seen->count; ++i)
	{
		const by_length entry = {((const df_seen_clip*)df_array_at(seen, i))->clip.seconds, (uint32_t)i};
		(void)df_array_append(&order, dd_view_of(&entry, sizeof entry));
	}
	(void)df_array_sort(&order, cmp_by_length, NULL);

	bool going = true;
	for (size_t i = 0; i < order.count && going; ++i)
	{
		const by_length* first = (const by_length*)df_array_at(&order, i);
		for (size_t j = i + 1; j < order.count; ++j)
		{
			const by_length* second = (const by_length*)df_array_at(&order, j);
			if (second->seconds - first->seconds > SAME_LENGTH_SECONDS)
			{
				break;
			}
			df_clip_link link;
			memset(&link, 0, sizeof link);
			link.a = first->clip < second->clip ? first->clip : second->clip;
			link.b = first->clip < second->clip ? second->clip : first->clip;
			const df_seen_clip* a = (const df_seen_clip*)df_array_at(seen, link.a);
			const df_seen_clip* b = (const df_seen_clip*)df_array_at(seen, link.b);
			link.alike = a->clip.look_key == b->clip.look_key && a->clip.width == b->clip.width &&
			             a->clip.height == b->clip.height;
			link.version = is_version(&a->look, &b->look, &link);
			if (link.alike && link.count == 0)
			{
				const bool blank = is_all_blank(&a->look);
				for (uint32_t f = 0; f < a->look.count && f < b->look.count; ++f)
				{
					if (blank || !a->look.frames[f].blank)
					{
						add_moment(&link, &a->look.frames[f], &b->look.frames[f]);
					}
				}
			}
			if (link.alike || link.version)
			{
				(void)df_array_append(&out->links, dd_view_of(&link, sizeof link));
			}
		}
		going = cancel == NULL || !df_cancelled(cancel, cancel_gen);
	}
	df_array_free(&order);
	going = going && (!cuts || find_cuts(seen, cancel, cancel_gen, &out->links));
	keep_linked(seen, out);
	return going;
}

/* ---- What is remembered -------------------------------------------------------------------------------------- */

/* Two clips that are not duplicates, by their looks. copies is 0, or, where both looks are the same, how many clips
   were said to be apart: one more of them is asked about again. */
typedef struct apart_pair
{
	uint64_t a; /* a <= b */
	uint64_t b;
	uint32_t copies;
} apart_pair;

typedef struct file_content
{
	uint64_t file; /* df_item_key(path) */
	int64_t modified;
	uint64_t content;
} file_content;

void df_duplicate_memory_init(df_duplicate_memory* self)
{
	memset(self, 0, sizeof *self);
	df_array_init(&self->apart, sizeof(apart_pair));
	df_array_init(&self->content, sizeof(file_content));
	df_array_init(&self->combined, sizeof(uint64_t));
	df_hash_init(&self->by_file);
}

void df_duplicate_memory_free(df_duplicate_memory* self)
{
	df_array_free(&self->apart);
	df_array_free(&self->content);
	df_array_free(&self->combined);
	df_hash_free(&self->by_file);
}

static void put_content(df_duplicate_memory* self, uint64_t file, int64_t modified, uint64_t content)
{
	const file_content entry = {file, modified, content};
	uint64_t at = 0;
	if (df_hash_get(&self->by_file, file, &at))
	{
		*(file_content*)df_array_at(&self->content, (size_t)at) = entry;
	}
	else if (df_hash_put(&self->by_file, file, self->content.count) == DD_OK &&
	         df_array_append(&self->content, dd_view_of(&entry, sizeof entry)) != DD_OK)
	{
		(void)df_hash_remove(&self->by_file, file);
	}
}

static void put_apart(df_duplicate_memory* self, uint64_t a, uint64_t b, uint32_t copies)
{
	const apart_pair pair = {a < b ? a : b, a < b ? b : a, copies};
	for (size_t i = 0; i < self->apart.count; ++i)
	{
		apart_pair* held = (apart_pair*)df_array_at(&self->apart, i);
		if (held->a == pair.a && held->b == pair.b)
		{
			held->copies = held->copies > copies ? held->copies : copies;
			return;
		}
	}
	(void)df_array_append(&self->apart, dd_view_of(&pair, sizeof pair));
}

void df_duplicate_memory_set_content(df_duplicate_memory* self, dd_string path, int64_t modified, uint64_t content)
{
	put_content(self, df_item_key(path), modified, content);
}

uint64_t df_duplicate_memory_content(const df_duplicate_memory* self, dd_string path, int64_t modified)
{
	uint64_t at = 0;
	if (!df_hash_get(&self->by_file, df_item_key(path), &at))
	{
		return 0;
	}
	const file_content* held = (const file_content*)df_array_at(&self->content, (size_t)at);
	return held->modified == modified ? held->content : 0;
}

bool df_duplicate_memory_is_combined(const df_duplicate_memory* self, uint64_t key)
{
	const uint64_t* p = (const uint64_t*)self->combined.p;
	for (size_t i = 0; i < self->combined.count; ++i)
	{
		if (p[i] == key)
		{
			return true;
		}
	}
	return false;
}

void df_duplicate_memory_set_combined(df_duplicate_memory* self, uint64_t key)
{
	if (!df_duplicate_memory_is_combined(self, key))
	{
		(void)df_array_append(&self->combined, dd_view_of(&key, sizeof key));
	}
}

/* The number text begins with, moving text past it; false where there is none. */
static bool take_number(const char** text, int base, uint64_t* out)
{
	char* end = NULL;
	*out = strtoull(*text, &end, base);
	const bool found = end != *text;
	*text = end;
	return found;
}

/* One line of the file: "apart look look copies", "content file modified content", or "combined set". */
static void read_memory_line(df_duplicate_memory* self, const char* line)
{
	static const char apart[] = "apart ";
	static const char content[] = "content ";
	static const char combined[] = "combined ";
	uint64_t a = 0;
	uint64_t b = 0;
	uint64_t n = 0;
	if (strncmp(line, apart, sizeof apart - 1) == 0)
	{
		line += sizeof apart - 1;
		if (take_number(&line, 16, &a) && take_number(&line, 16, &b) && take_number(&line, 10, &n))
		{
			put_apart(self, a, b, n < UINT32_MAX ? (uint32_t)n : UINT32_MAX);
		}
	}
	else if (strncmp(line, content, sizeof content - 1) == 0)
	{
		line += sizeof content - 1;
		if (take_number(&line, 16, &a) && take_number(&line, 10, &n) && take_number(&line, 16, &b) && a != 0)
		{
			put_content(self, a, (int64_t)n, b);
		}
	}
	else if (strncmp(line, combined, sizeof combined - 1) == 0)
	{
		line += sizeof combined - 1;
		if (take_number(&line, 16, &a))
		{
			df_duplicate_memory_set_combined(self, a);
		}
	}
}

void df_duplicate_memory_load(df_duplicate_memory* self, dd_string path)
{
	df_array_clear(&self->apart);
	df_array_clear(&self->content);
	df_array_clear(&self->combined);
	df_hash_clear(&self->by_file);
	self->path = df_intern(path);
	df_array bytes;
	df_array_init(&bytes, sizeof(uint8_t));
	if (path.len > 0 && df_read_text_file(path, MEMORY_MAX_BYTES, &bytes) == DD_OK)
	{
		const dd_view_u8 text = df_array_bytes(&bytes);
		for (size_t from = 0; from < text.len;)
		{
			char line[128];
			size_t len = 0;
			while (from < text.len && text.p[from] != '\n')
			{
				if (len + 1 < sizeof line)
				{
					line[len++] = (char)text.p[from];
				}
				++from;
			}
			++from;
			line[len] = '\0';
			read_memory_line(self, line);
		}
	}
	df_array_free(&bytes);
}

static void append_line(df_array* out, const char* line, int32_t len)
{
	if (len > 0)
	{
		(void)df_array_append(out, dd_view_of(line, (size_t)len));
	}
}

bool df_duplicate_memory_save(const df_duplicate_memory* self)
{
	if (self->path.len == 0)
	{
		return true;
	}
	df_array bytes;
	df_array_init(&bytes, sizeof(uint8_t));
	char line[128];
	for (size_t i = 0; i < self->apart.count; ++i)
	{
		const apart_pair* p = (const apart_pair*)df_array_at(&self->apart, i);
		append_line(&bytes, line,
		            snprintf(line, sizeof line, "apart %016" PRIx64 " %016" PRIx64 " %" PRIu32 "\n", p->a, p->b,
		                     p->copies));
	}
	for (size_t i = 0; i < self->content.count; ++i)
	{
		const file_content* c = (const file_content*)df_array_at(&self->content, i);
		append_line(&bytes, line,
		            snprintf(line, sizeof line, "content %016" PRIx64 " %" PRId64 " %016" PRIx64 "\n", c->file,
		                     c->modified, c->content));
	}
	for (size_t i = 0; i < self->combined.count; ++i)
	{
		append_line(&bytes, line,
		            snprintf(line, sizeof line, "combined %016" PRIx64 "\n",
		                     *(const uint64_t*)df_array_at(&self->combined, i)));
	}
	char err[DF_LINE_CAP];
	const dd_string failed = df_save_file_replacing(self->path, df_array_bytes(&bytes), false,
	                                                dd_slice_of(err, sizeof err));
	df_array_free(&bytes);
	if (failed.len > 0)
	{
		df_log(df_cs("duplicate clips"), failed);
	}
	return failed.len == 0;
}

/* ---- The sets ------------------------------------------------------------------------------------------------ */

typedef struct set_builder
{
	const df_clip_links* links;
	const df_duplicate_memory* memory;
	const bool* shown;
	df_array ends; /* uint32_t: each clip's links one after another; first[c] to first[c + 1] */
	df_array first;
	df_hash copies; /* a look -> how many clips have it */
} set_builder;

static const df_set_clip* clip_at(const df_clip_links* links, uint32_t i)
{
	return (const df_set_clip*)df_array_at(&links->clips, i);
}

static bool is_apart(const set_builder* b, const df_set_clip* x, const df_set_clip* y)
{
	const uint64_t lo = x->look_key < y->look_key ? x->look_key : y->look_key;
	const uint64_t hi = x->look_key < y->look_key ? y->look_key : x->look_key;
	for (size_t i = 0; i < b->memory->apart.count; ++i)
	{
		const apart_pair* p = (const apart_pair*)df_array_at(&b->memory->apart, i);
		if (p->a == lo && p->b == hi)
		{
			uint64_t copies = 0;
			(void)df_hash_get(&b->copies, lo, &copies);
			return lo != hi || copies <= p->copies;
		}
	}
	return false;
}

/* What link is, as far as the files have been read. False where it is nothing, or of a kind not shown. */
static bool judge(const set_builder* b, const df_clip_link* link, df_clip_likeness* likeness, bool* unchecked)
{
	const df_set_clip* x = clip_at(b->links, link->a);
	const df_set_clip* y = clip_at(b->links, link->b);
	*unchecked = false;
	*likeness = link->version ? DF_CLIP_VERSION : DF_CLIP_CUT;
	bool is_one = link->version || link->cut;
	if (link->alike)
	{
		const uint64_t cx = df_duplicate_memory_content(b->memory, x->path, x->modified);
		const uint64_t cy = df_duplicate_memory_content(b->memory, y->path, y->modified);
		*unchecked = cx == 0 || cy == 0;
		if (*unchecked || cx == cy)
		{
			*likeness = DF_CLIP_SAME_FILM;
			is_one = true;
		}
	}
	return is_one && b->shown[*likeness] && !is_apart(b, x, y);
}

static int32_t cmp_keeper(void* ctx, const void* a, const void* b)
{
	const df_clip_links* links = (const df_clip_links*)ctx;
	const df_set_clip* l = clip_at(links, *(const uint32_t*)a);
	const df_set_clip* r = clip_at(links, *(const uint32_t*)b);
	const int64_t lp = (int64_t)l->width * l->height;
	const int64_t rp = (int64_t)r->width * r->height;
	/* The longest leads: a cut is compared with the whole. */
	if (l->seconds > r->seconds + SAME_LENGTH_SECONDS || r->seconds > l->seconds + SAME_LENGTH_SECONDS)
	{
		return l->seconds > r->seconds ? -1 : 1;
	}
	if (lp != rp)
	{
		return lp > rp ? -1 : 1;
	}
	if (l->size != r->size)
	{
		return l->size > r->size ? -1 : 1;
	}
	return txt_icmp(l->path, r->path);
}

typedef struct candidate
{
	uint32_t clip;
	const df_clip_link* link; /* to the set's first; null for itself */
	df_clip_likeness likeness;
	bool unchecked;
} candidate;

/* The moment of member that shows what the first does at first_ms, or as near it as any. */
static uint32_t moment_like(const candidate* c, uint32_t first_ms)
{
	uint32_t best = 0;
	uint32_t best_off = UINT32_MAX;
	const bool first_is_a = c->link->a != c->clip;
	for (uint32_t i = 0; i < c->link->count; ++i)
	{
		const uint32_t f = first_is_a ? c->link->a_ms[i] : c->link->b_ms[i];
		const uint32_t off = f > first_ms ? f - first_ms : first_ms - f;
		if (off < best_off)
		{
			best_off = off;
			best = first_is_a ? c->link->b_ms[i] : c->link->a_ms[i];
		}
	}
	return best;
}

/* The moment of the first clip most of the others share, the nearest to the middle of what they do. */
static uint32_t shared_moment(const df_array* members)
{
	const candidate* second = (const candidate*)df_array_at(members, 1);
	const bool first_is_a = second->link->a != second->clip;
	const uint32_t* moments = first_is_a ? second->link->a_ms : second->link->b_ms;
	uint32_t best = 0;
	uint32_t best_votes = 0;
	uint32_t best_off = UINT32_MAX;
	for (uint32_t i = 0; i < second->link->count; ++i)
	{
		uint32_t votes = 0;
		for (size_t m = 1; m < members->count; ++m)
		{
			const candidate* c = (const candidate*)df_array_at(members, m);
			const uint32_t* its = c->link->a != c->clip ? c->link->a_ms : c->link->b_ms;
			for (uint32_t k = 0; k < c->link->count; ++k)
			{
				if (its[k] == moments[i])
				{
					++votes;
					break;
				}
			}
		}
		const uint32_t middle = second->link->count / 2u;
		const uint32_t off = i > middle ? i - middle : middle - i;
		if (votes > best_votes || (votes == best_votes && off < best_off))
		{
			best = moments[i];
			best_votes = votes;
			best_off = off;
		}
	}
	return best;
}

static void add_set(const set_builder* b, const df_array* members, df_clip_sets* out)
{
	df_clip_set set;
	memset(&set, 0, sizeof set);
	set.first = (uint32_t)out->members.count;
	set.count = (uint32_t)members->count;
	const uint32_t first_ms = shared_moment(members);
	const df_set_clip* head = clip_at(b->links, ((const candidate*)df_array_at(members, 0))->clip);
	for (size_t i = 0; i < members->count; ++i)
	{
		const candidate* c = (const candidate*)df_array_at(members, i);
		const df_set_clip* clip = clip_at(b->links, c->clip);
		const df_set_member m = {c->clip, i == 0 ? first_ms : moment_like(c, first_ms)};
		(void)df_array_append(&out->members, dd_view_of(&m, sizeof m));
		set.likeness = i > 0 && c->likeness > set.likeness ? c->likeness : set.likeness;
		set.unchecked = set.unchecked || c->unchecked;
		set.pictures_differ = set.pictures_differ || clip->width != head->width || clip->height != head->height;
		set.sizes_differ = set.sizes_differ || clip->size != head->size;
		set.lengths_differ = set.lengths_differ || clip->seconds != head->seconds;
	}
	(void)df_array_append(&out->sets, dd_view_of(&set, sizeof set));
}

/* Fills an empty array with count zeroed records. */
static bool make_records(df_array* a, size_t count)
{
	if (df_array_reserve(a, count) != DD_OK)
	{
		return false;
	}
	if (count > 0)
	{
		memset(a->p, 0, count * a->stride);
	}
	a->count = count;
	return true;
}

typedef struct set_order
{
	const df_clip_links* links;
	const df_clip_sets* sets;
} set_order;

static int32_t cmp_set(void* ctx, const void* a, const void* b)
{
	const set_order* o = (const set_order*)ctx;
	const df_clip_set* l = (const df_clip_set*)a;
	const df_clip_set* r = (const df_clip_set*)b;
	if (l->likeness != r->likeness)
	{
		return l->likeness < r->likeness ? -1 : 1;
	}
	const df_set_member* ml = (const df_set_member*)df_array_at(&o->sets->members, l->first);
	const df_set_member* mr = (const df_set_member*)df_array_at(&o->sets->members, r->first);
	return txt_icmp(clip_at(o->links, ml->clip)->path, clip_at(o->links, mr->clip)->path);
}

void df_clip_sets_find(const df_clip_links* links, const df_duplicate_memory* memory,
                       const bool shown[DF_CLIP_LIKENESS_COUNT], df_clip_sets* out)
{
	df_array_clear(&out->sets);
	df_array_clear(&out->members);
	const size_t n = links->clips.count;
	set_builder b = {.links = links, .memory = memory, .shown = shown};
	df_array order;
	df_array taken;
	df_array members;
	df_array_init(&b.ends, sizeof(uint32_t));
	df_array_init(&b.first, sizeof(uint32_t));
	df_hash_init(&b.copies);
	df_array_init(&order, sizeof(uint32_t));
	df_array_init(&taken, sizeof(bool));
	df_array_init(&members, sizeof(candidate));
	const bool ok = make_records(&b.first, n + 1) && make_records(&order, n) && make_records(&taken, n) &&
	                make_records(&b.ends, links->links.count * 2u);
	if (ok && n > 0)
	{
		uint32_t* first = (uint32_t*)b.first.p;
		uint32_t* ends = (uint32_t*)b.ends.p;
		uint32_t* by = (uint32_t*)order.p;
		bool* used = (bool*)taken.p;
		for (size_t i = 0; i < n; ++i)
		{
			by[i] = (uint32_t)i;
			uint64_t copies = 0;
			const uint64_t look = clip_at(links, (uint32_t)i)->look_key;
			(void)df_hash_get(&b.copies, look, &copies);
			(void)df_hash_put(&b.copies, look, copies + 1u);
		}
		for (size_t i = 0; i < links->links.count; ++i)
		{
			const df_clip_link* link = (const df_clip_link*)df_array_at(&links->links, i);
			++first[link->a];
			++first[link->b];
		}
		uint32_t at = 0;
		for (size_t i = 0; i <= n; ++i)
		{
			const uint32_t count = first[i];
			at += count;
			first[i] = at; /* the end, which filling moves back to the beginning */
		}
		for (size_t i = links->links.count; i-- > 0;)
		{
			const df_clip_link* link = (const df_clip_link*)df_array_at(&links->links, i);
			ends[--first[link->a]] = (uint32_t)i;
			ends[--first[link->b]] = (uint32_t)i;
		}
		(void)df_array_sort(&order, cmp_keeper, (void*)(uintptr_t)links);
		for (size_t i = 0; i < n; ++i)
		{
			const uint32_t head = by[i];
			if (used[head])
			{
				continue;
			}
			df_array_clear(&members);
			const candidate self = {.clip = head, .likeness = DF_CLIP_SAME_FILM};
			(void)df_array_append(&members, dd_view_of(&self, sizeof self));
			for (uint32_t e = first[head]; e < first[head + 1]; ++e)
			{
				const df_clip_link* link = (const df_clip_link*)df_array_at(&links->links, ends[e]);
				candidate c = {.clip = link->a == head ? link->b : link->a, .link = link};
				bool fits = !used[c.clip] && judge(&b, link, &c.likeness, &c.unchecked);
				for (size_t m = 1; m < members.count && fits; ++m)
				{
					const uint32_t other = ((const candidate*)df_array_at(&members, m))->clip;
					fits = other != c.clip && !is_apart(&b, clip_at(links, c.clip), clip_at(links, other));
				}
				if (fits)
				{
					(void)df_array_append(&members, dd_view_of(&c, sizeof c));
				}
			}
			if (members.count < 2)
			{
				continue;
			}
			for (size_t m = 0; m < members.count; ++m)
			{
				used[((const candidate*)df_array_at(&members, m))->clip] = true;
			}
			add_set(&b, &members, out);
		}
		set_order so = {links, out};
		(void)df_array_sort(&out->sets, cmp_set, &so);
	}
	df_array_free(&b.ends);
	df_array_free(&b.first);
	df_hash_free(&b.copies);
	df_array_free(&order);
	df_array_free(&taken);
	df_array_free(&members);
}

void df_duplicate_memory_set_apart(df_duplicate_memory* self, dd_view_u64 looks, bool apart)
{
	for (size_t i = 0; i < looks.len; ++i)
	{
		uint32_t copies = 0;
		for (size_t k = 0; k < looks.len; ++k)
		{
			copies += looks.p[k] == looks.p[i] ? 1u : 0u;
		}
		for (size_t k = i + 1; k < looks.len; ++k)
		{
			if (apart)
			{
				put_apart(self, looks.p[i], looks.p[k], looks.p[k] == looks.p[i] ? copies : 0u);
				continue;
			}
			for (size_t n = self->apart.count; n-- > 0;)
			{
				const apart_pair* held = (const apart_pair*)df_array_at(&self->apart, n);
				if ((held->a == looks.p[i] && held->b == looks.p[k]) ||
				    (held->a == looks.p[k] && held->b == looks.p[i]))
				{
					df_array_remove(&self->apart, n);
				}
			}
		}
	}
}
