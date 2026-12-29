// This file is part of the Diffractor photo and video organizer
// Copyright 2026  Zac Walker
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Purpose: Resolve file and book evidence per face, compare the unassigned faces with named people, and order Unknown.
// This pass never writes identity, training data or visibility. Owned by docs/faces.md#7-recognizing-people.

#include "model_faces_groups.h"

#include "libdesktop/sys/atomic.h"
#include "libdesktop/sys/path.h"
#include "libdesktop/text/compare.h"
#include "libdesktop/text/strings.h"
#include "model_dates.h"
#include "model_faces_search.h"
#include "model_items.h"

#include <math.h>

/* ---- Helpers ------------------------------------------------------------------------------------------------- */

void df_picture_evidence_init(df_picture_evidence* ev)
{
	memset(ev, 0, sizeof *ev);
	df_array_init(&ev->regions, sizeof(df_faces_named_region));
}

void df_picture_evidence_free(df_picture_evidence* ev)
{
	df_array_free(&ev->regions);
	memset(ev, 0, sizeof *ev);
}

static void face_person_init(df_face_person* p)
{
	memset(p, 0, sizeof *p);
	df_array_init(&p->confirmed, sizeof(df_person_member));
	df_array_init(&p->suggested, sizeof(df_person_member));
	df_array_init(&p->samples, sizeof(uint32_t));
	df_array_init(&p->positive, sizeof(df_face_exemplar));
	df_array_init(&p->negative, sizeof(df_face_exemplar));
}

static void face_person_free(df_face_person* p)
{
	df_array_free(&p->confirmed);
	df_array_free(&p->suggested);
	df_array_free(&p->samples);
	df_array_free(&p->positive);
	df_array_free(&p->negative);
}

static void overview_release_fn(df_shared* s)
{
	df_overview* o = (df_overview*)(void*)s;
	df_face_store_release(o->store);
	df_roster_release(o->roster);
	for (size_t i = 0; i < o->people.count; i++)
	{
		face_person_free((df_face_person*)df_array_at(&o->people, i));
	}
	df_array_free(&o->people);
	df_array_free(&o->unknown);
	df_array_free(&o->hidden);
	df_array_free(&o->not_faces);
	df_array_free(&o->unknown_by_similarity);
	df_array_free(&o->unknown_runs);
	df_array_free(&o->probably_not_faces);
	df_array_free(&o->members);
	df_hash_free(&o->members_by_face);
	for (size_t i = 0; i < o->ruled_out.count; i++)
	{
		df_face_ruled_out* ro = (df_face_ruled_out*)df_array_at(&o->ruled_out, i);
		df_array_free(&ro->person_ids);
	}
	df_array_free(&o->ruled_out);
	df_hash_free(&o->ruled_out_by_face);
	for (size_t i = 0; i < o->picture_people.count; i++)
	{
		df_picture_people_entry* pe = (df_picture_people_entry*)df_array_at(&o->picture_people, i);
		df_array_free(&pe->people);
	}
	df_array_free(&o->picture_people);
	df_hash_free(&o->picture_people_by_path);
	for (size_t i = 0; i < o->contradicted.count; i++)
	{
		df_contradicted_entry* ce = (df_contradicted_entry*)df_array_at(&o->contradicted, i);
		df_array_free(&ce->names);
	}
	df_array_free(&o->contradicted);
	df_hash_free(&o->contradicted_by_path);
	df_array_free(&o->count_adjustments);
	df_hash_free(&o->count_adjustments_by_name);
}

const df_overview* df_overview_retain(const df_overview* o)
{
	return (const df_overview*)(const void*)df_shared_retain(o != NULL ? &o->shared : NULL);
}

void df_overview_release(const df_overview* o)
{
	df_shared_release(o != NULL ? &o->shared : NULL);
}

static bool binary_search_u32(const df_array* arr, uint32_t value)
{
	const uint32_t* p = (const uint32_t*)arr->p;
	size_t lo = 0;
	size_t hi = arr->count;
	while (lo < hi)
	{
		const size_t mid = lo + (hi - lo) / 2u;
		if (p[mid] < value)
		{
			lo = mid + 1u;
		}
		else
		{
			hi = mid;
		}
	}
	return lo < arr->count && p[lo] == value;
}

bool df_overview_is_not_a_face(const df_overview* o, uint32_t face)
{
	return o != NULL && binary_search_u32(&o->not_faces, face);
}

bool df_overview_is_probably_not_a_face(const df_overview* o, uint32_t face)
{
	return o != NULL && binary_search_u32(&o->probably_not_faces, face);
}

const df_face_membership* df_overview_find_membership(const df_overview* o, uint32_t face)
{
	if (o == NULL)
	{
		return NULL;
	}
	uint64_t idx = 0;
	if (!df_hash_get(&o->members_by_face, (uint64_t)face + 1u, &idx))
	{
		return NULL;
	}
	return (const df_face_membership*)df_array_at(&o->members, (size_t)idx);
}

const df_array* df_overview_find_ruled_out(const df_overview* o, uint32_t face)
{
	if (o == NULL)
	{
		return NULL;
	}
	uint64_t idx = 0;
	if (!df_hash_get(&o->ruled_out_by_face, (uint64_t)face + 1u, &idx))
	{
		return NULL;
	}
	const df_face_ruled_out* ro = (const df_face_ruled_out*)df_array_at(&o->ruled_out, (size_t)idx);
	return &ro->person_ids;
}

const df_array* df_overview_find_picture_people(const df_overview* o, dd_string path)
{
	if (o == NULL)
	{
		return NULL;
	}
	uint64_t idx = 0;
	if (!df_hash_get(&o->picture_people_by_path, df_item_key(path), &idx))
	{
		return NULL;
	}
	const df_picture_people_entry* pe = (const df_picture_people_entry*)df_array_at(&o->picture_people, (size_t)idx);
	return &pe->people;
}

bool df_overview_file_name_contradicted(const df_overview* o, dd_string path, dd_string name)
{
	if (o == NULL)
	{
		return false;
	}
	uint64_t idx = 0;
	if (!df_hash_get(&o->contradicted_by_path, df_item_key(path), &idx))
	{
		return false;
	}
	const df_contradicted_entry* ce = (const df_contradicted_entry*)df_array_at(&o->contradicted, (size_t)idx);
	for (size_t i = 0; i < ce->names.count; i++)
	{
		const dd_string n = *(const dd_string*)df_array_at(&ce->names, i);
		if (txt_icmp(n, name) == 0)
		{
			return true;
		}
	}
	return false;
}

/* ---- Internal algorithms ------------------------------------------------------------------------------------- */

static double entry_quality(const df_face_entry* e)
{
	const double eye = (double)e->eye_distance / 70.0;
	return (double)e->confidence / 100.0 * 0.3 + (double)e->frontal / 255.0 * 0.4 + (eye < 1.0 ? eye : 1.0) * 0.3;
}

static dd_status select_exemplars(df_array* faces, size_t limit, df_array* out)
{
	df_array result;
	df_array_init(&result, sizeof(df_face_exemplar));
	if (faces->count <= limit)
	{
		*out = *faces;
		df_array_init(faces, sizeof(df_face_exemplar));
		return DD_OK;
	}

	const size_t max_candidates = 4096u;
	if (faces->count > max_candidates)
	{
		df_face_exemplar* p = (df_face_exemplar*)faces->p;
		for (size_t i = 0; i < max_candidates; i++)
		{
			p[i] = p[i * faces->count / max_candidates];
		}
		faces->count = max_candidates;
	}

	const df_face_exemplar* p = (const df_face_exemplar*)faces->p;
	size_t next = 0;
	for (size_t i = 1u; i < faces->count; i++)
	{
		if (p[i].quality > p[next].quality)
		{
			next = i;
		}
	}

	df_array nearest;
	df_array_init(&nearest, sizeof(float));
	if (df_array_reserve(&nearest, faces->count) != DD_OK)
	{
		df_array_free(&nearest);
		return DD_NO_MEMORY;
	}
	for (size_t i = 0; i < faces->count; i++)
	{
		float* v = (float*)df_array_push(&nearest);
		*v = DF_NOT_COMPARED;
	}
	float* nearest_p = (float*)nearest.p;
	const size_t take = limit < faces->count ? limit : faces->count;
	for (size_t n = 0; n < take; n++)
	{
		const df_face_exemplar chosen = p[next];
		df_face_exemplar* dst = (df_face_exemplar*)df_array_push(&result);
		if (dst == NULL)
		{
			df_array_free(&nearest);
			df_array_free(&result);
			return DD_NO_MEMORY;
		}
		*dst = chosen;
		nearest_p[next] = 2.0f;
		for (size_t i = 0; i < faces->count; i++)
		{
			if (nearest_p[i] < 2.0f)
			{
				const float s = df_faces_similarity_hash(&chosen.hash, &p[i].hash);
				if (s > nearest_p[i])
				{
					nearest_p[i] = s;
				}
			}
		}
		size_t min_idx = 0;
		for (size_t i = 1u; i < faces->count; i++)
		{
			if (nearest_p[i] < nearest_p[min_idx])
			{
				min_idx = i;
			}
		}
		next = min_idx;
	}
	df_array_free(&nearest);
	df_array_free(out);
	*out = result;
	return DD_OK;
}

static float best_match(df_faces_hash query, uint32_t face, const df_array* exemplars)
{
	float best = DF_NOT_COMPARED;
	const df_face_exemplar* p = (const df_face_exemplar*)exemplars->p;
	for (size_t i = 0; i < exemplars->count; i++)
	{
		if (face != p[i].face)
		{
			const float s = df_faces_similarity_hash(&query, &p[i].hash);
			if (s > best)
			{
				best = s;
			}
		}
	}
	return best;
}

static void choose_samples(df_face_person* p, const df_face_store* store, const int32_t* years)
{
	while (p->samples.count < 3u)
	{
		bool has_best = false;
		uint32_t best = 0;
		double highest = -1.0;
		for (size_t i = 0; i < p->confirmed.count; i++)
		{
			const df_person_member* m = (const df_person_member*)df_array_at(&p->confirmed, i);
			bool already = false;
			for (size_t si = 0; si < p->samples.count; si++)
			{
				if (*(const uint32_t*)df_array_at(&p->samples, si) == m->face)
				{
					already = true;
					break;
				}
			}
			if (already)
			{
				continue;
			}
			const df_face_entry* e = df_face_store_entry(store, m->face);
			double diversity = 1.0;
			for (size_t si = 0; si < p->samples.count; si++)
			{
				const uint32_t sample = *(const uint32_t*)df_array_at(&p->samples, si);
				const df_face_entry* s = df_face_store_entry(store, sample);
				double era = 0.0;
				if (years[e->run] != 0 && years[s->run] != 0)
				{
					const int32_t diff = years[e->run] - years[s->run];
					const double d = (double)(diff < 0 ? -diff : diff) / 10.0;
					era = d < 1.0 ? d : 1.0;
				}
				const int32_t fdiff = (int32_t)e->frontal - (int32_t)s->frontal;
				const double pose = (double)(fdiff < 0 ? -fdiff : fdiff) / 255.0;
				const double div = era * 0.55 + pose * 0.45;
				if (div < diversity)
				{
					diversity = div;
				}
			}
			const double score = diversity + entry_quality(e) * 0.2 + (df_face_entry_is_good(e) ? 0.5 : 0.0) +
			                     (df_face_store_run(store, e->run)->video ? 0.0 : 1.0);
			if (!has_best || score > highest || (score == highest && m->face < best))
			{
				highest = score;
				best = m->face;
				has_best = true;
			}
		}
		if (!has_best)
		{
			break;
		}
		uint32_t* sp = (uint32_t*)df_array_push(&p->samples);
		if (sp == NULL)
		{
			break;
		}
		*sp = best;
	}
}

static bool contains_name(const df_array* names, dd_string name)
{
	for (size_t i = 0; i < names->count; i++)
	{
		const dd_string n = *(const dd_string*)df_array_at(names, i);
		if (txt_icmp(n, name) == 0)
		{
			return true;
		}
	}
	return false;
}

typedef struct df_unknown_neighbour
{
	size_t nearest;
	float score;
} df_unknown_neighbour;

typedef struct df_rot_item
{
	uint64_t rot;
	size_t index;
} df_rot_item;

static int32_t cmp_rot_item(void* ctx, const void* a, const void* b)
{
	(void)ctx;
	const df_rot_item* ra = (const df_rot_item*)a;
	const df_rot_item* rb = (const df_rot_item*)b;
	if (ra->rot != rb->rot)
	{
		return ra->rot < rb->rot ? -1 : 1;
	}
	if (ra->index != rb->index)
	{
		return ra->index < rb->index ? -1 : 1;
	}
	return 0;
}

typedef struct df_order_unknown_ctx
{
	const df_face_store* store;
	const df_array* unknown;
	const df_array* comparable;
	const uint64_t* projections;
	const df_faces_tuning* tuning;
	bool exact;
	df_array* found; /* array of df_array of df_unknown_neighbour */
	df_faces_cancel_fn* cancel;
	void* cancel_ctx;
	uint32_t stopped;
} df_order_unknown_ctx;

static void offer_neighbour(df_unknown_neighbour* n, size_t to, float s)
{
	if (s > n->score || (s == n->score && to < n->nearest))
	{
		n->nearest = to;
		n->score = s;
	}
}

static void order_unknown_look(void* task_ctx, size_t begin, size_t end)
{
	df_order_unknown_ctx* ctx = (df_order_unknown_ctx*)task_ctx;
	const size_t nearby = 24u;
	const uint32_t* unk_p = (const uint32_t*)ctx->unknown->p;
	const size_t* comp_p = (const size_t*)ctx->comparable->p;

	for (size_t pass = begin; pass < end && sys_atomic_load_u32(&ctx->stopped) == 0; pass++)
	{
		df_array* matches = &ctx->found[pass];
		df_array_init(matches, sizeof(df_unknown_neighbour));
		if (df_array_reserve(matches, ctx->unknown->count) != DD_OK)
		{
			sys_atomic_store_u32(&ctx->stopped, 1u);
			return;
		}
		for (size_t i = 0; i < ctx->unknown->count; i++)
		{
			df_unknown_neighbour* n = (df_unknown_neighbour*)df_array_push(matches);
			n->nearest = SIZE_MAX;
			n->score = DF_NOT_COMPARED;
		}
		df_unknown_neighbour* matches_p = (df_unknown_neighbour*)matches->p;

		df_array order;
		df_array_init(&order, sizeof(size_t));
		if (df_array_copy(&order, ctx->comparable) != DD_OK)
		{
			sys_atomic_store_u32(&ctx->stopped, 1u);
			return;
		}
		if (!ctx->exact)
		{
			df_array rot_items;
			df_array_init(&rot_items, sizeof(df_rot_item));
			if (df_array_reserve(&rot_items, ctx->comparable->count) != DD_OK)
			{
				df_array_free(&order);
				sys_atomic_store_u32(&ctx->stopped, 1u);
				return;
			}
			const uint32_t shift = (uint32_t)pass * 16u;
			for (size_t i = 0; i < ctx->comparable->count; i++)
			{
				const size_t idx = comp_p[i];
				const uint64_t k = ctx->projections[idx];
				const uint64_t rot = shift == 0 ? k : ((k << shift) | (k >> (64u - shift)));
				df_rot_item* ri = (df_rot_item*)df_array_push(&rot_items);
				ri->rot = rot;
				ri->index = idx;
			}
			(void)df_array_sort(&rot_items, cmp_rot_item, NULL);
			size_t* ord_p = (size_t*)order.p;
			const df_rot_item* rp = (const df_rot_item*)rot_items.p;
			for (size_t i = 0; i < rot_items.count; i++)
			{
				ord_p[i] = rp[i].index;
			}
			df_array_free(&rot_items);
		}

		const size_t* ord_p = (const size_t*)order.p;
		for (size_t a = 0; a < order.count; a++)
		{
			if ((a & 255u) == 0 &&
			    (sys_atomic_load_u32(&ctx->stopped) != 0 || (ctx->cancel != NULL && ctx->cancel(ctx->cancel_ctx))))
			{
				sys_atomic_store_u32(&ctx->stopped, 1u);
				df_array_free(&order);
				return;
			}
			const size_t i = ord_p[a];
			const uint32_t f = unk_p[i];
			const df_face_entry* entry = df_face_store_entry(ctx->store, f);
			const uint32_t run = entry->run;
			const bool good = df_face_entry_is_good(entry);
			const size_t end_at = ctx->exact ? order.count
			                                 : (order.count < a + nearby + 1u ? order.count : a + nearby + 1u);
			const df_faces_hash hf = df_face_store_hash(ctx->store, f);
			for (size_t b = a + 1u; b < end_at; b++)
			{
				const size_t j = ord_p[b];
				const uint32_t fj = unk_p[j];
				const df_face_entry* other = df_face_store_entry(ctx->store, fj);
				if (other->run == run)
				{
					continue;
				}
				const df_faces_hash hfj = df_face_store_hash(ctx->store, fj);
				const float score = df_faces_similarity_hash(&hf, &hfj);
				/* Small and turned faces of different people look more alike than good ones do. */
				if (score < (good && df_face_entry_is_good(other) ? ctx->tuning->confident : ctx->tuning->clear_alike))
				{
					continue;
				}
				offer_neighbour(&matches_p[i], j, score);
				offer_neighbour(&matches_p[j], i, score);
			}
		}
		df_array_free(&order);
	}
}

typedef struct df_earlier_ctx
{
	const df_face_store* store;
	const df_array* taken; /* int64_t */
} df_earlier_ctx;

static int32_t compare_earlier_face(const df_earlier_ctx* ctx, uint32_t fa, uint32_t fb)
{
	const uint32_t ra = df_face_store_entry(ctx->store, fa)->run;
	const uint32_t rb = df_face_store_entry(ctx->store, fb)->run;
	if (ra != rb)
	{
		const int64_t* tp = (const int64_t*)ctx->taken->p;
		const int64_t da = ra < ctx->taken->count ? tp[ra] : 0;
		const int64_t db = rb < ctx->taken->count ? tp[rb] : 0;
		const bool va = df_date_is_valid(da);
		const bool vb = df_date_is_valid(db);
		if (va != vb)
		{
			return va ? -1 : 1;
		}
		if (da != db)
		{
			return da < db ? -1 : 1;
		}
		const dd_string pa = df_face_store_run(ctx->store, ra)->path;
		const dd_string pb = df_face_store_run(ctx->store, rb)->path;
		const int32_t fc = txt_icmp(sys_path_folder(pa), sys_path_folder(pb));
		if (fc != 0)
		{
			return fc < 0 ? -1 : 1;
		}
		const int32_t nc = txt_icmp(sys_path_file_name(pa), sys_path_file_name(pb));
		if (nc != 0)
		{
			return nc < 0 ? -1 : 1;
		}
	}
	if (fa != fb)
	{
		return fa < fb ? -1 : 1;
	}
	return 0;
}

static int32_t cmp_earlier_u32(void* ctx, const void* a, const void* b)
{
	return compare_earlier_face(ctx, *(const uint32_t*)a, *(const uint32_t*)b);
}

typedef struct df_run_sort_ctx
{
	const df_earlier_ctx* earlier;
	const uint32_t* sizes;
	const size_t* first;
	const uint32_t* unk;
} df_run_sort_ctx;

static int32_t cmp_run_root(void* ctx_p, const void* a, const void* b)
{
	const df_run_sort_ctx* ctx = (const df_run_sort_ctx*)ctx_p;
	const size_t ra = *(const size_t*)a;
	const size_t rb = *(const size_t*)b;
	if (ctx->sizes[ra] != ctx->sizes[rb])
	{
		return ctx->sizes[ra] > ctx->sizes[rb] ? -1 : 1;
	}
	return compare_earlier_face(ctx->earlier, ctx->unk[ctx->first[ra]], ctx->unk[ctx->first[rb]]);
}

static size_t dsu_root(size_t* parent, size_t i)
{
	while (parent[i] != i)
	{
		parent[i] = parent[parent[i]];
		i = parent[i];
	}
	return i;
}

typedef struct df_clip_pair
{
	size_t a;
	size_t b;
	float score;
} df_clip_pair;

static int32_t cmp_clip_pair_desc(void* ctx, const void* pa, const void* pb)
{
	(void)ctx;
	const df_clip_pair* a = (const df_clip_pair*)pa;
	const df_clip_pair* b = (const df_clip_pair*)pb;
	if (a->score != b->score)
	{
		return a->score > b->score ? -1 : 1;
	}
	if (a->a != b->a)
	{
		return a->a < b->a ? -1 : 1;
	}
	return a->b < b->b ? -1 : (a->b > b->b ? 1 : 0);
}

/* Whether some face from first to end, all of one video, is in the group rooted at root and on screen with face i. */
static bool group_is_on_screen_with(const df_face_store* store, const uint32_t* unk, const size_t* comp, size_t first,
                                    size_t end, size_t* parent, size_t root, size_t i)
{
	for (size_t k = first; k < end; k++)
	{
		const size_t other = comp[k];
		if (other != i && dsu_root(parent, other) == root && !df_face_store_apart(store, unk[other], unk[i]))
		{
			return true;
		}
	}
	return false;
}

/* Purpose: puts each face the comparison between files left alone with the face most like it in its own video, where the
   two are never on screen together: someone who turned or walked out of the light is often found twice. Only a face left
   alone joins, and once, so that a chain of likenesses never runs two groups together. */
static void join_leftovers_in_clips(const df_face_store* store, const df_array* unknown, const df_array* comparable,
                                    const df_faces_tuning* t, size_t* parent)
{
	const uint32_t* unk_p = (const uint32_t*)unknown->p;
	const size_t* comp_p = (const size_t*)comparable->p;
	df_array grouped_arr;
	df_array_init(&grouped_arr, sizeof(uint8_t));
	df_array pairs;
	df_array_init(&pairs, sizeof(df_clip_pair));
	if (df_array_reserve(&grouped_arr, unknown->count) != DD_OK)
	{
		return;
	}
	for (size_t i = 0; i < unknown->count; i++)
	{
		(void)df_array_push(&grouped_arr);
	}
	uint8_t* grouped = grouped_arr.p;
	memset(grouped, 0, unknown->count);
	for (size_t ci = 0; ci < comparable->count; ci++)
	{
		const size_t root = dsu_root(parent, comp_p[ci]);
		if (root != comp_p[ci])
		{
			grouped[root] = 1u;
			grouped[comp_p[ci]] = 1u;
		}
	}

	size_t end = 0;
	for (size_t first = 0; first < comparable->count; first = end)
	{
		const uint32_t run = df_face_store_entry(store, unk_p[comp_p[first]])->run;
		for (end = first + 1u; end < comparable->count; end++)
		{
			if (df_face_store_entry(store, unk_p[comp_p[end]])->run != run)
			{
				break;
			}
		}
		df_array_clear(&pairs);
		for (size_t i = first; i < end; i++)
		{
			for (size_t j = i + 1u; j < end; j++)
			{
				if (grouped[comp_p[i]] != 0 && grouped[comp_p[j]] != 0)
				{
					continue;
				}
				const float score = df_faces_similarity_at(store, unk_p[comp_p[i]], unk_p[comp_p[j]]);
				if (score < t->same_clip || !df_face_store_apart(store, unk_p[comp_p[i]], unk_p[comp_p[j]]))
				{
					continue;
				}
				df_clip_pair* pair = (df_clip_pair*)df_array_push(&pairs);
				if (pair != NULL)
				{
					*pair = (df_clip_pair){comp_p[i], comp_p[j], score};
				}
			}
		}
		if (pairs.count == 0 || df_array_sort(&pairs, cmp_clip_pair_desc, NULL) != DD_OK)
		{
			continue;
		}
		for (size_t p = 0; p < pairs.count; p++)
		{
			const df_clip_pair* pair = (const df_clip_pair*)df_array_at(&pairs, p);
			if (grouped[pair->a] != 0 && grouped[pair->b] != 0)
			{
				continue;
			}
			const size_t alone = grouped[pair->a] == 0 ? pair->a : pair->b;
			const size_t other = alone == pair->a ? pair->b : pair->a;
			const size_t root = dsu_root(parent, other);
			if (group_is_on_screen_with(store, unk_p, comp_p, first, end, parent, root, alone))
			{
				continue;
			}
			parent[alone > root ? alone : root] = alone > root ? root : alone;
			grouped[alone] = 1u;
			grouped[other] = 1u;
		}
	}
	df_array_free(&pairs);
	df_array_free(&grouped_arr);
}

static void order_unknown(const df_face_store* store, const df_array* unknown, const df_array* apart,
                          const df_array* taken, const df_faces_tuning* t, df_faces_cancel_fn* cancel, void* cancel_ctx,
                          df_faces_parallel_fn* parallel, void* parallel_ctx, df_array* out_faces, df_array* out_runs,
                          size_t* out_unclear_from)
{
	const size_t nearby = 24u;
	const size_t exact_limit = nearby * 4u;
	const uint32_t* unk_p = (const uint32_t*)unknown->p;

	df_array projections;
	df_array_init(&projections, sizeof(uint64_t));
	df_array comparable;
	df_array_init(&comparable, sizeof(size_t));
	if (df_array_reserve(&projections, unknown->count) != DD_OK)
	{
		df_array_free(&projections);
		df_array_free(&comparable);
		return;
	}
	for (size_t i = 0; i < unknown->count; i++)
	{
		(void)df_array_push(&projections);
	}
	uint64_t* proj_p = (uint64_t*)projections.p;

	for (size_t i = 0; i < unknown->count; i++)
	{
		if ((i & 255u) == 0 && cancel != NULL && cancel(cancel_ctx))
		{
			df_array_free(&projections);
			df_array_free(&comparable);
			return;
		}
		const df_face_entry* entry = df_face_store_entry(store, unk_p[i]);
		if (!df_face_entry_is_clear(entry, t) || binary_search_u32(apart, unk_p[i]))
		{
			continue;
		}
		size_t* cp = (size_t*)df_array_push(&comparable);
		if (cp == NULL)
		{
			df_array_free(&projections);
			df_array_free(&comparable);
			return;
		}
		*cp = i;
		const int8_t* values = df_face_store_values(store, unk_p[i]);
		uint64_t key = 0;
		for (size_t bit = 0; bit < 64u; bit++)
		{
			if (values[bit] > values[bit + 64u])
			{
				key |= (UINT64_C(1) << bit);
			}
		}
		proj_p[i] = key;
	}

	const bool exact = comparable.count <= exact_limit;
	const size_t found_count = exact ? 1u : 4u;
	df_array found_arr[4];
	memset(found_arr, 0, sizeof found_arr);

	df_order_unknown_ctx lctx;
	memset(&lctx, 0, sizeof lctx);
	lctx.store = store;
	lctx.unknown = unknown;
	lctx.comparable = &comparable;
	lctx.projections = proj_p;
	lctx.tuning = t;
	lctx.exact = exact;
	lctx.found = found_arr;
	lctx.cancel = cancel;
	lctx.cancel_ctx = cancel_ctx;

	if (parallel != NULL)
	{
		parallel(parallel_ctx, found_count, order_unknown_look, &lctx);
	}
	else
	{
		order_unknown_look(&lctx, 0, found_count);
	}

	if (sys_atomic_load_u32(&lctx.stopped) != 0 || (cancel != NULL && cancel(cancel_ctx)))
	{
		for (size_t i = 0; i < found_count; i++)
		{
			df_array_free(&found_arr[i]);
		}
		df_array_free(&projections);
		df_array_free(&comparable);
		return;
	}

	df_unknown_neighbour* matches_p = (df_unknown_neighbour*)found_arr[0].p;
	const size_t* comp_p = (const size_t*)comparable.p;
	for (size_t pass = 1u; pass < found_count; pass++)
	{
		const df_unknown_neighbour* other_p = (const df_unknown_neighbour*)found_arr[pass].p;
		for (size_t ci = 0; ci < comparable.count; ci++)
		{
			const size_t i = comp_p[ci];
			if (other_p[i].nearest != SIZE_MAX)
			{
				offer_neighbour(&matches_p[i], other_p[i].nearest, other_p[i].score);
			}
		}
		df_array_free(&found_arr[pass]);
	}

	df_array parent_arr;
	df_array_init(&parent_arr, sizeof(size_t));
	(void)df_array_reserve(&parent_arr, unknown->count);
	for (size_t i = 0; i < unknown->count; i++)
	{
		size_t* p = (size_t*)df_array_push(&parent_arr);
		*p = i;
	}
	size_t* parent = (size_t*)parent_arr.p;
	for (size_t ci = 0; ci < comparable.count; ci++)
	{
		const size_t i = comp_p[ci];
		if (matches_p[i].nearest == SIZE_MAX)
		{
			continue;
		}
		const size_t a = dsu_root(parent, i);
		const size_t b = dsu_root(parent, matches_p[i].nearest);
		const size_t lo = a < b ? a : b;
		const size_t hi = a > b ? a : b;
		parent[hi] = lo;
	}
	df_array_free(&found_arr[0]);
	df_array_free(&projections);
	join_leftovers_in_clips(store, unknown, &comparable, t, parent);
	df_array_free(&comparable);

	if (cancel != NULL && cancel(cancel_ctx))
	{
		df_array_free(&parent_arr);
		return;
	}

	df_earlier_ctx ectx = {store, taken};
	df_array size_arr;
	df_array_init(&size_arr, sizeof(uint32_t));
	df_array first_arr;
	df_array_init(&first_arr, sizeof(size_t));
	(void)df_array_reserve(&size_arr, unknown->count);
	(void)df_array_reserve(&first_arr, unknown->count);
	for (size_t i = 0; i < unknown->count; i++)
	{
		(void)df_array_push(&size_arr);
		size_t* fp = (size_t*)df_array_push(&first_arr);
		*fp = SIZE_MAX;
	}
	uint32_t* size_p = (uint32_t*)size_arr.p;
	size_t* first_p = (size_t*)first_arr.p;
	for (size_t i = 0; i < unknown->count; i++)
	{
		const size_t r = dsu_root(parent, i);
		size_p[r]++;
		if (first_p[r] == SIZE_MAX || compare_earlier_face(&ectx, unk_p[i], unk_p[first_p[r]]) < 0)
		{
			first_p[r] = i;
		}
	}

	df_array runs;
	df_array_init(&runs, sizeof(size_t));
	df_array clear;
	df_array_init(&clear, sizeof(uint32_t));
	df_array unclear;
	df_array_init(&unclear, sizeof(uint32_t));
	df_array unlike;
	df_array_init(&unlike, sizeof(uint32_t));

	for (size_t i = 0; i < unknown->count; i++)
	{
		if (dsu_root(parent, i) != i)
		{
			continue;
		}
		if (size_p[i] > 1u)
		{
			size_t* rp = (size_t*)df_array_push(&runs);
			*rp = i;
			continue;
		}
		const uint32_t f = unk_p[i];
		const df_face_entry* e = df_face_store_entry(store, f);
		if (binary_search_u32(apart, f))
		{
			*(uint32_t*)df_array_push(&unlike) = f;
		}
		else if (df_face_entry_is_clear(e, t))
		{
			*(uint32_t*)df_array_push(&clear) = f;
		}
		else
		{
			*(uint32_t*)df_array_push(&unclear) = f;
		}
	}

	df_run_sort_ctx rctx = {&ectx, size_p, first_p, unk_p};
	(void)df_array_sort(&runs, cmp_run_root, &rctx);

	(void)df_array_reserve(out_faces, unknown->count);
	for (size_t i = 0; i < unknown->count; i++)
	{
		(void)df_array_push(out_faces);
	}
	uint32_t* out_p = (uint32_t*)out_faces->p;

	df_array next_arr;
	df_array_init(&next_arr, sizeof(size_t));
	(void)df_array_reserve(&next_arr, unknown->count);
	for (size_t i = 0; i < unknown->count; i++)
	{
		(void)df_array_push(&next_arr);
	}
	size_t* next_p = (size_t*)next_arr.p;
	size_t at = 0;
	for (size_t i = 0; i < runs.count; i++)
	{
		const size_t r = *(const size_t*)df_array_at(&runs, i);
		*(uint32_t*)df_array_push(out_runs) = size_p[r];
		next_p[r] = at;
		at += size_p[r];
	}
	for (size_t i = 0; i < unknown->count; i++)
	{
		const size_t r = dsu_root(parent, i);
		if (size_p[r] > 1u)
		{
			out_p[next_p[r]++] = unk_p[i];
		}
	}

	size_t run_offset = 0;
	for (size_t i = 0; i < out_runs->count; i++)
	{
		const uint32_t len = *(const uint32_t*)df_array_at(out_runs, i);
		df_array slice_arr = {.p = (uint8_t*)(out_p + run_offset),
		                      .count = len,
		                      .capacity = len,
		                      .stride = sizeof(uint32_t),
		                      .alloc = NULL,
		                      .generation = 0};
		(void)df_array_sort(&slice_arr, cmp_earlier_u32, &ectx);
		run_offset += len;
	}

	(void)df_array_sort(&clear, cmp_earlier_u32, &ectx);
	for (size_t i = 0; i < clear.count; i++)
	{
		out_p[at++] = *(const uint32_t*)df_array_at(&clear, i);
	}
	*out_unclear_from = at;
	(void)df_array_sort(&unclear, cmp_earlier_u32, &ectx);
	for (size_t i = 0; i < unclear.count; i++)
	{
		out_p[at++] = *(const uint32_t*)df_array_at(&unclear, i);
	}
	(void)df_array_sort(&unlike, cmp_earlier_u32, &ectx);
	for (size_t i = 0; i < unlike.count; i++)
	{
		out_p[at++] = *(const uint32_t*)df_array_at(&unlike, i);
	}

	df_array_free(&next_arr);
	df_array_free(&runs);
	df_array_free(&clear);
	df_array_free(&unclear);
	df_array_free(&unlike);
	df_array_free(&size_arr);
	df_array_free(&first_arr);
	df_array_free(&parent_arr);
}

/* ---- Overview creation --------------------------------------------------------------------------------------- */

typedef struct df_offer
{
	uint32_t person;
	float score;
	float against;
} df_offer;

static int32_t cmp_offer_desc(void* ctx, const void* a, const void* b)
{
	(void)ctx;
	const df_offer* oa = (const df_offer*)a;
	const df_offer* ob = (const df_offer*)b;
	if (oa->score != ob->score)
	{
		return oa->score > ob->score ? -1 : 1;
	}
	return 0;
}

static int32_t cmp_member_desc(void* ctx, const void* a, const void* b)
{
	(void)ctx;
	const df_person_member* ma = (const df_person_member*)a;
	const df_person_member* mb = (const df_person_member*)b;
	if (ma->score != mb->score)
	{
		return ma->score > mb->score ? -1 : 1;
	}
	if (ma->face != mb->face)
	{
		return ma->face < mb->face ? -1 : 1;
	}
	return 0;
}

static int32_t cmp_face_person_order(void* ctx, const void* a, const void* b)
{
	(void)ctx;
	const df_face_person* pa = (const df_face_person*)a;
	const df_face_person* pb = (const df_face_person*)b;
	if (pa->confirmed_pictures != pb->confirmed_pictures)
	{
		return pa->confirmed_pictures > pb->confirmed_pictures ? -1 : 1;
	}
	if (pa->pictures != pb->pictures)
	{
		return pa->pictures > pb->pictures ? -1 : 1;
	}
	const int32_t c = txt_icmp(pa->name, pb->name);
	return c < 0 ? -1 : (c > 0 ? 1 : 0);
}

static int32_t cmp_dd_string_exact(void* ctx, const void* a, const void* b)
{
	(void)ctx;
	const dd_string sa = *(const dd_string*)a;
	const dd_string sb = *(const dd_string*)b;
	const size_t min_len = sa.len < sb.len ? sa.len : sb.len;
	if (min_len > 0)
	{
		const int r = memcmp(sa.p, sb.p, min_len);
		if (r != 0)
		{
			return r < 0 ? -1 : 1;
		}
	}
	if (sa.len != sb.len)
	{
		return sa.len < sb.len ? -1 : 1;
	}
	return 0;
}

typedef struct df_profile_item
{
	uint32_t person;
	df_array positive; /* df_face_exemplar */
	df_array negative; /* df_face_exemplar */
} df_profile_item;

typedef struct df_u32_vec
{
	uint32_t key;
	df_array values; /* uint32_t */
} df_u32_vec;

static const df_array* find_u32_vec(const df_array* vecs, const df_hash* by_key, uint32_t key)
{
	uint64_t idx = 0;
	if (!df_hash_get(by_key, (uint64_t)key + 1u, &idx))
	{
		return NULL;
	}
	return &((const df_u32_vec*)df_array_at(vecs, (size_t)idx))->values;
}

static df_array* ensure_u32_vec(df_array* vecs, df_hash* by_key, uint32_t key)
{
	uint64_t idx = 0;
	if (df_hash_get(by_key, (uint64_t)key + 1u, &idx))
	{
		return &((df_u32_vec*)df_array_at(vecs, (size_t)idx))->values;
	}
	const size_t new_idx = vecs->count;
	df_u32_vec* v = (df_u32_vec*)df_array_push(vecs);
	if (v == NULL)
	{
		return NULL;
	}
	v->key = key;
	df_array_init(&v->values, sizeof(uint32_t));
	(void)df_hash_put(by_key, (uint64_t)key + 1u, (uint64_t)new_idx);
	return &v->values;
}

static bool has_u32_unsorted(const df_array* arr, uint32_t val)
{
	const uint32_t* p = (const uint32_t*)arr->p;
	for (size_t i = 0; i < arr->count; i++)
	{
		if (p[i] == val)
		{
			return true;
		}
	}
	return false;
}

/* ---- What is remembered of the comparing ---------------------------------------------------------------------- */

/* A face that looks like somebody's examples: how much, and how much like the faces that are not theirs. */
typedef struct df_alike_face
{
	uint32_t face;
	float score;
	float against;
} df_alike_face;

/* The faces that look like one set of examples, ascending: those before faces are compared, the rest are not yet. */
typedef struct df_remembered_set
{
	uint64_t key;
	uint32_t faces;
	bool wanted;
	df_array alike; /* df_alike_face */
} df_remembered_set;

void df_faces_memory_init(df_faces_memory* self)
{
	memset(self, 0, sizeof *self);
	df_array_init(&self->sets, sizeof(df_remembered_set));
	df_hash_init(&self->by_key);
}

static void memory_clear(df_faces_memory* self)
{
	for (size_t i = 0; i < self->sets.count; i++)
	{
		df_array_free(&((df_remembered_set*)df_array_at(&self->sets, i))->alike);
	}
	df_array_clear(&self->sets);
	df_hash_clear(&self->by_key);
}

void df_faces_memory_free(df_faces_memory* self)
{
	memory_clear(self);
	df_array_free(&self->sets);
	df_hash_free(&self->by_key);
	df_face_store_release(self->store);
	memset(self, 0, sizeof *self);
}

static uint64_t examples_key(uint64_t key, const df_array* examples)
{
	key = df_hash_combine(key, (uint64_t)examples->count);
	const df_face_exemplar* p = (const df_face_exemplar*)examples->p;
	for (size_t i = 0; i < examples->count; i++)
	{
		uint32_t scale = 0;
		memcpy(&scale, &p[i].hash.scale, sizeof scale);
		key = df_hash_combine(key, (uint64_t)p[i].face << 32 | scale);
		key = df_hash_combine(key,
		                      df_hash_bytes((dd_view_u8){(const uint8_t*)p[i].hash.values, sizeof p[i].hash.values}));
	}
	return key;
}

/* A set of examples to compare every face with, and how alike a face must be to be worth remembering. */
typedef struct df_example_set
{
	const df_array* positive; /* df_face_exemplar */
	const df_array* negative; /* df_face_exemplar; NULL: none */
	float least;
	size_t set; /* in df_faces_memory.sets */
} df_example_set;

typedef struct df_compare_ctx
{
	const df_face_store* store;
	df_faces_memory* memory;
	const df_array* examples; /* df_example_set */
	uint32_t faces;
	df_faces_cancel_fn* cancel;
	void* cancel_ctx;
	uint32_t stopped;
} df_compare_ctx;

/* Compares the faces a set has not seen yet. What was compared before the pass was cancelled is kept for the next. */
static void compare_examples_task(void* task_ctx, size_t begin, size_t end)
{
	df_compare_ctx* ctx = (df_compare_ctx*)task_ctx;
	for (size_t e = begin; e < end; e++)
	{
		const df_example_set* ex = (const df_example_set*)df_array_at(ctx->examples, e);
		df_remembered_set* set = (df_remembered_set*)df_array_at(&ctx->memory->sets, ex->set);
		for (; set->faces < ctx->faces; set->faces++)
		{
			if (sys_atomic_load_u32(&ctx->stopped) != 0)
			{
				return;
			}
			const uint32_t f = set->faces;
			if ((f & 255u) == 0 && ctx->cancel != NULL && ctx->cancel(ctx->cancel_ctx))
			{
				sys_atomic_store_u32(&ctx->stopped, 1u);
				return;
			}
			if (!df_face_store_entry(ctx->store, f)->has_hash)
			{
				continue;
			}
			const df_faces_hash query = df_face_store_hash(ctx->store, f);
			const float score = best_match(query, f, ex->positive);
			if (score >= ex->least)
			{
				const float against = ex->negative != NULL ? best_match(query, f, ex->negative) : DF_NOT_COMPARED;
				df_alike_face* alike = (df_alike_face*)df_array_push(&set->alike);
				if (alike == NULL)
				{
					sys_atomic_store_u32(&ctx->stopped, 1u);
					return;
				}
				*alike = (df_alike_face){f, score, against};
			}
		}
	}
}

static bool want_examples(df_faces_memory* memory, df_array* examples, const df_array* positive,
                          const df_array* negative, float least)
{
	uint32_t bits = 0;
	memcpy(&bits, &least, sizeof bits);
	uint64_t key = examples_key(bits, positive);
	key = negative != NULL ? examples_key(key, negative) : key;
	uint64_t at = 0;
	if (!df_hash_get(&memory->by_key, key, &at))
	{
		at = (uint64_t)memory->sets.count;
		df_remembered_set* set = (df_remembered_set*)df_array_push(&memory->sets);
		if (set == NULL)
		{
			return false;
		}
		memset(set, 0, sizeof *set);
		set->key = key;
		df_array_init(&set->alike, sizeof(df_alike_face));
		if (df_hash_put(&memory->by_key, key, at) != DD_OK)
		{
			memory->sets.count--;
			return false;
		}
	}
	((df_remembered_set*)df_array_at(&memory->sets, (size_t)at))->wanted = true;
	df_example_set* ex = (df_example_set*)df_array_push(examples);
	if (ex == NULL)
	{
		return false;
	}
	*ex = (df_example_set){positive, negative, least, (size_t)at};
	return true;
}

/* Drops the sets nobody has any more, once every set wanted is found or made. */
static void forget_unwanted(df_faces_memory* memory, df_array* examples)
{
	size_t kept = 0;
	df_hash_clear(&memory->by_key);
	df_remembered_set* sets = (df_remembered_set*)memory->sets.p;
	df_example_set* ex = (df_example_set*)examples->p;
	for (size_t i = 0; i < memory->sets.count; i++)
	{
		if (!sets[i].wanted)
		{
			df_array_free(&sets[i].alike);
			continue;
		}
		sets[i].wanted = false;
		(void)df_hash_put(&memory->by_key, sets[i].key, (uint64_t)kept);
		for (size_t e = 0; e < examples->count; e++)
		{
			ex[e].set = ex[e].set == i ? kept : ex[e].set;
		}
		sets[kept++] = sets[i];
	}
	memory->sets.count = kept;
}

/* Purpose: whom each unknown face looks like, near, and whether it looks like what is no face. Only the examples that
   changed since memory was last used, and the faces added since, are compared; the rest is read from it. Answers false
   where cancelled. */
static bool score_unknown(const df_face_store* store, const df_overview* o, const df_array* profiles,
                          const df_array* unlike, const df_array* never_offer, const df_hash* never_by_face,
                          const df_faces_tuning* t, df_faces_memory* memory, df_array* near, uint8_t* like_not_a_face,
                          df_faces_cancel_fn* cancel, void* cancel_ctx, df_faces_parallel_fn* parallel,
                          void* parallel_ctx)
{
	if (memory->store != store)
	{
		memory_clear(memory);
		df_face_store_release(memory->store);
		memory->store = df_face_store_retain(store);
	}
	for (size_t i = 0; i < memory->sets.count; i++)
	{
		((df_remembered_set*)df_array_at(&memory->sets, i))->wanted = false;
	}

	df_array examples;
	df_array_init(&examples, sizeof(df_example_set));
	bool made = true;
	for (size_t i = 0; made && i < profiles->count; i++)
	{
		const df_profile_item* pr = (const df_profile_item*)df_array_at(profiles, i);
		made = want_examples(memory, &examples, &pr->positive, &pr->negative, t->confident - t->margin);
	}
	made = made && (unlike->count == 0 || want_examples(memory, &examples, unlike, NULL, t->same_face));
	if (!made)
	{
		df_array_free(&examples);
		return false;
	}
	forget_unwanted(memory, &examples);

	/* Two people with the same examples share a set, which only one task may fill. */
	df_array tasks;
	df_array_init(&tasks, sizeof(df_example_set));
	for (size_t i = 0; i < examples.count; i++)
	{
		const df_example_set* ex = (const df_example_set*)df_array_at(&examples, i);
		df_remembered_set* set = (df_remembered_set*)df_array_at(&memory->sets, ex->set);
		if (!set->wanted && set->faces < df_face_store_face_count(store))
		{
			df_example_set* task = (df_example_set*)df_array_push(&tasks);
			if (task == NULL)
			{
				made = false;
				break;
			}
			*task = *ex;
			set->wanted = true;
		}
	}

	df_compare_ctx ctx;
	memset(&ctx, 0, sizeof ctx);
	ctx.store = store;
	ctx.memory = memory;
	ctx.examples = &tasks;
	ctx.faces = df_face_store_face_count(store);
	ctx.cancel = cancel;
	ctx.cancel_ctx = cancel_ctx;
	if (made && tasks.count > 0)
	{
		if (parallel != NULL)
		{
			parallel(parallel_ctx, tasks.count, compare_examples_task, &ctx);
		}
		else
		{
			compare_examples_task(&ctx, 0, tasks.count);
		}
	}
	df_array_free(&tasks);
	if (!made || sys_atomic_load_u32(&ctx.stopped) != 0 || (cancel != NULL && cancel(cancel_ctx)))
	{
		df_array_free(&examples);
		return false;
	}

	/* The unknown faces and each set's are both ascending. */
	const uint32_t* unk_p = (const uint32_t*)o->unknown.p;
	for (size_t e = 0; e < examples.count; e++)
	{
		const df_example_set* ex = (const df_example_set*)df_array_at(&examples, e);
		const df_array* alike = &((const df_remembered_set*)df_array_at(&memory->sets, ex->set))->alike;
		const df_alike_face* ap = (const df_alike_face*)alike->p;
		size_t u = 0;
		for (size_t i = 0; i < alike->count; i++)
		{
			while (u < o->unknown.count && unk_p[u] < ap[i].face)
			{
				u++;
			}
			if (u == o->unknown.count)
			{
				break;
			}
			if (unk_p[u] != ap[i].face)
			{
				continue;
			}
			if (e >= profiles->count)
			{
				like_not_a_face[u] = 1u;
				continue;
			}
			/* Someone confirmed in this file already is scored too: a video may show them again. */
			const uint32_t person = ((const df_profile_item*)df_array_at(profiles, e))->person;
			const df_array* denied = find_u32_vec(never_offer, never_by_face, ap[i].face);
			if (denied != NULL && has_u32_unsorted(denied, person))
			{
				continue;
			}
			df_offer* of = (df_offer*)df_array_push(&near[u]);
			if (of != NULL)
			{
				*of = (df_offer){person, ap[i].score, ap[i].against};
			}
		}
	}
	df_array_free(&examples);
	for (size_t u = 0; u < o->unknown.count; u++)
	{
		(void)df_array_sort(&near[u], cmp_offer_desc, NULL);
	}
	return true;
}

/* A face with someone confirmed on it, or offered for it. */
typedef struct df_placed_face
{
	uint32_t face;
	uint32_t person;
} df_placed_face;

typedef struct df_placed_face_view
{
	const df_placed_face* p;
	size_t len;
} df_placed_face_view;

/* Purpose: how much face f looks like person: like one of their faces in this video, or like all that is known of them.
   Answers DF_NOT_COMPARED where they do not look enough alike for one person, or are on screen with f: a frame is read
   every second or two, so what seems to be on screen together may have followed, and a face as alike as together_alike
   goes by its looks. */
static float likeness_in_clip(const df_overview* o, const df_faces_tuning* t, df_placed_face_view placed,
                              const df_array* again, const df_array* offers, uint32_t f, uint32_t person)
{
	float in_clip = DF_NOT_COMPARED;
	for (size_t i = 0; i < placed.len; i++)
	{
		if (placed.p[i].person != person)
		{
			continue;
		}
		const float s = df_faces_similarity_at(o->store, placed.p[i].face, f);
		if (s < t->together_alike && !df_face_store_apart(o->store, placed.p[i].face, f))
		{
			return DF_NOT_COMPARED;
		}
		in_clip = s > in_clip ? s : in_clip;
	}
	for (size_t i = 0; i < again->count; i++)
	{
		const df_placed_face* other = (const df_placed_face*)df_array_at(again, i);
		if (other->person == person && !df_face_store_apart(o->store, other->face, f))
		{
			return DF_NOT_COMPARED;
		}
	}
	float known = DF_NOT_COMPARED;
	for (size_t i = 0; i < offers->count; i++)
	{
		const df_offer* l = (const df_offer*)df_array_at(offers, i);
		if (l->person == person)
		{
			known = l->score;
			break;
		}
	}
	const float score = in_clip > known ? in_clip : known;
	return score >= t->offer_in_clip ? score : DF_NOT_COMPARED;
}

/* Purpose: whether someone is confirmed in this video. */
static bool is_placed(df_placed_face_view placed, uint32_t person)
{
	for (size_t i = 0; i < placed.len; i++)
	{
		if (placed.p[i].person == person)
		{
			return true;
		}
	}
	return false;
}

/* Purpose: offers the people confirmed in a video for its other faces: a person who turns, or steps into other light, is
   often found twice. Only for a face never on screen with them, small and turned ones too, and more like them than like
   anyone else confirmed there by the usual margin; being there gives them a start of in_clip on everyone who is not,
   and on the faces that were said not to be theirs.
   The most alike goes first, so that a second face offered is apart from it too. */
static void offer_again_in_clip(df_overview* o, const df_faces_tuning* t, df_placed_face_view placed, dd_view_u32 faces,
                                const df_array* near_offers, const df_array* never_offer, const df_hash* never_by_face,
                                df_array* again)
{
	for (;;)
	{
		df_placed_face best = {0, 0};
		float best_score = DF_NOT_COMPARED;
		for (size_t u = 0; u < faces.len; u++)
		{
			const uint32_t f = faces.p[u];
			bool done = !df_face_store_entry(o->store, f)->has_hash;
			for (size_t i = 0; !done && i < again->count; i++)
			{
				done = ((const df_placed_face*)df_array_at(again, i))->face == f;
			}
			if (done)
			{
				continue;
			}
			const df_array* denied = find_u32_vec(never_offer, never_by_face, f);
			for (size_t p = 0; p < placed.len; p++)
			{
				const uint32_t person = placed.p[p].person;
				if (denied != NULL && has_u32_unsorted(denied, person))
				{
					continue;
				}
				const float score = likeness_in_clip(o, t, placed, again, &near_offers[u], f, person);
				if (score <= best_score)
				{
					continue;
				}
				const df_face_person* who = (const df_face_person*)df_array_at(&o->people, person);
				float rival = best_match(df_face_store_hash(o->store, f), f, &who->negative) - t->in_clip;
				for (size_t i = 0; i < placed.len; i++)
				{
					const float s = placed.p[i].person == person
					                    ? DF_NOT_COMPARED
					                    : df_faces_similarity_at(o->store, placed.p[i].face, f);
					rival = s > rival ? s : rival;
				}
				for (size_t i = 0; i < near_offers[u].count; i++)
				{
					const df_offer* l = (const df_offer*)df_array_at(&near_offers[u], i);
					if (l->person != person)
					{
						const float s = is_placed(placed, l->person) ? l->score : l->score - t->in_clip;
						rival = s > rival ? s : rival;
					}
				}
				if (score - rival >= t->margin)
				{
					best = (df_placed_face){f, person};
					best_score = score;
				}
			}
		}
		if (best_score <= DF_NOT_COMPARED)
		{
			return;
		}
		df_placed_face* kept = (df_placed_face*)df_array_push(again);
		df_person_member* pm = (df_person_member*)df_array_push(
			&((df_face_person*)df_array_at(&o->people, best.person))->suggested);
		if (kept == NULL || pm == NULL)
		{
			return;
		}
		*kept = best;
		pm->face = best.face;
		pm->score = best_score;
		pm->kind = DF_MEMBER_SUGGESTED;
	}
}

static void add_contradicted_name(df_overview* o, dd_string path, dd_string name)
{
	const dd_string ipath = df_intern(path);
	const dd_string iname = df_intern(name);
	const uint64_t pk = df_item_key(ipath);
	uint64_t idx64 = 0;
	df_contradicted_entry* ce = NULL;
	if (df_hash_get(&o->contradicted_by_path, pk, &idx64))
	{
		ce = (df_contradicted_entry*)df_array_at(&o->contradicted, (size_t)idx64);
	}
	else
	{
		const size_t idx = o->contradicted.count;
		ce = (df_contradicted_entry*)df_array_push(&o->contradicted);
		if (ce == NULL)
		{
			return;
		}
		ce->path = ipath;
		df_array_init(&ce->names, sizeof(dd_string));
		(void)df_hash_put(&o->contradicted_by_path, pk, (uint64_t)idx);
	}
	if (contains_name(&ce->names, iname))
	{
		return;
	}
	dd_string* np = (dd_string*)df_array_push(&ce->names);
	if (np != NULL)
	{
		*np = iname;
	}

	const uint64_t nk = df_hash_string_nocase(iname);
	uint64_t aidx64 = 0;
	if (df_hash_get(&o->count_adjustments_by_name, nk, &aidx64))
	{
		df_count_adjustment* ca = (df_count_adjustment*)df_array_at(&o->count_adjustments, (size_t)aidx64);
		ca->delta--;
	}
	else
	{
		const size_t idx = o->count_adjustments.count;
		df_count_adjustment* ca = (df_count_adjustment*)df_array_push(&o->count_adjustments);
		if (ca != NULL)
		{
			ca->name = iname;
			ca->delta = -1;
			(void)df_hash_put(&o->count_adjustments_by_name, nk, (uint64_t)idx);
		}
	}
}

static bool mark_overrides_file_name(const df_overview* o, const df_hash* by_name, const df_hash* by_id,
                                     const df_face_mark* mark, dd_string raw_name)
{
	if (mark == NULL)
	{
		return false;
	}
	if (mark->visibility != DF_FACE_VISIBILITY_VISIBLE)
	{
		return true;
	}
	const dd_string canonical = df_roster_canonical_name(o->roster, raw_name);
	uint64_t p_idx64 = 0;
	if (df_hash_get(by_name, df_hash_string_nocase(canonical), &p_idx64))
	{
		const df_face_person* fp = (const df_face_person*)df_array_at(&o->people, (size_t)p_idx64);
		if (binary_search_u32(&mark->rejected, fp->id))
		{
			return true;
		}
	}
	if (mark->person != 0)
	{
		uint64_t assigned_idx64 = 0;
		if (!df_hash_get(by_id, (uint64_t)mark->person + 1u, &assigned_idx64))
		{
			return true;
		}
		const df_face_person* assigned = (const df_face_person*)df_array_at(&o->people, (size_t)assigned_idx64);
		if (txt_icmp(assigned->name, canonical) != 0)
		{
			return true;
		}
	}
	return false;
}

typedef struct df_spelling_count
{
	dd_string name;
	int32_t count;
} df_spelling_count;

/* ---- People named in a file with no face to show for it ------------------------------------------------------- */

typedef struct df_named_file
{
	dd_string path;  /* interned */
	uint32_t person; /* The book's stable ID, which outlasts the sorting of the overview's people. */
	uint32_t run;    /* The file's faces, or UINT32_MAX where it has not been read for them. */
	bool in_file;    /* Its own metadata names them too. Only where run is UINT32_MAX. */
} df_named_file;

/* Purpose: whether names, a file's own list of the people in it, holds name and nothing the user said contradicts it. */
static bool names_hold_person(const df_overview* o, dd_string names, dd_string path, dd_string name)
{
	const size_t count = names.len > 0 ? txt_str_split_count(names, true, NULL) : 0;
	df_array parts;
	df_array_init(&parts, sizeof(dd_string));
	bool found = false;
	if (count > 0 && df_array_reserve(&parts, count) == DD_OK)
	{
		size_t got = 0;
		(void)txt_str_split(names, true, NULL, (dd_slice_string){(dd_string*)parts.p, count}, &got);
		for (size_t i = 0; !found && i < got; i++)
		{
			const dd_string raw = txt_str_trim(((const dd_string*)parts.p)[i]);
			found = txt_icmp(df_roster_canonical_name(o->roster, raw), name) == 0 &&
			        !df_overview_file_name_contradicted(o, path, raw);
		}
	}
	df_array_free(&parts);
	return found;
}

static void count_one_more(df_overview* o, dd_string name)
{
	const uint64_t key = df_hash_string_nocase(name);
	uint64_t at = 0;
	if (df_hash_get(&o->count_adjustments_by_name, key, &at))
	{
		((df_count_adjustment*)df_array_at(&o->count_adjustments, (size_t)at))->delta++;
		return;
	}
	at = (uint64_t)o->count_adjustments.count;
	df_count_adjustment* ca = (df_count_adjustment*)df_array_push(&o->count_adjustments);
	ca->name = name;
	ca->delta = 1;
	(void)df_hash_put(&o->count_adjustments_by_name, key, at);
}

static void find_named_files(const df_overview* o, const struct df_face_store* store, const df_picture_marks* pm,
                             df_faces_regions_fn* regions, void* regions_ctx, df_array* out)
{
	for (size_t i = 0; i < pm->marks.count; i++)
	{
		const df_face_mark* m = (const df_face_mark*)df_array_at(&pm->marks, i);
		const df_kept_person* who = df_face_mark_is_name_only(m) ? df_roster_person(o->roster, m->person) : NULL;
		if (who == NULL)
		{
			continue;
		}
		df_named_file nf = {.path = pm->path, .person = m->person, .run = UINT32_MAX};
		if (!df_face_store_find(store, pm->path, &nf.run))
		{
			nf.run = UINT32_MAX;
			df_picture_evidence info;
			df_picture_evidence_init(&info);
			regions(regions_ctx, pm->path, &info);
			nf.in_file = names_hold_person(o, info.names, pm->path, who->name);
			df_picture_evidence_free(&info);
		}
		*(df_named_file*)df_array_push(out) = nf;
	}
}

static df_picture_people_entry* people_of_picture(df_overview* o, dd_string path)
{
	const uint64_t key = df_item_key(path);
	uint64_t at = 0;
	if (df_hash_get(&o->picture_people_by_path, key, &at))
	{
		return (df_picture_people_entry*)df_array_at(&o->picture_people, (size_t)at);
	}
	at = (uint64_t)o->picture_people.count;
	df_picture_people_entry* pe = (df_picture_people_entry*)df_array_push(&o->picture_people);
	pe->path = path;
	df_array_init(&pe->people, sizeof(df_picture_person));
	(void)df_hash_put(&o->picture_people_by_path, key, at);
	return pe;
}

/* Purpose: puts those people among the ones in their files, as confirmed as a face confirmed. The overview's people are
   in their final order. */
static void name_files(df_overview* o, const df_array* named_files)
{
	for (size_t i = 0; i < named_files->count; i++)
	{
		const df_named_file* nf = (const df_named_file*)df_array_at(named_files, i);
		uint32_t person = 0;
		while (person < o->people.count && ((const df_face_person*)df_array_at(&o->people, person))->id != nf->person)
		{
			person++;
		}
		if (person == o->people.count)
		{
			continue;
		}
		df_array* people = &people_of_picture(o, nf->path)->people;
		df_picture_person* pp = NULL;
		for (size_t j = 0; pp == NULL && j < people->count; j++)
		{
			df_picture_person* at = (df_picture_person*)df_array_at(people, j);
			pp = at->person == person ? at : NULL;
		}
		if (pp == NULL)
		{
			pp = (df_picture_person*)df_array_push(people);
			pp->person = person;
		}
		pp->confirmed = true;
	}
}

df_overview* df_overview_create_for_test(void)
{
	df_overview* o = (df_overview*)(void*)df_shared_alloc(sizeof(df_overview), DF_SHARED_FACE_OVERVIEW,
	                                                      overview_release_fn);
	if (o == NULL)
	{
		return NULL;
	}
	df_array_init(&o->people, sizeof(df_face_person));
	df_array_init(&o->unknown, sizeof(uint32_t));
	df_array_init(&o->hidden, sizeof(uint32_t));
	df_array_init(&o->not_faces, sizeof(uint32_t));
	df_array_init(&o->unknown_by_similarity, sizeof(uint32_t));
	df_array_init(&o->unknown_runs, sizeof(uint32_t));
	df_array_init(&o->probably_not_faces, sizeof(uint32_t));
	df_array_init(&o->members, sizeof(df_face_membership));
	df_hash_init(&o->members_by_face);
	df_array_init(&o->ruled_out, sizeof(df_face_ruled_out));
	df_hash_init(&o->ruled_out_by_face);
	df_array_init(&o->picture_people, sizeof(df_picture_people_entry));
	df_hash_init(&o->picture_people_by_path);
	df_array_init(&o->contradicted, sizeof(df_contradicted_entry));
	df_hash_init(&o->contradicted_by_path);
	df_array_init(&o->count_adjustments, sizeof(df_count_adjustment));
	df_hash_init(&o->count_adjustments_by_name);
	return o;
}

const df_overview* df_faces_make_overview(const struct df_face_store* store, df_faces_regions_fn* regions,
                                          void* regions_ctx, df_face_book* book, df_faces_cancel_fn* cancel,
                                          void* cancel_ctx, const df_faces_tuning* t, df_faces_parallel_fn* parallel,
                                          void* parallel_ctx)
{
	df_faces_memory memory;
	df_faces_memory_init(&memory);
	const df_overview* o = df_faces_make_overview_again(store, regions, regions_ctx, book, cancel, cancel_ctx, t,
	                                                    parallel, parallel_ctx, &memory);
	df_faces_memory_free(&memory);
	return o;
}

const df_overview* df_faces_make_overview_again(const struct df_face_store* store, df_faces_regions_fn* regions,
                                                void* regions_ctx, df_face_book* book, df_faces_cancel_fn* cancel,
                                                void* cancel_ctx, const df_faces_tuning* t,
                                                df_faces_parallel_fn* parallel, void* parallel_ctx,
                                                df_faces_memory* memory)
{
	if (store == NULL || (cancel != NULL && cancel(cancel_ctx)))
	{
		return NULL;
	}
	if (t == NULL)
	{
		t = df_faces_defaults();
	}

	df_overview* o = (df_overview*)(void*)df_shared_alloc(sizeof(df_overview), DF_SHARED_FACE_OVERVIEW,
	                                                      overview_release_fn);
	if (o == NULL)
	{
		return NULL;
	}
	o->store = df_face_store_retain(store);
	o->generation = df_face_store_generation(store);
	o->book_generation = df_face_book_generation(book);
	o->roster = df_face_book_people(book);

	df_array_init(&o->people, sizeof(df_face_person));
	df_array_init(&o->unknown, sizeof(uint32_t));
	df_array_init(&o->hidden, sizeof(uint32_t));
	df_array_init(&o->not_faces, sizeof(uint32_t));
	df_array_init(&o->unknown_by_similarity, sizeof(uint32_t));
	df_array_init(&o->unknown_runs, sizeof(uint32_t));
	df_array_init(&o->probably_not_faces, sizeof(uint32_t));
	df_array_init(&o->members, sizeof(df_face_membership));
	df_hash_init(&o->members_by_face);
	df_array_init(&o->ruled_out, sizeof(df_face_ruled_out));
	df_hash_init(&o->ruled_out_by_face);
	df_array_init(&o->picture_people, sizeof(df_picture_people_entry));
	df_hash_init(&o->picture_people_by_path);
	df_array_init(&o->contradicted, sizeof(df_contradicted_entry));
	df_hash_init(&o->contradicted_by_path);
	df_array_init(&o->count_adjustments, sizeof(df_count_adjustment));
	df_hash_init(&o->count_adjustments_by_name);

	df_array marks;
	df_array_init(&marks, sizeof(df_picture_marks));
	df_hash marks_by_path;
	df_hash_init(&marks_by_path);
	df_array signatures;
	df_array_init(&signatures, sizeof(df_signature_mark_entry));
	(void)df_face_book_all_marks(book, &marks);
	for (size_t i = 0; i < marks.count; i++)
	{
		const df_picture_marks* pm = (const df_picture_marks*)df_array_at(&marks, i);
		(void)df_hash_put(&marks_by_path, df_item_key(pm->path), (uint64_t)i);
	}
	(void)df_face_book_all_signatures(book, &signatures);

	const uint32_t runs = df_face_store_run_count(store);
	const uint32_t model = df_faces_model_id();

	df_hash by_name;
	df_hash_init(&by_name);
	df_hash by_id;
	df_hash_init(&by_id);
	df_array spellings; /* df_array of df_spelling_count */
	df_array_init(&spellings, sizeof(df_array));

	for (size_t i = 0; i < o->roster->people.count; i++)
	{
		const df_kept_person* kp = (const df_kept_person*)df_array_at(&o->roster->people, i);
		if (kp->name.len == 0)
		{
			continue;
		}
		const uint64_t nk = df_hash_string_nocase(kp->name);
		uint64_t pidx64 = 0;
		if (!df_hash_get(&by_name, nk, &pidx64))
		{
			pidx64 = (uint64_t)o->people.count;
			df_face_person* fp = (df_face_person*)df_array_push(&o->people);
			face_person_init(fp);
			fp->id = kp->id;
			fp->name = kp->name;
			df_array* sp = (df_array*)df_array_push(&spellings);
			df_array_init(sp, sizeof(df_spelling_count));
			(void)df_hash_put(&by_name, nk, pidx64);
		}
		(void)df_hash_put(&by_id, (uint64_t)kp->id + 1u, pidx64);
	}

	df_array years;
	df_array_init(&years, sizeof(int32_t));
	df_array taken_on;
	df_array_init(&taken_on, sizeof(int64_t));
	df_array file_names;
	df_array_init(&file_names, sizeof(dd_string));
	(void)df_array_reserve(&years, runs);
	(void)df_array_reserve(&taken_on, runs);
	(void)df_array_reserve(&file_names, runs);
	for (uint32_t r = 0; r < runs; r++)
	{
		(void)df_array_push(&years);
		(void)df_array_push(&taken_on);
		(void)df_array_push(&file_names);
	}
	int32_t* years_p = (int32_t*)years.p;
	int64_t* taken_p = (int64_t*)taken_on.p;
	dd_string* fnames_p = (dd_string*)file_names.p;

	df_array negatives;
	df_array_init(&negatives, sizeof(df_array));
	df_array positives;
	df_array_init(&positives, sizeof(df_array));
	for (size_t i = 0; i < o->people.count; i++)
	{
		df_array_init((df_array*)df_array_push(&negatives), sizeof(df_face_exemplar));
		df_array_init((df_array*)df_array_push(&positives), sizeof(df_face_exemplar));
	}

	df_array unlike;
	df_array_init(&unlike, sizeof(df_face_exemplar));
	df_array never_offer;
	df_array_init(&never_offer, sizeof(df_u32_vec));
	df_hash never_by_face;
	df_hash_init(&never_by_face);
	df_array represented; /* df_face_signature, sorted or linear? Let's use df_array sorted/binary search */
	df_array_init(&represented, sizeof(df_face_signature));
	df_array occupied;
	df_array_init(&occupied, sizeof(df_u32_vec));
	df_hash occupied_by_run;
	df_hash_init(&occupied_by_run);
	df_array placed_here; /* df_placed_face, in the order of the files */
	df_array_init(&placed_here, sizeof(df_placed_face));
	df_array named_offers_face;
	df_array_init(&named_offers_face, sizeof(uint32_t));
	df_array named_offers_person;
	df_array_init(&named_offers_person, sizeof(uint32_t));
	df_hash visited_marked_paths;
	df_hash_init(&visited_marked_paths);

	bool cancelled = false;
	for (uint32_t r = 0; r < runs; r++)
	{
		if ((r & 255u) == 0 && cancel != NULL && cancel(cancel_ctx))
		{
			cancelled = true;
			break;
		}
		const df_picture_run* run = df_face_store_run(store, r);
		if (!df_picture_run_is_current(run) || run->model != model || run->count == 0)
		{
			continue;
		}
		df_picture_evidence info;
		df_picture_evidence_init(&info);
		regions(regions_ctx, run->path, &info);
		years_p[r] = info.year;
		taken_p[r] = info.taken;
		fnames_p[r] = info.names;

		df_array found;
		df_array_init(&found, sizeof(df_faces_found_face));
		df_array boxes;
		df_array_init(&boxes, sizeof(df_rectd));
		(void)df_array_reserve(&found, run->count);
		(void)df_array_reserve(&boxes, run->count);
		for (uint32_t i = 0; i < run->count; i++)
		{
			df_faces_found_face* ff = (df_faces_found_face*)df_array_push(&found);
			df_faces_found_face_init(ff);
			const df_rectd b = df_face_entry_bounds(df_face_store_entry(store, run->first + i));
			ff->box = b;
			*(df_rectd*)df_array_push(&boxes) = b;
		}

		df_array matched;
		df_array_init(&matched, sizeof(int32_t));
		(void)df_faces_match_regions((df_faces_named_region_view){(const df_faces_named_region*)info.regions.p,
		                                                          info.regions.count},
		                             (df_faces_found_face_view){(const df_faces_found_face*)found.p, found.count},
		                             &matched);

		df_array name_of;
		df_array_init(&name_of, sizeof(dd_string));
		for (uint32_t i = 0; i < run->count; i++)
		{
			*(dd_string*)df_array_push(&name_of) = df_string_empty();
		}
		dd_string* name_of_p = (dd_string*)name_of.p;

		df_array retained;
		df_array_init(&retained, sizeof(dd_string));
		df_array overridden;
		df_array_init(&overridden, sizeof(dd_string));

		uint64_t pic_idx64 = 0;
		const df_picture_marks* picture = NULL;
		if (df_hash_get(&marks_by_path, df_item_key(run->path), &pic_idx64))
		{
			picture = (const df_picture_marks*)df_array_at(&marks, (size_t)pic_idx64);
			(void)df_hash_put(&visited_marked_paths, df_item_key(run->path), 1u);
		}

		const int32_t* matched_p = (const int32_t*)matched.p;
		for (size_t k = 0; k < matched.count; k++)
		{
			const df_faces_named_region* reg = (const df_faces_named_region*)df_array_at(&info.regions, k);
			if (reg->name.len == 0)
			{
				continue;
			}
			if (matched_p[k] >= 0)
			{
				name_of_p[matched_p[k]] = reg->name;
			}
			else
			{
				const df_face_mark* mark = (picture != NULL && df_faces_named_region_has_area(reg))
				                               ? df_faces_find_mark((df_face_mark_view){(const df_face_mark*)
				                                                                            picture->marks.p,
				                                                                        picture->marks.count},
				                                                    reg->area, 0)
				                               : NULL;
				if (mark_overrides_file_name(o, &by_name, &by_id, mark, reg->name))
				{
					*(dd_string*)df_array_push(&overridden) = reg->name;
				}
				else
				{
					*(dd_string*)df_array_push(&retained) = reg->name;
				}
			}
		}

		df_array mark_of;
		df_array_init(&mark_of, sizeof(const df_face_mark*));
		for (uint32_t i = 0; i < run->count; i++)
		{
			*(const df_face_mark**)df_array_push(&mark_of) = NULL;
		}
		const df_face_mark** mark_of_p = (const df_face_mark**)mark_of.p;
		if (picture != NULL)
		{
			df_array matched_marks;
			df_array_init(&matched_marks, sizeof(int32_t));
			(void)df_faces_match_marks((df_face_mark_view){(const df_face_mark*)picture->marks.p, picture->marks.count},
			                           (df_rectd_view){(const df_rectd*)boxes.p, boxes.count}, &matched_marks);
			const int32_t* mm_p = (const int32_t*)matched_marks.p;
			for (size_t k = 0; k < matched_marks.count; k++)
			{
				if (mm_p[k] >= 0)
				{
					mark_of_p[mm_p[k]] = (const df_face_mark*)df_array_at(&picture->marks, k);
				}
			}
			df_array_free(&matched_marks);
		}

		for (uint32_t i = 0; i < run->count; i++)
		{
			const uint32_t f = run->first + i;
			const df_face_entry* entry = df_face_store_entry(store, f);
			const df_face_mark* mark = mark_of_p[i];
			const bool has_hash = entry->has_hash;
			df_face_signature signature;
			memset(&signature, 0, sizeof signature);
			if (has_hash)
			{
				signature = df_face_store_signature(store, f);
			}
			if (mark != NULL && mark->has_signature &&
			    (!has_hash || !df_face_signature_eq(&mark->signature, &signature)))
			{
				mark = NULL;
			}
			bool train = has_hash;
			if (has_hash)
			{
				const df_signature_mark_entry* sig_p = (const df_signature_mark_entry*)signatures.p;
				size_t lo = 0;
				size_t hi = signatures.count;
				while (lo < hi)
				{
					const size_t mid = lo + (hi - lo) / 2u;
					if (df_face_signature_cmp(&sig_p[mid].key, &signature) < 0)
					{
						lo = mid + 1u;
					}
					else
					{
						hi = mid;
					}
				}
				if (lo < signatures.count && df_face_signature_eq(&sig_p[lo].key, &signature) && sig_p[lo].has_mark)
				{
					mark = &sig_p[lo].mark;
					bool seen_sig = false;
					for (size_t ri = 0; ri < represented.count; ri++)
					{
						if (df_face_signature_eq((const df_face_signature*)df_array_at(&represented, ri), &signature))
						{
							seen_sig = true;
							break;
						}
					}
					if (!seen_sig)
					{
						*(df_face_signature*)df_array_push(&represented) = signature;
						train = true;
					}
					else
					{
						train = false;
					}
				}
			}

			const dd_string name = name_of_p[i];
			const df_face_visibility vis = mark != NULL ? mark->visibility
			                                            : (df_face_entry_is_hidden(entry) ? DF_FACE_VISIBILITY_HIDDEN
			                                                                              : DF_FACE_VISIBILITY_VISIBLE);
			const bool is_hidden = (vis != DF_FACE_VISIBILITY_VISIBLE);
			bool has_placed = false;
			uint32_t placed = 0;
			df_member_kind kind = DF_MEMBER_CONFIRMED;

			if (mark != NULL)
			{
				uint64_t p_idx64 = 0;
				if (mark->person != 0 && df_hash_get(&by_id, (uint64_t)mark->person + 1u, &p_idx64))
				{
					has_placed = true;
					placed = (uint32_t)p_idx64;
				}
				if (mark->rejected.count > 0)
				{
					const size_t ro_idx = o->ruled_out.count;
					df_face_ruled_out* ro = (df_face_ruled_out*)df_array_push(&o->ruled_out);
					ro->face = f;
					df_array_init(&ro->person_ids, sizeof(uint32_t));
					(void)df_array_copy(&ro->person_ids, &mark->rejected);
					(void)df_hash_put(&o->ruled_out_by_face, (uint64_t)f + 1u, (uint64_t)ro_idx);
				}
				for (size_t ri = 0; ri < mark->rejected.count; ri++)
				{
					const uint32_t rid = *(const uint32_t*)df_array_at(&mark->rejected, ri);
					uint64_t r_idx64 = 0;
					if (df_hash_get(&by_id, (uint64_t)rid + 1u, &r_idx64))
					{
						const uint32_t rp = (uint32_t)r_idx64;
						df_array* no = ensure_u32_vec(&never_offer, &never_by_face, f);
						*(uint32_t*)df_array_push(no) = rp;
						if (train && !is_hidden)
						{
							df_array* neg = (df_array*)df_array_at(&negatives, rp);
							df_face_exemplar* ex = (df_face_exemplar*)df_array_push(neg);
							ex->face = f;
							ex->hash = signature.hash;
							ex->quality = entry_quality(entry);
						}
					}
				}
			}

			if (name.len > 0)
			{
				const dd_string canonical = df_roster_canonical_name(o->roster, name);
				uint64_t p_idx64 = 0;
				bool rejected = false;
				if (mark != NULL && df_hash_get(&by_name, df_hash_string_nocase(canonical), &p_idx64))
				{
					const df_face_person* fp = (const df_face_person*)df_array_at(&o->people, (size_t)p_idx64);
					rejected = binary_search_u32(&mark->rejected, fp->id);
				}
				const df_face_person* placed_p = has_placed ? (const df_face_person*)df_array_at(&o->people, placed)
				                                            : NULL;
				if (is_hidden || rejected || (has_placed && txt_icmp(placed_p->name, canonical) != 0))
				{
					*(dd_string*)df_array_push(&overridden) = name;
				}
				else
				{
					*(dd_string*)df_array_push(&retained) = name;
					if (!has_placed)
					{
						uint64_t np_idx64 = 0;
						if (!df_hash_get(&by_name, df_hash_string_nocase(canonical), &np_idx64))
						{
							np_idx64 = (uint64_t)o->people.count;
							df_face_person* fp = (df_face_person*)df_array_push(&o->people);
							face_person_init(fp);
							fp->id = 0;
							fp->name = df_intern(canonical);
							df_array_init((df_array*)df_array_push(&spellings), sizeof(df_spelling_count));
							df_array_init((df_array*)df_array_push(&negatives), sizeof(df_face_exemplar));
							df_array_init((df_array*)df_array_push(&positives), sizeof(df_face_exemplar));
							(void)df_hash_put(&by_name, df_hash_string_nocase(fp->name), np_idx64);
						}
						placed = (uint32_t)np_idx64;
						has_placed = true;
						kind = DF_MEMBER_NAMED;
					}
				}
			}

			if (is_hidden)
			{
				*(uint32_t*)df_array_push(&o->hidden) = f;
				if (vis == DF_FACE_VISIBILITY_NOT_A_FACE)
				{
					*(uint32_t*)df_array_push(&o->not_faces) = f;
					if (train)
					{
						df_face_exemplar* ex = (df_face_exemplar*)df_array_push(&unlike);
						ex->face = f;
						ex->hash = signature.hash;
						ex->quality = entry_quality(entry);
					}
				}
			}
			else if (has_placed)
			{
				df_face_person* fp = (df_face_person*)df_array_at(&o->people, placed);
				df_person_member* pm = (df_person_member*)df_array_push(&fp->confirmed);
				pm->face = f;
				pm->score = DF_NOT_COMPARED;
				pm->kind = kind;
				if (train)
				{
					df_array* pos = (df_array*)df_array_at(&positives, placed);
					df_face_exemplar* ex = (df_face_exemplar*)df_array_push(pos);
					ex->face = f;
					ex->hash = signature.hash;
					ex->quality = entry_quality(entry);
				}
				df_array* occ = ensure_u32_vec(&occupied, &occupied_by_run, r);
				*(uint32_t*)df_array_push(occ) = placed;
				if (run->video && has_hash)
				{
					df_placed_face* pf = (df_placed_face*)df_array_push(&placed_here);
					if (pf != NULL)
					{
						*pf = (df_placed_face){f, placed};
					}
				}
			}
			else
			{
				*(uint32_t*)df_array_push(&o->unknown) = f;
			}
		}

		bool has_region_area = false;
		for (size_t k = 0; k < info.regions.count; k++)
		{
			if (df_faces_named_region_has_area((const df_faces_named_region*)df_array_at(&info.regions, k)))
			{
				has_region_area = true;
				break;
			}
		}
		if (run->count == 1u && o->unknown.count > 0 && *(const uint32_t*)df_array_last(&o->unknown) == run->first &&
		    !has_region_area && info.names.len > 0)
		{
			const size_t part_count = txt_str_split_count(info.names, true, NULL);
			if (part_count > 0)
			{
				df_array parts;
				df_array_init(&parts, sizeof(dd_string));
				(void)df_array_reserve(&parts, part_count);
				for (size_t pi = 0; pi < part_count; pi++)
				{
					(void)df_array_push(&parts);
				}
				size_t got = 0;
				(void)txt_str_split(info.names, true, NULL, (dd_slice_string){(dd_string*)parts.p, part_count}, &got);
				dd_string only = df_string_empty();
				int32_t named = 0;
				for (size_t pi = 0; pi < got; pi++)
				{
					const dd_string raw = txt_str_trim(((const dd_string*)parts.p)[pi]);
					if (raw.len == 0)
					{
						continue;
					}
					const dd_string canonical = df_roster_canonical_name(o->roster, raw);
					if (named == 0 || txt_icmp(only, canonical) != 0)
					{
						named++;
						only = canonical;
					}
				}
				df_array_free(&parts);
				if (named == 1 && !contains_name(&overridden, only))
				{
					uint64_t p_idx64 = 0;
					if (!df_hash_get(&by_name, df_hash_string_nocase(only), &p_idx64))
					{
						p_idx64 = (uint64_t)o->people.count;
						df_face_person* fp = (df_face_person*)df_array_push(&o->people);
						face_person_init(fp);
						fp->id = 0;
						fp->name = df_intern(only);
						df_array_init((df_array*)df_array_push(&spellings), sizeof(df_spelling_count));
						df_array_init((df_array*)df_array_push(&negatives), sizeof(df_face_exemplar));
						df_array_init((df_array*)df_array_push(&positives), sizeof(df_face_exemplar));
						(void)df_hash_put(&by_name, df_hash_string_nocase(fp->name), p_idx64);
					}
					const df_array* denied = find_u32_vec(&never_offer, &never_by_face, run->first);
					if (denied == NULL || !has_u32_unsorted(denied, (uint32_t)p_idx64))
					{
						*(uint32_t*)df_array_push(&named_offers_face) = run->first;
						*(uint32_t*)df_array_push(&named_offers_person) = (uint32_t)p_idx64;
					}
				}
			}
		}

		for (size_t oi = 0; oi < overridden.count; oi++)
		{
			const dd_string n = *(const dd_string*)df_array_at(&overridden, oi);
			if (!contains_name(&retained, n))
			{
				add_contradicted_name(o, run->path, n);
			}
		}
		(void)df_array_sort(&retained, cmp_dd_string_exact, NULL);
		for (size_t ri = 0; ri < retained.count; ri++)
		{
			const dd_string n = *(const dd_string*)df_array_at(&retained, ri);
			if (ri > 0 && dd_string_eq(n, *(const dd_string*)df_array_at(&retained, ri - 1u)))
			{
				continue;
			}
			uint64_t p_idx64 = 0;
			if (df_hash_get(&by_name, df_hash_string_nocase(n), &p_idx64))
			{
				const df_face_person* fp = (const df_face_person*)df_array_at(&o->people, (size_t)p_idx64);
				if (fp->id == 0)
				{
					df_array* sp_arr = (df_array*)df_array_at(&spellings, (size_t)p_idx64);
					bool found_sp = false;
					for (size_t si = 0; si < sp_arr->count; si++)
					{
						df_spelling_count* sc = (df_spelling_count*)df_array_at(sp_arr, si);
						if (dd_string_eq(sc->name, n))
						{
							sc->count++;
							found_sp = true;
							break;
						}
					}
					if (!found_sp)
					{
						df_spelling_count* sc = (df_spelling_count*)df_array_push(sp_arr);
						sc->name = df_intern(n);
						sc->count = 1;
					}
				}
			}
		}

		df_array_free(&retained);
		df_array_free(&overridden);
		df_array_free(&mark_of);
		df_array_free(&name_of);
		df_array_free(&matched);
		for (size_t fi = 0; fi < found.count; fi++)
		{
			df_faces_found_face_free((df_faces_found_face*)df_array_at(&found, fi));
		}
		df_array_free(&found);
		df_array_free(&boxes);
		df_picture_evidence_free(&info);
	}

	for (size_t mi = 0; !cancelled && mi < marks.count; mi++)
	{
		const df_picture_marks* pm = (const df_picture_marks*)df_array_at(&marks, mi);
		if (df_hash_get(&visited_marked_paths, df_item_key(pm->path), NULL))
		{
			continue;
		}
		if (cancel != NULL && cancel(cancel_ctx))
		{
			cancelled = true;
			break;
		}
		df_picture_evidence info;
		df_picture_evidence_init(&info);
		regions(regions_ctx, pm->path, &info);
		if (info.regions.count > 0)
		{
			df_array retained;
			df_array_init(&retained, sizeof(dd_string));
			df_array overridden;
			df_array_init(&overridden, sizeof(dd_string));
			const df_face_mark_view pm_view = {(const df_face_mark*)pm->marks.p, pm->marks.count};
			for (size_t ri = 0; ri < info.regions.count; ri++)
			{
				const df_faces_named_region* reg = (const df_faces_named_region*)df_array_at(&info.regions, ri);
				if (reg->name.len == 0 || !df_faces_named_region_has_area(reg))
				{
					continue;
				}
				const df_face_mark* mark = df_faces_find_mark(pm_view, reg->area, 0);
				if (mark_overrides_file_name(o, &by_name, &by_id, mark, reg->name))
				{
					*(dd_string*)df_array_push(&overridden) = reg->name;
				}
				else
				{
					*(dd_string*)df_array_push(&retained) = reg->name;
				}
			}
			for (size_t oi = 0; oi < overridden.count; oi++)
			{
				const dd_string n = *(const dd_string*)df_array_at(&overridden, oi);
				if (!contains_name(&retained, n))
				{
					add_contradicted_name(o, pm->path, n);
				}
			}
			df_array_free(&retained);
			df_array_free(&overridden);
		}
		df_picture_evidence_free(&info);
	}

	df_array named_files; /* df_named_file */
	df_array_init(&named_files, sizeof(df_named_file));
	for (size_t i = 0; !cancelled && i < marks.count; i++)
	{
		find_named_files(o, store, (const df_picture_marks*)df_array_at(&marks, i), regions, regions_ctx, &named_files);
	}
	const size_t named_count = named_files.count;
	for (size_t i = 0; i < marks.count; i++)
	{
		df_picture_marks* pm = (df_picture_marks*)df_array_at(&marks, i);
		for (size_t j = 0; j < pm->marks.count; j++)
		{
			df_face_mark_free((df_face_mark*)df_array_at(&pm->marks, j));
		}
		df_array_free(&pm->marks);
	}
	df_array_free(&marks);
	df_hash_free(&marks_by_path);
	df_hash_free(&visited_marked_paths);

	const size_t limit = (size_t)(t->exemplars > 1 ? t->exemplars : 1);
	for (size_t si = 0; !cancelled && si < signatures.count; si++)
	{
		const df_signature_mark_entry* se = (const df_signature_mark_entry*)df_array_at(&signatures, si);
		if (!se->has_mark || se->key.model != model)
		{
			continue;
		}
		bool seen_sig = false;
		for (size_t ri = 0; ri < represented.count; ri++)
		{
			if (df_face_signature_eq((const df_face_signature*)df_array_at(&represented, ri), &se->key))
			{
				seen_sig = true;
				break;
			}
		}
		if (seen_sig)
		{
			continue;
		}
		const df_face_exemplar ref = {UINT32_MAX, se->key.hash, 0.0};
		if (se->mark.visibility == DF_FACE_VISIBILITY_NOT_A_FACE)
		{
			*(df_face_exemplar*)df_array_push(&unlike) = ref;
		}
		if (df_face_mark_is_hidden(&se->mark))
		{
			continue;
		}
		uint64_t p_idx64 = 0;
		if (se->mark.person != 0 && df_hash_get(&by_id, (uint64_t)se->mark.person + 1u, &p_idx64))
		{
			df_array* pos = (df_array*)df_array_at(&positives, (size_t)p_idx64);
			*(df_face_exemplar*)df_array_push(pos) = ref;
		}
		for (size_t ri = 0; ri < se->mark.rejected.count; ri++)
		{
			const uint32_t rid = *(const uint32_t*)df_array_at(&se->mark.rejected, ri);
			uint64_t r_idx64 = 0;
			if (df_hash_get(&by_id, (uint64_t)rid + 1u, &r_idx64))
			{
				df_array* neg = (df_array*)df_array_at(&negatives, (size_t)r_idx64);
				*(df_face_exemplar*)df_array_push(neg) = ref;
			}
		}
	}
	for (size_t i = 0; i < signatures.count; i++)
	{
		df_face_mark_free(&((df_signature_mark_entry*)df_array_at(&signatures, i))->mark);
	}
	df_array_free(&signatures);
	df_array_free(&represented);
	df_hash_free(&by_name);
	df_hash_free(&by_id);

	if (!cancelled)
	{
		df_array unlike_limited;
		df_array_init(&unlike_limited, sizeof(df_face_exemplar));
		(void)select_exemplars(&unlike, limit, &unlike_limited);
		df_array_free(&unlike);
		unlike = unlike_limited;
	}

	df_array profiles;
	df_array_init(&profiles, sizeof(df_profile_item));
	for (size_t p = 0; !cancelled && p < o->people.count; p++)
	{
		if (cancel != NULL && cancel(cancel_ctx))
		{
			cancelled = true;
			break;
		}
		df_face_person* who = (df_face_person*)df_array_at(&o->people, p);
		df_array* sp_arr = (df_array*)df_array_at(&spellings, p);
		if (sp_arr->count > 0)
		{
			const df_spelling_count* best_sp = (const df_spelling_count*)df_array_at(sp_arr, 0);
			for (size_t si = 1u; si < sp_arr->count; si++)
			{
				const df_spelling_count* cand = (const df_spelling_count*)df_array_at(sp_arr, si);
				if (cand->count > best_sp->count ||
				    (cand->count == best_sp->count && cmp_dd_string_exact(NULL, &cand->name, &best_sp->name) < 0))
				{
					best_sp = cand;
				}
			}
			who->name = best_sp->name;
		}

		df_array* pos_raw = (df_array*)df_array_at(&positives, p);
		df_array* neg_raw = (df_array*)df_array_at(&negatives, p);
		df_array pos_lim;
		df_array_init(&pos_lim, sizeof(df_face_exemplar));
		(void)select_exemplars(pos_raw, limit, &pos_lim);
		if (pos_lim.count > 0)
		{
			for (size_t mi = 0; mi < who->confirmed.count; mi++)
			{
				df_person_member* m = (df_person_member*)df_array_at(&who->confirmed, mi);
				if (df_face_store_entry(store, m->face)->has_hash)
				{
					m->score = best_match(df_face_store_hash(store, m->face), m->face, &pos_lim);
				}
			}
			df_profile_item* pr = (df_profile_item*)df_array_push(&profiles);
			pr->person = (uint32_t)p;
			pr->positive = pos_lim;
			df_array_init(&pr->negative, sizeof(df_face_exemplar));
			(void)select_exemplars(neg_raw, limit, &pr->negative);
		}
		else
		{
			df_array_free(&pos_lim);
		}
		choose_samples(who, store, years_p);
	}

	for (size_t i = 0; i < spellings.count; i++)
	{
		df_array_free((df_array*)df_array_at(&spellings, i));
	}
	df_array_free(&spellings);
	for (size_t i = 0; i < positives.count; i++)
	{
		df_array_free((df_array*)df_array_at(&positives, i));
		df_array_free((df_array*)df_array_at(&negatives, i));
	}
	df_array_free(&positives);
	df_array_free(&negatives);
	df_array_free(&years);

	df_array near;
	df_array_init(&near, sizeof(df_array));
	df_array like_not_a_face;
	df_array_init(&like_not_a_face, sizeof(uint8_t));
	if (!cancelled && o->unknown.count > 0)
	{
		(void)df_array_reserve(&near, o->unknown.count);
		(void)df_array_reserve(&like_not_a_face, o->unknown.count);
		for (size_t i = 0; i < o->unknown.count; i++)
		{
			df_array_init((df_array*)df_array_push(&near), sizeof(df_offer));
			(void)df_array_push(&like_not_a_face);
		}
		if (profiles.count > 0 || unlike.count > 0)
		{
			cancelled = !score_unknown(store, o, &profiles, &unlike, &never_offer, &never_by_face, t, memory,
			                           (df_array*)near.p, (uint8_t*)like_not_a_face.p, cancel, cancel_ctx, parallel,
			                           parallel_ctx);
		}
	}
	df_array_free(&unlike);

	for (size_t i = 0; i < profiles.count; i++)
	{
		df_profile_item* pr = (df_profile_item*)df_array_at(&profiles, i);
		df_face_person* fp = (df_face_person*)df_array_at(&o->people, pr->person);
		fp->positive = pr->positive;
		fp->negative = pr->negative;
	}
	df_array_free(&profiles);

	typedef struct df_candidate
	{
		size_t at;
		bool offered;
	} df_candidate;

	const uint32_t* unk_p = (const uint32_t*)o->unknown.p;
	df_array* near_p = (df_array*)near.p;
	size_t placed_at = 0;
	for (size_t u = 0; !cancelled && u < o->unknown.count;)
	{
		if ((u & 255u) == 0 && cancel != NULL && cancel(cancel_ctx))
		{
			cancelled = true;
			break;
		}
		const uint32_t r = df_face_store_entry(store, unk_p[u])->run;
		df_array candidates;
		df_array_init(&candidates, sizeof(df_candidate));
		df_array taken;
		df_array_init(&taken, sizeof(uint32_t));
		const df_array* occ = find_u32_vec(&occupied, &occupied_by_run, r);
		if (occ != NULL)
		{
			(void)df_array_copy(&taken, occ);
		}
		const size_t first_face = u;
		for (; u < o->unknown.count && df_face_store_entry(store, unk_p[u])->run == r; u++)
		{
			if (near_p[u].count > 0)
			{
				df_candidate* c = (df_candidate*)df_array_push(&candidates);
				c->at = u;
				c->offered = false;
			}
		}

		while (placed_at < placed_here.count &&
		       df_face_store_entry(store, ((const df_placed_face*)df_array_at(&placed_here, placed_at))->face)->run < r)
		{
			placed_at++;
		}
		size_t placed_end = placed_at;
		while (placed_end < placed_here.count &&
		       df_face_store_entry(store, ((const df_placed_face*)df_array_at(&placed_here, placed_end))->face)->run ==
		           r)
		{
			placed_end++;
		}
		bool offered_any = false;
		if (placed_end > placed_at)
		{
			df_array again;
			df_array_init(&again, sizeof(df_placed_face));
			offer_again_in_clip(o, t,
			                    (df_placed_face_view){(const df_placed_face*)placed_here.p + placed_at,
			                                          placed_end - placed_at},
			                    (dd_view_u32){unk_p + first_face, u - first_face}, near_p + first_face, &never_offer,
			                    &never_by_face, &again);
			for (size_t ai = 0; ai < again.count; ai++)
			{
				const uint32_t face = ((const df_placed_face*)df_array_at(&again, ai))->face;
				offered_any = true;
				for (size_t ci = 0; ci < candidates.count; ci++)
				{
					df_candidate* c = (df_candidate*)df_array_at(&candidates, ci);
					c->offered = c->offered || unk_p[c->at] == face;
				}
			}
			df_array_free(&again);
			placed_at = placed_end;
		}
		for (;;)
		{
			df_candidate* winner = NULL;
			df_offer best = {0, 0.0f, 0.0f};
			for (size_t ci = 0; ci < candidates.count; ci++)
			{
				df_candidate* c = (df_candidate*)df_array_at(&candidates, ci);
				if (c->offered)
				{
					continue;
				}
				const df_offer* first = NULL;
				float rival = DF_NOT_COMPARED;
				const df_array* offs = &near_p[c->at];
				for (size_t li = 0; li < offs->count; li++)
				{
					const df_offer* l = (const df_offer*)df_array_at(offs, li);
					if (has_u32_unsorted(&taken, l->person))
					{
						continue;
					}
					if (first == NULL)
					{
						first = l;
					}
					else
					{
						rival = l->score;
						break;
					}
				}
				const float barrier = first != NULL ? (rival > first->against ? rival : first->against) : 0.0f;
				if (first != NULL && first->score >= t->confident && first->score - barrier >= t->margin &&
				    (winner == NULL || first->score > best.score))
				{
					winner = c;
					best = *first;
				}
			}
			if (winner == NULL)
			{
				break;
			}
			df_face_person* fp = (df_face_person*)df_array_at(&o->people, best.person);
			df_person_member* pm = (df_person_member*)df_array_push(&fp->suggested);
			pm->face = unk_p[winner->at];
			pm->score = best.score;
			pm->kind = DF_MEMBER_SUGGESTED;
			winner->offered = true;
			offered_any = true;
			*(uint32_t*)df_array_push(&taken) = best.person;
		}

		if (!offered_any)
		{
			for (size_t ni = 0; ni < named_offers_face.count; ni++)
			{
				if (*(const uint32_t*)df_array_at(&named_offers_face, ni) == unk_p[first_face])
				{
					const uint32_t np = *(const uint32_t*)df_array_at(&named_offers_person, ni);
					float s = DF_NOT_COMPARED;
					const df_array* offs = &near_p[first_face];
					for (size_t li = 0; li < offs->count; li++)
					{
						const df_offer* l = (const df_offer*)df_array_at(offs, li);
						if (l->person == np)
						{
							s = l->score;
							break;
						}
					}
					df_face_person* fp = (df_face_person*)df_array_at(&o->people, np);
					df_person_member* pm = (df_person_member*)df_array_push(&fp->suggested);
					pm->face = unk_p[first_face];
					pm->score = s;
					pm->kind = DF_MEMBER_SUGGESTED;
					break;
				}
			}
		}

		df_array_free(&candidates);
		df_array_free(&taken);
	}

	for (size_t i = 0; i < near.count; i++)
	{
		df_array_free(&near_p[i]);
	}
	df_array_free(&near);
	for (size_t i = 0; i < occupied.count; i++)
	{
		df_array_free(&((df_u32_vec*)df_array_at(&occupied, i))->values);
	}
	df_array_free(&occupied);
	df_hash_free(&occupied_by_run);
	df_array_free(&named_offers_face);
	df_array_free(&named_offers_person);
	for (size_t i = 0; i < never_offer.count; i++)
	{
		df_array_free(&((df_u32_vec*)df_array_at(&never_offer, i))->values);
	}
	df_array_free(&never_offer);
	df_hash_free(&never_by_face);
	df_array_free(&placed_here);

	if (cancelled)
	{
		df_array_free(&named_files);
		df_array_free(&like_not_a_face);
		df_array_free(&taken_on);
		df_array_free(&file_names);
		df_overview_release(o);
		return NULL;
	}

	for (size_t pi = 0; pi < o->people.count; pi++)
	{
		df_face_person* p = (df_face_person*)df_array_at(&o->people, pi);
		df_array pics;
		df_array_init(&pics, sizeof(uint32_t));
		df_hash pic_set;
		df_hash_init(&pic_set);

		for (size_t mi = 0; mi < p->confirmed.count; mi++)
		{
			const uint32_t prun =
				df_face_store_entry(store, ((const df_person_member*)df_array_at(&p->confirmed, mi))->face)->run;
			if (!df_hash_get(&pic_set, (uint64_t)prun + 1u, NULL))
			{
				(void)df_hash_put(&pic_set, (uint64_t)prun + 1u, 1u);
				*(uint32_t*)df_array_push(&pics) = prun;
			}
		}
		uint32_t unread = 0;
		for (size_t ni = 0; ni < named_count; ni++)
		{
			const df_named_file* nf = (const df_named_file*)df_array_at(&named_files, ni);
			if (nf->person != p->id)
			{
				continue;
			}
			if (nf->run == UINT32_MAX)
			{
				unread++;
			}
			else if (!df_hash_get(&pic_set, (uint64_t)nf->run + 1u, NULL))
			{
				(void)df_hash_put(&pic_set, (uint64_t)nf->run + 1u, 1u);
				*(uint32_t*)df_array_push(&pics) = nf->run;
			}
		}
		(void)df_array_sort(&p->confirmed, cmp_member_desc, NULL);
		p->confirmed_pictures = (uint32_t)pics.count + unread;

		for (size_t mi = 0; mi < p->suggested.count; mi++)
		{
			const uint32_t prun =
				df_face_store_entry(store, ((const df_person_member*)df_array_at(&p->suggested, mi))->face)->run;
			if (!df_hash_get(&pic_set, (uint64_t)prun + 1u, NULL))
			{
				(void)df_hash_put(&pic_set, (uint64_t)prun + 1u, 1u);
				*(uint32_t*)df_array_push(&pics) = prun;
			}
		}
		(void)df_array_sort(&p->suggested, cmp_member_desc, NULL);
		p->pictures = (uint32_t)pics.count + unread;

		for (size_t ri = 0; ri < pics.count; ri++)
		{
			const uint32_t r = *(const uint32_t*)df_array_at(&pics, ri);
			if (!names_hold_person(o, fnames_p[r], df_face_store_run(store, r)->path, p->name))
			{
				count_one_more(o, p->name);
			}
		}
		for (size_t ni = 0; ni < named_count; ni++)
		{
			const df_named_file* nf = (const df_named_file*)df_array_at(&named_files, ni);
			if (nf->person == p->id && nf->run == UINT32_MAX && !nf->in_file)
			{
				count_one_more(o, p->name);
			}
		}

		df_array_free(&pics);
		df_hash_free(&pic_set);
	}
	df_array_free(&file_names);

	(void)df_array_sort(&o->people, cmp_face_person_order, NULL);

	for (uint32_t p = 0; p < (uint32_t)o->people.count; p++)
	{
		const df_face_person* fp = (const df_face_person*)df_array_at(&o->people, p);
		for (int pass = 0; pass < 2; pass++)
		{
			const bool confirmed = (pass == 0);
			const df_array* section = confirmed ? &fp->confirmed : &fp->suggested;
			for (uint32_t i = 0; i < (uint32_t)section->count; i++)
			{
				const uint32_t f = ((const df_person_member*)df_array_at(section, i))->face;
				const size_t midx = o->members.count;
				df_face_membership* fm = (df_face_membership*)df_array_push(&o->members);
				fm->face = f;
				fm->person = p;
				fm->offset = i;
				fm->confirmed = confirmed;
				(void)df_hash_put(&o->members_by_face, (uint64_t)f + 1u, (uint64_t)midx);

				const dd_string rpath = df_face_store_run_of_face(store, f)->path;
				df_picture_people_entry* pe = people_of_picture(o, rpath);
				if (pe->people.count == 0 || ((const df_picture_person*)df_array_last(&pe->people))->person != p)
				{
					df_picture_person* pp = (df_picture_person*)df_array_push(&pe->people);
					pp->person = p;
					pp->confirmed = confirmed;
				}
			}
		}
	}
	name_files(o, &named_files);
	df_array_free(&named_files);

	const uint8_t* lnaf_p = (const uint8_t*)like_not_a_face.p;
	size_t write_idx = 0;
	for (size_t u = 0; u < o->unknown.count; u++)
	{
		const uint32_t f = unk_p[u];
		const bool is_member = df_overview_find_membership(o, f) != NULL;
		if (lnaf_p[u] != 0 && !is_member)
		{
			*(uint32_t*)df_array_push(&o->probably_not_faces) = f;
		}
		if (!is_member)
		{
			((uint32_t*)o->unknown.p)[write_idx++] = f;
		}
	}
	o->unknown.count = write_idx;
	df_array_free(&like_not_a_face);

	order_unknown(store, &o->unknown, &o->probably_not_faces, &taken_on, t, cancel, cancel_ctx, parallel, parallel_ctx,
	              &o->unknown_by_similarity, &o->unknown_runs, &o->unclear_from);
	df_array_free(&taken_on);

	if (cancel != NULL && cancel(cancel_ctx))
	{
		df_overview_release(o);
		return NULL;
	}
	return o;
}

/* ---- Likely people ------------------------------------------------------------------------------------------- */

typedef struct df_likely_query
{
	uint32_t face;
	df_faces_hash hash;
	df_array beside;           /* uint32_t */
	const df_array* ruled_out; /* uint32_t, sorted */
} df_likely_query;

typedef struct df_likely_ranked
{
	uint32_t person;
	float score;
} df_likely_ranked;

typedef struct df_likely_sort_ctx
{
	const df_overview* o;
} df_likely_sort_ctx;

static int32_t cmp_likely_ranked(void* ctx_p, const void* a, const void* b)
{
	const df_likely_sort_ctx* ctx = (const df_likely_sort_ctx*)ctx_p;
	const df_likely_ranked* ra = (const df_likely_ranked*)a;
	const df_likely_ranked* rb = (const df_likely_ranked*)b;
	if (ra->score != rb->score)
	{
		return ra->score > rb->score ? -1 : 1;
	}
	const dd_string na = ((const df_face_person*)df_array_at(&ctx->o->people, ra->person))->name;
	const dd_string nb = ((const df_face_person*)df_array_at(&ctx->o->people, rb->person))->name;
	const int32_t c = txt_icmp(na, nb);
	return c < 0 ? -1 : (c > 0 ? 1 : 0);
}

dd_status df_faces_likely_people(const df_overview* o, dd_view_u32 faces, dd_view_string leave_out,
                                 const df_faces_tuning* t, df_array* out_likely)
{
	const size_t most = 3u;
	const size_t compared = 64u;
	df_array_clear(out_likely);
	if (o == NULL || o->store == NULL)
	{
		return DD_OK;
	}
	if (t == NULL)
	{
		t = df_faces_defaults();
	}

	const df_face_store* store = o->store;
	const uint32_t face_count = df_face_store_face_count(store);
	df_array hashed;
	df_array_init(&hashed, sizeof(uint32_t));
	for (size_t i = 0; i < faces.len; i++)
	{
		const uint32_t f = faces.p[i];
		if (f < face_count && df_face_store_entry(store, f)->has_hash)
		{
			*(uint32_t*)df_array_push(&hashed) = f;
		}
	}

	df_array queries;
	df_array_init(&queries, sizeof(df_likely_query));
	const size_t count = compared < hashed.count ? compared : hashed.count;
	const uint32_t* hashed_p = (const uint32_t*)hashed.p;
	for (size_t i = 0; i < count; i++)
	{
		df_likely_query* q = (df_likely_query*)df_array_push(&queries);
		q->face = hashed_p[i * hashed.count / count];
		q->hash = df_face_store_hash(store, q->face);
		df_array_init(&q->beside, sizeof(uint32_t));
		const df_picture_run* run = df_face_store_run(store, df_face_store_entry(store, q->face)->run);
		for (uint32_t k = 0; k < run->count; k++)
		{
			const uint32_t other = run->first + k;
			if (other != q->face)
			{
				const df_face_membership* m = df_overview_find_membership(o, other);
				if (m != NULL && m->confirmed && !df_face_store_apart(store, other, q->face))
				{
					*(uint32_t*)df_array_push(&q->beside) = m->person;
				}
			}
		}
		q->ruled_out = df_overview_find_ruled_out(o, q->face);
	}
	df_array_free(&hashed);

	df_array ranking;
	df_array_init(&ranking, sizeof(df_likely_ranked));
	for (uint32_t p = 0; p < (uint32_t)o->people.count; p++)
	{
		const df_face_person* who = (const df_face_person*)df_array_at(&o->people, p);
		if (who->positive.count == 0 || who->name.len == 0)
		{
			continue;
		}
		bool left_out = false;
		for (size_t li = 0; li < leave_out.len; li++)
		{
			const dd_string n = o->roster != NULL ? df_roster_canonical_name(o->roster, leave_out.p[li])
			                                      : leave_out.p[li];
			if (txt_icmp(n, who->name) == 0)
			{
				left_out = true;
				break;
			}
		}
		if (left_out)
		{
			continue;
		}

		double likeness = 0.0;
		double against = 0.0;
		size_t compared_with = 0;
		size_t against_with = 0;
		for (size_t qi = 0; qi < queries.count; qi++)
		{
			const df_likely_query* q = (const df_likely_query*)df_array_at(&queries, qi);
			if (has_u32_unsorted(&q->beside, p) ||
			    (who->id != 0 && q->ruled_out != NULL && binary_search_u32(q->ruled_out, who->id)))
			{
				continue;
			}
			const float s = best_match(q->hash, q->face, &who->positive);
			if (s == DF_NOT_COMPARED)
			{
				continue;
			}
			likeness += (double)s;
			compared_with++;
			const float a = best_match(q->hash, q->face, &who->negative);
			if (a != DF_NOT_COMPARED)
			{
				against += (double)a;
				against_with++;
			}
		}
		if (compared_with == 0)
		{
			continue;
		}
		const float score = (float)(likeness / (double)compared_with);
		if (score < t->similar || (against_with > 0 && against / (double)against_with >= (double)score))
		{
			continue;
		}
		df_likely_ranked* r = (df_likely_ranked*)df_array_push(&ranking);
		r->person = p;
		r->score = score;
	}

	for (size_t qi = 0; qi < queries.count; qi++)
	{
		df_array_free(&((df_likely_query*)df_array_at(&queries, qi))->beside);
	}
	df_array_free(&queries);

	df_likely_sort_ctx sctx = {o};
	(void)df_array_sort(&ranking, cmp_likely_ranked, &sctx);

	float first_score = 0.0f;
	for (size_t i = 0; i < ranking.count; i++)
	{
		const df_likely_ranked* r = (const df_likely_ranked*)df_array_at(&ranking, i);
		if (out_likely->count == most || (out_likely->count > 0 && first_score - r->score >= t->margin))
		{
			break;
		}
		if (out_likely->count == 0)
		{
			first_score = r->score;
		}
		df_likely_person* lp = (df_likely_person*)df_array_push(out_likely);
		lp->name = ((const df_face_person*)df_array_at(&o->people, r->person))->name;
		lp->score = r->score;
	}

	df_array_free(&ranking);
	return DD_OK;
}
