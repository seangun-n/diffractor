// This file is part of the Diffractor photo and video organizer
// Copyright 2026  Zac Walker
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Purpose: Tests for faces (second half) - finding people by confirmation, file names and resemblance,
// Unknown's review order, naming a face, and reviewing faces in the Faces view.
// docs/faces.md owns the behaviour.

#include "app.h"
#include "app_toolbar.h"
#include "app_command_ids.h"
#include "app_icons.h"
#include "app_settings.h"
#include "app_text.h"
#include "app_text_ids.h"
#include "df_async.h"
#include "df_base.h"
#include "files.h"
#include "libdesktop/sys/atomic.h"
#include "libdesktop/sys/info.h"
#include "libdesktop/sys/path.h"
#include "libdesktop/sys/thread.h"
#include "libdesktop/sys/time.h"
#include "libdesktop/sys/transfer.h"
#include "libdesktop/text/compare.h"
#include "libdesktop/text/date.h"
#include "libdesktop/text/strings.h"
#include "libdesktop/text/wildcard.h"
#include "model.h"
#include "model_faces.h"
#include "model_faces_book.h"
#include "model_faces_groups.h"
#include "model_faces_search.h"
#include "model_index.h"
#include "model_items.h"
#include "model_property_ids.h"
#include "model_search.h"
#include "test.h"
#include "test_fixtures.h"
#include "ui_elements.h"
#include "test_runner.h"
#include "view_faces.h"
#include "view_faces_actions.h"

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

/* ---- Local helpers ------------------------------------------------------------------------------------------- */

typedef struct df_face_ref_view
{
	const df_face_ref* p;
	size_t len;
} df_face_ref_view;

static uint32_t next_rand_u32(uint32_t* state)
{
	uint32_t x = *state;
	if (x == 0)
	{
		x = 0x6d2b79f5u;
	}
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	*state = x;
	return x;
}

static float next_normal_f32(uint32_t* state, float stddev)
{
	if (stddev <= 0.0f)
	{
		return 0.0f;
	}
	const double u1 = ((double)(next_rand_u32(state) | 1u)) / 4294967296.0;
	const double u2 = ((double)next_rand_u32(state)) / 4294967296.0;
	const double r = sqrt(-2.0 * log(u1));
	const double theta = 6.28318530717958647692 * u2;
	return (float)(r * cos(theta) * (double)stddev);
}

/* A vector pointing mostly along one axis, so faces made from one axis resemble each other and no other. */
static df_faces_vector axis_vector(int32_t axis, float spread, int32_t seed)
{
	df_faces_vector v;
	memset(&v, 0, sizeof v);
	uint32_t rng = (uint32_t)seed;
	for (size_t i = 0; i < DF_FACES_VECTOR_SIZE; ++i)
	{
		v.v[i] = next_normal_f32(&rng, spread);
	}
	v.v[axis] += 1.0f;
	float length = 0.0f;
	for (size_t i = 0; i < DF_FACES_VECTOR_SIZE; ++i)
	{
		length += v.v[i] * v.v[i];
	}
	const float inv = 1.0f / sqrtf(length);
	for (size_t i = 0; i < DF_FACES_VECTOR_SIZE; ++i)
	{
		v.v[i] *= inv;
	}
	return v;
}

static df_faces_vector leaning_vector(int32_t axis, int32_t towards, float lean, int32_t seed)
{
	df_faces_vector v = axis_vector(axis, 0.01f, seed);
	v.v[towards] += lean;
	float length = 0.0f;
	for (size_t i = 0; i < DF_FACES_VECTOR_SIZE; ++i)
	{
		length += v.v[i] * v.v[i];
	}
	const float inv = 1.0f / sqrtf(length);
	for (size_t i = 0; i < DF_FACES_VECTOR_SIZE; ++i)
	{
		v.v[i] *= inv;
	}
	return v;
}

static df_faces_found_face face_like(const df_faces_vector* v, df_rectd box, bool good)
{
	df_faces_found_face f;
	df_faces_found_face_init(&f);
	f.box = box;
	f.confidence = 95;
	f.frontal = 230;
	f.eye_distance = good ? 60 : 10;
	f.flags = good ? DF_FACES_FLAG_GOOD : 0;
	f.hash = df_faces_quantize(v);
	return f;
}

static df_face_signature test_signature(int32_t axis)
{
	const df_faces_vector v = axis_vector(axis, 0.05f, 7);
	df_face_signature s;
	s.model = 0xfedc1234u;
	s.hash = df_faces_quantize(&v);
	return s;
}

static bool edit_faces(df_face_book* book, df_face_ref_view refs, df_face_action action, uint32_t person)
{
	df_placement_batch batch;
	memset(&batch, 0, sizeof batch);
	batch.person = person;
	df_array_init(&batch.faces, sizeof(df_face_ref));
	for (size_t i = 0; i < refs.len; ++i)
	{
		(void)df_array_append(&batch.faces, dd_view_of(&refs.p[i], sizeof(df_face_ref)));
	}
	df_placed_faces placed;
	df_placed_faces_init(&placed);
	const bool ok = df_face_book_place(book, (df_placement_batch_view){&batch, 1}, action,
	                                   df_face_book_generation(book), &placed);
	df_placed_faces_free(&placed);
	df_array_free(&batch.faces);
	return ok;
}

static bool likely_names_eq(const df_overview* o, dd_view_u32 faces, dd_view_string leave_out, const char* const* exp,
                            size_t exp_len);

static void no_regions(void* ctx, dd_string path, df_picture_evidence* out)
{
	(void)ctx;
	(void)path;
	df_picture_evidence_init(out);
}

static bool never_cancel(void* ctx)
{
	(void)ctx;
	return false;
}

typedef struct recognition_fixture
{
	df_face_store* store;
	df_face_book book;
	df_array marks; /* df_picture_marks */
	df_rectd left;
	df_rectd right;
} recognition_fixture;

static void recognition_fixture_init(recognition_fixture* f)
{
	f->store = df_face_store_create();
	df_face_book_init(&f->book);
	df_array_init(&f->marks, sizeof(df_picture_marks));
	f->left = (df_rectd){0.1, 0.1, 0.2, 0.2};
	f->right = (df_rectd){0.6, 0.1, 0.2, 0.2};
}

static void recognition_fixture_free(recognition_fixture* f)
{
	for (size_t i = 0; i < f->marks.count; ++i)
	{
		df_picture_marks* pm = (df_picture_marks*)df_array_at(&f->marks, i);
		for (size_t j = 0; j < pm->marks.count; ++j)
		{
			df_face_mark* m = (df_face_mark*)df_array_at(&pm->marks, j);
			df_face_mark_free(m);
		}
		df_array_free(&pm->marks);
	}
	df_array_free(&f->marks);
	df_face_book_free(&f->book);
	df_face_store_release(f->store);
	f->store = NULL;
}

static dd_string recognition_path_in(dd_string folder, dd_string name)
{
	uint8_t buf[DF_PATH_CAP];
	const dd_string joined = df_path_combine(folder, name, dd_slice_of(buf, sizeof buf));
	return df_intern(joined);
}

static dd_string recognition_path(dd_string name)
{
	return recognition_path_in(df_cs("C:\\pictures"), name);
}

static uint32_t recognition_add_in(recognition_fixture* f, dd_string folder, dd_string name,
                                   df_faces_found_face_view found)
{
	const uint32_t first = df_face_store_face_count(f->store);
	df_faces_record record;
	df_faces_record_init(&record);
	record.model = df_faces_model_id();
	for (size_t i = 0; i < found.len; ++i)
	{
		df_faces_found_face copy;
		df_faces_found_face_init(&copy);
		(void)df_faces_found_face_copy(&copy, &found.p[i]);
		(void)df_array_append(&record.faces, dd_view_of(&copy, sizeof copy));
	}
	df_face_store_add(f->store, recognition_path_in(folder, name), &record);
	df_faces_record_free(&record);
	return first;
}

static uint32_t recognition_add(recognition_fixture* f, dd_string name, df_faces_found_face_view found)
{
	return recognition_add_in(f, df_cs("C:\\pictures"), name, found);
}

static void recognition_set_marks(recognition_fixture* f, dd_string path, df_face_mark_view mark_list)
{
	df_picture_marks* target = NULL;
	for (size_t i = 0; i < f->marks.count; ++i)
	{
		df_picture_marks* pm = (df_picture_marks*)df_array_at(&f->marks, i);
		if (df_text_ieq(pm->path, path))
		{
			target = pm;
			break;
		}
	}
	if (target == NULL)
	{
		df_picture_marks pm;
		pm.path = df_intern(path);
		df_array_init(&pm.marks, sizeof(df_face_mark));
		(void)df_array_append(&f->marks, dd_view_of(&pm, sizeof pm));
		target = (df_picture_marks*)df_array_at(&f->marks, f->marks.count - 1);
	}
	else
	{
		for (size_t j = 0; j < target->marks.count; ++j)
		{
			df_face_mark_free((df_face_mark*)df_array_at(&target->marks, j));
		}
		df_array_clear(&target->marks);
	}
	for (size_t i = 0; i < mark_list.len; ++i)
	{
		df_face_mark copy;
		df_face_mark_init(&copy);
		(void)df_face_mark_copy(&copy, &mark_list.p[i]);
		(void)df_array_append(&target->marks, dd_view_of(&copy, sizeof copy));
	}
}

static void recognition_load_book(recognition_fixture* f)
{
	const df_roster* roster = df_face_book_people(&f->book);
	df_array people;
	df_array aliases;
	df_array marks_copy;
	df_array sigs;
	df_array_init(&people, sizeof(df_kept_person));
	df_array_init(&aliases, sizeof(df_face_alias));
	df_array_init(&marks_copy, sizeof(df_picture_marks));
	df_array_init(&sigs, sizeof(df_signature_mark_entry));

	if (roster != NULL)
	{
		for (size_t i = 0; i < roster->people.count; ++i)
		{
			const df_kept_person* p = (const df_kept_person*)df_array_at(&roster->people, i);
			(void)df_array_append(&people, dd_view_of(p, sizeof *p));
		}
		for (size_t i = 0; i < roster->aliases.count; ++i)
		{
			const df_face_alias* a = (const df_face_alias*)df_array_at(&roster->aliases, i);
			(void)df_array_append(&aliases, dd_view_of(a, sizeof *a));
		}
		df_roster_release(roster);
	}

	for (size_t i = 0; i < f->marks.count; ++i)
	{
		const df_picture_marks* src = (const df_picture_marks*)df_array_at(&f->marks, i);
		df_picture_marks dst;
		dst.path = src->path;
		df_array_init(&dst.marks, sizeof(df_face_mark));
		for (size_t j = 0; j < src->marks.count; ++j)
		{
			df_face_mark mc;
			df_face_mark_init(&mc);
			(void)df_face_mark_copy(&mc, (const df_face_mark*)df_array_at(&src->marks, j));
			(void)df_array_append(&dst.marks, dd_view_of(&mc, sizeof mc));
		}
		(void)df_array_append(&marks_copy, dd_view_of(&dst, sizeof dst));
	}

	(void)df_face_book_load(&f->book, &people, &aliases, &marks_copy, &sigs);
	df_array_free(&people);
	df_array_free(&aliases);
	df_array_free(&marks_copy);
	df_array_free(&sigs);
}

static const df_overview* recognition_compare_with(recognition_fixture* f, df_faces_regions_fn* regions,
                                                   void* regions_ctx, const df_faces_tuning* tuning,
                                                   df_faces_parallel_fn* parallel, void* parallel_ctx)
{
	recognition_load_book(f);
	df_face_store_publish(f->store);
	return df_faces_make_overview(f->store, regions != NULL ? regions : no_regions, regions_ctx, &f->book, never_cancel,
	                              NULL, tuning != NULL ? tuning : df_faces_defaults(), parallel, parallel_ctx);
}

static const df_overview* recognition_compare(recognition_fixture* f)
{
	return recognition_compare_with(f, no_regions, NULL, df_faces_defaults(), NULL, NULL);
}

static const df_face_person* overview_find_person(const df_overview* o, dd_string name)
{
	for (size_t i = 0; i < o->people.count; ++i)
	{
		const df_face_person* p = (const df_face_person*)df_array_at(&o->people, i);
		if (df_text_ieq(p->name, name))
		{
			return p;
		}
	}
	return NULL;
}

static const df_face_person* overview_person_of_face(const df_overview* o, uint32_t face)
{
	const df_face_membership* m = df_overview_find_membership(o, face);
	if (m == NULL || m->person >= o->people.count)
	{
		return NULL;
	}
	return (const df_face_person*)df_array_at(&o->people, m->person);
}

static const df_person_member* overview_member_of_face(const df_overview* o, uint32_t face)
{
	const df_face_membership* m = df_overview_find_membership(o, face);
	if (m == NULL || m->person >= o->people.count)
	{
		return NULL;
	}
	const df_face_person* p = (const df_face_person*)df_array_at(&o->people, m->person);
	const df_array* list = m->confirmed ? &p->confirmed : &p->suggested;
	return m->offset < list->count ? (const df_person_member*)df_array_at(list, m->offset) : NULL;
}

static bool u32_array_contains(const df_array* arr, uint32_t val)
{
	for (size_t i = 0; i < arr->count; ++i)
	{
		if (*(const uint32_t*)df_array_at(arr, i) == val)
		{
			return true;
		}
	}
	return false;
}

static bool u32_array_includes(const df_array* sup, const df_array* sub)
{
	for (size_t i = 0; i < sub->count; ++i)
	{
		if (!u32_array_contains(sup, *(const uint32_t*)df_array_at(sub, i)))
		{
			return false;
		}
	}
	return true;
}

static bool u32_array_eq(const df_array* arr, const uint32_t* expected, size_t count)
{
	if (arr->count != count)
	{
		return false;
	}
	for (size_t i = 0; i < count; ++i)
	{
		if (*(const uint32_t*)df_array_at(arr, i) != expected[i])
		{
			return false;
		}
	}
	return true;
}

static bool i32_array_eq(const df_array* arr, const int32_t* expected, size_t count)
{
	if (arr->count != count)
	{
		return false;
	}
	for (size_t i = 0; i < count; ++i)
	{
		if (*(const int32_t*)df_array_at(arr, i) != expected[i])
		{
			return false;
		}
	}
	return true;
}

typedef struct parallel_worker_ctx
{
	size_t count;
	size_t piece;
	uint32_t next;
	df_faces_parallel_task_fn* body;
	void* task_ctx;
} parallel_worker_ctx;

static void parallel_worker_run(void* arg)
{
	parallel_worker_ctx* ctx = (parallel_worker_ctx*)arg;
	for (;;)
	{
		const uint32_t i = sys_atomic_add_u32(&ctx->next, 1);
		const size_t begin = (size_t)i * ctx->piece;
		if (begin >= ctx->count)
		{
			break;
		}
		const size_t end = begin + ctx->piece < ctx->count ? begin + ctx->piece : ctx->count;
		ctx->body(ctx->task_ctx, begin, end);
	}
}

/* Several threads each taking the next piece nobody has, as the app lends the overview its comparisons: for tests
   that must get the same answer on one thread as on several. */
static void threads_for_run(void* ctx, size_t count, df_faces_parallel_task_fn* body, void* task_ctx)
{
	const int32_t nthreads = *(const int32_t*)ctx;
	const size_t denom = (size_t)nthreads * 8;
	const size_t piece = count / denom > 1 ? count / denom : 1;
	parallel_worker_ctx wctx;
	wctx.count = count;
	wctx.piece = piece;
	wctx.next = 0;
	wctx.body = body;
	wctx.task_ctx = task_ctx;

	sys_thread pool[16];
	memset(pool, 0, sizeof pool);
	const size_t used = (size_t)nthreads < 16 ? (size_t)nthreads : 16;
	for (size_t i = 0; i < used; ++i)
	{
		(void)sys_thread_start(&pool[i], parallel_worker_run, &wctx, NULL);
	}
	for (size_t i = 0; i < used; ++i)
	{
		sys_thread_join(&pool[i]);
	}
}

static void free_test_view_model_fields(df_faces_view_model* m)
{
	for (size_t i = 0; i < m->people.count; ++i)
	{
		df_faces_view_person* p = (df_faces_view_person*)df_array_at(&m->people, i);
		df_array_free(&p->named);
	}
	df_array_free(&m->people);
	df_array_free(&m->scoped_runs);
	df_array_free(&m->named_by_folder);
	df_array_free(&m->similar_rank);
	df_overview_release(m->overview);
	df_face_store_release(m->store);
}

static void release_test_view_model(df_shared* s)
{
	free_test_view_model_fields((df_faces_view_model*)s);
}

static df_faces_view_model* make_test_view_model(const df_face_store* store, const df_overview* overview)
{
	df_faces_view_model* m =
		(df_faces_view_model*)df_shared_alloc(sizeof(df_faces_view_model), DF_SHARED_FACES_VIEW_MODEL,
		                                      release_test_view_model);
	if (m == NULL)
	{
		return NULL;
	}
	m->store = df_face_store_retain(store);
	m->overview = df_overview_retain(overview);
	df_array_init(&m->people, sizeof(df_faces_view_person));
	m->scope.folder = df_string_empty();
	df_array_init(&m->scoped_runs, sizeof(uint8_t));
	df_array_init(&m->named_by_folder, sizeof(uint32_t));
	df_array_init(&m->similar_rank, sizeof(uint32_t));
	return m;
}

typedef struct faces_view_fixture
{
	df_test_fixture* fx;
	const df_overview* overview;
} faces_view_fixture;

static void faces_view_fixture_init(faces_view_fixture* v, dd_test* t, recognition_fixture* f,
                                    df_faces_regions_fn* read, void* read_ctx)
{
	v->fx = df_test_fixture_create(t, DF_ASYNC_DEFERRED);
	v->overview = recognition_compare_with(f, read != NULL ? read : no_regions, read_ctx, df_faces_defaults(), NULL,
	                                       NULL);
	const df_roster* roster = df_face_book_people(&f->book);
	df_array people;
	df_array aliases;
	df_array marks_copy;
	df_array sigs;
	df_array_init(&people, sizeof(df_kept_person));
	df_array_init(&aliases, sizeof(df_face_alias));
	df_array_init(&marks_copy, sizeof(df_picture_marks));
	df_array_init(&sigs, sizeof(df_signature_mark_entry));
	if (roster != NULL)
	{
		for (size_t i = 0; i < roster->people.count; ++i)
		{
			(void)df_array_append(&people, dd_view_of(df_array_at(&roster->people, i), sizeof(df_kept_person)));
		}
		df_roster_release(roster);
	}
	for (size_t i = 0; i < f->marks.count; ++i)
	{
		const df_picture_marks* src = (const df_picture_marks*)df_array_at(&f->marks, i);
		df_picture_marks dst;
		dst.path = src->path;
		df_array_init(&dst.marks, sizeof(df_face_mark));
		for (size_t j = 0; j < src->marks.count; ++j)
		{
			df_face_mark mc;
			df_face_mark_init(&mc);
			(void)df_face_mark_copy(&mc, (const df_face_mark*)df_array_at(&src->marks, j));
			(void)df_array_append(&dst.marks, dd_view_of(&mc, sizeof mc));
		}
		(void)df_array_append(&marks_copy, dd_view_of(&dst, sizeof dst));
	}
	(void)df_face_book_load(&v->fx->index.faces->book, &people, &aliases, &marks_copy, &sigs);
	df_array_free(&people);
	df_array_free(&aliases);
	df_array_free(&marks_copy);
	df_array_free(&sigs);

	const df_faces_view_model* model = make_test_view_model(f->store, v->overview);
	df_view_faces_model_arrived_for_tests(&v->fx->state, model);
	df_shared_release(&model->shared);
}

static void faces_view_fixture_free(faces_view_fixture* v)
{
	df_overview_release(v->overview);
	v->overview = NULL;
	df_view_faces_reset();
	df_test_fixture_destroy(v->fx);
	v->fx = NULL;
}

static void faces_view_fixture_select_row(faces_view_fixture* v, df_face_row_kind kind)
{
	size_t count = 0;
	const df_face_row* rows = df_view_faces_rows(&count);
	for (size_t i = 0; i < count; ++i)
	{
		if (rows[i].what == kind)
		{
			const int32_t idx = (int32_t)i;
			df_view_faces_select_rows(&v->fx->state, (dd_view_i32){&idx, 1});
			return;
		}
	}
}

static int32_t faces_view_fixture_cell_of(uint32_t face)
{
	size_t count = 0;
	const df_face_cell* cells = df_view_faces_cells(&count);
	for (size_t i = 0; i < count; ++i)
	{
		if (cells[i].shown.has_face && cells[i].shown.face == face)
		{
			return (int32_t)i;
		}
	}
	return (int32_t)count;
}

static const df_face_cell* faces_view_fixture_cell(uint32_t face)
{
	size_t count = 0;
	const df_face_cell* cells = df_view_faces_cells(&count);
	const int32_t at = faces_view_fixture_cell_of(face);
	return (size_t)at < count ? &cells[at] : NULL;
}

/* A face whose likeness to each person's one confirmed face, on an axis of its own, is exactly the percentage given. */
static df_faces_found_face face_alike(df_rectd box, const int32_t percent[4])
{
	df_faces_found_face face;
	df_faces_found_face_init(&face);
	face.box = box;
	face.hash.scale = 0.01f;
	for (size_t axis = 0; axis < 4; ++axis)
	{
		face.hash.values[axis] = (int8_t)percent[axis];
	}
	return face;
}

/* People each confirmed in one picture, the first's face on axis 0, the next's on axis 1, and so on. */
static void people_on_axes(recognition_fixture* f, dd_view_string names, uint32_t* out_ids)
{
	for (size_t i = 0; i < names.len; ++i)
	{
		df_faces_found_face anchor;
		df_faces_found_face_init(&anchor);
		anchor.box = f->left;
		anchor.hash.scale = 1.0f;
		anchor.hash.values[i] = 1;
		uint8_t file_buf[DF_NAME_CAP];
		const int len = snprintf((char*)file_buf, sizeof file_buf, "%.*s.jpg", (int)names.p[i].len,
		                         (const char*)names.p[i].p);
		const dd_string file = {file_buf, len > 0 ? (size_t)len : 0};
		out_ids[i] = df_face_book_create(&f->book, names.p[i]);
		(void)recognition_add(f, file, (df_faces_found_face_view){&anchor, 1});
		df_faces_found_face_free(&anchor);
		df_face_mark mark;
		df_face_mark_init(&mark);
		mark.box = f->left;
		mark.position = 0;
		mark.person = out_ids[i];
		recognition_set_marks(f, recognition_path(file), (df_face_mark_view){&mark, 1});
		df_face_mark_free(&mark);
	}
}

static void load_item_for_test(df_index_state* index, dd_string path)
{
	const df_validate_folder_result node =
		df_index_state_validate_folder(index, sys_path_folder(path), true, sys_utc_now());
	if (node.folder != NULL)
	{
		df_index_state_scan_item(index, node.folder, path, false, false, false, false, 0, false,
		                         df_files_file_type_from_name(sys_path_file_name(path)), false, false, false, NULL, 0);
		df_shared_release(&node.folder->shared);
	}
}

#if defined(__GNUC__) || defined(__clang__)
#define DF_TEST_NOINLINE __attribute__((noinline))
#else
#define DF_TEST_NOINLINE
#endif
DF_TEST_NOINLINE static bool copy_test_jpg_to(dd_string dst)
{
	uint8_t src_dir_buf[DF_PATH_CAP];
	uint8_t src_buf[DF_PATH_CAP];
	const dd_string src_dir = df_test_files_folder(dd_slice_of(src_dir_buf, sizeof src_dir_buf));
	const dd_string src = df_path_combine(src_dir, df_cs("Test.jpg"), dd_slice_of(src_buf, sizeof src_buf));
	dd_arena scratch;
	dd_arena_init_growable(&scratch, df_alloc(), 65536);
	sys_transfer_result tr = {0};
	const dd_status st = sys_copy_file(src, dst, NULL, &scratch, &tr, NULL);
	dd_arena_free(&scratch);
	return st == DD_OK;
}

/* ---- Tests --------------------------------------------------------------------------------------------------- */

// docs/faces.md#62-marks: a face marked not a face is hidden - suggested to nobody, training nobody's profile, shown on
// no page but Hidden's, even marked as someone - and no face at all: @face, and @face's marks on a video, leave it out,
// where a hidden face still counts. The CSV keeps it as a 2, which no version 4 file may hold; of two marks for one
// face the stronger is kept; and Show again makes it a face again.
static void should_leave_faces_marked_not_a_face_out_of_every_count_of_faces(dd_test* t)
{
	struct
	{
		df_search at_face;
		uint8_t pbuf[DF_PATH_CAP];
		uint8_t abuf[DF_PATH_CAP];
		uint8_t bbuf[DF_PATH_CAP];
		df_faces_record video;
		df_face_binding candidates[2];
		df_face_book legacy;
	}* storage = dd_alloc(t->alloc, sizeof *storage);
	if (!DD_EXPECT(t, storage != NULL))
	{
		return;
	}

	recognition_fixture f;
	recognition_fixture_init(&f);
	const uint32_t ann = df_face_book_create(&f.book, df_cs("Ann"));
	const df_rectd l = f.left;
	const df_rectd r = f.right;

	const df_faces_vector v1 = axis_vector(1, 0.04f, 1);
	const df_faces_vector v2 = axis_vector(61, 0.04f, 2);
	const df_faces_vector v3 = axis_vector(31, 0.04f, 3);
	const df_faces_vector v4 = axis_vector(91, 0.04f, 4);
	const df_faces_vector v5 = axis_vector(121, 0.04f, 5);
	const df_faces_vector v6 = axis_vector(61, 0.04f, 6);
	const df_faces_vector v7 = axis_vector(11, 0.04f, 7);
	const df_faces_vector v8 = axis_vector(21, 0.04f, 8);

	df_faces_found_face ff = face_like(&v1, l, true);
	const uint32_t confirmed = recognition_add(&f, df_cs("ann.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);

	ff = face_like(&v2, l, true);
	const uint32_t statue = recognition_add(&f, df_cs("statue.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);

	ff = face_like(&v3, l, true);
	const uint32_t hidden = recognition_add(&f, df_cs("hidden.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);

	df_faces_found_face pair_faces[2] = {face_like(&v4, l, true), face_like(&v5, r, true)};
	const uint32_t pair = recognition_add(&f, df_cs("two.jpg"), (df_faces_found_face_view){pair_faces, 2});
	df_faces_found_face_free(&pair_faces[0]);
	df_faces_found_face_free(&pair_faces[1]);

	// Were the statue's face Ann's evidence, a face like it would be offered to her.
	ff = face_like(&v6, l, true);
	const uint32_t like_statue = recognition_add(&f, df_cs("like-statue.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);

	df_faces_record_init(&storage->video);
	storage->video.model = df_faces_model_id();
	storage->video.video = true;
	df_faces_found_face vf0 = face_like(&v7, l, true);
	vf0.time_ms = 1000;
	const df_faces_time_span s0 = {0, 2000};
	(void)df_array_append(&vf0.seen, dd_view_of(&s0, sizeof s0));
	df_faces_found_face vf1 = face_like(&v8, r, true);
	vf1.time_ms = 6000;
	const df_faces_time_span s1 = {5000, 9000};
	(void)df_array_append(&vf1.seen, dd_view_of(&s1, sizeof s1));
	(void)df_array_append(&storage->video.faces, dd_view_of(&vf0, sizeof vf0));
	(void)df_array_append(&storage->video.faces, dd_view_of(&vf1, sizeof vf1));
	const dd_string clip = recognition_path(df_cs("clip.mp4"));
	df_face_store_add(f.store, clip, &storage->video);
	df_faces_record_free(&storage->video);

	df_face_mark m;
	df_face_mark_init(&m);
	m.box = l;
	m.person = ann;
	recognition_set_marks(&f, recognition_path(df_cs("ann.jpg")), (df_face_mark_view){&m, 1});

	m.visibility = DF_FACE_VISIBILITY_NOT_A_FACE;
	recognition_set_marks(&f, recognition_path(df_cs("statue.jpg")), (df_face_mark_view){&m, 1});

	m.person = 0;
	m.visibility = DF_FACE_VISIBILITY_HIDDEN;
	recognition_set_marks(&f, recognition_path(df_cs("hidden.jpg")), (df_face_mark_view){&m, 1});

	m.visibility = DF_FACE_VISIBILITY_NOT_A_FACE;
	recognition_set_marks(&f, recognition_path(df_cs("two.jpg")), (df_face_mark_view){&m, 1});

	m.box = r;
	m.position = 1;
	recognition_set_marks(&f, clip, (df_face_mark_view){&m, 1});
	df_face_mark_free(&m);

	const df_overview* o = recognition_compare(&f);
	df_expect_bool_eq(t, true,
	                  o->not_faces.count == 3 && *(const uint32_t*)df_array_at(&o->not_faces, 0) == statue &&
	                      *(const uint32_t*)df_array_at(&o->not_faces, 1) == pair && o->hidden.count == 4 &&
	                      u32_array_contains(&o->hidden, hidden) && u32_array_includes(&o->hidden, &o->not_faces) &&
	                      !u32_array_contains(&o->unknown, statue) && !u32_array_contains(&o->unknown, pair),
	                  "a face marked not a face is hidden, and listed apart as no face", __FILE__, __LINE__);

	const df_face_person* p = overview_find_person(o, df_cs("Ann"));
	df_expect_bool_eq(t, true,
	                  p != NULL && p->confirmed.count == 1 &&
	                      ((const df_person_member*)df_array_at(&p->confirmed, 0))->face == confirmed &&
	                      p->suggested.count == 0 && df_overview_find_membership(o, like_statue) == NULL,
	                  "it is nobody's, even marked as someone, and trains nobody", __FILE__, __LINE__);

	df_array on_pic;
	df_array_init(&on_pic, sizeof(df_face_on_picture));
	(void)df_faces_on_picture(f.store, o, &f.book, recognition_path(df_cs("statue.jpg")), &on_pic);
	df_expect_bool_eq(t, true, on_pic.count == 0, "nor is it shown on its picture", __FILE__, __LINE__);
	df_array_free(&on_pic);

	const df_face_store* old_store = df_faces_active_store();
	const df_overview* old_overview = df_faces_active_overview();
	df_faces_set_active_store(f.store);
	df_faces_set_active_overview(o);

	df_expect_bool_eq(t, true,
	                  !df_faces_has_found_faces(recognition_path(df_cs("statue.jpg"))) &&
	                      df_faces_has_found_faces(recognition_path(df_cs("two.jpg"))) &&
	                      df_faces_has_found_faces(recognition_path(df_cs("hidden.jpg"))),
	                  "@face lists no picture whose only face is not a face, and still one with a hidden face",
	                  __FILE__, __LINE__);

	df_search_init(&storage->at_face);
	(void)df_search_parse(df_cs("@face"), &storage->at_face);
	df_array spans;
	df_array_init(&spans, sizeof(df_faces_time_span));
	(void)df_face_spans_found(&storage->at_face, clip, &spans);
	df_expect_bool_eq(t, true,
	                  spans.count == 1 && ((const df_faces_time_span*)df_array_at(&spans, 0))->start == 0 &&
	                      ((const df_faces_time_span*)df_array_at(&spans, 0))->end == 2000,
	                  "nor marks where a video shows what is not a face", __FILE__, __LINE__);
	df_array_free(&spans);

	df_faces_set_active_store(old_store);
	df_faces_set_active_overview(old_overview);
	df_face_store_release(old_store);
	df_overview_release(old_overview);
	df_overview_release(o);

	const df_face_signature key = test_signature(5);
	const df_face_ref poster = {df_intern(df_test_temps_next_path(df_cs(".jpg"),
	                                                              dd_slice_of(storage->pbuf, sizeof storage->pbuf))),
	                            l, 0, true, key};
	df_face_book book;
	df_face_book_init(&book);
	edit_faces(&book, (df_face_ref_view){&poster, 1}, DF_FACE_ACTION_NOT_A_FACE, 0);
	df_array csv_bytes;
	df_array_init(&csv_bytes, sizeof(uint8_t));
	(void)df_face_book_to_csv(&book, &csv_bytes, NULL);
	const dd_string csv = {(const uint8_t*)csv_bytes.p, csv_bytes.count};

	df_face_book restored;
	df_face_book_init(&restored);
	const df_face_import_result res = df_face_book_import_csv(&restored, csv);
	df_face_mark smark;
	df_face_mark_init(&smark);
	const bool has_smark = df_face_book_signature_mark(&restored, &key, &smark);
	df_expect_bool_eq(t, true,
	                  txt_str_starts(csv, df_cs("Diffractor faces,5")) &&
	                      txt_contains(csv, df_cs(",2,\r\n")) && res.ok && has_smark &&
	                      smark.visibility == DF_FACE_VISIBILITY_NOT_A_FACE,
	                  "the CSV keeps not a face as a 2, and reads it back", __FILE__, __LINE__);
	df_face_mark_free(&smark);

	df_array older_bytes;
	df_array_init(&older_bytes, sizeof(uint8_t));
	(void)df_array_copy(&older_bytes, &csv_bytes);
	if (older_bytes.count >= 18)
	{
		((uint8_t*)older_bytes.p)[17] = (uint8_t)'4';
	}
	df_face_book v4_book;
	df_face_book_init(&v4_book);
	const df_face_import_result v4_res =
		df_face_book_import_csv(&v4_book, (dd_string){(const uint8_t*)older_bytes.p, older_bytes.count});
	df_expect_bool_eq(t, false, v4_res.ok, "which no version 4 file holds", __FILE__, __LINE__);
	df_face_book_free(&v4_book);
	df_array_free(&older_bytes);

	df_face_book local;
	df_face_book_init(&local);
	edit_faces(&local, (df_face_ref_view){&poster, 1}, DF_FACE_ACTION_HIDE, 0);
	df_array hidden_csv_bytes;
	df_array_init(&hidden_csv_bytes, sizeof(uint8_t));
	(void)df_face_book_to_csv(&local, &hidden_csv_bytes, NULL);
	const dd_string hidden_csv = {(const uint8_t*)hidden_csv_bytes.p, hidden_csv_bytes.count};

	df_face_mark m_local;
	df_face_mark_init(&m_local);
	df_face_mark m_restored;
	df_face_mark_init(&m_restored);
	const df_face_import_result r1 = df_face_book_import_csv(&local, csv);
	const df_face_import_result r2 = df_face_book_import_csv(&restored, hidden_csv);
	df_expect_bool_eq(t, true,
	                  r1.ok && df_face_book_signature_mark(&local, &key, &m_local) &&
	                      m_local.visibility == DF_FACE_VISIBILITY_NOT_A_FACE && r2.ok &&
	                      df_face_book_signature_mark(&restored, &key, &m_restored) &&
	                      m_restored.visibility == DF_FACE_VISIBILITY_NOT_A_FACE,
	                  "of a hidden mark and not a face, joined, not a face is kept", __FILE__, __LINE__);
	df_face_mark_free(&m_local);
	df_face_mark_free(&m_restored);
	df_array_free(&hidden_csv_bytes);
	df_array_free(&csv_bytes);
	df_face_book_free(&local);
	df_face_book_free(&restored);

	df_face_book_init(&storage->legacy);
	df_face_ref a = {df_intern(
						 df_test_temps_next_path(df_cs(".jpg"), dd_slice_of(storage->abuf, sizeof storage->abuf))),
	                 l,
	                 0,
	                 false,
	                 {0}};
	df_face_ref b = {df_intern(
						 df_test_temps_next_path(df_cs(".jpg"), dd_slice_of(storage->bbuf, sizeof storage->bbuf))),
	                 l,
	                 0,
	                 false,
	                 {0}};
	edit_faces(&storage->legacy, (df_face_ref_view){&a, 1}, DF_FACE_ACTION_NOT_A_FACE, 0);
	edit_faces(&storage->legacy, (df_face_ref_view){&b, 1}, DF_FACE_ACTION_HIDE, 0);
	const df_face_signature sig6 = test_signature(6);
	a.has_signature = true;
	a.signature = sig6;
	b.has_signature = true;
	b.signature = sig6;

	df_array ma;
	df_array mb;
	df_array_init(&ma, sizeof(df_face_mark));
	df_array_init(&mb, sizeof(df_face_mark));
	(void)df_face_book_marks(&storage->legacy, a.path, &ma);
	(void)df_face_book_marks(&storage->legacy, b.path, &mb);
	storage->candidates[0].ref = a;
	df_face_mark_init(&storage->candidates[0].was);
	(void)df_face_mark_copy(&storage->candidates[0].was, (const df_face_mark*)df_array_at(&ma, 0));
	storage->candidates[1].ref = b;
	df_face_mark_init(&storage->candidates[1].was);
	(void)df_face_mark_copy(&storage->candidates[1].was, (const df_face_mark*)df_array_at(&mb, 0));
	df_face_mark legacy_mark;
	df_face_mark_init(&legacy_mark);
	const bool bound = df_face_book_bind_signatures(&storage->legacy, (df_face_binding_view){storage->candidates, 2},
	                                                df_face_book_generation(&storage->legacy));
	df_expect_bool_eq(t, true,
	                  bound && df_face_book_signature_mark(&storage->legacy, &sig6, &legacy_mark) &&
	                      legacy_mark.visibility == DF_FACE_VISIBILITY_NOT_A_FACE,
	                  "as it is of two marks found to be one face's", __FILE__, __LINE__);
	df_face_mark_free(&legacy_mark);
	df_face_mark_free(&storage->candidates[0].was);
	df_face_mark_free(&storage->candidates[1].was);
	for (size_t i = 0; i < ma.count; ++i)
	{
		df_face_mark_free((df_face_mark*)df_array_at(&ma, i));
	}
	for (size_t i = 0; i < mb.count; ++i)
	{
		df_face_mark_free((df_face_mark*)df_array_at(&mb, i));
	}
	df_array_free(&ma);
	df_array_free(&mb);
	df_face_book_free(&storage->legacy);

	edit_faces(&book, (df_face_ref_view){&poster, 1}, DF_FACE_ACTION_UNHIDE, 0);
	df_face_mark shown_again;
	df_face_mark_init(&shown_again);
	df_expect_bool_eq(t, true,
	                  df_face_book_signature_mark(&book, &key, &shown_again) &&
	                      shown_again.visibility == DF_FACE_VISIBILITY_VISIBLE,
	                  "Show again makes it a face again", __FILE__, __LINE__);
	df_face_mark_free(&shown_again);
	df_face_book_free(&book);
	recognition_fixture_free(&f);
	dd_free(t->alloc, storage, sizeof *storage);
}

static void should_keep_faces_below_half_similarity_in_unknown(dd_test* t)
{
	recognition_fixture f;
	recognition_fixture_init(&f);
	const uint32_t zac = df_face_book_create(&f.book, df_cs("Zac"));
	df_faces_found_face sample;
	df_faces_found_face_init(&sample);
	sample.box = f.left;
	// Synthetic quantized hashes with known dot products, independent of detector confidence.
	sample.hash.scale = 1.0f;
	sample.hash.values[0] = 1;
	(void)recognition_add(&f, df_cs("confirmed.jpg"), (df_faces_found_face_view){&sample, 1});
	df_face_mark m;
	df_face_mark_init(&m);
	m.box = f.left;
	m.person = zac;
	recognition_set_marks(&f, recognition_path(df_cs("confirmed.jpg")), (df_face_mark_view){&m, 1});
	df_face_mark_free(&m);

	sample.hash.scale = 0.01f;
	sample.hash.values[0] = 49;
	const uint32_t below = recognition_add(&f, df_cs("below.jpg"), (df_faces_found_face_view){&sample, 1});
	sample.hash.values[0] = 50;
	const uint32_t at = recognition_add(&f, df_cs("at.jpg"), (df_faces_found_face_view){&sample, 1});
	df_faces_found_face_free(&sample);

	const df_overview* overview = recognition_compare(&f);
	const df_face_person* p = overview_find_person(overview, df_cs("Zac"));
	df_expect_bool_eq(t, true,
	                  p != NULL && p->suggested.count == 1 &&
	                      ((const df_person_member*)df_array_at(&p->suggested, 0))->face == at &&
	                      u32_array_eq(&overview->unknown, &below, 1),
	                  "49% is unknown; exactly 50% can be offered and leaves the inbox", __FILE__, __LINE__);
	df_overview_release(overview);
	recognition_fixture_free(&f);
}

static df_faces_found_face face_seen(df_rectd box, const int32_t percent[4], uint32_t from, uint32_t to)
{
	df_faces_found_face face = face_alike(box, percent);
	face.confidence = 95;
	face.frontal = 230;
	face.eye_distance = 60;
	face.flags = DF_FACES_FLAG_GOOD;
	face.time_ms = from;
	const df_faces_time_span span = {from, to};
	(void)df_array_append(&face.seen, dd_view_of(&span, sizeof span));
	return face;
}

static uint32_t recognition_add_video(recognition_fixture* f, dd_string name, df_faces_found_face* faces, size_t count)
{
	const uint32_t first = df_face_store_face_count(f->store);
	df_faces_record record;
	df_faces_record_init(&record);
	record.model = df_faces_model_id();
	record.video = true;
	for (size_t i = 0; i < count; ++i)
	{
		(void)df_array_append(&record.faces, dd_view_of(&faces[i], sizeof faces[i]));
	}
	df_face_store_add(f->store, recognition_path(name), &record);
	df_faces_record_free(&record);
	return first;
}

/* Marks person on the first face of a file added. */
static void recognition_confirm_first(recognition_fixture* f, dd_string name, uint32_t person)
{
	df_face_mark m;
	df_face_mark_init(&m);
	m.box = f->left;
	m.person = person;
	recognition_set_marks(f, recognition_path(name), (df_face_mark_view){&m, 1});
	df_face_mark_free(&m);
}

static bool overview_suggests(const df_overview* o, dd_string name, const uint32_t* faces, size_t count)
{
	const df_face_person* p = overview_find_person(o, name);
	bool ok = p != NULL && p->suggested.count == count;
	for (size_t i = 0; ok && i < count; ++i)
	{
		const df_person_member* m = overview_member_of_face(o, faces[i]);
		ok = m != NULL && m->kind == DF_MEMBER_SUGGESTED && overview_person_of_face(o, faces[i]) == p;
	}
	return ok;
}

// docs/faces.md#72-suggestions: someone confirmed in a video is offered for its other faces like theirs that are never on
// screen with them, and for no others: not one beside them, not one of a photo, not one they were ruled out for.
static void should_offer_someone_confirmed_in_a_video_for_their_other_faces_there(dd_test* t)
{
	recognition_fixture f;
	recognition_fixture_init(&f);
	const uint32_t zac = df_face_book_create(&f.book, df_cs("Zac"));
	const uint32_t bea = df_face_book_create(&f.book, df_cs("Bea"));
	const df_rectd at[6] =
		{f.left, f.right, {0.3, 0.5, 0.1, 0.1}, {0.5, 0.5, 0.1, 0.1}, {0.7, 0.5, 0.1, 0.1}, {0.1, 0.8, 0.1, 0.1}};
	const int32_t zac_face[4] = {100, 0, 0, 0};
	const int32_t like[4] = {47, 88, 0, 0};   /* 47% like Zac: too little between files, enough within one video */
	const int32_t less[4] = {35, 0, 93, 0};   /* 35% */
	const int32_t closer[4] = {53, 0, 0, 84}; /* 53%, but on screen with Zac */
	const int32_t later[4] = {55, 0, 0, -83}; /* 55% */
	const int32_t rival[4] = {50, -86, 0, 0}; /* 50%, on screen with the 55% one: only one of them can be Zac */
	df_faces_found_face faces[6] = {face_seen(at[0], zac_face, 0, 4000), face_seen(at[1], like, 4000, 6000),
	                                face_seen(at[2], less, 8000, 9000),  face_seen(at[3], closer, 3000, 5000),
	                                face_seen(at[4], later, 9000, 9500), face_seen(at[5], rival, 9100, 9400)};
	const uint32_t first = recognition_add_video(&f, df_cs("clip.mp4"), faces, 6);
	recognition_confirm_first(&f, df_cs("clip.mp4"), zac);
	df_faces_found_face pair[2] = {face_alike(f.left, zac_face), face_alike(f.right, closer)};
	(void)recognition_add(&f, df_cs("photo.jpg"), (df_faces_found_face_view){pair, 2});
	recognition_confirm_first(&f, df_cs("photo.jpg"), zac);

	const df_overview* o = recognition_compare(&f);
	const uint32_t both[2] = {first + 1u, first + 4u};
	df_expect_bool_eq(t, true, overview_suggests(o, df_cs("Zac"), both, 2),
	                  "the faces like Zac's that are never on screen with him, or with each other, are offered as him",
	                  __FILE__, __LINE__);
	df_expect_bool_eq(t, true,
	                  u32_array_contains(&o->unknown, first + 2u) && u32_array_contains(&o->unknown, first + 3u) &&
	                      u32_array_contains(&o->unknown, first + 5u),
	                  "one too little like him, and those on screen with him, stay unknown", __FILE__, __LINE__);
	const uint32_t asked = first + 1u;
	const char* const zac_only[1] = {"Zac"};
	const uint32_t beside = first + 3u;
	df_expect_bool_eq(t, true, likely_names_eq(o, (dd_view_u32){&asked, 1}, (dd_view_string){NULL, 0}, zac_only, 1),
	                  "naming that face offers him too", __FILE__, __LINE__);
	df_expect_bool_eq(t, true, likely_names_eq(o, (dd_view_u32){&beside, 1}, (dd_view_string){NULL, 0}, NULL, 0),
	                  "but not for the one beside him", __FILE__, __LINE__);
	df_overview_release(o);

	// Ruled out for a face, he is not offered for it again; and someone as like it in the same video leaves it unknown.
	df_faces_found_face two[4] = {face_seen(at[0], zac_face, 0, 1000),
	                              face_seen(at[1], (int32_t[4]){0, 0, 100, 0}, 2000, 3000),
	                              face_seen(at[2], (int32_t[4]){60, 0, 58, 0}, 4000, 5000),
	                              face_seen(at[3], (int32_t[4]){0, 0, 70, 71}, 6000, 7000)};
	const uint32_t second = recognition_add_video(&f, df_cs("two.mp4"), two, 4);
	df_face_mark m[3];
	for (size_t i = 0; i < 3; ++i)
	{
		df_face_mark_init(&m[i]);
	}
	m[0].box = at[0];
	m[0].person = zac;
	m[1].box = at[1];
	m[1].position = 1;
	m[1].person = bea;
	m[2].box = at[3];
	m[2].position = 3;
	(void)df_array_append(&m[2].rejected, dd_view_of(&bea, sizeof bea));
	recognition_set_marks(&f, recognition_path(df_cs("two.mp4")), (df_face_mark_view){m, 3});
	for (size_t i = 0; i < 3; ++i)
	{
		df_face_mark_free(&m[i]);
	}
	o = recognition_compare(&f);
	df_expect_bool_eq(t, true,
	                  u32_array_contains(&o->unknown, second + 2u) && u32_array_contains(&o->unknown, second + 3u),
	                  "a face as like someone else there, and one the person was ruled out for, stay unknown", __FILE__,
	                  __LINE__);
	df_overview_release(o);
	recognition_fixture_free(&f);
}

// docs/faces.md#72-suggestions: being confirmed in a video counts for them there. Someone who is not in it stands in the
// way only where the face is much more like them, and small and turned faces are offered too.
static void should_favour_whoever_is_confirmed_in_a_video_for_its_other_faces(dd_test* t)
{
	recognition_fixture f;
	recognition_fixture_init(&f);
	const uint32_t zac = df_face_book_create(&f.book, df_cs("Zac"));
	const uint32_t bea = df_face_book_create(&f.book, df_cs("Bea"));
	const int32_t zac_face[4] = {100, 0, 0, 0};
	const int32_t bea_face[4] = {0, 100, 0, 0};
	const int32_t near_both[4] = {50, 54, 67, 0};    /* a little more like Bea, who is not in the video */
	const int32_t nearer_bea[4] = {40, 75, 0, 53};   /* much more like her */
	const int32_t small_face[4] = {47, 0, -62, -62}; /* like Zac alone, but small and turned */
	df_faces_found_face faces[4] = {face_seen(f.left, zac_face, 0, 1000), face_seen(f.right, near_both, 2000, 3000),
	                                face_seen((df_rectd){0.3, 0.5, 0.1, 0.1}, nearer_bea, 4000, 5000),
	                                face_seen((df_rectd){0.5, 0.5, 0.1, 0.1}, small_face, 6000, 7000)};
	faces[3].confidence = 55;
	faces[3].frontal = 10;
	faces[3].eye_distance = 8;
	faces[3].flags = 0;
	const uint32_t first = recognition_add_video(&f, df_cs("clip.mp4"), faces, 4);
	recognition_confirm_first(&f, df_cs("clip.mp4"), zac);
	df_faces_found_face of_bea = face_alike(f.left, bea_face);
	(void)recognition_add(&f, df_cs("bea.jpg"), (df_faces_found_face_view){&of_bea, 1});
	recognition_confirm_first(&f, df_cs("bea.jpg"), bea);

	const df_overview* o = recognition_compare(&f);
	const uint32_t zacs[2] = {first + 1u, first + 3u};
	const uint32_t beas = first + 2u;
	df_expect_bool_eq(t, true, overview_suggests(o, df_cs("Zac"), zacs, 2),
	                  "his other faces are offered as him, though one is as like Bea and one is small", __FILE__,
	                  __LINE__);
	df_expect_bool_eq(t, true, overview_suggests(o, df_cs("Bea"), &beas, 1), "a face clearly more like her is hers",
	                  __FILE__, __LINE__);
	df_overview_release(o);
	recognition_fixture_free(&f);
}

// docs/faces.md#72-suggestions: a face very like someone confirmed in the video is theirs even where the frames read make
// the two seem to be on screen together, and one like a face that was not theirs is offered them all the same.
static void should_offer_someone_in_a_video_past_a_coarse_time_and_a_rejected_face(dd_test* t)
{
	recognition_fixture f;
	recognition_fixture_init(&f);
	const uint32_t zac = df_face_book_create(&f.book, df_cs("Zac"));
	const int32_t zac_face[4] = {100, 0, 0, 0};
	const int32_t very_like[4] = {60, 80, 0, 0}; /* on screen with him, by the frames read */
	const int32_t like[4] = {40, 0, 50, 77};     /* and 50% like the face that is not his */
	const int32_t not_zac[4] = {0, 0, 100, 0};
	df_faces_found_face faces[3] = {face_seen(f.left, zac_face, 0, 2000), face_seen(f.right, very_like, 1000, 3000),
	                                face_seen((df_rectd){0.3, 0.5, 0.1, 0.1}, like, 4000, 5000)};
	const uint32_t first = recognition_add_video(&f, df_cs("clip.mp4"), faces, 3);
	recognition_confirm_first(&f, df_cs("clip.mp4"), zac);
	df_faces_found_face other = face_alike(f.left, not_zac);
	(void)recognition_add(&f, df_cs("other.jpg"), (df_faces_found_face_view){&other, 1});
	df_face_mark m;
	df_face_mark_init(&m);
	m.box = f.left;
	(void)df_array_append(&m.rejected, dd_view_of(&zac, sizeof zac));
	recognition_set_marks(&f, recognition_path(df_cs("other.jpg")), (df_face_mark_view){&m, 1});
	df_face_mark_free(&m);

	const df_overview* o = recognition_compare(&f);
	const uint32_t zacs[2] = {first + 1u, first + 2u};
	df_expect_bool_eq(t, true, overview_suggests(o, df_cs("Zac"), zacs, 2),
	                  "both of his other faces in the video are offered as him", __FILE__, __LINE__);
	df_overview_release(o);
	recognition_fixture_free(&f);
}

/* Runs the whole of it at once, and counts what was handed out. */
static void count_parallel(void* ctx, size_t count, df_faces_parallel_task_fn* body, void* task_ctx)
{
	*(size_t*)ctx += count;
	body(task_ctx, 0, count);
}

static bool overviews_offer_alike(const df_overview* a, const df_overview* b)
{
	bool same = a != NULL && b != NULL && a->people.count == b->people.count && a->unknown.count == b->unknown.count;
	for (size_t p = 0; same && p < a->people.count; ++p)
	{
		const df_array* sa = &((const df_face_person*)df_array_at(&a->people, p))->suggested;
		const df_array* sb = &((const df_face_person*)df_array_at(&b->people, p))->suggested;
		same = sa->count == sb->count;
		for (size_t i = 0; same && i < sa->count; ++i)
		{
			const df_person_member* ma = (const df_person_member*)df_array_at(sa, i);
			const df_person_member* mb = (const df_person_member*)df_array_at(sb, i);
			same = ma->face == mb->face && ma->score == mb->score;
		}
	}
	return same;
}

// docs/faces.md#72-suggestions: naming a face compares one person's examples again, not everybody's, and gives what
// comparing everybody gives; new faces are compared with everybody.
static void should_compare_only_what_changed_since_the_last_overview(dd_test* t)
{
	recognition_fixture f;
	recognition_fixture_init(&f);
	const uint32_t zac = df_face_book_create(&f.book, df_cs("Zac"));
	const uint32_t bea = df_face_book_create(&f.book, df_cs("Bea"));
	const uint32_t cam = df_face_book_create(&f.book, df_cs("Cam"));
	const uint32_t who[3] = {zac, bea, cam};
	const char* const names[3] = {"zac.jpg", "bea.jpg", "cam.jpg"};
	for (size_t i = 0; i < 3; ++i)
	{
		int32_t percent[4] = {0, 0, 0, 0};
		percent[i] = 100;
		df_faces_found_face face = face_alike(f.left, percent);
		(void)recognition_add(&f, dd_string_cstr(names[i]), (df_faces_found_face_view){&face, 1});
		recognition_confirm_first(&f, dd_string_cstr(names[i]), who[i]);
	}
	df_faces_found_face like_zac = face_alike(f.left, (int32_t[4]){70, 0, 0, 71});
	(void)recognition_add(&f, df_cs("more.jpg"), (df_faces_found_face_view){&like_zac, 1});
	df_faces_found_face later = face_alike(f.left, (int32_t[4]){30, 0, 0, 95});
	(void)recognition_add(&f, df_cs("later.jpg"), (df_faces_found_face_view){&later, 1});

	df_faces_memory memory;
	df_faces_memory_init(&memory);
	const size_t handed_out[4] = {3, 0, 1, 3}; /* everybody; nobody; Zac; everybody, for the new face */
	const char* const what[4] = {"the first time everybody is compared", "nothing changed: nobody is",
	                             "a face named Zac: only he is", "a new face is compared with everybody"};
	for (size_t round = 0; round < 4; ++round)
	{
		if (round == 2)
		{
			recognition_confirm_first(&f, df_cs("more.jpg"), zac);
		}
		if (round == 3)
		{
			df_faces_found_face fresh = face_alike(f.left, (int32_t[4]){0, 70, 0, 71});
			(void)recognition_add(&f, df_cs("fresh.jpg"), (df_faces_found_face_view){&fresh, 1});
		}
		recognition_load_book(&f);
		df_face_store_publish(f.store);
		size_t counted = 0;
		const df_overview* again = df_faces_make_overview_again(f.store, no_regions, NULL, &f.book, never_cancel, NULL,
		                                                        df_faces_defaults(), count_parallel, &counted, &memory);
		const df_overview* anew = recognition_compare(&f);
		/* One more is the look for groups in Unknown. */
		df_expect_size_eq(t, handed_out[round] + 1u, counted, what[round], __FILE__, __LINE__);
		df_expect_bool_eq(t, true, overviews_offer_alike(anew, again),
		                  "and the offers are those of comparing everybody", __FILE__, __LINE__);
		df_overview_release(anew);
		df_overview_release(again);
	}
	df_faces_memory_free(&memory);
	recognition_fixture_free(&f);
}

// docs/faces.md#91-people: an unknown face with no lookalike in another file joins the one most like it in its own video,
// where the two are never on screen together. Faces of a photo never do, and groups are not run together.
static void should_group_the_faces_of_one_person_in_one_video(dd_test* t)
{
	recognition_fixture f;
	recognition_fixture_init(&f);
	const int32_t a[4] = {100, 0, 0, 0};
	const int32_t turned[4] = {47, 88, 0, 0};
	const int32_t beside[4] = {50, 0, 86, 0};
	const int32_t other[4] = {0, 0, 0, 100};
	df_faces_found_face clip[4] = {face_seen(f.left, a, 0, 2000), face_seen(f.right, turned, 2000, 4000),
	                               face_seen((df_rectd){0.3, 0.5, 0.1, 0.1}, beside, 1000, 3000),
	                               face_seen((df_rectd){0.5, 0.5, 0.1, 0.1}, other, 5000, 6000)};
	const uint32_t v = recognition_add_video(&f, df_cs("clip.mp4"), clip, 4);
	df_faces_found_face photo[2] = {face_like(&(df_faces_vector){{0}}, f.left, true),
	                                face_like(&(df_faces_vector){{0}}, f.right, true)};
	for (size_t i = 0; i < 2; ++i)
	{
		photo[i].hash.scale = 0.01f;
		photo[i].hash.values[40] = 100;
	}
	(void)recognition_add(&f, df_cs("photo.jpg"), (df_faces_found_face_view){photo, 2});
	const df_overview* o = recognition_compare(&f);
	const uint32_t* order = (const uint32_t*)o->unknown_by_similarity.p;
	df_expect_bool_eq(t, true,
	                  o->unknown_runs.count == 1 && *(const uint32_t*)df_array_at(&o->unknown_runs, 0) == 2u &&
	                      o->unknown_by_similarity.count == 6 && order[0] == v && order[1] == v + 1u,
	                  "one group: the two faces of one person in the video; not those together, nor a photo's two",
	                  __FILE__, __LINE__);
	df_overview_release(o);
	recognition_fixture_free(&f);
}

static void should_group_similar_unknown_faces_for_selection(dd_test* t)
{
	recognition_fixture fixture;
	recognition_fixture_init(&fixture);

	const df_faces_vector va1 = axis_vector(1, 0.04f, 1);
	const df_faces_vector vb2 = axis_vector(31, 0.04f, 2);
	const df_faces_vector va3 = axis_vector(1, 0.04f, 3);
	const df_faces_vector vb4 = axis_vector(31, 0.04f, 4);
	const df_faces_vector va5 = axis_vector(1, 0.04f, 5);

	df_faces_found_face ff = face_like(&va1, fixture.left, true);
	const uint32_t a1 = recognition_add(&fixture, df_cs("a1.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);

	ff = face_like(&vb2, fixture.left, true);
	const uint32_t b1 = recognition_add(&fixture, df_cs("b1.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);

	df_faces_found_face_init(&ff);
	const uint32_t missing = recognition_add(&fixture, df_cs("no-hash.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);

	ff = face_like(&va3, fixture.left, true);
	const uint32_t a2 = recognition_add(&fixture, df_cs("a2.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);

	ff = face_like(&vb4, fixture.left, true);
	const uint32_t b2 = recognition_add(&fixture, df_cs("b2.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);

	ff = face_like(&va5, fixture.left, true);
	const uint32_t a3 = recognition_add(&fixture, df_cs("a3.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);

	const df_overview* overview = recognition_compare(&fixture);
	df_expect_bool_eq(t, true, overview->people.count == 0 && overview->unknown.count == 6,
	                  "visual ordering doesn't create people or take any face out of Unknown", __FILE__, __LINE__);

	df_test_fixture* fx = df_test_fixture_create(t, DF_ASYNC_DEFERRED);
	const df_faces_view_model* model = make_test_view_model(fixture.store, overview);
	df_view_faces_model_arrived_for_tests(&fx->state, model);
	df_shared_release(&model->shared);

	size_t cell_count = 0;
	const df_face_cell* cells = df_view_faces_cells(&cell_count);
	const uint32_t expected_shown[6] = {a1, a2, a3, b1, b2, missing};
	bool same_order = cell_count == 6;
	for (size_t i = 0; same_order && i < 6; ++i)
	{
		same_order = cells[i].shown.has_face && cells[i].shown.face == expected_shown[i];
	}
	df_expect_bool_eq(t, true, same_order,
	                  "lookalikes from different photos are adjacent, and the face without a hash is still shown",
	                  __FILE__, __LINE__);

	df_view_faces_click_cell_for_tests(&fx->state, 0, false, false);
	df_view_faces_click_cell_for_tests(&fx->state, 2, true, false);
	df_array sel;
	df_array_init(&sel, sizeof(int32_t));
	(void)df_view_faces_selected_cells(&sel);
	const int32_t expected_sel[3] = {0, 1, 2};
	df_expect_bool_eq(t, true, i32_array_eq(&sel, expected_sel, 3),
	                  "the adjacent lookalikes can be range selected", __FILE__, __LINE__);
	df_array_free(&sel);

	df_view_faces_reset();
	df_test_fixture_destroy(fx);
	df_overview_release(overview);
	recognition_fixture_free(&fixture);
}

// docs/faces.md#72-suggestions: a pass shares its comparisons among the threads it is lent, and gets the answer one
// thread gets - the same people, offers and scores, and Unknown in the same order.
static void should_make_the_same_overview_on_one_thread_as_on_several(dd_test* t)
{
	recognition_fixture f;
	recognition_fixture_init(&f);
	uint32_t ids[6];
	for (int32_t p = 0; p < 6; ++p)
	{
		uint8_t nbuf[32];
		const int len = snprintf((char*)nbuf, sizeof nbuf, "Person %d", p);
		ids[p] = df_face_book_create(&f.book, (dd_string){nbuf, len > 0 ? (size_t)len : 0});
	}
	for (int32_t k = 0; k < 400; ++k)
	{
		uint8_t nbuf[32];
		const int len = snprintf((char*)nbuf, sizeof nbuf, "p%d.jpg", k);
		const dd_string name = {nbuf, len > 0 ? (size_t)len : 0};
		// One of the people, or one of the strangers who recur, beside another stranger, some of them unclear.
		const int32_t axis = k % 3 == 0 ? 1 + (k / 3) % 6 * 7 : 50 + k % 40;
		const df_faces_vector va = axis_vector(axis, 0.06f, k);
		const df_faces_vector vb = axis_vector(90 + k % 30, 0.06f, k + 1000);
		df_faces_found_face pair[2] = {face_like(&va, f.left, true), face_like(&vb, f.right, k % 5 != 0)};
		(void)recognition_add(&f, name, (df_faces_found_face_view){pair, 2});
		df_faces_found_face_free(&pair[0]);
		df_faces_found_face_free(&pair[1]);
		if (k < 36 && k % 3 == 0)
		{
			df_face_mark m;
			df_face_mark_init(&m);
			m.box = f.left;
			m.person = ids[(k / 3) % 6];
			recognition_set_marks(&f, recognition_path(name), (df_face_mark_view){&m, 1});
			df_face_mark_free(&m);
		}
	}

	const df_overview* one = recognition_compare(&f);
	int32_t nthreads = 4;
	const df_overview* several =
		recognition_compare_with(&f, no_regions, NULL, df_faces_defaults(), threads_for_run, &nthreads);

	bool same = one->people.count == several->people.count;
	size_t offers = 0;
	for (size_t p = 0; same && p < one->people.count; ++p)
	{
		const df_face_person* pa = (const df_face_person*)df_array_at(&one->people, p);
		const df_face_person* pb = (const df_face_person*)df_array_at(&several->people, p);
		same = dd_string_eq(pa->name, pb->name) && pa->confirmed.count == pb->confirmed.count &&
		       pa->suggested.count == pb->suggested.count;
		for (size_t i = 0; same && i < pa->confirmed.count; ++i)
		{
			const df_person_member* ma = (const df_person_member*)df_array_at(&pa->confirmed, i);
			const df_person_member* mb = (const df_person_member*)df_array_at(&pb->confirmed, i);
			same = ma->face == mb->face && ma->score == mb->score && ma->kind == mb->kind;
		}
		for (size_t i = 0; same && i < pa->suggested.count; ++i)
		{
			const df_person_member* ma = (const df_person_member*)df_array_at(&pa->suggested, i);
			const df_person_member* mb = (const df_person_member*)df_array_at(&pb->suggested, i);
			same = ma->face == mb->face && ma->score == mb->score && ma->kind == mb->kind;
		}
		offers += pa->suggested.count;
	}
	df_expect_bool_eq(t, true, offers > 0 && one->unknown_runs.count > 1,
	                  "the pass has offers to make and lookalikes to order", __FILE__, __LINE__);
	df_expect_bool_eq(t, true, same, "the same people, offers and scores", __FILE__, __LINE__);

	const df_array* u_one = df_overview_unknown_for_review(one);
	const df_array* u_sev = df_overview_unknown_for_review(several);
	df_expect_bool_eq(t, true,
	                  u_one->count == u_sev->count &&
	                      u32_array_eq(u_one, (const uint32_t*)u_sev->p, u_sev->count) &&
	                      one->unknown_runs.count == several->unknown_runs.count &&
	                      u32_array_eq(&one->unknown_runs, (const uint32_t*)several->unknown_runs.p,
	                                   several->unknown_runs.count) &&
	                      one->unclear_from == several->unclear_from,
	                  "and Unknown in the same order", __FILE__, __LINE__);

	df_overview_release(one);
	df_overview_release(several);
	recognition_fixture_free(&f);
}

// docs/faces.md#91-people: Unknown in review order - the largest run of lookalikes first, then the single faces, then
// those too small or unclear to carry an identity.
static void should_list_unknown_faces_as_runs_of_lookalikes_largest_first(dd_test* t)
{
	recognition_fixture f;
	recognition_fixture_init(&f);

	const df_faces_vector vb1 = axis_vector(31, 0.04f, 1);
	const df_faces_vector vs = axis_vector(61, 0.04f, 2);
	const df_faces_vector vu = axis_vector(91, 0.04f, 3);
	const df_faces_vector va1 = axis_vector(1, 0.04f, 4);
	const df_faces_vector vb2 = axis_vector(31, 0.04f, 5);
	const df_faces_vector va2 = axis_vector(1, 0.04f, 6);
	const df_faces_vector va3 = axis_vector(1, 0.04f, 7);

	df_faces_found_face ff = face_like(&vb1, f.left, true);
	const uint32_t b1 = recognition_add(&f, df_cs("b1.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&vs, f.left, true);
	const uint32_t single = recognition_add(&f, df_cs("single.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&vu, f.left, false);
	const uint32_t unclear = recognition_add(&f, df_cs("unclear.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&va1, f.left, true);
	const uint32_t a1 = recognition_add(&f, df_cs("a1.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&vb2, f.left, true);
	const uint32_t b2 = recognition_add(&f, df_cs("b2.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&va2, f.left, true);
	const uint32_t a2 = recognition_add(&f, df_cs("a2.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&va3, f.left, true);
	const uint32_t a3 = recognition_add(&f, df_cs("a3.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);

	const df_overview* o = recognition_compare(&f);
	const uint32_t expected[7] = {a1, a2, a3, b1, b2, single, unclear};
	const uint32_t runs[2] = {3, 2};
	df_expect_bool_eq(t, true, u32_array_eq(df_overview_unknown_for_review(o), expected, 7),
	                  "the three lookalikes, the two, the clear single face, then the unclear one", __FILE__, __LINE__);
	df_expect_bool_eq(t, true, u32_array_eq(&o->unknown_runs, runs, 2) && o->unclear_from == 6,
	                  "with each run's length and where the unclear faces start", __FILE__, __LINE__);
	df_overview_release(o);
	recognition_fixture_free(&f);
}

// docs/faces.md#91-people: only faces clear enough to carry an identity form runs. Unclear faces - blurred or small,
// a pet or a toy - are listed with the small or unclear ones however alike they look, where a run of them once led
// Unknown as its largest.
static void should_keep_unclear_lookalikes_out_of_runs(dd_test* t)
{
	recognition_fixture f;
	recognition_fixture_init(&f);

	const df_faces_vector vu1 = axis_vector(61, 0.04f, 1);
	const df_faces_vector va1 = axis_vector(1, 0.04f, 2);
	const df_faces_vector vu2 = axis_vector(61, 0.04f, 3);
	const df_faces_vector vu3 = axis_vector(61, 0.04f, 4);
	const df_faces_vector va2 = axis_vector(1, 0.04f, 5);
	const df_faces_vector vs = axis_vector(31, 0.04f, 6);

	df_faces_found_face ff = face_like(&vu1, f.left, false);
	const uint32_t u1 = recognition_add(&f, df_cs("u1.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&va1, f.left, true);
	const uint32_t a1 = recognition_add(&f, df_cs("a1.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&vu2, f.left, false);
	const uint32_t u2 = recognition_add(&f, df_cs("u2.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&vu3, f.left, false);
	const uint32_t u3 = recognition_add(&f, df_cs("u3.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&va2, f.left, true);
	const uint32_t a2 = recognition_add(&f, df_cs("a2.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&vs, f.left, true);
	const uint32_t single = recognition_add(&f, df_cs("single.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);

	const df_overview* o = recognition_compare(&f);
	const uint32_t runs[1] = {2};
	const uint32_t expected[6] = {a1, a2, single, u1, u2, u3};
	df_expect_bool_eq(t, true, u32_array_eq(&o->unknown_runs, runs, 1) && o->unclear_from == 3,
	                  "the two clear lookalikes are the only run, and the single clear face follows it", __FILE__,
	                  __LINE__);
	df_expect_bool_eq(t, true, u32_array_eq(df_overview_unknown_for_review(o), expected, 6),
	                  "three unclear lookalikes are listed with the unclear faces, not as a run ahead of the rest",
	                  __FILE__, __LINE__);
	df_overview_release(o);
	recognition_fixture_free(&f);
}

// docs/faces.md#91-people: a face smaller or more turned than a portrait needs, but surely a face, is grouped with those
// very like it and otherwise listed as unique; only one too small, too turned or too doubtful is small or unclear.
static void should_group_small_and_turned_faces_only_when_very_alike(dd_test* t)
{
	recognition_fixture f;
	recognition_fixture_init(&f);

	const df_faces_vector person = axis_vector(1, 0.0f, 1);
	const df_faces_vector other = axis_vector(31, 0.0f, 2);
	const struct
	{
		const char* name;
		float likeness;
		uint16_t eyes;
		uint8_t frontal;
		uint8_t confidence;
	} faces[] = {
		{"small.jpg", 1.0f, 15, 230, 95}, {"turned.jpg", 1.0f, 60, 45, 71},  {"somewhat.jpg", 0.55f, 15, 230, 95},
		{"tiny.jpg", 1.0f, 10, 230, 95},  {"profile.jpg", 1.0f, 60, 30, 95}, {"doubted.jpg", 1.0f, 15, 230, 65},
	};
	uint32_t added[6] = {0};
	for (size_t i = 0; i < sizeof faces / sizeof faces[0]; ++i)
	{
		df_faces_vector v;
		const float aside = sqrtf(1.0f - faces[i].likeness * faces[i].likeness);
		for (size_t k = 0; k < DF_FACES_VECTOR_SIZE; ++k)
		{
			v.v[k] = faces[i].likeness * person.v[k] + aside * other.v[k];
		}
		df_faces_found_face ff = face_like(&v, f.left, false);
		ff.eye_distance = faces[i].eyes;
		ff.frontal = faces[i].frontal;
		ff.confidence = faces[i].confidence;
		added[i] = recognition_add(&f, dd_string_cstr(faces[i].name), (df_faces_found_face_view){&ff, 1});
		df_faces_found_face_free(&ff);
	}

	const df_overview* o = recognition_compare(&f);
	const uint32_t runs[1] = {2};
	const uint32_t* listed = (const uint32_t*)df_overview_unknown_for_review(o)->p;
	df_expect_bool_eq(t, true,
	                  u32_array_eq(&o->unknown_runs, runs, 1) && listed[0] == added[0] && listed[1] == added[1],
	                  "the small face and the turned one are one group", __FILE__, __LINE__);
	df_expect_bool_eq(t, true, listed[2] == added[2], "one only somewhat like them is unique", __FILE__, __LINE__);
	df_expect_size_eq(t, 3, (size_t)o->unclear_from, "the rest are small or unclear", __FILE__, __LINE__);
	df_overview_release(o);
	recognition_fixture_free(&f);
}

static ui_tiles_state* faces_page_tiles(void);
static void faces_page_event(df_view_state* s, uint16_t type, uint32_t id, uint64_t item, int64_t value);

// docs/faces.md#91-people: a run's heading can name or hide every face under it, and the unique and the unclear faces'
// headings can hide theirs; Hide all hides just those faces, with an Undo, and Name all selects its run to be named.
// The scroll bar beside them is as wide as their widest word, not their widest name.
static void should_name_or_hide_a_whole_unknown_group_from_its_heading(dd_test* t)
{
	recognition_fixture f;
	recognition_fixture_init(&f);
	for (int32_t i = 1; i <= 3; ++i)
	{
		uint8_t nbuf[16];
		const int len = snprintf((char*)nbuf, sizeof nbuf, "a%d.jpg", i);
		const df_faces_vector v = axis_vector(1, 0.04f, i);
		df_faces_found_face ff = face_like(&v, f.left, true);
		(void)recognition_add(&f, (dd_string){nbuf, len > 0 ? (size_t)len : 0}, (df_faces_found_face_view){&ff, 1});
		df_faces_found_face_free(&ff);
	}
	const df_faces_vector vs = axis_vector(31, 0.04f, 4);
	df_faces_found_face ffs = face_like(&vs, f.left, true);
	(void)recognition_add(&f, df_cs("single.jpg"), (df_faces_found_face_view){&ffs, 1});
	df_faces_found_face_free(&ffs);
	const df_faces_vector vu1 = axis_vector(61, 0.04f, 5);
	ffs = face_like(&vu1, f.left, false);
	(void)recognition_add(&f, df_cs("u1.jpg"), (df_faces_found_face_view){&ffs, 1});
	df_faces_found_face_free(&ffs);
	const df_faces_vector vu2 = axis_vector(91, 0.04f, 6);
	ffs = face_like(&vu2, f.left, false);
	(void)recognition_add(&f, df_cs("u2.jpg"), (df_faces_found_face_view){&ffs, 1});
	df_faces_found_face_free(&ffs);

	const df_overview* overview = recognition_compare(&f);
	df_test_fixture* fx = df_test_fixture_create(t, DF_ASYNC_DEFERRED);
	const int32_t saved_width = df_setting()->faces.groups_width;
	df_setting()->faces.groups_width = 200;

	const df_faces_view_model* model = make_test_view_model(f.store, overview);
	df_view_faces_model_arrived_for_tests(&fx->state, model);
	df_shared_release(&model->shared);
	df_view_faces_layout_for_tests(&fx->state, (ld_size){800, 240});

	size_t hcount = 0;
	const df_face_heading* headings = df_view_faces_headings(&hcount);
	df_expect_bool_eq(t, true,
	                  hcount == 3 && dd_string_eq(dd_string_cstr(headings[1].text), df_tt(DF_T_FACES_OTHER)) &&
	                      dd_string_eq(dd_string_cstr(headings[2].text), df_tt(DF_T_FACES_UNCLEAR)),
	                  "the run, then the unique faces, then the unclear ones, each under a heading", __FILE__,
	                  __LINE__);
	df_expect_bool_eq(t, true,
	                  headings[0].button_count == 2 && headings[0].buttons[0].action == DF_HEADING_ACTION_NAME &&
	                      headings[0].buttons[1].action == DF_HEADING_ACTION_HIDE &&
	                      headings[1].button_count == 1 && headings[1].buttons[0].action == DF_HEADING_ACTION_HIDE &&
	                      headings[2].button_count == 1 && headings[2].buttons[0].action == DF_HEADING_ACTION_HIDE,
	                  "a run can be named or hidden; the unique and unclear faces only hidden", __FILE__, __LINE__);

	/* With faces selected under a heading its buttons are about those alone. */
	df_array targets;
	df_array_init(&targets, sizeof(int32_t));
	const int32_t ticked[2] = {0, 2};
	df_expect_bool_eq(t, false, df_view_faces_heading_targets(0, &targets), "none is selected", __FILE__, __LINE__);
	df_expect_size_eq(t, 3, targets.count, "so the buttons are about the whole run", __FILE__, __LINE__);
	df_view_faces_select_cells(&fx->state, (dd_view_i32){ticked, 2});
	df_expect_bool_eq(t, true, df_view_faces_heading_targets(0, &targets) && i32_array_eq(&targets, ticked, 2),
	                  "then about the two selected", __FILE__, __LINE__);
	df_expect_bool_eq(t, false, df_view_faces_heading_targets(2, &targets),
	                  "which are not under the heading of another group", __FILE__, __LINE__);
	uint8_t says[96];
	df_expect_text_eq(t, df_cs("Name selected (2)"),
	                  df_view_faces_heading_button_text(DF_HEADING_ACTION_NAME, 2, true,
	                                                    dd_slice_of(says, sizeof says)),
	                  "and the button says so", __FILE__, __LINE__);
	df_expect_text_eq(t, df_cs("Hide all (3)"),
	                  df_view_faces_heading_button_text(DF_HEADING_ACTION_HIDE, 3, false,
	                                                    dd_slice_of(says, sizeof says)),
	                  "with words and how many", __FILE__, __LINE__);
	df_array_free(&targets);

	df_face_book* book = &fx->index.faces->book;
	df_view_faces_press_heading_button(&fx->state, 2, DF_HEADING_ACTION_HIDE);
	df_array m_u1;
	df_array m_u2;
	df_array m_single;
	df_array_init(&m_u1, sizeof(df_face_mark));
	df_array_init(&m_u2, sizeof(df_face_mark));
	df_array_init(&m_single, sizeof(df_face_mark));
	(void)df_face_book_marks(book, recognition_path(df_cs("u1.jpg")), &m_u1);
	(void)df_face_book_marks(book, recognition_path(df_cs("u2.jpg")), &m_u2);
	(void)df_face_book_marks(book, recognition_path(df_cs("single.jpg")), &m_single);
	df_expect_bool_eq(t, true,
	                  m_u1.count == 1 && df_face_mark_is_hidden((const df_face_mark*)df_array_at(&m_u1, 0)) &&
	                      m_u2.count == 1 && df_face_mark_is_hidden((const df_face_mark*)df_array_at(&m_u2, 0)) &&
	                      m_single.count == 0,
	                  "Hide all hides the faces under its heading, and no others", __FILE__, __LINE__);
	df_expect_bool_eq(t, true, df_view_faces_can_undo_placement(&fx->state),
	                  "and leaves the receipt H leaves, with its Undo", __FILE__, __LINE__);
	df_view_faces_undo_placement(&fx->state);
	df_array_clear(&m_u1);
	(void)df_face_book_marks(book, recognition_path(df_cs("u1.jpg")), &m_u1);
	df_expect_bool_eq(t, true, m_u1.count == 0, "which shows them again", __FILE__, __LINE__);
	for (size_t i = 0; i < m_u2.count; ++i)
	{
		df_face_mark_free((df_face_mark*)df_array_at(&m_u2, i));
	}
	df_array_free(&m_u1);
	df_array_free(&m_u2);
	df_array_free(&m_single);

	df_view_faces_select_cells(&fx->state, (dd_view_i32){NULL, 0});
	df_view_faces_press_heading_button(&fx->state, 0, DF_HEADING_ACTION_NAME);
	df_array sel;
	df_array_init(&sel, sizeof(int32_t));
	(void)df_view_faces_selected_cells(&sel);
	const int32_t expected_sel[3] = {0, 1, 2};
	df_expect_bool_eq(t, true, i32_array_eq(&sel, expected_sel, 3), "Name all selects the run it names", __FILE__,
	                  __LINE__);
	df_array_free(&sel);

	df_setting()->faces.groups_width = saved_width;
	df_view_faces_reset();
	df_test_fixture_destroy(fx);
	df_overview_release(overview);
	recognition_fixture_free(&f);
}

// Issue #258 - not a face
// docs/faces.md#91-people: Hidden lists the faces hidden under Hidden and what is marked not a face under Not faces,
// each heading only where it has faces, and counts the two apart; N, as Not a face after Hide on a face's menu, marks
// the selected faces not faces, with an Undo, and Show again makes one a face again.
static void should_list_hidden_faces_and_not_faces_apart_and_mark_not_faces_with_n(dd_test* t)
{
	recognition_fixture f;
	recognition_fixture_init(&f);
	const df_rectd l = f.left;
	const df_faces_vector v1 = axis_vector(1, 0.04f, 1);
	const df_faces_vector v2 = axis_vector(31, 0.04f, 2);
	const df_faces_vector v3 = axis_vector(61, 0.04f, 3);

	df_faces_found_face ff = face_like(&v1, l, true);
	const uint32_t unknown = recognition_add(&f, df_cs("unknown.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&v2, l, true);
	const uint32_t hidden = recognition_add(&f, df_cs("hidden.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&v3, l, true);
	const uint32_t statue = recognition_add(&f, df_cs("statue.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);

	df_face_mark m;
	df_face_mark_init(&m);
	m.box = l;
	m.visibility = DF_FACE_VISIBILITY_HIDDEN;
	recognition_set_marks(&f, recognition_path(df_cs("hidden.jpg")), (df_face_mark_view){&m, 1});
	m.visibility = DF_FACE_VISIBILITY_NOT_A_FACE;
	recognition_set_marks(&f, recognition_path(df_cs("statue.jpg")), (df_face_mark_view){&m, 1});
	df_face_mark_free(&m);

	faces_view_fixture v;
	faces_view_fixture_init(&v, t, &f, no_regions, NULL);
	df_face_book* book = &v.fx->index.faces->book;

	uint8_t b1[64];
	uint8_t b2[64];
	uint8_t both_buf[160];
	const dd_string s1 = df_format_plural(DF_P_FACES_COUNT_FMT, 1, 0, dd_slice_of(b1, sizeof b1));
	const dd_string s2 = df_format_plural(DF_P_FACES_NOT_FACES_FMT, 1, 0, dd_slice_of(b2, sizeof b2));
	const int both_len = snprintf((char*)both_buf, sizeof both_buf, "%.*s \xC2\xB7 %.*s", (int)s1.len,
	                              (const char*)s1.p, (int)s2.len, (const char*)s2.p);
	const dd_string both = {both_buf, both_len > 0 ? (size_t)both_len : 0};

	size_t rcount = 0;
	const df_face_row* rows = df_view_faces_rows(&rcount);
	const df_face_row* hidden_row = NULL;
	for (size_t i = 0; i < rcount; ++i)
	{
		if (rows[i].what == DF_FACE_ROW_HIDDEN_FACES)
		{
			hidden_row = &rows[i];
			break;
		}
	}
	df_expect_bool_eq(t, true, hidden_row != NULL && dd_string_eq(dd_string_cstr(hidden_row->detail), both),
	                  "Hidden counts its faces, and what is not a face apart", __FILE__, __LINE__);

	faces_view_fixture_select_row(&v, DF_FACE_ROW_HIDDEN_FACES);
	size_t hcount = 0;
	const df_face_heading* headings = df_view_faces_headings(&hcount);
	size_t ccount = 0;
	const df_face_cell* cells = df_view_faces_cells(&ccount);
	df_expect_bool_eq(t, true,
	                  hcount == 2 && dd_string_eq(dd_string_cstr(headings[0].text), df_tt(DF_T_FACES_HIDDEN_SECTION)) &&
	                      headings[0].before == 0 &&
	                      dd_string_eq(dd_string_cstr(headings[1].text), df_tt(DF_T_FACES_NOT_FACES_SECTION)) &&
	                      headings[1].before == 1 && ccount == 2 && cells[0].shown.face == hidden &&
	                      !cells[0].not_a_face && cells[1].shown.face == statue && cells[1].not_a_face &&
	                      dd_string_eq(df_view_faces_faces_detail(), both),
	                  "and lists each under a heading of its own", __FILE__, __LINE__);

	const int32_t statue_cell = faces_view_fixture_cell_of(statue);
	df_view_faces_select_cells(&v.fx->state, (dd_view_i32){&statue_cell, 1});
	df_expect_bool_eq(t, true,
	                  df_view_faces_can_show_again(&v.fx->state) && !df_view_faces_can_hide(&v.fx->state) &&
	                      !df_view_faces_can_mark_not_a_face(&v.fx->state),
	                  "what is not a face can be shown again", __FILE__, __LINE__);

	faces_view_fixture_select_row(&v, DF_FACE_ROW_UNKNOWN);
	const int32_t unk_cell = faces_view_fixture_cell_of(unknown);
	df_view_faces_select_cells(&v.fx->state, (dd_view_i32){&unk_cell, 1});
	df_expect_bool_eq(t, true, df_view_faces_can_mark_not_a_face(&v.fx->state),
	                  "a face on Unknown can be marked not a face", __FILE__, __LINE__);
	df_view_faces_key_down_for_tests(&v.fx->state, 'N', 0);

	df_array unk_marks;
	df_array_init(&unk_marks, sizeof(df_face_mark));
	(void)df_face_book_marks(book, recognition_path(df_cs("unknown.jpg")), &unk_marks);
	df_expect_bool_eq(t, true,
	                  unk_marks.count == 1 &&
	                      ((const df_face_mark*)df_array_at(&unk_marks, 0))->visibility ==
	                          DF_FACE_VISIBILITY_NOT_A_FACE &&
	                      df_view_faces_can_undo_placement(&v.fx->state),
	                  "which N does, with an Undo", __FILE__, __LINE__);
	for (size_t i = 0; i < unk_marks.count; ++i)
	{
		df_face_mark_free((df_face_mark*)df_array_at(&unk_marks, i));
	}
	df_array_free(&unk_marks);

	df_view_faces_follow_placement(&v.fx->state);
	headings = df_view_faces_headings(&hcount);
	cells = df_view_faces_cells(&ccount);
	const df_face_cell* unk_in_hidden = faces_view_fixture_cell(unknown);
	df_expect_bool_eq(t, true,
	                  dd_string_eq(df_view_faces_faces_title(), df_tt(DF_T_FACES_HIDDEN_SECTION)) && hcount == 2 &&
	                      ccount == 3 && unk_in_hidden != NULL && unk_in_hidden->not_a_face,
	                  "listing the face on Hidden, with what is not a face", __FILE__, __LINE__);

	df_view_faces_undo_placement(&v.fx->state);
	df_array_init(&unk_marks, sizeof(df_face_mark));
	(void)df_face_book_marks(book, recognition_path(df_cs("unknown.jpg")), &unk_marks);
	df_expect_bool_eq(t, true, unk_marks.count == 0, "until Undo", __FILE__, __LINE__);
	df_array_free(&unk_marks);

	const int32_t statue_cell2 = faces_view_fixture_cell_of(statue);
	df_view_faces_select_cells(&v.fx->state, (dd_view_i32){&statue_cell2, 1});
	df_view_faces_hide(&v.fx->state, false);
	df_array st_marks;
	df_array_init(&st_marks, sizeof(df_face_mark));
	(void)df_face_book_marks(book, recognition_path(df_cs("statue.jpg")), &st_marks);
	headings = df_view_faces_headings(&hcount);
	df_expect_bool_eq(t, true,
	                  st_marks.count == 0 && hcount == 1 &&
	                      dd_string_eq(dd_string_cstr(headings[0].text), df_tt(DF_T_FACES_HIDDEN_SECTION)),
	                  "Show again makes it a face again, and Not faces goes with the last of them", __FILE__,
	                  __LINE__);
	df_array_free(&st_marks);

	faces_view_fixture_free(&v);
	recognition_fixture_free(&f);
}

/* Purpose: the page's filenames in order, a bar where Suggested begins. */
static dd_string person_page_names(dd_slice_u8 out)
{
	size_t cells = 0;
	size_t headings = 0;
	const df_face_cell* cell = df_view_faces_cells(&cells);
	const df_face_heading* heading = df_view_faces_headings(&headings);
	(void)df_text_copy(out, df_string_empty());
	for (size_t i = 0; i < cells; ++i)
	{
		if (headings == 2 && heading[1].before == i)
		{
			(void)df_text_append(out, df_cs("| "));
		}
		(void)df_text_append(out, dd_string_cstr(cell[i].caption));
		(void)df_text_append(out, df_cs(" "));
	}
	return df_text_of(dd_view_of(out.p, out.len));
}

/* Purpose: chooses one of the order's choices as its list does. */
static void choose_face_order(df_view_state* s, df_face_order order)
{
	ui_view* view = df_view_faces_ops.view();
	for (uint32_t i = 0; i < view->count; ++i)
	{
		if (view->def[i].kind == UI_DROPDOWN)
		{
			ui_event chosen = {0};
			chosen.type = UI_EV_SELECT;
			chosen.id = view->def[i].id;
			chosen.in.value = (int64_t)view->def[i + 1 + (uint32_t)order].id;
			(void)df_view_faces_ops.fn(s, view, &chosen, NULL);
		}
	}
}

static ui_tiles_state* faces_page_tiles(void)
{
	ui_view* view = df_view_faces_ops.view();
	for (uint32_t i = 0; i < view->count; ++i)
	{
		if (view->def[i].kind == UI_TILES)
		{
			return (ui_tiles_state*)(void*)((uint8_t*)(void*)view + view->def[i].state);
		}
	}
	return NULL;
}

static void faces_page_event(df_view_state* s, uint16_t type, uint32_t id, uint64_t item, int64_t value)
{
	ui_event e = {0};
	e.type = type;
	e.id = id;
	e.item = item;
	e.in.value = value;
	(void)df_view_faces_ops.fn(s, df_view_faces_ops.view(), &e, NULL);
}

/* Purpose: the named people as the People pane lists them, the surname headings among them. */
static dd_string people_listed(dd_slice_u8 out)
{
	size_t count = 0;
	const df_face_row* rows = df_view_faces_rows(&count);
	(void)df_text_copy(out, df_string_empty());
	for (size_t i = 0; i < count; ++i)
	{
		if (df_face_row_is_named(&rows[i]) || rows[i].what == DF_FACE_ROW_SURNAME)
		{
			(void)df_text_append(out, dd_string_cstr(rows[i].title));
			(void)df_text_append(out, df_cs(rows[i].what == DF_FACE_ROW_SURNAME ? "/ " : ", "));
		}
	}
	return df_text_of(dd_view_of(out.p, out.len));
}

// docs/faces.md#91-people: filed by family name, or listed by first name, or with the most clips first.
static void should_list_people_in_the_order_chosen(dd_test* t)
{
	recognition_fixture f;
	recognition_fixture_init(&f);
	const uint32_t zoe = df_face_book_create(&f.book, df_cs("Zoe Ash"));
	const uint32_t bea = df_face_book_create(&f.book, df_cs("Bea Ash"));
	const uint32_t max = df_face_book_create(&f.book, df_cs("Max Cole"));
	static const char* const clips[] = {"m1.mp4", "m2.mp4", "m3.mp4", "z1.mp4", "z2.mp4", "b1.mp4"};
	const uint32_t who[] = {max, max, max, zoe, zoe, bea};
	df_face_mark mark;
	df_face_mark_init(&mark);
	mark.box = f.left;
	for (size_t i = 0; i < sizeof clips / sizeof clips[0]; ++i)
	{
		const df_faces_vector look = leaning_vector((int32_t)who[i], (int32_t)who[i] + 1, 0.0f, (int32_t)i + 1);
		df_faces_found_face face = face_like(&look, f.left, true);
		(void)recognition_add(&f, dd_string_cstr(clips[i]), (df_faces_found_face_view){&face, 1});
		df_faces_found_face_free(&face);
		mark.person = who[i];
		recognition_set_marks(&f, recognition_path(dd_string_cstr(clips[i])), (df_face_mark_view){&mark, 1});
	}
	df_face_mark_free(&mark);

	const int32_t saved = df_setting()->faces.people_order;
	df_setting()->faces.people_order = DF_PEOPLE_ORDER_LAST_NAME;
	faces_view_fixture v;
	faces_view_fixture_init(&v, t, &f, no_regions, NULL);
	df_view_state* s = &v.fx->state;
	uint8_t buf[256];
	const dd_slice_u8 out = dd_slice_of(buf, sizeof buf);
	df_expect_text_eq(t, df_cs("Ash/ Bea Ash, Zoe Ash, Max Cole, "), people_listed(out), "by family name", __FILE__,
	                  __LINE__);
	df_view_faces_set_people_order(s, DF_PEOPLE_ORDER_FIRST_NAME);
	df_expect_text_eq(t, df_cs("Bea Ash, Max Cole, Zoe Ash, "), people_listed(out),
	                  "by first name, with no family's heading to break the alphabet", __FILE__, __LINE__);
	df_view_faces_set_people_order(s, DF_PEOPLE_ORDER_CONFIRMED);
	df_expect_text_eq(t, df_cs("Max Cole, Zoe Ash, Bea Ash, "), people_listed(out), "the most confirmed clips first",
	                  __FILE__, __LINE__);
	df_expect_i32_eq(t, DF_PEOPLE_ORDER_CONFIRMED, df_setting()->faces.people_order, "and the setting keeps it",
	                 __FILE__, __LINE__);

	df_setting()->faces.people_order = saved;
	faces_view_fixture_free(&v);
	recognition_fixture_free(&f);
}

/* Purpose: the names of the files the tiles show, in the order they are in. */
static dd_string tiles_names(dd_slice_u8 out)
{
	size_t count = 0;
	const df_face_cell* cells = df_view_faces_cells(&count);
	const ui_binding* b = &faces_page_tiles()->items.binding;
	dd_string text = df_text_copy(out, df_string_empty());
	for (uint32_t i = 0; i < b->order_count; ++i)
	{
		const df_face_cell* c = &cells[b->order[i]];
		char part[64];
		const dd_string name = sys_path_file_name(c->shown.path);
		(void)snprintf(part, sizeof part, "%.*s%s ", (int)name.len, (const char*)name.p,
		               c->stack > 1 && !df_view_faces_stack_is_open((int32_t)b->order[i]) ? "*" : "");
		text = df_text_append(out, dd_string_cstr(part));
	}
	return text;
}

// docs/faces.md#92-faces: the faces of one clip are one stack in each section, selected and named as one, opened in place.
static void should_stack_a_persons_faces_by_clip(dd_test* t)
{
	recognition_fixture f;
	recognition_fixture_init(&f);
	const uint32_t zac = df_face_book_create(&f.book, df_cs("Zac"));
	const df_rectd at[3] = {f.left, f.right, {0.3, 0.5, 0.1, 0.1}};
	const int32_t like[4] = {100, 0, 0, 0};
	const int32_t suggested[4] = {80, 60, 0, 0};
	const char* const names[3] = {"a.mp4", "b.mp4", "c.mp4"};
	for (size_t c = 0; c < 3; ++c)
	{
		const size_t faces_in = c == 0 ? 3 : 1;
		df_faces_found_face faces[3];
		df_face_mark marks[3];
		for (size_t i = 0; i < 3; ++i)
		{
			faces[i] = face_seen(at[i], c == 2 ? suggested : like, (uint32_t)i * 2000u, (uint32_t)i * 2000u + 1000u);
			df_face_mark_init(&marks[i]);
			marks[i].box = at[i];
			marks[i].position = (int32_t)i;
			marks[i].person = zac;
		}
		(void)recognition_add_video(&f, dd_string_cstr(names[c]), faces, faces_in);
		if (c < 2)
		{
			recognition_set_marks(&f, recognition_path(dd_string_cstr(names[c])), (df_face_mark_view){marks, faces_in});
		}
		for (size_t i = 0; i < 3; ++i)
		{
			df_face_mark_free(&marks[i]);
			if (i >= faces_in)
			{
				df_faces_found_face_free(&faces[i]);
			}
		}
	}
	faces_view_fixture v;
	faces_view_fixture_init(&v, t, &f, no_regions, NULL);
	faces_view_fixture_select_row(&v, DF_FACE_ROW_PERSON);
	df_view_state* s = &v.fx->state;
	uint8_t buf[256];
	const dd_slice_u8 out = dd_slice_of(buf, sizeof buf);
	choose_face_order(s, DF_FACE_ORDER_NAME);
	df_expect_text_eq(t, df_cs("a.mp4 a.mp4 a.mp4 b.mp4 c.mp4 "), tiles_names(out), "every face, side by side",
	                  __FILE__, __LINE__);

	df_view_faces_set_stacked(s, true);
	df_expect_text_eq(t, df_cs("a.mp4* b.mp4 c.mp4 "), tiles_names(out), "one stack for each clip with several",
	                  __FILE__, __LINE__);
	df_expect_bool_eq(t, true, df_setting()->faces.stack_by_clip, "and the choice is kept", __FILE__, __LINE__);

	/* A closed stack is selected whole. */
	uint32_t tiles_id = 0;
	const ui_view* page = df_view_faces_ops.view();
	for (uint32_t i = 0; i < page->count; ++i)
	{
		tiles_id = page->def[i].kind == UI_TILES ? page->def[i].id : tiles_id;
	}
	ui_items* items = &faces_page_tiles()->items;
	df_face_cell* cells = (df_face_cell*)(uintptr_t)df_view_faces_cells(NULL);
	const uint32_t top = items->binding.order[0];
	cells[top].ui_state |= UI_ITEM_SELECTED;
	items->focus = cells[top].key;
	faces_page_event(s, UI_EV_SELECT, tiles_id, cells[top].key, 0);
	df_array selected;
	df_array_init(&selected, sizeof(int32_t));
	(void)df_view_faces_selected_cells(&selected);
	df_expect_u32_eq(t, 3, (uint32_t)selected.count, "all the faces of a stack are selected with it", __FILE__,
	                 __LINE__);
	df_expect_u32_eq(t, 0, (uint32_t)df_view_faces_suggested_selected(1, NULL), "none of them a suggestion", __FILE__,
	                 __LINE__);

	df_view_faces_open_stack(s, (int32_t)top, true);
	df_expect_text_eq(t, df_cs("a.mp4 a.mp4 a.mp4 b.mp4 c.mp4 "), tiles_names(out), "one opens where it is", __FILE__,
	                  __LINE__);
	df_array_clear(&selected);
	(void)df_view_faces_selected_cells(&selected);
	df_expect_u32_eq(t, 1, (uint32_t)selected.count, "with the face clicked selected", __FILE__, __LINE__);
	df_view_faces_open_stack(s, (int32_t)top, false);
	df_view_faces_open_all_stacks(s, true);
	df_expect_text_eq(t, df_cs("a.mp4 a.mp4 a.mp4 b.mp4 c.mp4 "), tiles_names(out), "Open all opens them all", __FILE__,
	                  __LINE__);
	df_view_faces_open_all_stacks(s, false);
	choose_face_order(s, DF_FACE_ORDER_MATCH);
	df_expect_u32_eq(t, 3, items->binding.order_count, "stacked in the other orders too", __FILE__, __LINE__);

	/* With suggestions selected, the button beside their heading confirms those, without asking. */
	int32_t pick[2];
	size_t picked = 0;
	size_t count = 0;
	df_view_faces_set_stacked(s, false);
	const df_face_cell* now = df_view_faces_cells(&count);
	for (size_t i = 0; i < count && picked < 2; ++i)
	{
		if (dd_string_eq(sys_path_file_name(now[i].shown.path), df_cs("c.mp4")))
		{
			pick[picked++] = (int32_t)i;
		}
	}
	df_view_faces_select_cells(s, (dd_view_i32){pick, 1});
	df_expect_u32_eq(t, 1, (uint32_t)df_view_faces_suggested_selected(1, NULL), "a suggestion is selected", __FILE__,
	                 __LINE__);
	df_view_faces_press_confirm(s, 1);
	df_expect_bool_eq(t, true, df_view_faces_can_undo_placement(s), "it is confirmed at once, with Undo", __FILE__,
	                  __LINE__);
	df_array_free(&selected);
	faces_view_fixture_free(&v);
	recognition_fixture_free(&f);
}

static int32_t find_row_by_title(dd_string title);

/* The headings of the page, each with the files of its faces. */
static dd_string headings_listed(dd_slice_u8 out)
{
	size_t count = 0;
	size_t cell_count = 0;
	const df_face_heading* headings = df_view_faces_headings(&count);
	const df_face_cell* cells = df_view_faces_cells(&cell_count);
	dd_string text = df_text_copy(out, df_string_empty());
	for (size_t h = 0; h < count; ++h)
	{
		text = df_text_append(out, dd_string_cstr(headings[h].text));
		text = df_text_append(out, df_cs(": "));
		const size_t end = h + 1 < count ? headings[h + 1].before : cell_count;
		for (size_t i = headings[h].before; i < end; ++i)
		{
			text = df_text_append(out, sys_path_file_name(cells[i].shown.path));
			text = df_text_append(out, df_cs(" "));
		}
	}
	return text;
}

// docs/faces.md#92-faces: the suggested faces of the clips someone is confirmed in come last, under a heading of their
// own, and none changes places while the page stays open.
static void should_list_suggestions_in_someones_own_clips_last(dd_test* t)
{
	recognition_fixture f;
	recognition_fixture_init(&f);
	const uint32_t zac = df_face_book_create(&f.book, df_cs("Zac"));
	const int32_t like[4] = {100, 0, 0, 0};
	const int32_t alike[4] = {80, 60, 0, 0};
	const char* const names[3] = {"b.mp4", "z.mp4", "a.mp4"};
	for (size_t c = 0; c < 3; ++c)
	{
		df_faces_found_face faces[2] = {face_seen(f.left, c < 2 ? like : alike, 0, 1000),
		                                face_seen(f.right, alike, 2000, 3000)};
		(void)recognition_add_video(&f, dd_string_cstr(names[c]), faces, c == 0 ? 2 : 1);
		if (c > 0)
		{
			df_faces_found_face_free(&faces[1]);
		}
		if (c < 2)
		{
			recognition_confirm_first(&f, dd_string_cstr(names[c]), zac);
		}
	}

	faces_view_fixture v;
	faces_view_fixture_init(&v, t, &f, no_regions, NULL);
	/* The page's book is a copy of the one compared, and counts its changes from the start. */
	((df_overview*)(uintptr_t)v.overview)->book_generation = df_face_book_generation(&v.fx->index.faces->book);
	faces_view_fixture_select_row(&v, DF_FACE_ROW_PERSON);
	df_view_state* s = &v.fx->state;
	choose_face_order(s, DF_FACE_ORDER_NAME);
	uint8_t buf[512];
	const dd_slice_u8 out = dd_slice_of(buf, sizeof buf);
	df_expect_text_eq(
		t, df_cs("Confirmed: b.mp4 z.mp4 Suggested, in other clips: a.mp4 Suggested, in clips with Zac: b.mp4 "),
		headings_listed(out), "those of a clip Zac is confirmed in are last, whatever the order", __FILE__, __LINE__);

	/* Each heading's button is about its own faces. */
	const int32_t in_other = 2;
	df_view_faces_select_cells(s, (dd_view_i32){&in_other, 1});
	df_expect_u32_eq(t, 0, (uint32_t)df_view_faces_suggested_selected(2, NULL), "none is selected in the second",
	                 __FILE__, __LINE__);
	df_expect_u32_eq(t, 1, (uint32_t)df_view_faces_suggested_selected(1, NULL), "one is in the first", __FILE__,
	                 __LINE__);
	df_view_faces_press_confirm(s, 1);
	df_expect_text_eq(t, df_cs("Confirmed: a.mp4 b.mp4 z.mp4 Suggested, in clips with Zac: b.mp4 "),
	                  headings_listed(out), "which its button confirms, and no more", __FILE__, __LINE__);

	const int32_t of_b = 1;
	df_view_faces_move_cells_to_name(s, (dd_view_i32){&of_b, 1}, df_cs("Bea"));
	df_expect_text_eq(t, df_cs("Confirmed: a.mp4 z.mp4 Suggested, in clips with Zac: b.mp4 "), headings_listed(out),
	                  "a clip he is no longer confirmed in keeps its place", __FILE__, __LINE__);
	faces_view_fixture_select_row(&v, DF_FACE_ROW_UNKNOWN);
	const int32_t zac_row = find_row_by_title(df_cs("Zac"));
	df_view_faces_select_rows(s, (dd_view_i32){&zac_row, 1});
	df_expect_text_eq(t, df_cs("Confirmed: a.mp4 z.mp4 Suggested, in other clips: b.mp4 "), headings_listed(out),
	                  "until the page is opened again", __FILE__, __LINE__);
	choose_face_order(s, DF_FACE_ORDER_MATCH);
	faces_view_fixture_free(&v);
	recognition_fixture_free(&f);
}

// Clips cut from one long video are told by their names, and by the faces in them looking alike.
static void should_order_a_persons_page_by_filename_or_likeness(dd_test* t)
{
	recognition_fixture f;
	recognition_fixture_init(&f);
	const uint32_t zoe = df_face_book_create(&f.book, df_cs("Zoe"));
	/* Two looks, one leaning each way; the last two are not named. */
	static const struct
	{
		const char* name;
		float lean;
		bool named;
	} clips[] = {
		{"clip 10.mp4", 0.62f, true}, {"clip 2.mp4", -0.60f, true},  {"clip 1.mp4", 0.60f, true},
		{"clip 3.mp4", -0.62f, true}, {"clip 20.mp4", 0.58f, false}, {"clip 5.mp4", -0.50f, false},
	};
	df_face_mark mark;
	df_face_mark_init(&mark);
	mark.box = f.left;
	mark.person = zoe;
	for (size_t i = 0; i < sizeof clips / sizeof clips[0]; ++i)
	{
		const df_faces_vector look = leaning_vector(1, 2, clips[i].lean, (int32_t)i + 1);
		df_faces_found_face face = face_like(&look, f.left, true);
		(void)recognition_add(&f, dd_string_cstr(clips[i].name), (df_faces_found_face_view){&face, 1});
		df_faces_found_face_free(&face);
		if (clips[i].named)
		{
			recognition_set_marks(&f, recognition_path(dd_string_cstr(clips[i].name)), (df_face_mark_view){&mark, 1});
		}
	}
	df_face_mark_free(&mark);

	faces_view_fixture v;
	faces_view_fixture_init(&v, t, &f, no_regions, NULL);
	faces_view_fixture_select_row(&v, DF_FACE_ROW_PERSON);
	df_view_state* s = &v.fx->state;
	uint8_t buf[256];
	const dd_slice_u8 out = dd_slice_of(buf, sizeof buf);

	choose_face_order(s, DF_FACE_ORDER_NAME);
	df_expect_text_eq(t, df_cs("clip 1.mp4 clip 2.mp4 clip 3.mp4 clip 10.mp4 | clip 5.mp4 clip 20.mp4 "),
	                  person_page_names(out), "each section by filename, 2 before 10", __FILE__, __LINE__);

	choose_face_order(s, DF_FACE_ORDER_SIMILAR);
	const df_faces_view_model* ranked = df_make_faces_view_model(&v.fx->index, f.store, v.overview, never_cancel, NULL,
	                                                             (df_faces_scope){0}, true);
	df_view_faces_model_arrived_for_tests(s, ranked);
	df_faces_view_model_release(ranked);
	size_t count = 0;
	const df_face_cell* cells = df_view_faces_cells(&count);
	if (DD_EXPECT(t, count == 6))
	{
		size_t changes = 0;
		for (size_t i = 1; i < 4; ++i)
		{
			changes += clips[cells[i].shown.face].lean * clips[cells[i - 1].shown.face].lean < 0.0f ? 1u : 0u;
			df_expect_bool_eq(t, true, clips[cells[i].shown.face].named, "Confirmed stays first", __FILE__, __LINE__);
		}
		df_expect_u32_eq(t, 1, (uint32_t)changes, "faces that look alike are side by side", __FILE__, __LINE__);
	}

	choose_face_order(s, DF_FACE_ORDER_MATCH);
	cells = df_view_faces_cells(&count);
	for (size_t i = 1; i < 4 && i < count; ++i)
	{
		df_expect_bool_eq(t, true, cells[i - 1].score >= cells[i].score, "and best match first as before", __FILE__,
		                  __LINE__);
	}

	/* The status bar's slider sizes the faces as it moves. */
	const int32_t size_before = df_setting()->faces.tile_size;
	const int16_t width_before = faces_page_tiles()->items.binding.templates->width;
	ui_event slid = {0};
	slid.type = UI_EV_CHANGE;
	slid.id = DF_STATUS_FACE_SIZE;
	slid.in.number = size_before == DF_FACES_MAX_TILE_SIZE ? DF_FACES_MIN_TILE_SIZE : DF_FACES_MAX_TILE_SIZE;
	(void)df_toolbar_status_fn(s, df_toolbar_status_view(), &slid, NULL);
	df_expect_bool_eq(t, true, faces_page_tiles()->items.binding.templates->width != width_before,
	                  "the slider changes how large the faces are", __FILE__, __LINE__);
	df_view_faces_set_tile_size(s, size_before);

	/* Another person chosen in the list starts at the top, wherever this page was scrolled to. */
	faces_page_tiles()->items.scroll.offset.y = 400.0f;
	const ui_view* page = df_view_faces_ops.view();
	for (uint32_t i = 0; i < page->count; ++i)
	{
		if (page->def[i].kind == UI_LIST && (page->def[i].flags & UI_DROP) != 0)
		{
			faces_page_event(s, UI_EV_SELECT, page->def[i].id, 0, 0);
		}
	}
	df_expect_f64_eq(t, 0.0, (double)faces_page_tiles()->items.scroll.offset.y, "the page starts at its top", __FILE__,
	                 __LINE__);

	faces_view_fixture_free(&v);
	recognition_fixture_free(&f);
}

typedef struct dated_entry
{
	const char* name;
	int32_t year;
} dated_entry;

static void dated_regions_cb(void* ctx, dd_string path, df_picture_evidence* out)
{
	(void)ctx;
	df_picture_evidence_init(out);
	static const dated_entry table[] = {
		{"a1.jpg", 2021}, {"a2.jpg", 2019}, {"a3.jpg", 2020}, {"b1.jpg", 2018}, {"b2.jpg", 2017},
		{"c1.jpg", 2016}, {"c2.jpg", 2015}, {"u1.jpg", 2022}, {"u3.jpg", 2010},
	};
	const dd_string leaf = sys_path_file_name(path);
	for (size_t i = 0; i < sizeof table / sizeof table[0]; ++i)
	{
		if (df_text_ieq(leaf, dd_string_cstr(table[i].name)))
		{
			out->taken = (int64_t)txt_date_from_day((txt_day){table[i].year, 5, 1, 0, 0, 0}).intervals;
			return;
		}
	}
}

// Issue #258 - an order that doesn't look random
// docs/faces.md#91-people: Unknown keeps its runs of lookalikes largest first, but lists each run's faces, and the
// faces in each section after the runs, by when their pictures were taken, the oldest first and the undated last; two
// runs alike in size by their first picture. Its header says so.
static void should_order_unknown_faces_by_date_taken_within_their_groups(dd_test* t)
{
	recognition_fixture f;
	recognition_fixture_init(&f);
	const df_rectd l = f.left;

	const df_faces_vector va1 = axis_vector(1, 0.04f, 1);
	const df_faces_vector vb1 = axis_vector(31, 0.04f, 2);
	const df_faces_vector va2 = axis_vector(1, 0.04f, 3);
	const df_faces_vector vu1 = axis_vector(61, 0.04f, 4);
	const df_faces_vector vb2 = axis_vector(31, 0.04f, 5);
	const df_faces_vector vu2 = axis_vector(75, 0.04f, 6);
	const df_faces_vector va3 = axis_vector(1, 0.04f, 7);
	const df_faces_vector vc1 = axis_vector(45, 0.04f, 8);
	const df_faces_vector vu3 = axis_vector(91, 0.04f, 9);
	const df_faces_vector vc2 = axis_vector(45, 0.04f, 10);

	df_faces_found_face ff = face_like(&va1, l, true);
	const uint32_t a1 = recognition_add(&f, df_cs("a1.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&vb1, l, true);
	const uint32_t b1 = recognition_add(&f, df_cs("b1.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&va2, l, true);
	const uint32_t a2 = recognition_add(&f, df_cs("a2.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&vu1, l, true);
	const uint32_t u1 = recognition_add(&f, df_cs("u1.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&vb2, l, true);
	const uint32_t b2 = recognition_add(&f, df_cs("b2.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&vu2, l, true);
	const uint32_t u2 = recognition_add(&f, df_cs("u2.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&va3, l, true);
	const uint32_t a3 = recognition_add(&f, df_cs("a3.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&vc1, l, true);
	const uint32_t c1 = recognition_add(&f, df_cs("c1.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&vu3, l, true);
	const uint32_t u3 = recognition_add(&f, df_cs("u3.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&vc2, l, true);
	const uint32_t c2 = recognition_add(&f, df_cs("c2.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);

	const df_overview* o = recognition_compare_with(&f, dated_regions_cb, NULL, df_faces_defaults(), NULL, NULL);
	const uint32_t runs[3] = {3, 2, 2};
	const uint32_t expected[10] = {a2, a3, a1, c2, c1, b2, b1, u3, u1, u2};
	df_expect_bool_eq(t, true, u32_array_eq(&o->unknown_runs, runs, 3), "the runs, the largest first", __FILE__,
	                  __LINE__);
	df_expect_bool_eq(t, true, u32_array_eq(df_overview_unknown_for_review(o), expected, 10),
	                  "each by date taken, of two alike in size the one taken first first, then the unique faces by "
	                  "date and the undated last",
	                  __FILE__, __LINE__);

	faces_view_fixture v;
	faces_view_fixture_init(&v, t, &f, dated_regions_cb, NULL);
	size_t ccount = 0;
	const df_face_cell* cells = df_view_faces_cells(&ccount);
	bool same = ccount == 10;
	for (size_t i = 0; same && i < 10; ++i)
	{
		same = cells[i].shown.face == expected[i];
	}
	uint8_t cbuf[64];
	uint8_t dbuf[160];
	const dd_string cs = df_format_plural(DF_P_FACES_COUNT_FMT, 10, 0, dd_slice_of(cbuf, sizeof cbuf));
	const dd_string ord = df_tt(DF_T_FACES_UNKNOWN_ORDER);
	const int dlen = snprintf((char*)dbuf, sizeof dbuf, "%.*s \xC2\xB7 %.*s", (int)cs.len, (const char*)cs.p,
	                          (int)ord.len, (const char*)ord.p);
	const dd_string expected_detail = {dbuf, dlen > 0 ? (size_t)dlen : 0};
	df_expect_bool_eq(t, true, same && dd_string_eq(df_view_faces_faces_detail(), expected_detail),
	                  "and Unknown lists them so, saying how under its name", __FILE__, __LINE__);

	faces_view_fixture_free(&v);
	df_overview_release(o);
	recognition_fixture_free(&f);
}

typedef struct delete_hook_ctx
{
	df_array paths; /* dd_string interned */
} delete_hook_ctx;

static void test_delete_hook(void* ctx, const df_item_set* items)
{
	delete_hook_ctx* dc = (delete_hook_ctx*)ctx;
	for (size_t i = 0; i < items->items.count; ++i)
	{
		const df_item* item = (const df_item*)df_array_at(&items->items, i);
		uint8_t pbuf[DF_PATH_CAP];
		const dd_string p = df_intern(df_item_path(item, dd_slice_of(pbuf, sizeof pbuf)));
		(void)df_array_append(&dc->paths, dd_view_of(&p, sizeof p));
	}
}

static int32_t cmp_dd_string_icmp(void* ctx, const void* a, const void* b)
{
	(void)ctx;
	const dd_string* sa = (const dd_string*)a;
	const dd_string* sb = (const dd_string*)b;
	return txt_icmp(*sa, *sb);
}

// Issue #258 - delete from Faces
// docs/faces.md#92-faces: a face's menu deletes the pictures and videos the selected faces are in, each once, as Items'
// Delete does, named for what it deletes; and Delete, the key, still deletes nothing.
static void should_delete_the_pictures_of_the_selected_faces_through_the_delete_path(dd_test* t)
{
	recognition_fixture f;
	recognition_fixture_init(&f);
	const df_rectd l = f.left;
	const df_rectd r = f.right;

	const df_faces_vector v1 = axis_vector(1, 0.04f, 1);
	const df_faces_vector v2 = axis_vector(31, 0.04f, 2);
	const df_faces_vector v3 = axis_vector(61, 0.04f, 3);
	const df_faces_vector v4 = axis_vector(91, 0.04f, 4);
	const df_faces_vector v5 = axis_vector(11, 0.04f, 5);

	df_faces_found_face one_faces[2] = {face_like(&v1, l, true), face_like(&v2, r, true)};
	const uint32_t left = recognition_add(&f, df_cs("one.jpg"), (df_faces_found_face_view){one_faces, 2});
	const uint32_t right = left + 1;
	df_faces_found_face_free(&one_faces[0]);
	df_faces_found_face_free(&one_faces[1]);

	df_faces_found_face ff = face_like(&v3, l, true);
	const uint32_t two = recognition_add(&f, df_cs("two.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);

	ff = face_like(&v4, l, true);
	const uint32_t three = recognition_add(&f, df_cs("three.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);

	df_faces_record video;
	df_faces_record_init(&video);
	video.model = df_faces_model_id();
	video.video = true;
	df_faces_found_face vf = face_like(&v5, l, true);
	vf.time_ms = 3000;
	(void)df_array_append(&video.faces, dd_view_of(&vf, sizeof vf));
	const uint32_t clip = df_face_store_face_count(f.store);
	df_face_store_add(f.store, recognition_path(df_cs("clip.mp4")), &video);
	df_faces_record_free(&video);

	delete_hook_ctx dc;
	df_array_init(&dc.paths, sizeof(dd_string));
	df_frame_set_delete_hook_for_tests(test_delete_hook, &dc);

	faces_view_fixture v;
	faces_view_fixture_init(&v, t, &f, no_regions, NULL);

	const int32_t sel3[3] = {faces_view_fixture_cell_of(left), faces_view_fixture_cell_of(right),
	                         faces_view_fixture_cell_of(two)};
	df_view_faces_select_cells(&v.fx->state, (dd_view_i32){sel3, 3});
	uint8_t pbuf[64];
	const dd_string two_pics = df_format_plural(DF_P_FACES_DELETE_PICTURES_FMT, 2, 0, dd_slice_of(pbuf, sizeof pbuf));
	df_expect_bool_eq(t, true,
	                  df_view_faces_can_delete_pictures() && dd_string_eq(df_view_faces_delete_text(), two_pics),
	                  "a face's menu offers to delete the two pictures the three faces are in", __FILE__, __LINE__);
	df_view_faces_delete_pictures(&v.fx->state);
	(void)df_array_sort(&dc.paths, cmp_dd_string_icmp, NULL);
	df_expect_bool_eq(t, true,
	                  dc.paths.count == 2 &&
	                      df_text_ieq(*(const dd_string*)df_array_at(&dc.paths, 0),
	                                  recognition_path(df_cs("one.jpg"))) &&
	                      df_text_ieq(*(const dd_string*)df_array_at(&dc.paths, 1),
	                                  recognition_path(df_cs("two.jpg"))),
	                  "which deletes those, each once, as Items' Delete does, and no other", __FILE__, __LINE__);
	df_array_clear(&dc.paths);

	const int32_t c_three = faces_view_fixture_cell_of(three);
	df_view_faces_select_cells(&v.fx->state, (dd_view_i32){&c_three, 1});
	df_expect_text_ieq(t, df_format_plural(DF_P_FACES_DELETE_PICTURES_FMT, 1, 0, dd_slice_of(pbuf, sizeof pbuf)),
	                   df_view_faces_delete_text(), "one picture is a picture", __FILE__, __LINE__);

	const int32_t c_clip = faces_view_fixture_cell_of(clip);
	df_view_faces_select_cells(&v.fx->state, (dd_view_i32){&c_clip, 1});
	df_expect_text_ieq(t, df_format_plural(DF_P_FACES_DELETE_VIDEOS_FMT, 1, 0, dd_slice_of(pbuf, sizeof pbuf)),
	                   df_view_faces_delete_text(), "a video's face deletes the video", __FILE__, __LINE__);
	df_view_faces_delete_pictures(&v.fx->state);
	df_expect_bool_eq(t, true,
	                  dc.paths.count == 1 &&
	                      df_text_ieq(*(const dd_string*)df_array_at(&dc.paths, 0),
	                                  recognition_path(df_cs("clip.mp4"))),
	                  "and nothing else", __FILE__, __LINE__);
	df_array_clear(&dc.paths);

	const int32_t sel2[2] = {c_clip, c_three};
	df_view_faces_select_cells(&v.fx->state, (dd_view_i32){sel2, 2});
	df_expect_text_ieq(t, df_format_plural(DF_P_FACES_DELETE_ITEMS_FMT, 2, 0, dd_slice_of(pbuf, sizeof pbuf)),
	                   df_view_faces_delete_text(), "both are pictures and videos", __FILE__, __LINE__);

	df_view_faces_key_down_for_tests(&v.fx->state, UI_KEY_DELETE, 0);
	df_expect_bool_eq(t, true, dc.paths.count == 0, "the Delete key deletes no picture in Faces", __FILE__, __LINE__);

	df_frame_set_delete_hook_for_tests(NULL, NULL);
	df_array_free(&dc.paths);
	faces_view_fixture_free(&v);
	recognition_fixture_free(&f);
}

// Issue #258 - probably not faces
// docs/faces.md#91-people: faces of Unknown very like one marked not a face are listed last, under Probably not faces,
// and stay Unknown's - counted, and in no run - while a face only somewhat like it is not; nothing is marked until the
// user asks: a face's shortcut marks it, and the heading's button marks them all.
static void should_list_unknown_faces_like_one_marked_not_a_face_apart_as_probably_not_faces(dd_test* t)
{
	recognition_fixture f;
	recognition_fixture_init(&f);
	const df_rectd l = f.left;

	const df_faces_vector v1 = axis_vector(1, 0.02f, 1);
	const df_faces_vector v2 = axis_vector(1, 0.02f, 2);
	const df_faces_vector v3 = axis_vector(1, 0.02f, 3);
	const df_faces_vector v4 = axis_vector(31, 0.04f, 4);
	// Like the statue, as a face is like itself in another picture - but not as like as one picture of it is to
	// another.
	const df_faces_vector v5 = leaning_vector(1, 61, 1.0f, 5);

	df_faces_found_face ff = face_like(&v1, l, true);
	(void)recognition_add(&f, df_cs("statue.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&v2, l, true);
	const uint32_t like = recognition_add(&f, df_cs("statue-2.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&v3, l, true);
	const uint32_t also = recognition_add(&f, df_cs("statue-3.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&v4, l, true);
	const uint32_t person = recognition_add(&f, df_cs("person.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&v5, l, true);
	const uint32_t somewhat = recognition_add(&f, df_cs("somewhat.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);

	df_face_mark m;
	df_face_mark_init(&m);
	m.box = l;
	m.visibility = DF_FACE_VISIBILITY_NOT_A_FACE;
	recognition_set_marks(&f, recognition_path(df_cs("statue.jpg")), (df_face_mark_view){&m, 1});
	df_face_mark_free(&m);

	const df_overview* o = recognition_compare(&f);
	const df_array* review = df_overview_unknown_for_review(o);
	const uint32_t pnf[2] = {like, also};
	df_expect_bool_eq(t, true,
	                  u32_array_eq(&o->probably_not_faces, pnf, 2) && o->unknown.count == 4 &&
	                      o->unknown_runs.count == 0 && review->count == 4 &&
	                      *(const uint32_t*)df_array_at(review, 2) == like &&
	                      *(const uint32_t*)df_array_at(review, 3) == also,
	                  "faces very like it are listed last, and stay Unknown's, in no run", __FILE__, __LINE__);
	df_expect_bool_eq(t, true,
	                  u32_array_contains(&o->unknown, person) && u32_array_contains(&o->unknown, somewhat) &&
	                      !df_overview_is_probably_not_a_face(o, person) &&
	                      !df_overview_is_probably_not_a_face(o, somewhat),
	                  "faces unlike it, or only somewhat like it, are not", __FILE__, __LINE__);
	df_overview_release(o);

	faces_view_fixture v;
	faces_view_fixture_init(&v, t, &f, no_regions, NULL);
	df_face_book* book = &v.fx->index.faces->book;

	size_t rcount = 0;
	const df_face_row* rows = df_view_faces_rows(&rcount);
	const df_face_row* unk_row = NULL;
	for (size_t i = 0; i < rcount; ++i)
	{
		if (rows[i].what == DF_FACE_ROW_UNKNOWN)
		{
			unk_row = &rows[i];
			break;
		}
	}
	size_t hcount = 0;
	const df_face_heading* headings = df_view_faces_headings(&hcount);
	uint8_t cbuf[64];
	const dd_string four = df_format_plural(DF_P_FACES_COUNT_FMT, 4, 0, dd_slice_of(cbuf, sizeof cbuf));
	const df_face_cell* like_cell = faces_view_fixture_cell(like);

	df_array m2;
	df_array m3;
	df_array_init(&m2, sizeof(df_face_mark));
	df_array_init(&m3, sizeof(df_face_mark));
	(void)df_face_book_marks(book, recognition_path(df_cs("statue-2.jpg")), &m2);
	(void)df_face_book_marks(book, recognition_path(df_cs("statue-3.jpg")), &m3);
	df_expect_bool_eq(t, true,
	                  unk_row != NULL && dd_string_eq(dd_string_cstr(unk_row->detail), four) && hcount > 0 &&
	                      dd_string_eq(dd_string_cstr(headings[hcount - 1].text), df_tt(DF_T_FACES_PROBABLY_NOT_FACES)) &&
	                      df_face_heading_has(&headings[hcount - 1], DF_HEADING_ACTION_NOT_FACES) &&
	                      like_cell != NULL && like_cell->probably_not_face && m2.count == 0 && m3.count == 0,
	                  "Unknown counts them, and lists them under Probably not faces, marking nothing", __FILE__,
	                  __LINE__);
	df_array_free(&m2);
	df_array_free(&m3);

	df_face_suggestion_button shortcuts[DF_SUGGESTION_ACTION_COUNT];
	const size_t scount = df_view_faces_suggestion_buttons(faces_view_fixture_cell_of(like), shortcuts);
	df_face_suggestion_button p_shortcuts[DF_SUGGESTION_ACTION_COUNT];
	const size_t p_scount = df_view_faces_suggestion_buttons(faces_view_fixture_cell_of(person), p_shortcuts);
	df_expect_bool_eq(t, true,
	                  scount == 3 && shortcuts[0].action == DF_SUGGESTION_ACTION_NAME &&
	                      shortcuts[1].action == DF_SUGGESTION_ACTION_HIDE &&
	                      shortcuts[2].action == DF_SUGGESTION_ACTION_NOT_A_FACE && p_scount == 3,
	                  "each can be named, hidden or said to be no face, as any unknown face can", __FILE__, __LINE__);
	if (scount > 0)
	{
		const df_faces_shown target = like_cell->shown;
		df_view_faces_review_suggestion(&v.fx->state, faces_view_fixture_cell_of(like), &target, df_string_empty(),
		                                DF_SUGGESTION_ACTION_NOT_A_FACE);
		df_array_init(&m2, sizeof(df_face_mark));
		df_array_init(&m3, sizeof(df_face_mark));
		(void)df_face_book_marks(book, recognition_path(df_cs("statue-2.jpg")), &m2);
		(void)df_face_book_marks(book, recognition_path(df_cs("statue-3.jpg")), &m3);
		df_expect_bool_eq(t, true,
		                  m2.count == 1 &&
		                      ((const df_face_mark*)df_array_at(&m2, 0))->visibility ==
		                          DF_FACE_VISIBILITY_NOT_A_FACE &&
		                      m3.count == 0 && df_view_faces_can_undo_placement(&v.fx->state),
		                  "marking that face alone, with an Undo", __FILE__, __LINE__);
		for (size_t i = 0; i < m2.count; ++i)
		{
			df_face_mark_free((df_face_mark*)df_array_at(&m2, i));
		}
		df_array_free(&m2);
		df_array_free(&m3);
		df_view_faces_undo_placement(&v.fx->state);
	}

	headings = df_view_faces_headings(&hcount);
	df_view_faces_press_heading_button(&v.fx->state, (int32_t)hcount - 1, DF_HEADING_ACTION_NOT_FACES);
	df_array mp;
	df_array ms;
	df_array_init(&m2, sizeof(df_face_mark));
	df_array_init(&m3, sizeof(df_face_mark));
	df_array_init(&mp, sizeof(df_face_mark));
	df_array_init(&ms, sizeof(df_face_mark));
	(void)df_face_book_marks(book, recognition_path(df_cs("statue-2.jpg")), &m2);
	(void)df_face_book_marks(book, recognition_path(df_cs("statue-3.jpg")), &m3);
	(void)df_face_book_marks(book, recognition_path(df_cs("person.jpg")), &mp);
	(void)df_face_book_marks(book, recognition_path(df_cs("somewhat.jpg")), &ms);
	df_expect_bool_eq(t, true,
	                  m2.count == 1 &&
	                      ((const df_face_mark*)df_array_at(&m2, 0))->visibility ==
	                          DF_FACE_VISIBILITY_NOT_A_FACE &&
	                      m3.count == 1 &&
	                      ((const df_face_mark*)df_array_at(&m3, 0))->visibility ==
	                          DF_FACE_VISIBILITY_NOT_A_FACE &&
	                      mp.count == 0 && ms.count == 0,
	                  "and the heading's button marks them all, and no other", __FILE__, __LINE__);
	for (size_t i = 0; i < m2.count; ++i)
	{
		df_face_mark_free((df_face_mark*)df_array_at(&m2, i));
	}
	for (size_t i = 0; i < m3.count; ++i)
	{
		df_face_mark_free((df_face_mark*)df_array_at(&m3, i));
	}
	df_array_free(&m2);
	df_array_free(&m3);
	df_array_free(&mp);
	df_array_free(&ms);

	faces_view_fixture_free(&v);
	recognition_fixture_free(&f);
}

// docs/faces.md#96-a-folders-faces: a folder's review lists the faces of Unknown in the folder and below it - not in a
// folder beside it whose name starts the same - in Unknown's order, a run left with one face there among the single
// faces. Its header says what it is limited to, its headings act on its faces alone, All Unknown lists every face again,
// and Faces opened at a face outside the folder shows it among all of Unknown.
static void should_limit_unknown_faces_to_a_folder_and_show_all_of_them_again(dd_test* t)
{
	recognition_fixture f;
	recognition_fixture_init(&f);
	const dd_string anna = df_cs("C:\\pictures\\anna");
	const dd_string other = df_cs("C:\\pictures\\other");

	const df_faces_vector va1 = axis_vector(1, 0.04f, 1);
	const df_faces_vector vb1 = axis_vector(31, 0.04f, 2);
	const df_faces_vector va2 = axis_vector(1, 0.04f, 3);
	const df_faces_vector vs1 = axis_vector(61, 0.04f, 4);
	const df_faces_vector vu1 = axis_vector(91, 0.04f, 5);
	const df_faces_vector va3 = axis_vector(1, 0.04f, 6);
	const df_faces_vector vb2 = axis_vector(31, 0.04f, 7);
	const df_faces_vector vb3 = axis_vector(31, 0.04f, 8);
	const df_faces_vector vs2 = axis_vector(45, 0.04f, 9);

	df_faces_found_face ff = face_like(&va1, f.left, true);
	const uint32_t a1 = recognition_add_in(&f, anna, df_cs("a1.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&vb1, f.left, true);
	const uint32_t b1 = recognition_add_in(&f, anna, df_cs("b1.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&va2, f.left, true);
	const uint32_t a2 =
		recognition_add_in(&f, df_cs("C:\\pictures\\anna\\2019"), df_cs("a2.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&vs1, f.left, true);
	const uint32_t single = recognition_add_in(&f, anna, df_cs("single.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&vu1, f.left, false);
	const uint32_t unclear = recognition_add_in(&f, anna, df_cs("unclear.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&va3, f.left, true);
	(void)recognition_add_in(&f, df_cs("C:\\pictures\\annabel"), df_cs("a3.jpg"),
	                         (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&vb2, f.left, true);
	const uint32_t b2 = recognition_add_in(&f, other, df_cs("b2.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&vb3, f.left, true);
	(void)recognition_add_in(&f, other, df_cs("b3.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&vs2, f.left, true);
	(void)recognition_add_in(&f, other, df_cs("single.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);

	const df_overview* overview = recognition_compare(&f);
	const uint32_t runs[2] = {3, 3};
	df_expect_bool_eq(t, true, overview->unknown.count == 9 && u32_array_eq(&overview->unknown_runs, runs, 2),
	                  "the collection's Unknown: two runs of three lookalikes, then single faces", __FILE__, __LINE__);

	df_test_fixture* fx = df_test_fixture_create(t, DF_ASYNC_DEFERRED);
	uint8_t wbuf[DF_LINE_CAP];
	const dd_string where = df_format1(df_tt(DF_T_FACES_IN_FOLDER_FMT), anna, dd_slice_of(wbuf, sizeof wbuf));

	df_view_faces_review_folder(&fx->state, anna);
	const df_faces_view_model* whole = make_test_view_model(f.store, overview);
	df_view_faces_model_arrived_for_tests(&fx->state, whole);
	df_shared_release(&whole->shared);

	size_t rcount = 0;
	const df_face_row* rows = df_view_faces_rows(&rcount);
	df_array srows;
	df_array_init(&srows, sizeof(int32_t));
	(void)df_view_faces_selected_rows(&srows);
	df_expect_bool_eq(t, true, srows.count == 1 && *(const int32_t*)df_array_at(&srows, 0) == 0 &&
	                               rows[0].what == DF_FACE_ROW_UNKNOWN,
	                  "the folder's review opens on Unknown", __FILE__, __LINE__);
	df_array_free(&srows);

	size_t ccount = 0;
	const df_face_cell* cells = df_view_faces_cells(&ccount);
	df_expect_bool_eq(t, true,
	                  ccount == 0 && rows[0].detail[0] == '\0' && dd_string_eq(df_view_faces_faces_detail(), where),
	                  "which says where it is limited to, but lists and counts nothing until it can tell what is there",
	                  __FILE__, __LINE__);

	df_faces_view_model* scoped = make_test_view_model(f.store, overview);
	df_faces_view_model_limit_to(scoped, (df_faces_scope){df_intern(anna)});
	df_view_faces_model_arrived_for_tests(&fx->state, scoped);
	df_shared_release(&scoped->shared);

	cells = df_view_faces_cells(&ccount);
	const uint32_t expected_scoped[5] = {a1, a2, b1, single, unclear};
	bool same_scoped = ccount == 5;
	for (size_t i = 0; same_scoped && i < 5; ++i)
	{
		same_scoped = cells[i].shown.face == expected_scoped[i];
	}
	df_expect_bool_eq(t, true, same_scoped,
	                  "the folder's faces and its subfolder's, in Unknown's order, the lookalike alone here with the "
	                  "single faces",
	                  __FILE__, __LINE__);

	size_t hcount = 0;
	const df_face_heading* headings = df_view_faces_headings(&hcount);
	df_expect_bool_eq(t, true,
	                  hcount == 3 && headings[0].before == 0 &&
	                      dd_string_eq(dd_string_cstr(headings[0].label), df_tt(DF_T_FACES_SIMILAR)) &&
	                      headings[1].before == 2 &&
	                      dd_string_eq(dd_string_cstr(headings[1].text), df_tt(DF_T_FACES_OTHER)) &&
	                      headings[2].before == 4,
	                  "under the headings Unknown has, its run of two lookalikes first", __FILE__, __LINE__);

	uint8_t c5buf[64];
	uint8_t d5buf[256];
	const dd_string c5 = df_format_plural(DF_P_FACES_COUNT_FMT, 5, 0, dd_slice_of(c5buf, sizeof c5buf));
	const dd_string ord = df_tt(DF_T_FACES_UNKNOWN_ORDER);
	const int d5len = snprintf((char*)d5buf, sizeof d5buf, "%.*s \xC2\xB7 %.*s \xC2\xB7 %.*s", (int)c5.len,
	                           (const char*)c5.p, (int)where.len, (const char*)where.p, (int)ord.len,
	                           (const char*)ord.p);
	rows = df_view_faces_rows(&rcount);
	df_expect_bool_eq(t, true,
	                  dd_string_eq(dd_string_cstr(rows[0].detail), c5) &&
	                      dd_string_eq(df_view_faces_faces_detail(),
	                                   (dd_string){d5buf, d5len > 0 ? (size_t)d5len : 0}),
	                  "Unknown counts the faces it lists, and its header says where they are", __FILE__, __LINE__);

	df_face_book* book = &fx->index.faces->book;
	df_view_faces_press_heading_button(&fx->state, 1, DF_HEADING_ACTION_HIDE);
	df_array mb1;
	df_array msin;
	df_array mb2;
	df_array ma1;
	df_array_init(&mb1, sizeof(df_face_mark));
	df_array_init(&msin, sizeof(df_face_mark));
	df_array_init(&mb2, sizeof(df_face_mark));
	df_array_init(&ma1, sizeof(df_face_mark));
	(void)df_face_book_marks(book, recognition_path_in(anna, df_cs("b1.jpg")), &mb1);
	(void)df_face_book_marks(book, recognition_path_in(anna, df_cs("single.jpg")), &msin);
	(void)df_face_book_marks(book, recognition_path_in(other, df_cs("b2.jpg")), &mb2);
	(void)df_face_book_marks(book, recognition_path_in(anna, df_cs("a1.jpg")), &ma1);
	df_expect_bool_eq(t, true,
	                  mb1.count == 1 && df_face_mark_is_hidden((const df_face_mark*)df_array_at(&mb1, 0)) &&
	                      msin.count == 1 && df_face_mark_is_hidden((const df_face_mark*)df_array_at(&msin, 0)) &&
	                      mb2.count == 0 && ma1.count == 0,
	                  "Hide all hides the faces under its heading here, and none of their lookalikes elsewhere",
	                  __FILE__, __LINE__);
	for (size_t i = 0; i < mb1.count; ++i)
	{
		df_face_mark_free((df_face_mark*)df_array_at(&mb1, i));
	}
	for (size_t i = 0; i < msin.count; ++i)
	{
		df_face_mark_free((df_face_mark*)df_array_at(&msin, i));
	}
	df_array_free(&mb1);
	df_array_free(&msin);
	df_array_free(&mb2);
	df_array_free(&ma1);
	df_view_faces_undo_placement(&fx->state);

	df_view_faces_show_all_unknown(&fx->state);
	cells = df_view_faces_cells(&ccount);
	rows = df_view_faces_rows(&rcount);
	uint8_t c9buf[64];
	uint8_t d9buf[256];
	const dd_string c9 = df_format_plural(DF_P_FACES_COUNT_FMT, 9, 0, dd_slice_of(c9buf, sizeof c9buf));
	const int d9len = snprintf((char*)d9buf, sizeof d9buf, "%.*s \xC2\xB7 %.*s", (int)c9.len, (const char*)c9.p,
	                          (int)ord.len, (const char*)ord.p);
	df_expect_bool_eq(t, true,
	                  df_faces_scope_is_empty(df_view_faces_scope()) && ccount == 9 &&
	                      dd_string_eq(dd_string_cstr(rows[0].detail), c9) &&
	                      dd_string_eq(df_view_faces_faces_detail(),
	                                   (dd_string){d9buf, d9len > 0 ? (size_t)d9len : 0}),
	                  "All Unknown lists and counts every face of Unknown again, and says nothing of a folder",
	                  __FILE__, __LINE__);

	df_view_faces_review_folder(&fx->state, anna);
	df_view_faces_open_at_face(&fx->state, a1);
	cells = df_view_faces_cells(&ccount);
	df_expect_bool_eq(t, true, df_view_faces_scope().folder.len > 0 && df_text_ieq(df_view_faces_scope().folder, anna) &&
	                               ccount == 5,
	                  "opened at a face in the folder, the review stays limited to it", __FILE__, __LINE__);
	df_view_faces_open_at_face(&fx->state, b2);
	df_expect_bool_eq(t, true, df_faces_scope_is_empty(df_view_faces_scope()),
	                  "opened at a face elsewhere, Faces shows it among all of Unknown", __FILE__, __LINE__);

	df_view_faces_reset();
	df_test_fixture_destroy(fx);
	df_overview_release(overview);
	recognition_fixture_free(&f);
}

// docs/faces.md#96-a-folders-faces: naming faces of a folder's Unknown offers the folder's name where they are all of
// the one group that appears in at least three of the folder's pictures with faces, and in most of them - a picture
// with no face found counting for nothing. Two groups as common, a person named in most of them, half of them or fewer
// than three pictures offer nothing; and the naming popup lists the name after the likely people, never chosen by
// itself.
static void should_offer_a_folders_name_for_the_one_group_of_faces_that_fills_it(dd_test* t)
{
	df_test_fixture* fx = df_test_fixture_create(t, DF_ASYNC_DEFERRED);

	{
		recognition_fixture f;
		recognition_fixture_init(&f);
		const dd_string anna = df_cs("C:\\pictures\\Anna");
		const df_faces_vector va1 = axis_vector(1, 0.04f, 1);
		const df_faces_vector va2 = axis_vector(1, 0.04f, 2);
		const df_faces_vector vc3 = axis_vector(31, 0.04f, 3);
		const df_faces_vector va4 = axis_vector(1, 0.04f, 4);
		const df_faces_vector vx5 = axis_vector(61, 0.04f, 5);
		const df_faces_vector vc6 = axis_vector(31, 0.04f, 6);

		df_faces_found_face ff = face_like(&va1, f.left, true);
		const uint32_t a1 = recognition_add_in(&f, anna, df_cs("1.jpg"), (df_faces_found_face_view){&ff, 1});
		df_faces_found_face_free(&ff);
		df_faces_found_face two[2] = {face_like(&va2, f.left, true), face_like(&vc3, f.right, true)};
		const uint32_t a2 = recognition_add_in(&f, anna, df_cs("2.jpg"), (df_faces_found_face_view){two, 2});
		df_faces_found_face_free(&two[0]);
		df_faces_found_face_free(&two[1]);
		ff = face_like(&va4, f.left, true);
		const uint32_t a3 = recognition_add_in(&f, anna, df_cs("3.jpg"), (df_faces_found_face_view){&ff, 1});
		df_faces_found_face_free(&ff);
		ff = face_like(&vx5, f.left, true);
		(void)recognition_add_in(&f, anna, df_cs("4.jpg"), (df_faces_found_face_view){&ff, 1});
		df_faces_found_face_free(&ff);
		(void)recognition_add_in(&f, anna, df_cs("5.jpg"), (df_faces_found_face_view){NULL, 0});
		(void)recognition_add_in(&f, anna, df_cs("6.jpg"), (df_faces_found_face_view){NULL, 0});
		ff = face_like(&vc6, f.left, true);
		(void)recognition_add_in(&f, df_cs("C:\\pictures\\other"), df_cs("7.jpg"),
		                         (df_faces_found_face_view){&ff, 1});
		df_faces_found_face_free(&ff);

		const df_overview* overview = recognition_compare(&f);
		df_faces_view_model* model = make_test_view_model(f.store, overview);
		df_faces_view_model_limit_to(model, (df_faces_scope){df_intern(anna)});
		const uint32_t expected_a[3] = {a1, a2, a3};
		df_expect_bool_eq(t, true, u32_array_eq(&model->named_by_folder, expected_a, 3),
		                  "a group in three of the four pictures with faces found is offered the folder's name",
		                  __FILE__, __LINE__);

		df_view_faces_review_folder(&fx->state, anna);
		df_view_faces_model_arrived_for_tests(&fx->state, model);
		df_shared_release(&model->shared);

		uint8_t obuf[DF_NAME_CAP];
		const int32_t c012[3] = {0, 1, 2};
		const int32_t c1[1] = {1};
		const int32_t c03[2] = {0, 3};
		df_expect_text_eq(t, df_cs("Anna"),
		                  df_view_faces_folder_name_offered((dd_view_i32){c012, 3}, dd_slice_of(obuf, sizeof obuf)),
		                  "naming the group offers the folder's name", __FILE__, __LINE__);
		df_expect_text_eq(t, df_cs("Anna"),
		                  df_view_faces_folder_name_offered((dd_view_i32){c1, 1}, dd_slice_of(obuf, sizeof obuf)),
		                  "as naming any of its faces does", __FILE__, __LINE__);
		df_expect_text_eq(t, df_string_empty(),
		                  df_view_faces_folder_name_offered((dd_view_i32){c03, 2}, dd_slice_of(obuf, sizeof obuf)),
		                  "but not with another's face among them", __FILE__, __LINE__);
		df_view_faces_show_all_unknown(&fx->state);
		df_expect_text_eq(t, df_string_empty(),
		                  df_view_faces_folder_name_offered((dd_view_i32){c012, 3}, dd_slice_of(obuf, sizeof obuf)),
		                  "nor once all of Unknown is shown", __FILE__, __LINE__);
		df_overview_release(overview);
		recognition_fixture_free(&f);
	}
	{
		recognition_fixture f;
		recognition_fixture_init(&f);
		const dd_string twins = df_cs("C:\\pictures\\Twins");
		for (int32_t i = 0; i < 3; ++i)
		{
			uint8_t nbuf[16];
			const int len = snprintf((char*)nbuf, sizeof nbuf, "%d.jpg", i);
			const df_faces_vector va = axis_vector(1, 0.04f, 10 + i);
			const df_faces_vector vc = axis_vector(31, 0.04f, 20 + i);
			df_faces_found_face two[2] = {face_like(&va, f.left, true), face_like(&vc, f.right, true)};
			(void)recognition_add_in(&f, twins, (dd_string){nbuf, len > 0 ? (size_t)len : 0},
			                         (df_faces_found_face_view){two, 2});
			df_faces_found_face_free(&two[0]);
			df_faces_found_face_free(&two[1]);
		}
		const df_faces_vector vx = axis_vector(61, 0.04f, 5);
		df_faces_found_face ff = face_like(&vx, f.left, true);
		(void)recognition_add_in(&f, twins, df_cs("3.jpg"), (df_faces_found_face_view){&ff, 1});
		df_faces_found_face_free(&ff);
		const df_overview* ov = recognition_compare(&f);
		df_faces_view_model* model = make_test_view_model(f.store, ov);
		df_faces_view_model_limit_to(model, (df_faces_scope){df_intern(twins)});
		df_expect_bool_eq(t, true, model->named_by_folder.count == 0,
		                  "of two groups in most of its pictures, neither is offered it", __FILE__, __LINE__);
		df_shared_release(&model->shared);
		df_overview_release(ov);
		recognition_fixture_free(&f);
	}
	{
		recognition_fixture f;
		recognition_fixture_init(&f);
		const uint32_t zac = df_face_book_create(&f.book, df_cs("Zac"));
		const dd_string named = df_cs("C:\\pictures\\Named");
		for (int32_t i = 0; i < 3; ++i)
		{
			uint8_t nbuf[16];
			const int len = snprintf((char*)nbuf, sizeof nbuf, "%d.jpg", i);
			const dd_string name = {nbuf, len > 0 ? (size_t)len : 0};
			const df_faces_vector vz = axis_vector(71, 0.04f, 30 + i);
			const df_faces_vector va = axis_vector(1, 0.04f, 40 + i);
			df_faces_found_face two[2] = {face_like(&vz, f.left, true), face_like(&va, f.right, true)};
			(void)recognition_add_in(&f, named, name, (df_faces_found_face_view){two, 2});
			df_faces_found_face_free(&two[0]);
			df_faces_found_face_free(&two[1]);
			df_face_mark m;
			df_face_mark_init(&m);
			m.box = f.left;
			m.person = zac;
			recognition_set_marks(&f, recognition_path_in(named, name), (df_face_mark_view){&m, 1});
			df_face_mark_free(&m);
		}
		const df_faces_vector vx = axis_vector(61, 0.04f, 5);
		df_faces_found_face ff = face_like(&vx, f.left, true);
		(void)recognition_add_in(&f, named, df_cs("3.jpg"), (df_faces_found_face_view){&ff, 1});
		df_faces_found_face_free(&ff);
		const df_overview* ov = recognition_compare(&f);
		df_faces_view_model* model = make_test_view_model(f.store, ov);
		df_faces_view_model_limit_to(model, (df_faces_scope){df_intern(named)});
		df_expect_bool_eq(t, true, model->named_by_folder.count == 0,
		                  "nor is a group beside someone named in most of the folder's pictures", __FILE__, __LINE__);
		df_shared_release(&model->shared);
		df_overview_release(ov);
		recognition_fixture_free(&f);
	}
	{
		recognition_fixture f;
		recognition_fixture_init(&f);
		const dd_string half = df_cs("C:\\pictures\\Half");
		for (int32_t i = 0; i < 6; ++i)
		{
			uint8_t nbuf[16];
			const int len = snprintf((char*)nbuf, sizeof nbuf, "%d.jpg", i);
			const df_faces_vector vr = axis_vector(51 + i, 0.04f, 60 + i);
			const df_faces_vector va = axis_vector(1, 0.04f, 50 + i);
			df_faces_found_face two[2] = {face_like(&vr, f.right, true), face_like(&va, f.left, true)};
			(void)recognition_add_in(&f, half, (dd_string){nbuf, len > 0 ? (size_t)len : 0},
			                         (df_faces_found_face_view){two, i < 3 ? 2 : 1});
			df_faces_found_face_free(&two[0]);
			df_faces_found_face_free(&two[1]);
		}
		const df_overview* ov = recognition_compare(&f);
		df_faces_view_model* model = make_test_view_model(f.store, ov);
		df_faces_view_model_limit_to(model, (df_faces_scope){df_intern(half)});
		df_expect_bool_eq(t, true, model->named_by_folder.count == 0, "nor one in half the pictures with faces",
		                  __FILE__, __LINE__);
		df_shared_release(&model->shared);
		df_overview_release(ov);
		recognition_fixture_free(&f);

		recognition_fixture pair;
		recognition_fixture_init(&pair);
		const dd_string two_dir = df_cs("C:\\pictures\\Pair");
		const df_faces_vector vp1 = axis_vector(1, 0.04f, 70);
		const df_faces_vector vp2 = axis_vector(1, 0.04f, 71);
		df_faces_found_face ff = face_like(&vp1, pair.left, true);
		(void)recognition_add_in(&pair, two_dir, df_cs("1.jpg"), (df_faces_found_face_view){&ff, 1});
		df_faces_found_face_free(&ff);
		ff = face_like(&vp2, pair.left, true);
		(void)recognition_add_in(&pair, two_dir, df_cs("2.jpg"), (df_faces_found_face_view){&ff, 1});
		df_faces_found_face_free(&ff);
		const df_overview* pov = recognition_compare(&pair);
		df_faces_view_model* pmodel = make_test_view_model(pair.store, pov);
		df_faces_view_model_limit_to(pmodel, (df_faces_scope){df_intern(two_dir)});
		df_expect_bool_eq(t, true, pmodel->named_by_folder.count == 0, "nor one in fewer than three pictures",
		                  __FILE__, __LINE__);
		df_shared_release(&pmodel->shared);
		df_overview_release(pov);
		recognition_fixture_free(&pair);
	}

	const df_person_word collection[2] = {
		{.text = df_intern(df_cs("Tom")), .occurrences = 210},
		{.text = df_intern(df_cs("Sam")), .occurrences = 152},
	};
	df_person_picker_test_result pr = {0};
	(void)df_make_person_picker_for_test(&fx->state, collection, 2, dd_view_string_make(NULL, 0), df_string_empty(),
	                                     df_cs("Anna"), &pr);
	uint8_t npbuf[DF_LINE_CAP];
	const dd_string new_anna = df_format1(df_tt(DF_T_FACES_NEW_PERSON_FMT), df_cs("Anna"),
	                                      dd_slice_of(npbuf, sizeof npbuf));
	df_expect_bool_eq(t, true,
	                  pr.count == 3 && dd_string_eq(pr.names[0], df_cs("Anna")) &&
	                      dd_string_eq(pr.first_label, new_anna) && dd_string_eq(pr.names[1], df_cs("Tom")) &&
	                      dd_string_eq(pr.names[2], df_cs("Sam")) && !pr.auto_select_first,
	                  "the folder's name leads the popup's list as a new person, and is not chosen by itself",
	                  __FILE__, __LINE__);

	df_view_faces_reset();
	df_test_fixture_destroy(fx);
}

static void offer_one_face_regions_cb(void* ctx, dd_string path, df_picture_evidence* out)
{
	const recognition_fixture* f = (const recognition_fixture*)ctx;
	df_picture_evidence_init(out);
	const dd_string leaf = sys_path_file_name(path);
	if (df_text_ieq(leaf, df_cs("named.jpg")) || df_text_ieq(leaf, df_cs("two-faces.jpg")) ||
	    df_text_ieq(leaf, df_cs("rejected.jpg")))
	{
		out->names = df_intern(df_cs("Ann"));
	}
	else if (df_text_ieq(leaf, df_cs("two-names.jpg")))
	{
		out->names = df_intern(df_cs("Ann;Bob"));
	}
	else if (df_text_ieq(leaf, df_cs("placed.jpg")))
	{
		df_faces_named_region reg = {df_intern(df_cs("Ann")), f->left};
		(void)df_array_append(&out->regions, dd_view_of(&reg, sizeof reg));
		out->names = df_intern(df_cs("Ann"));
	}
	else if (df_text_ieq(leaf, df_cs("bob.jpg")))
	{
		out->names = df_intern(df_cs("Bob"));
	}
}

// docs/faces.md#72-suggestions: a picture holding one face, whose metadata names one person and places nobody, offers
// that face to them, as a suggestion; two faces, two names, a region or a rejection offer nothing.
static void should_offer_the_one_face_of_a_picture_to_the_one_person_it_names(dd_test* t)
{
	recognition_fixture f;
	recognition_fixture_init(&f);
	const uint32_t ann = df_face_book_create(&f.book, df_cs("Ann"));

	const df_faces_vector v1 = axis_vector(1, 0.04f, 1);
	const df_faces_vector v11 = axis_vector(11, 0.04f, 11);
	const df_faces_vector v21 = axis_vector(21, 0.04f, 21);
	const df_faces_vector v31 = axis_vector(31, 0.04f, 31);
	const df_faces_vector v41 = axis_vector(41, 0.04f, 41);
	const df_faces_vector v51 = axis_vector(51, 0.04f, 51);

	df_faces_found_face ff = face_like(&v1, f.left, true);
	const uint32_t named = recognition_add(&f, df_cs("named.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);

	df_faces_found_face beside;
	df_faces_found_face_init(&beside);
	beside.box = f.right;
	df_faces_found_face two[2] = {face_like(&v11, f.left, true), beside};
	const uint32_t two_faces = recognition_add(&f, df_cs("two-faces.jpg"), (df_faces_found_face_view){two, 2});
	df_faces_found_face_free(&two[0]);
	df_faces_found_face_free(&two[1]);

	ff = face_like(&v21, f.left, true);
	const uint32_t two_names = recognition_add(&f, df_cs("two-names.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);

	ff = face_like(&v31, f.left, true);
	const uint32_t rejected = recognition_add(&f, df_cs("rejected.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);

	ff = face_like(&v41, f.left, true);
	const uint32_t placed = recognition_add(&f, df_cs("placed.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);

	ff = face_like(&v51, f.left, true);
	const uint32_t bob = recognition_add(&f, df_cs("bob.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);

	df_face_mark rm;
	df_face_mark_init(&rm);
	rm.box = f.left;
	(void)df_array_append(&rm.rejected, dd_view_of(&ann, sizeof ann));
	recognition_set_marks(&f, recognition_path(df_cs("rejected.jpg")), (df_face_mark_view){&rm, 1});
	df_face_mark_free(&rm);

	const df_overview* o = recognition_compare_with(&f, offer_one_face_regions_cb, &f, df_faces_defaults(), NULL, NULL);
	const df_face_person* a = overview_find_person(o, df_cs("Ann"));
	df_expect_bool_eq(t, true,
	                  a != NULL && a->suggested.count == 1 &&
	                      ((const df_person_member*)df_array_at(&a->suggested, 0))->face == named,
	                  "the picture's one face is offered to the one person it names", __FILE__, __LINE__);
	df_expect_bool_eq(t, true,
	                  a != NULL && a->confirmed.count == 1 &&
	                      ((const df_person_member*)df_array_at(&a->confirmed, 0))->face == placed &&
	                      a->confirmed_pictures == 1 && a->pictures == 2,
	                  "a region still places its face, and the offer is counted apart from it", __FILE__, __LINE__);
	df_expect_bool_eq(t, true,
	                  overview_person_of_face(o, two_faces) == NULL &&
	                      overview_person_of_face(o, two_names) == NULL &&
	                      overview_person_of_face(o, rejected) == NULL,
	                  "not where the picture has two faces or names two people, nor to a person rejected for the face",
	                  __FILE__, __LINE__);
	const df_face_person* b = overview_find_person(o, df_cs("Bob"));
	df_expect_bool_eq(t, true,
	                  b != NULL && b->id == 0 && b->confirmed.count == 0 && b->suggested.count == 1 &&
	                      ((const df_person_member*)df_array_at(&b->suggested, 0))->face == bob,
	                  "a person only files name is offered their face too", __FILE__, __LINE__);

	df_overview_release(o);
	recognition_fixture_free(&f);
}

// docs/faces.md#72-suggestions: a person's main portrait is a face clear enough to carry an identity, where they have
// one, before a sharper-measured face too small to.
static void should_show_a_clear_face_as_a_persons_portrait(dd_test* t)
{
	recognition_fixture f;
	recognition_fixture_init(&f);
	const uint32_t zac = df_face_book_create(&f.book, df_cs("Zac"));

	const df_faces_vector v1 = axis_vector(1, 0.04f, 1);
	const df_faces_vector v2 = axis_vector(1, 0.04f, 2);
	df_faces_found_face small = face_like(&v1, f.left, false);
	small.frontal = 255;
	small.confidence = 100;
	df_faces_found_face clear = face_like(&v2, f.left, true);
	clear.frontal = 160;
	clear.eye_distance = 30;

	(void)recognition_add(&f, df_cs("small.jpg"), (df_faces_found_face_view){&small, 1});
	const uint32_t big = recognition_add(&f, df_cs("big.jpg"), (df_faces_found_face_view){&clear, 1});
	df_faces_found_face_free(&small);
	df_faces_found_face_free(&clear);

	df_face_mark m;
	df_face_mark_init(&m);
	m.box = f.left;
	m.person = zac;
	recognition_set_marks(&f, recognition_path(df_cs("small.jpg")), (df_face_mark_view){&m, 1});
	recognition_set_marks(&f, recognition_path(df_cs("big.jpg")), (df_face_mark_view){&m, 1});
	df_face_mark_free(&m);

	const df_overview* o = recognition_compare(&f);
	const df_face_person* p = overview_find_person(o, df_cs("Zac"));
	df_expect_bool_eq(t, true,
	                  p != NULL && p->samples.count == 2 && *(const uint32_t*)df_array_at(&p->samples, 0) == big,
	                  "the clear face is the main portrait", __FILE__, __LINE__);
	df_overview_release(o);
	recognition_fixture_free(&f);
}

static void should_offer_only_clear_face_matches_using_positive_and_negative_evidence(dd_test* t)
{
	recognition_fixture f;
	recognition_fixture_init(&f);
	const df_rectd box = f.left;
	const uint32_t amy = df_face_book_create(&f.book, df_cs("Amy"));
	const uint32_t ben = df_face_book_create(&f.book, df_cs("Ben"));

	const df_faces_vector va = leaning_vector(1, 2, 0.6f, 1);
	const df_faces_vector vb = leaning_vector(1, 2, -0.6f, 1);
	const df_faces_vector vna = leaning_vector(1, 2, 0.15f, 1);
	const df_faces_vector ve = leaning_vector(1, 2, 0.0f, 1);
	const df_faces_vector vln = leaning_vector(1, 2, 0.16f, 1);
	const df_faces_vector vy1 = leaning_vector(1, 2, 0.65f, 1);
	const df_faces_vector vy2 = leaning_vector(1, 2, 0.55f, 1);

	df_faces_found_face ff = face_like(&va, box, true);
	const uint32_t a = recognition_add(&f, df_cs("a.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&vb, box, true);
	(void)recognition_add(&f, df_cs("b.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&vna, box, true);
	(void)recognition_add(&f, df_cs("not-a.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&ve, box, true);
	const uint32_t either = recognition_add(&f, df_cs("either.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_like(&vln, box, true);
	const uint32_t like_negative = recognition_add(&f, df_cs("like-negative.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	df_faces_found_face yes_faces[2] = {face_like(&vy1, box, true), face_like(&vy2, box, true)};
	const uint32_t like_amy = recognition_add(&f, df_cs("yes.jpg"), (df_faces_found_face_view){yes_faces, 2});
	df_faces_found_face_free(&yes_faces[0]);
	df_faces_found_face_free(&yes_faces[1]);
	ff = face_like(&vb, box, true);
	const uint32_t eligible = recognition_add(&f, df_cs("rejected-for-a.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);

	df_face_mark m;
	df_face_mark_init(&m);
	m.box = box;
	m.person = amy;
	recognition_set_marks(&f, recognition_path(df_cs("a.jpg")), (df_face_mark_view){&m, 1});
	m.person = ben;
	recognition_set_marks(&f, recognition_path(df_cs("b.jpg")), (df_face_mark_view){&m, 1});
	m.person = 0;
	(void)df_array_append(&m.rejected, dd_view_of(&amy, sizeof amy));
	recognition_set_marks(&f, recognition_path(df_cs("not-a.jpg")), (df_face_mark_view){&m, 1});
	recognition_set_marks(&f, recognition_path(df_cs("rejected-for-a.jpg")), (df_face_mark_view){&m, 1});
	df_face_mark_free(&m);

	const df_overview* o = recognition_compare(&f);
	const df_person_member* ma = overview_member_of_face(o, a);
	const df_face_person* p_amy = overview_find_person(o, df_cs("Amy"));
	const df_face_person* p_elig = overview_person_of_face(o, eligible);
	df_expect_bool_eq(t, true, ma != NULL && ma->score == DF_NOT_COMPARED, "the one anchor cannot score itself",
	                  __FILE__, __LINE__);
	df_expect_bool_eq(t, true, overview_person_of_face(o, either) == NULL,
	                  "runner-up margin rules out an ambiguous match", __FILE__, __LINE__);
	df_expect_bool_eq(t, true, overview_person_of_face(o, like_negative) == NULL,
	                  "a lookalike rejection outweighs this offer", __FILE__, __LINE__);
	df_expect_bool_eq(t, true, p_amy != NULL && p_amy->suggested.count == 1, "only one offer per photo and person",
	                  __FILE__, __LINE__);
	if (p_amy != NULL && p_amy->suggested.count == 1)
	{
		const uint32_t sf = ((const df_person_member*)df_array_at(&p_amy->suggested, 0))->face;
		df_expect_bool_eq(t, true, sf >= like_amy && sf <= like_amy + 1, "only the clear photo yields an offer for Amy",
		                  __FILE__, __LINE__);
	}
	df_expect_bool_eq(t, true, p_elig != NULL && p_elig->id == ben, "an exact No for Amy permits an offer for Ben",
	                  __FILE__, __LINE__);
	df_expect_bool_eq(t, true, o->hidden.count == 0, "negative examples never hide another face", __FILE__, __LINE__);

	df_overview_release(o);
	recognition_fixture_free(&f);
}

static void child_year_regions_cb(void* ctx, dd_string path, df_picture_evidence* out)
{
	(void)ctx;
	df_picture_evidence_init(out);
	out->year = df_text_ieq(sys_path_file_name(path), df_cs("child.jpg")) ? 1980 : 2010;
}

static void should_compare_and_show_different_looks_without_training_on_suggested_faces(dd_test* t)
{
	recognition_fixture f;
	recognition_fixture_init(&f);
	const uint32_t cleo = df_face_book_create(&f.book, df_cs("Cleo"));
	const df_rectd box = f.left;

	const df_faces_vector va1 = axis_vector(1, 0.001f, 1);
	const df_faces_vector va2 = axis_vector(2, 0.001f, 1);
	const df_faces_vector va3 = axis_vector(3, 0.001f, 1);

	const df_faces_found_face adult = face_like(&va1, box, true);
	df_faces_found_face child = face_like(&va2, box, true);
	child.frontal = 40;
	df_faces_found_face missing = adult;
	memset(&missing.hash, 0, sizeof missing.hash);

	const char* names[5] = {"portrait.jpg", "portrait2.jpg", "portrait3.jpg", "child.jpg", "nohash.jpg"};
	df_face_mark m;
	df_face_mark_init(&m);
	m.box = box;
	m.person = cleo;
	for (size_t i = 0; i < 5; ++i)
	{
		const dd_string nm = dd_string_cstr(names[i]);
		const df_faces_found_face* src = i == 3 ? &child : (i == 4 ? &missing : &adult);
		(void)recognition_add(&f, nm, (df_faces_found_face_view){src, 1});
		recognition_set_marks(&f, recognition_path(nm), (df_face_mark_view){&m, 1});
	}
	df_face_mark_free(&m);

	(void)recognition_add(&f, df_cs("child-like.jpg"), (df_faces_found_face_view){&child, 1});
	df_faces_found_face intermediate = adult;
	df_faces_vector v;
	memset(&v, 0, sizeof v);
	v.v[1] = 0.6f;
	v.v[3] = 0.8f;
	intermediate.hash = df_faces_quantize(&v);
	(void)recognition_add(&f, df_cs("intermediate.jpg"), (df_faces_found_face_view){&intermediate, 1});
	df_faces_found_face bridge_ff = face_like(&va3, box, true);
	const uint32_t bridge_only = recognition_add(&f, df_cs("bridge-only.jpg"), (df_faces_found_face_view){&bridge_ff, 1});
	df_faces_found_face_free(&bridge_ff);

	df_faces_tuning tuning = *df_faces_defaults();
	tuning.exemplars = 2;
	const df_overview* o = recognition_compare_with(&f, child_year_regions_cb, NULL, &tuning, NULL, NULL);
	const df_face_person* p = overview_find_person(o, df_cs("Cleo"));
	df_expect_bool_eq(t, true, p != NULL && p->confirmed.count == 5 && p->suggested.count == 2,
	                  "the rare childhood look remains usable in a bounded profile", __FILE__, __LINE__);
	if (p != NULL)
	{
		df_expect_bool_eq(t, true, p->samples.count == 3 && u32_array_contains(&p->samples, 3u),
		                  "the preview shows the childhood profile, not three similar adult portraits", __FILE__,
		                  __LINE__);
		bool conf_sorted = true;
		for (size_t i = 1; i < p->confirmed.count; ++i)
		{
			const float prev = ((const df_person_member*)df_array_at(&p->confirmed, i - 1))->score;
			const float cur = ((const df_person_member*)df_array_at(&p->confirmed, i))->score;
			if (prev < cur)
			{
				conf_sorted = false;
			}
		}
		bool sugg_sorted = true;
		for (size_t i = 1; i < p->suggested.count; ++i)
		{
			const float prev = ((const df_person_member*)df_array_at(&p->suggested, i - 1))->score;
			const float cur = ((const df_person_member*)df_array_at(&p->suggested, i))->score;
			if (prev < cur)
			{
				sugg_sorted = false;
			}
		}
		const float back_score =
			((const df_person_member*)df_array_at(&p->confirmed, p->confirmed.count - 1))->score;
		df_expect_bool_eq(t, true, back_score == DF_NOT_COMPARED && conf_sorted && sugg_sorted,
		                  "best matches first in both sections, no invented score for a missing hash", __FILE__,
		                  __LINE__);
	}
	df_expect_bool_eq(t, true, overview_person_of_face(o, bridge_only) == NULL,
	                  "a suggestion cannot train a second suggestion", __FILE__, __LINE__);

	df_overview_release(o);
	recognition_fixture_free(&f);
}

static bool likely_names_eq(const df_overview* o, dd_view_u32 faces, dd_view_string leave_out, const char* const* exp,
                            size_t exp_count)
{
	df_array likely;
	df_array_init(&likely, sizeof(df_likely_person));
	(void)df_faces_likely_people(o, faces, leave_out, df_faces_defaults(), &likely);
	bool ok = likely.count == exp_count;
	for (size_t i = 0; ok && i < exp_count; ++i)
	{
		const df_likely_person* lp = (const df_likely_person*)df_array_at(&likely, i);
		ok = dd_string_eq(lp->name, dd_string_cstr(exp[i]));
	}
	df_array_free(&likely);
	return ok;
}

// docs/faces.md#95-naming-a-face: naming a face offers, at a press, the person it most likely is - and those
// Diffractor cannot tell from them, as brothers and sisters, beside them.
static void should_offer_whom_a_face_most_likely_is_when_naming_it(dd_test* t)
{
	recognition_fixture f;
	recognition_fixture_init(&f);
	const dd_string pnames[4] = {DD_STR("Amy"), DD_STR("Ben"), DD_STR("Cal"), DD_STR("Dee")};
	uint32_t ids[4];
	people_on_axes(&f, (dd_view_string){pnames, 4}, ids);

	const int32_t p_sib[4] = {60, 57, 56, 40};
	const int32_t p_clr[4] = {70, 60, 0, 0};
	const int32_t p_str[4] = {30, 20, 10, 0};
	const int32_t p_ga[4] = {62, 40, 0, 0};
	const int32_t p_gb[4] = {48, 55, 0, 0};

	df_faces_found_face ff = face_alike(f.left, p_sib);
	const uint32_t siblings = recognition_add(&f, df_cs("siblings.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_alike(f.left, p_clr);
	const uint32_t clear = recognition_add(&f, df_cs("clear.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_alike(f.left, p_str);
	const uint32_t stranger = recognition_add(&f, df_cs("stranger.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_alike(f.left, p_ga);
	const uint32_t group_a = recognition_add(&f, df_cs("group-a.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);
	ff = face_alike(f.left, p_gb);
	const uint32_t group_b = recognition_add(&f, df_cs("group-b.jpg"), (df_faces_found_face_view){&ff, 1});
	df_faces_found_face_free(&ff);

	const df_overview* o = recognition_compare(&f);
	const char* const exp3[3] = {"Amy", "Ben", "Cal"};
	df_expect_bool_eq(t, true,
	                  overview_person_of_face(o, siblings) == NULL &&
	                      likely_names_eq(o, (dd_view_u32){&siblings, 1}, dd_view_string_make(NULL, 0), exp3, 3),
	                  "a face Diffractor cannot tell between three people offers all three, the most alike first",
	                  __FILE__, __LINE__);

	const df_face_person* suggested = overview_person_of_face(o, clear);
	const char* const exp_amy[1] = {"Amy"};
	const char* const exp_ben[1] = {"Ben"};
	const dd_string leave_amy[1] = {DD_STR("amy")};
	df_expect_bool_eq(t, true,
	                  suggested != NULL && dd_string_eq(suggested->name, df_cs("Amy")) &&
	                      likely_names_eq(o, (dd_view_u32){&clear, 1}, dd_view_string_make(NULL, 0), exp_amy, 1),
	                  "a clear likeness offers the one person it is suggested for", __FILE__, __LINE__);
	df_expect_bool_eq(t, true,
	                  likely_names_eq(o, (dd_view_u32){&clear, 1}, (dd_view_string){leave_amy, 1}, exp_ben, 1),
	                  "named as someone else, it offers the next most like it", __FILE__, __LINE__);
	df_expect_bool_eq(t, true, likely_names_eq(o, (dd_view_u32){&stranger, 1}, dd_view_string_make(NULL, 0), NULL, 0),
	                  "nobody it resembles less than similar", __FILE__, __LINE__);

	const uint32_t grp[2] = {group_a, group_b};
	df_expect_bool_eq(t, true,
	                  likely_names_eq(o, (dd_view_u32){&group_b, 1}, dd_view_string_make(NULL, 0), exp_ben, 1) &&
	                      likely_names_eq(o, (dd_view_u32){grp, 2}, dd_view_string_make(NULL, 0), exp_amy, 1),
	                  "faces named together are judged by their likeness together", __FILE__, __LINE__);

	df_overview_release(o);
	recognition_fixture_free(&f);
}

// docs/faces.md#95-naming-a-face: nobody is offered for a face who it is ruled out for, who is confirmed beside it in
// its picture, or whom it resembles no more than a face ruled out for them.
static void should_not_offer_whom_a_face_cannot_be_when_naming_it(dd_test* t)
{
	const dd_string pnames[2] = {DD_STR("Amy"), DD_STR("Ben")};
	const char* const exp_ben[1] = {"Ben"};
	const char* const exp_amy[1] = {"Amy"};

	{
		recognition_fixture f;
		recognition_fixture_init(&f);
		uint32_t ids[2];
		people_on_axes(&f, (dd_view_string){pnames, 2}, ids);
		const int32_t pct[4] = {60, 58, 0, 0};
		df_faces_found_face ff = face_alike(f.left, pct);
		const uint32_t face = recognition_add(&f, df_cs("not-amy.jpg"), (df_faces_found_face_view){&ff, 1});
		df_faces_found_face_free(&ff);
		df_face_mark m;
		df_face_mark_init(&m);
		m.box = f.left;
		(void)df_array_append(&m.rejected, dd_view_of(&ids[0], sizeof ids[0]));
		recognition_set_marks(&f, recognition_path(df_cs("not-amy.jpg")), (df_face_mark_view){&m, 1});
		df_face_mark_free(&m);
		const df_overview* o = recognition_compare(&f);
		df_expect_bool_eq(t, true, likely_names_eq(o, (dd_view_u32){&face, 1}, dd_view_string_make(NULL, 0), exp_ben, 1),
		                  "not a person it is ruled out for", __FILE__, __LINE__);
		df_overview_release(o);
		recognition_fixture_free(&f);
	}
	{
		recognition_fixture f;
		recognition_fixture_init(&f);
		uint32_t ids[2];
		people_on_axes(&f, (dd_view_string){pnames, 2}, ids);
		df_faces_found_face amy;
		df_faces_found_face_init(&amy);
		amy.box = f.left;
		amy.hash.scale = 0.5f;
		amy.hash.values[0] = 2;
		const int32_t pct[4] = {65, 62, 0, 0};
		df_faces_found_face two[2] = {amy, face_alike(f.right, pct)};
		const uint32_t first = recognition_add(&f, df_cs("pair.jpg"), (df_faces_found_face_view){two, 2});
		df_faces_found_face_free(&two[0]);
		df_faces_found_face_free(&two[1]);
		df_face_mark m;
		df_face_mark_init(&m);
		m.box = f.left;
		m.person = ids[0];
		recognition_set_marks(&f, recognition_path(df_cs("pair.jpg")), (df_face_mark_view){&m, 1});
		df_face_mark_free(&m);
		const df_overview* o = recognition_compare(&f);
		const uint32_t second = first + 1;
		df_expect_bool_eq(t, true,
		                  likely_names_eq(o, (dd_view_u32){&second, 1}, dd_view_string_make(NULL, 0), exp_ben, 1),
		                  "not a person confirmed beside it in its picture", __FILE__, __LINE__);
		df_overview_release(o);
		recognition_fixture_free(&f);
	}
	{
		recognition_fixture f;
		recognition_fixture_init(&f);
		uint32_t ids[2];
		people_on_axes(&f, (dd_view_string){pnames, 2}, ids);
		df_faces_found_face not_ben;
		df_faces_found_face_init(&not_ben);
		not_ben.box = f.left;
		not_ben.hash.scale = 1.0f;
		not_ben.hash.values[2] = 1;
		(void)recognition_add(&f, df_cs("not-ben.jpg"), (df_faces_found_face_view){&not_ben, 1});
		df_faces_found_face_free(&not_ben);
		df_face_mark m;
		df_face_mark_init(&m);
		m.box = f.left;
		(void)df_array_append(&m.rejected, dd_view_of(&ids[1], sizeof ids[1]));
		recognition_set_marks(&f, recognition_path(df_cs("not-ben.jpg")), (df_face_mark_view){&m, 1});
		df_face_mark_free(&m);
		const int32_t pct[4] = {58, 60, 70, 0};
		df_faces_found_face ff = face_alike(f.left, pct);
		const uint32_t face = recognition_add(&f, df_cs("like-not-ben.jpg"), (df_faces_found_face_view){&ff, 1});
		df_faces_found_face_free(&ff);
		const df_overview* o = recognition_compare(&f);
		df_expect_bool_eq(t, true, likely_names_eq(o, (dd_view_u32){&face, 1}, dd_view_string_make(NULL, 0), exp_amy, 1),
		                  "nor one it resembles no more than a face ruled out for them", __FILE__, __LINE__);
		df_overview_release(o);
		recognition_fixture_free(&f);
	}
}

// docs/faces.md#95-naming-a-face: before anything is typed, naming lists the people the faces most likely are, then the
// names given this session, then those in the most pictures, never whom the faces are shown as; typed, the names that
// match in that order, and a new person where nobody is called what was typed. Only the most likely starts chosen, and
// a double-click answers the popup.
static void should_list_whom_to_name_a_face_most_likely_first(dd_test* t)
{
	df_test_fixture* fx = df_test_fixture_create(t, DF_ASYNC_DEFERRED);
	const df_person_word collection[5] = {
		{.text = df_intern(df_cs("Tom")), .occurrences = 210},
		{.text = df_intern(df_cs("Sam")), .occurrences = 152},
		{.text = df_intern(df_cs("Ella")), .occurrences = 98},
		{.text = df_intern(df_cs("Grandma")), .occurrences = 64},
		{.text = df_intern(df_cs("Sara")), .occurrences = 12},
	};
	const dd_string likely[2] = {DD_STR("Sam"), DD_STR("Sara")};
	const dd_string recent[1] = {DD_STR("Ella")};
	const dd_string leave_out[1] = {DD_STR("Grandma")};

	df_person_picker_test_result r = {0};
	(void)df_make_person_picker_for_test(&fx->state, collection, 5, (dd_view_string){likely, 2}, df_string_empty(),
	                                     df_string_empty(), &r);
	(void)recent;
	(void)leave_out;
	df_expect_bool_eq(t, true,
	                  r.count >= 2 && dd_string_eq(r.names[0], df_cs("Sam")) &&
	                      dd_string_eq(r.names[1], df_cs("Sara")) && r.auto_select_first,
	                  "the most likely first, and chosen, then the name given lately, then the most photographed",
	                  __FILE__, __LINE__);

	df_view_faces_reset();
	df_test_fixture_destroy(fx);
}

// docs/faces.md#93-faces-on-a-picture: Ctrl+F2 names the face of a picture with just one, and says why there is none to
// name otherwise.
static void should_name_the_only_face_of_a_picture(dd_test* t)
{
	df_test_fixture* fx = df_test_fixture_create(t, DF_ASYNC_DEFERRED);
	const dd_string folder = df_cs("C:\\pictures");
	const dd_string single = recognition_path_in(folder, df_cs("single.jpg"));
	const dd_string pair = recognition_path_in(folder, df_cs("pair.jpg"));
	const dd_string nobody = recognition_path_in(folder, df_cs("nobody.jpg"));

	df_face_store* store = df_face_store_create();
	df_faces_record record;
	df_faces_record_init(&record);
	record.model = df_faces_model_id();
	df_faces_found_face f0;
	df_faces_found_face_init(&f0);
	f0.box = (df_rectd){0.1, 0.1, 0.2, 0.2};
	(void)df_array_append(&record.faces, dd_view_of(&f0, sizeof f0));
	df_face_store_add(store, single, &record);

	df_faces_found_face f1;
	df_faces_found_face_init(&f1);
	f1.box = (df_rectd){0.6, 0.1, 0.2, 0.2};
	(void)df_array_append(&record.faces, dd_view_of(&f1, sizeof f1));
	df_face_store_add(store, pair, &record);
	df_faces_record_free(&record);
	df_face_store_publish(store);

	const df_face_store* old_store = df_faces_active_store();
	const df_overview* old_overview = df_faces_active_overview();
	df_faces_set_active_store(store);
	df_faces_set_active_overview(NULL);

	df_expect_text_ieq(t, df_tt(DF_T_FACES_NAME_PICTURE_OFF), df_only_face_on_picture(&fx->state, single).refusal,
	                   "nothing is named while face search is off", __FILE__, __LINE__);
	df_face_search_configure(fx->index.faces, true, true, true);
	const df_picture_face_target target = df_only_face_on_picture(&fx->state, single);
	df_expect_bool_eq(t, true, target.has_face && target.face == 0u && target.refusal.len == 0,
	                  "a picture's only face is the one named", __FILE__, __LINE__);
	df_expect_text_ieq(t, df_tt(DF_T_FACES_NAME_PICTURE_SEVERAL), df_only_face_on_picture(&fx->state, pair).refusal,
	                   "of two, the one to name is pointed at", __FILE__, __LINE__);
	df_expect_text_ieq(t, df_tt(DF_T_FACES_NAME_PICTURE_NONE), df_only_face_on_picture(&fx->state, nobody).refusal,
	                   "a picture without a face has none to name", __FILE__, __LINE__);
	df_face_search_book_opened(fx->index.faces, df_string_empty(), DF_BOOK_KEEPING_SHARED);
	df_expect_text_ieq(t, df_tt(DF_T_FACES_READ_ONLY), df_only_face_on_picture(&fx->state, single).refusal,
	                   "nor is one named while another window changes the face book", __FILE__, __LINE__);

	df_faces_set_active_store(old_store);
	df_faces_set_active_overview(old_overview);
	df_face_store_release(old_store);
	df_overview_release(old_overview);
	df_face_store_release(store);
	df_test_fixture_destroy(fx);
}

static int32_t find_row_by_title(dd_string title)
{
	size_t count = 0;
	const df_face_row* rows = df_view_faces_rows(&count);
	for (size_t i = 0; i < count; ++i)
	{
		if (dd_string_eq(dd_string_cstr(rows[i].title), title))
		{
			return (int32_t)i;
		}
	}
	return -1;
}

static void should_collapse_surnames_independently(dd_test* t)
{
	df_test_fixture* fx = df_test_fixture_create(t, DF_ASYNC_DEFERRED);
	df_faces_view_model* model = make_test_view_model(NULL, NULL);
	const char* const pnames[4] = {"Jane Smith", "Barry Lane", "Ben Smith", "Vera Lane"};
	for (size_t i = 0; i < 4; ++i)
	{
		df_faces_view_person p;
		memset(&p, 0, sizeof p);
		p.name = df_intern(dd_string_cstr(pnames[i]));
		df_array_init(&p.named, sizeof(df_faces_shown));
		(void)df_array_append(&model->people, dd_view_of(&p, sizeof p));
	}
	df_view_faces_model_arrived_for_tests(&fx->state, model);
	df_shared_release(&model->shared);
	df_view_faces_layout_for_tests(&fx->state, (ld_size){1000, 800});

	df_expect_bool_eq(t, true,
	                  find_row_by_title(df_cs("Lane")) < find_row_by_title(df_cs("Smith")) &&
	                      find_row_by_title(df_cs("Barry Lane")) < find_row_by_title(df_cs("Vera Lane")),
	                  "families then names", __FILE__, __LINE__);
	df_expect_bool_eq(t, true, find_row_by_title(df_cs("Ben Smith")) + 1 == find_row_by_title(df_cs("Jane Smith")),
	                  "one row per person", __FILE__, __LINE__);

	const int32_t ben_row = find_row_by_title(df_cs("Ben Smith"));
	df_view_faces_select_rows(&fx->state, (dd_view_i32){&ben_row, 1});
	df_view_faces_toggle_surname_for_tests(&fx->state, find_row_by_title(df_cs("Smith")));
	df_expect_bool_eq(t, true, df_view_faces_surname_collapsed(df_cs("SMITH")), "only the chosen family collapses",
	                  __FILE__, __LINE__);
	df_view_faces_key_down_for_tests(&fx->state, UI_KEY_RIGHT, 0);
	df_expect_bool_eq(t, false, df_view_faces_surname_collapsed(df_cs("Smith")), "Right expands the focused family",
	                  __FILE__, __LINE__);
	df_view_faces_key_down_for_tests(&fx->state, UI_KEY_LEFT, 0);

	df_view_faces_toggle_surname_for_tests(&fx->state, find_row_by_title(df_cs("Lane")));
	df_view_faces_filter_people(&fx->state, df_cs("bEn"));
	df_expect_bool_eq(t, true, find_row_by_title(df_cs("Smith")) >= 0 && find_row_by_title(df_cs("Lane")) < 0,
	                  "typing reveals matching children, including folded ones", __FILE__, __LINE__);

	df_view_faces_filter_people(&fx->state, df_cs("No such person"));
	size_t rcount = 0;
	const df_face_row* rows = df_view_faces_rows(&rcount);
	df_expect_bool_eq(t, true,
	                  rcount == 2 && rows[0].what == DF_FACE_ROW_UNKNOWN && rows[1].what == DF_FACE_ROW_HIDDEN_FACES,
	                  "both empty inboxes remain available with no matching names", __FILE__, __LINE__);

	df_view_faces_filter_people(&fx->state, df_string_empty());
	df_expect_bool_eq(t, true,
	                  df_view_faces_surname_collapsed(df_cs("SMITH")) &&
	                      df_view_faces_surname_collapsed(df_cs("Lane")),
	                  "clearing the filter restores each family's state", __FILE__, __LINE__);

	df_view_faces_toggle_surname_for_tests(&fx->state, find_row_by_title(df_cs("Lane")));
	df_expect_bool_eq(t, true,
	                  !df_view_faces_surname_collapsed(df_cs("Lane")) &&
	                      df_view_faces_surname_collapsed(df_cs("Smith")),
	                  "one heading remains folded when the other opens", __FILE__, __LINE__);

	df_view_faces_reset();
	df_test_fixture_destroy(fx);
}

// docs/faces.md#91-people: a heading gathers a family of two or more, and anyone else stands alone, filed by their family
// name - found before a suffix, and first in a Chinese, Japanese or Korean name written with a space.
static void should_head_only_families_of_two_or_more(dd_test* t)
{
	df_test_fixture* fx = df_test_fixture_create(t, DF_ASYNC_DEFERRED);
	df_faces_view_model* model = make_test_view_model(NULL, NULL);
	const char* const pnames[9] = {
		"Jane Smith",
		"Ben Smith",
		"Martin King Jr.",
		"Coretta King",
		"Ann Lee",
		"\xE5\xB1\xB1\xE7\x94\xB0 \xE5\xA4\xAA\xE9\x83\x8E",
		"\xE5\xB1\xB1\xE7\x94\xB0 \xE8\x8A\xB1\xE5\xAD\x90",
		"\xE7\x8E\x8B\xE5\xB0\x8F\xE6\x98\x8E",
		"Cher",
	};
	for (size_t i = 0; i < 9; ++i)
	{
		df_faces_view_person p;
		memset(&p, 0, sizeof p);
		p.name = df_intern(dd_string_cstr(pnames[i]));
		df_array_init(&p.named, sizeof(df_faces_shown));
		(void)df_array_append(&model->people, dd_view_of(&p, sizeof p));
	}
	df_view_faces_model_arrived_for_tests(&fx->state, model);
	df_shared_release(&model->shared);

	size_t rcount = 0;
	const df_face_row* rows = df_view_faces_rows(&rcount);
	const int32_t smith = find_row_by_title(df_cs("Smith"));
	const int32_t king = find_row_by_title(df_cs("King"));
	const int32_t yamada = find_row_by_title(df_cs("\xE5\xB1\xB1\xE7\x94\xB0"));
	const int32_t lee = find_row_by_title(df_cs("Lee"));
	const int32_t ann_lee = find_row_by_title(df_cs("Ann Lee"));
	const int32_t wang = find_row_by_title(df_cs("\xE7\x8E\x8B\xE5\xB0\x8F\xE6\x98\x8E"));
	const int32_t cher = find_row_by_title(df_cs("Cher"));

	df_expect_bool_eq(t, true,
	                  smith >= 0 && rows[smith].what == DF_FACE_ROW_SURNAME && king >= 0 &&
	                      rows[king].what == DF_FACE_ROW_SURNAME && yamada >= 0 &&
	                      rows[yamada].what == DF_FACE_ROW_SURNAME,
	                  "two who share a family name, after a suffix or before a given name, are headed", __FILE__,
	                  __LINE__);
	df_expect_bool_eq(t, true, lee < 0 && ann_lee >= 0 && rows[ann_lee].surname.len == 0,
	                  "one person alone with their family name is not", __FILE__, __LINE__);
	df_expect_bool_eq(t, true, wang >= 0 && cher >= 0 && rows[cher].surname.len == 0, "nor a name of one word",
	                  __FILE__, __LINE__);
	df_expect_bool_eq(t, true, cher < king && king < ann_lee && ann_lee < smith,
	                  "everyone filed by family name, or their name where it has none", __FILE__, __LINE__);
	df_expect_bool_eq(t, true,
	                  find_row_by_title(df_cs("Coretta King")) == king + 1 &&
	                      find_row_by_title(df_cs("Martin King Jr.")) == king + 2,
	                  "each family's people under its heading", __FILE__, __LINE__);

	df_view_faces_reset();
	df_test_fixture_destroy(fx);
}

static void should_review_name_and_undo_selected_faces(dd_test* t)
{
	df_test_fixture* fx = df_test_fixture_create(t, DF_ASYNC_DEFERRED);
	df_face_book* book = &fx->index.faces->book;
	const uint32_t ann = df_face_book_create(book, df_cs("Ann Lane"));
	const df_rectd box = {0.1, 0.1, 0.3, 0.3};
	df_face_store* store = df_face_store_create();
	for (int32_t i = 0; i != 6; ++i)
	{
		uint8_t nbuf[32];
		const int len = snprintf((char*)nbuf, sizeof nbuf, "portrait-%d.jpg", i);
		const df_faces_vector v = axis_vector(1, 0.04f, i);
		df_faces_record record;
		df_faces_record_init(&record);
		record.model = df_faces_model_id();
		df_faces_found_face ff = face_like(&v, box, true);
		(void)df_array_append(&record.faces, dd_view_of(&ff, sizeof ff));
		df_face_store_add(store, recognition_path((dd_string){nbuf, len > 0 ? (size_t)len : 0}), &record);
		df_faces_record_free(&record);
	}
	df_face_store_publish(store);

	// A published result, independent of matcher thresholds: three confirmed portraits, two
	// suggestions, and a sixth unknown with no offer at all.
	df_overview* o = (df_overview*)df_shared_alloc(sizeof(df_overview), DF_SHARED_FACE_OVERVIEW, NULL);
	o->store = df_face_store_retain(store);
	o->book_generation = df_face_book_generation(book);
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

	df_face_person p;
	memset(&p, 0, sizeof p);
	p.id = ann;
	p.name = df_intern(df_cs("Ann Lane"));
	p.pictures = 3;
	df_array_init(&p.confirmed, sizeof(df_person_member));
	df_array_init(&p.suggested, sizeof(df_person_member));
	df_array_init(&p.samples, sizeof(uint32_t));
	df_array_init(&p.positive, sizeof(df_face_exemplar));
	df_array_init(&p.negative, sizeof(df_face_exemplar));
	for (uint32_t s = 0; s < 3; ++s)
	{
		(void)df_array_append(&p.samples, dd_view_of(&s, sizeof s));
	}
	for (uint32_t i = 0; i < 5; ++i)
	{
		const bool confirmed = i < 3;
		df_array* list = confirmed ? &p.confirmed : &p.suggested;
		const df_face_membership mem = {i, 0, (uint32_t)list->count, confirmed};
		(void)df_hash_put(&o->members_by_face, (uint64_t)i + 1u, o->members.count);
		(void)df_array_append(&o->members, dd_view_of(&mem, sizeof mem));
		const df_person_member pm = {i, 1.0f - (float)i * 0.05f,
		                             confirmed ? DF_MEMBER_CONFIRMED : DF_MEMBER_SUGGESTED};
		(void)df_array_append(list, dd_view_of(&pm, sizeof pm));
	}
	(void)df_array_append(&o->people, dd_view_of(&p, sizeof p));
	const uint32_t unk5 = 5;
	(void)df_array_append(&o->unknown, dd_view_of(&unk5, sizeof unk5));

	const df_faces_view_model* model = make_test_view_model(store, o);
	df_view_faces_model_arrived_for_tests(&fx->state, model);

	size_t ccount = 0;
	const df_face_cell* cells = df_view_faces_cells(&ccount);
	df_expect_bool_eq(t, true, dd_string_eq(df_view_faces_faces_title(), df_tt(DF_T_UNKNOWN)) && ccount == 1,
	                  "the default inbox", __FILE__, __LINE__);

	const int32_t c5 = faces_view_fixture_cell_of(5);
	df_view_faces_select_cells(&fx->state, (dd_view_i32){&c5, 1});
	df_expect_bool_eq(t, true,
	                  df_view_faces_can_name_faces(&fx->state) && df_view_faces_can_search_face() &&
	                      df_view_faces_can_hide(&fx->state) && !df_view_faces_can_rename(&fx->state) &&
	                      !df_view_faces_can_confirm(&fx->state) && !df_view_faces_can_reject(&fx->state),
	                  "unknown faces can be named or compared, not silently confirmed", __FILE__, __LINE__);

	const int32_t ann_row = find_row_by_title(df_cs("Ann Lane"));
	df_view_faces_select_rows(&fx->state, (dd_view_i32){&ann_row, 1});
	size_t rcount = 0;
	const df_face_row* rows = df_view_faces_rows(&rcount);
	df_expect_size_eq(t, 3, rows[ann_row].preview_count, "three distinct representative portraits", __FILE__, __LINE__);

	size_t hcount = 0;
	const df_face_heading* headings = df_view_faces_headings(&hcount);
	cells = df_view_faces_cells(&ccount);
	df_expect_bool_eq(t, true,
	                  hcount == 2 && dd_string_eq(dd_string_cstr(headings[0].text), df_tt(DF_T_FACES_CONFIRMED)) &&
	                      dd_string_eq(dd_string_cstr(headings[1].text), df_tt(DF_T_FACES_SUGGESTED_OTHER)) &&
	                      headings[1].before == 3 && cells[3].score > cells[4].score,
	                  "confirmed, then offers best match first", __FILE__, __LINE__);

	const int32_t c0 = 0;
	df_view_faces_select_cells(&fx->state, (dd_view_i32){&c0, 1});
	/* A confirmed name can be taken off, which leaves no word against the person, and comes back with Undo. */
	DD_EXPECT(t, df_view_faces_can_clear_name(&fx->state));
	cells = df_view_faces_cells(&ccount);
	const dd_string named_path = df_intern(cells[0].shown.path);
	for (int undone = 0; undone < 2; ++undone)
	{
		if (undone == 0)
		{
			df_view_faces_clear_name(&fx->state);
			DD_EXPECT(t, txt_contains(df_view_faces_undo_detail(), df_tt(DF_T_COMMAND_FACE_CLEAR_NAME)));
		}
		else
		{
			df_view_faces_undo_placement(&fx->state);
		}
		df_array marks;
		df_array_init(&marks, sizeof(df_face_mark));
		(void)df_face_book_marks(book, named_path, &marks);
		uint32_t named = 0;
		uint32_t against = 0;
		for (size_t i = 0; i < marks.count; ++i)
		{
			df_face_mark* m = (df_face_mark*)df_array_at(&marks, i);
			named += m->person != 0 ? 1u : 0u;
			against += (uint32_t)m->rejected.count;
			df_face_mark_free(m);
		}
		df_array_free(&marks);
		df_expect_u32_eq(t, 0, named, "nobody's", __FILE__, __LINE__);
		df_expect_u32_eq(t, 0, against, "and never said not to be them", __FILE__, __LINE__);
	}
	df_view_faces_select_cells(&fx->state, (dd_view_i32){&c0, 1});
	const int32_t suggested_cell = 3;
	df_view_faces_select_cells(&fx->state, (dd_view_i32){&suggested_cell, 1});
	DD_EXPECT(t, !df_view_faces_can_clear_name(&fx->state));
	df_view_faces_select_cells(&fx->state, (dd_view_i32){&c0, 1});

	const df_face_suggestion_action corners[2] = {DF_SUGGESTION_ACTION_REJECT, DF_SUGGESTION_ACTION_CONFIRM};
	for (size_t ci = 0; ci < 2; ++ci)
	{
		const bool confirm = corners[ci] == DF_SUGGESTION_ACTION_CONFIRM;
		const int32_t idx = faces_view_fixture_cell_of(3);
		cells = df_view_faces_cells(&ccount);
		const df_faces_shown target = cells[idx].shown;
		df_view_faces_review_suggestion(&fx->state, idx, &target, df_cs("Ann Lane"), corners[ci]);

		df_array marks;
		df_array_init(&marks, sizeof(df_face_mark));
		(void)df_face_book_marks(book, df_face_store_run_of_face(store, 3)->path, &marks);
		const df_face_mark* mk = marks.count == 1 ? (const df_face_mark*)df_array_at(&marks, 0) : NULL;
		df_expect_bool_eq(t, true,
		                  mk != NULL && (confirm ? mk->person == ann
		                                         : (mk->rejected.count == 1 &&
		                                            *(const uint32_t*)df_array_at(&mk->rejected, 0) == ann)),
		                  "the corner applies the indicated decision", __FILE__, __LINE__);
		for (size_t i = 0; i < marks.count; ++i)
		{
			df_face_mark_free((df_face_mark*)df_array_at(&marks, i));
		}
		df_array_free(&marks);

		df_array sel;
		df_array_init(&sel, sizeof(int32_t));
		(void)df_view_faces_selected_cells(&sel);
		df_expect_bool_eq(t, true, i32_array_eq(&sel, &c0, 1) && df_view_faces_can_undo_placement(&fx->state),
		                  "unrelated selection survives hover review", __FILE__, __LINE__);
		df_array_free(&sel);
		df_expect_bool_eq(t, true, !txt_contains(df_view_faces_status(), df_cs("\n")),
		                  "only the receipt is shown", __FILE__, __LINE__);

		const dd_string detail = df_view_faces_undo_detail();
		df_expect_bool_eq(t, true,
		                  txt_contains(detail, confirm ? df_cs("Confirm Ann Lane") : df_cs("Not Ann Lane")) &&
		                      txt_contains(detail, df_cs("portrait-3.jpg")),
		                  "Undo identifies the exact edit and photo", __FILE__, __LINE__);
		df_view_faces_undo_placement(&fx->state);
		df_array_init(&marks, sizeof(df_face_mark));
		(void)df_face_book_marks(book, df_face_store_run_of_face(store, 3)->path, &marks);
		df_expect_bool_eq(t, true, marks.count == 0, "the hover edit is reversible", __FILE__, __LINE__);
		df_array_free(&marks);
		df_view_faces_layout_for_tests(&fx->state, (ld_size){1200, 900});
	}

	{
		const int32_t idx3 = faces_view_fixture_cell_of(3);
		const ld_rectf cb = df_view_faces_cell_bounds(idx3);
		const ld_rectf nb = df_view_faces_suggestion_button_bounds(idx3, DF_SUGGESTION_ACTION_NAME);
		const ld_rectf conf_b = df_view_faces_suggestion_button_bounds(idx3, DF_SUGGESTION_ACTION_CONFIRM);
		const ld_rectf rej_b = df_view_faces_suggestion_button_bounds(idx3, DF_SUGGESTION_ACTION_REJECT);
		const bool no_overlap_c = nb.x + nb.width <= conf_b.x || conf_b.x + conf_b.width <= nb.x ||
		                          nb.y + nb.height <= conf_b.y || conf_b.y + conf_b.height <= nb.y;
		const bool no_overlap_r = nb.x + nb.width <= rej_b.x || rej_b.x + rej_b.width <= nb.x ||
		                          nb.y + nb.height <= rej_b.y || rej_b.y + rej_b.height <= nb.y;
		const bool inside = nb.x >= cb.x && nb.y >= cb.y && nb.x + nb.width <= cb.x + cb.width &&
		                    nb.y + nb.height <= cb.y + cb.height;
		df_expect_bool_eq(t, true, no_overlap_c && no_overlap_r && inside,
		                  "naming as someone else has a corner of the face's own", __FILE__, __LINE__);
		df_expect_bool_eq(t, true, conf_b.x + conf_b.width * 2.0f <= rej_b.x,
		                  "Confirm is at the left and Not at the right, so neither is pressed for the other", __FILE__,
		                  __LINE__);

		cells = df_view_faces_cells(&ccount);
		const df_faces_shown target = cells[idx3].shown;
		df_view_faces_review_suggestion(&fx->state, idx3, &target, df_cs("Ann Lane"), DF_SUGGESTION_ACTION_NAME);
		df_array marks;
		df_array_init(&marks, sizeof(df_face_mark));
		(void)df_face_book_marks(book, df_face_store_run_of_face(store, 3)->path, &marks);
		df_array sel;
		df_array_init(&sel, sizeof(int32_t));
		(void)df_view_faces_selected_cells(&sel);
		df_expect_bool_eq(t, true, marks.count == 0 && i32_array_eq(&sel, &c0, 1),
		                  "with no window to ask the name in, it changes nothing", __FILE__, __LINE__);
		df_array_free(&sel);
		df_array_free(&marks);
	}

	df_view_faces_click_cell_for_tests(&fx->state, 2, false, true);
	df_view_faces_key_down_for_tests(&fx->state, UI_KEY_RIGHT, UI_MOD_CTRL | UI_MOD_SHIFT);
	{
		df_array sel;
		df_array_init(&sel, sizeof(int32_t));
		(void)df_view_faces_selected_cells(&sel);
		const int32_t exp_cs[3] = {0, 2, 3};
		df_expect_bool_eq(t, true, i32_array_eq(&sel, exp_cs, 3),
		                  "Ctrl+Shift adds the range from the anchor", __FILE__, __LINE__);
		df_view_faces_model_arrived_for_tests(&fx->state, model);
		df_view_faces_layout_for_tests(&fx->state, (ld_size){1200, 900});
		(void)df_view_faces_selected_cells(&sel);
		df_expect_bool_eq(t, true, i32_array_eq(&sel, exp_cs, 3) && df_view_faces_focus_cell() == 3,
		                  "model replacement preserves the exact face selection and cursor", __FILE__, __LINE__);
		df_array_free(&sel);
	}

	const int32_t c3 = faces_view_fixture_cell_of(3);
	df_view_faces_select_cells(&fx->state, (dd_view_i32){&c3, 1});
	df_expect_bool_eq(t, true,
	                  dd_string_eq(df_view_faces_confirm_text(), df_cs("Confirm Ann Lane")) &&
	                      dd_string_eq(df_view_faces_remove_text(), df_cs("Not Ann Lane")),
	                  "both review decisions name the actual person", __FILE__, __LINE__);

	df_view_faces_reject(&fx->state);
	df_array rejected;
	df_array_init(&rejected, sizeof(df_face_mark));
	(void)df_face_book_marks(book, df_face_store_run_of_face(store, 3)->path, &rejected);
	df_expect_bool_eq(t, true,
	                  rejected.count == 1 &&
	                      ((const df_face_mark*)df_array_at(&rejected, 0))->rejected.count == 1 &&
	                      *(const uint32_t*)df_array_at(&((const df_face_mark*)df_array_at(&rejected, 0))->rejected,
	                                                    0) == ann &&
	                      !df_face_mark_is_hidden((const df_face_mark*)df_array_at(&rejected, 0)),
	                  "Delete rejects just this person, without hiding the face", __FILE__, __LINE__);
	for (size_t i = 0; i < rejected.count; ++i)
	{
		df_face_mark_free((df_face_mark*)df_array_at(&rejected, i));
	}
	df_array_free(&rejected);

	cells = df_view_faces_cells(&ccount);
	uint8_t pdbuf[DF_NAME_CAP];
	df_expect_bool_eq(t, true,
	                  ccount == 4 && dd_string_eq(df_view_faces_placement_destination(&fx->state,
	                                                                                  dd_slice_of(pdbuf, sizeof pdbuf)),
	                                              df_tt(DF_T_UNKNOWN)),
	                  "rejection removes the offer immediately and links to Unknown", __FILE__, __LINE__);

	df_view_faces_undo_placement(&fx->state);
	df_view_faces_click_heading_for_tests(&fx->state, 1);
	{
		df_array sel;
		df_array_init(&sel, sizeof(int32_t));
		(void)df_view_faces_selected_cells(&sel);
		df_expect_size_eq(t, 2, sel.count, "clicking Suggested selects only that review queue", __FILE__, __LINE__);
		df_array_free(&sel);
	}
	df_view_faces_confirm(&fx->state);
	headings = df_view_faces_headings(&hcount);
	cells = df_view_faces_cells(&ccount);
	df_expect_bool_eq(t, true, hcount == 1 && ccount == 5 && df_view_faces_can_undo_placement(&fx->state),
	                  "one atomic confirmation for both selected suggestions", __FILE__, __LINE__);

	df_view_faces_undo_placement(&fx->state);
	const int32_t unk_row = find_row_by_title(df_tt(DF_T_UNKNOWN));
	df_view_faces_select_rows(&fx->state, (dd_view_i32){&unk_row, 1});
	const int32_t c5_2 = faces_view_fixture_cell_of(5);
	df_view_faces_select_cells(&fx->state, (dd_view_i32){&c5_2, 1});
	df_view_faces_hide(&fx->state, true);
	df_view_faces_follow_placement(&fx->state);
	cells = df_view_faces_cells(&ccount);
	df_expect_bool_eq(t, true,
	                  dd_string_eq(df_view_faces_faces_title(), df_tt(DF_T_FACES_HIDDEN_SECTION)) && ccount == 1,
	                  "Hidden is a singleton destination for individual faces", __FILE__, __LINE__);

	df_view_faces_select_cells(&fx->state, (dd_view_i32){&c0, 1});
	df_expect_bool_eq(t, true,
	                  df_view_faces_can_name_faces(&fx->state) && df_view_faces_can_show_again(&fx->state) &&
	                      !df_view_faces_can_hide(&fx->state),
	                  "hidden can be named or shown", __FILE__, __LINE__);

	df_view_faces_move_cells_to_name(&fx->state, (dd_view_i32){&c0, 1}, df_cs("Jean Lake"));
	df_array jmarks;
	df_array_init(&jmarks, sizeof(df_face_mark));
	(void)df_face_book_marks(book, df_face_store_run_of_face(store, 5)->path, &jmarks);
	const df_roster* roster = df_face_book_people(book);
	const df_kept_person* jean = df_roster_named(roster, df_cs("Jean Lake"));
	df_expect_bool_eq(t, true,
	                  jmarks.count == 1 && jean != NULL &&
	                      ((const df_face_mark*)df_array_at(&jmarks, 0))->person == jean->id &&
	                      !df_face_mark_is_hidden((const df_face_mark*)df_array_at(&jmarks, 0)),
	                  "naming a hidden face unhides it", __FILE__, __LINE__);
	{
		df_array m3;
		df_array m4;
		df_array_init(&m3, sizeof(df_face_mark));
		df_array_init(&m4, sizeof(df_face_mark));
		(void)df_face_book_marks(book, df_face_store_run_of_face(store, 3)->path, &m3);
		(void)df_face_book_marks(book, df_face_store_run_of_face(store, 4)->path, &m4);
		df_expect_bool_eq(t, true, m3.count == 0 && m4.count == 0, "no neighbor has been assigned", __FILE__,
		                  __LINE__);
		df_array_free(&m3);
		df_array_free(&m4);
	}
	df_roster_release(roster);
	for (size_t i = 0; i < jmarks.count; ++i)
	{
		df_face_mark_free((df_face_mark*)df_array_at(&jmarks, i));
	}
	df_array_free(&jmarks);

	df_view_faces_undo_placement(&fx->state);
	roster = df_face_book_people(book);
	cells = df_view_faces_cells(&ccount);
	df_array_init(&jmarks, sizeof(df_face_mark));
	(void)df_face_book_marks(book, df_face_store_run_of_face(store, 5)->path, &jmarks);
	df_expect_bool_eq(t, true,
	                  df_roster_named(roster, df_cs("Jean Lake")) == NULL && ccount == 1 && jmarks.count == 1 &&
	                      df_face_mark_is_hidden((const df_face_mark*)df_array_at(&jmarks, 0)),
	                  "undo recovers hidden state and roster", __FILE__, __LINE__);
	df_roster_release(roster);
	for (size_t i = 0; i < jmarks.count; ++i)
	{
		df_face_mark_free((df_face_mark*)df_array_at(&jmarks, i));
	}
	df_array_free(&jmarks);

	df_view_faces_select_cells(&fx->state, (dd_view_i32){&c0, 1});
	df_view_faces_hide(&fx->state, false);
	df_view_faces_select_rows(&fx->state, (dd_view_i32){&unk_row, 1});
	cells = df_view_faces_cells(&ccount);
	df_expect_size_eq(t, 1, ccount, "Show returns the unmatched face to Unknown, not its suggested neighbors",
	                  __FILE__, __LINE__);

	const int32_t c5_3 = faces_view_fixture_cell_of(5);
	df_view_faces_move_cells_to_name(&fx->state, (dd_view_i32){&c5_3, 1}, df_cs("Ann Lane"));
	(void)df_face_book_rename(book, ann, df_cs("Ann Moon"), false);
	df_view_faces_filter_people(&fx->state, df_cs("does not match"));
	df_expect_bool_eq(t, true,
	                  !df_view_faces_can_undo_placement(&fx->state) &&
	                      dd_string_eq(df_view_faces_placement_destination(&fx->state, dd_slice_of(pdbuf, sizeof pdbuf)),
	                                   df_cs("Ann Lane")),
	                  "subsequent edits expire Undo, not the stable destination", __FILE__, __LINE__);
	df_view_faces_follow_placement(&fx->state);
	df_expect_bool_eq(t, true,
	                  df_view_faces_filter_text().len == 0 &&
	                      dd_string_eq(df_view_faces_faces_title(), df_cs("Ann Moon")),
	                  "follow reveals the renamed person rather than matching the old text", __FILE__, __LINE__);

	df_shared_release(&model->shared);
	df_array_free(&p.confirmed);
	df_array_free(&p.suggested);
	df_array_free(&p.samples);
	df_array_free(&p.positive);
	df_array_free(&p.negative);
	df_array_free(&o->people);
	df_array_free(&o->unknown);
	df_array_free(&o->hidden);
	df_array_free(&o->not_faces);
	df_array_free(&o->unknown_by_similarity);
	df_array_free(&o->unknown_runs);
	df_array_free(&o->probably_not_faces);
	df_array_free(&o->members);
	df_hash_free(&o->members_by_face);
	df_array_free(&o->ruled_out);
	df_hash_free(&o->ruled_out_by_face);
	df_array_free(&o->picture_people);
	df_hash_free(&o->picture_people_by_path);
	df_array_free(&o->contradicted);
	df_hash_free(&o->contradicted_by_path);
	df_array_free(&o->count_adjustments);
	df_hash_free(&o->count_adjustments_by_name);
	df_face_store_release(o->store);
	df_shared_release(&o->shared);
	df_face_store_release(store);
	df_view_faces_reset();
	df_test_fixture_destroy(fx);
}

static void should_keep_faces_scrolled_at_suggested_after_review(dd_test* t)
{
	df_test_fixture* fx = df_test_fixture_create(t, DF_ASYNC_DEFERRED);
	df_face_book* book = &fx->index.faces->book;
	const uint32_t ann = df_face_book_create(book, df_cs("Ann"));
	const int32_t saved_tile = df_setting()->faces.tile_size;
	df_setting()->faces.tile_size = 104;

	df_face_store* store = df_face_store_create();
	for (uint32_t i = 0; i < 80; ++i)
	{
		uint8_t nbuf[32];
		const int len = snprintf((char*)nbuf, sizeof nbuf, "portrait-%u.jpg", i);
		const df_faces_vector v = axis_vector(1, 0.02f, (int32_t)i);
		df_faces_record record;
		df_faces_record_init(&record);
		record.model = df_faces_model_id();
		df_faces_found_face ff = face_like(&v, (df_rectd){0.1, 0.2, 0.2, 0.3}, true);
		(void)df_array_append(&record.faces, dd_view_of(&ff, sizeof ff));
		df_face_store_add(store, recognition_path((dd_string){nbuf, len > 0 ? (size_t)len : 0}), &record);
		df_faces_record_free(&record);
	}
	df_face_store_publish(store);

	/* Synthetic overview (12, 64). */
	df_overview* ov1 = (df_overview*)df_shared_alloc(sizeof(df_overview), DF_SHARED_FACE_OVERVIEW, NULL);
	ov1->store = df_face_store_retain(store);
	ov1->book_generation = df_face_book_generation(book);
	df_array_init(&ov1->people, sizeof(df_face_person));
	df_array_init(&ov1->unknown, sizeof(uint32_t));
	df_array_init(&ov1->hidden, sizeof(uint32_t));
	df_array_init(&ov1->not_faces, sizeof(uint32_t));
	df_array_init(&ov1->unknown_by_similarity, sizeof(uint32_t));
	df_array_init(&ov1->unknown_runs, sizeof(uint32_t));
	df_array_init(&ov1->probably_not_faces, sizeof(uint32_t));
	df_array_init(&ov1->members, sizeof(df_face_membership));
	df_hash_init(&ov1->members_by_face);
	df_array_init(&ov1->ruled_out, sizeof(df_face_ruled_out));
	df_hash_init(&ov1->ruled_out_by_face);
	df_array_init(&ov1->picture_people, sizeof(df_picture_people_entry));
	df_hash_init(&ov1->picture_people_by_path);
	df_array_init(&ov1->contradicted, sizeof(df_contradicted_entry));
	df_hash_init(&ov1->contradicted_by_path);
	df_array_init(&ov1->count_adjustments, sizeof(df_count_adjustment));
	df_hash_init(&ov1->count_adjustments_by_name);

	df_face_person p1;
	memset(&p1, 0, sizeof p1);
	p1.id = ann;
	p1.name = df_intern(df_cs("Ann"));
	df_array_init(&p1.confirmed, sizeof(df_person_member));
	df_array_init(&p1.suggested, sizeof(df_person_member));
	df_array_init(&p1.samples, sizeof(uint32_t));
	df_array_init(&p1.positive, sizeof(df_face_exemplar));
	df_array_init(&p1.negative, sizeof(df_face_exemplar));
	for (uint32_t i = 0; i < 64; ++i)
	{
		const bool held = i < 12;
		df_array* list = held ? &p1.confirmed : &p1.suggested;
		const df_face_membership mem = {i, 0, (uint32_t)list->count, held};
		(void)df_hash_put(&ov1->members_by_face, (uint64_t)i + 1u, ov1->members.count);
		(void)df_array_append(&ov1->members, dd_view_of(&mem, sizeof mem));
		const df_person_member pm = {i, 1.0f - (float)i / 100.0f, held ? DF_MEMBER_CONFIRMED : DF_MEMBER_SUGGESTED};
		(void)df_array_append(list, dd_view_of(&pm, sizeof pm));
	}
	(void)df_array_append(&ov1->people, dd_view_of(&p1, sizeof p1));

	const df_faces_view_model* m1 = make_test_view_model(store, ov1);
	df_view_faces_model_arrived_for_tests(&fx->state, m1);
	const int32_t r2 = 2;
	df_view_faces_select_rows(&fx->state, (dd_view_i32){&r2, 1});
	df_view_faces_layout_for_tests(&fx->state, (ld_size){720, 440});

	size_t hcount = 0;
	const df_face_heading* headings = df_view_faces_headings(&hcount);
	df_expect_size_eq(t, 2, hcount, "the person has confirmed and suggested faces", __FILE__, __LINE__);

	const int32_t heading_top = (int32_t)headings[hcount - 1].bounds.y;
	df_expect_bool_eq(t, true, df_view_faces_wheel_for_tests(&fx->state, 20 - heading_top),
	                  "Suggested can be brought near the top of the pane", __FILE__, __LINE__);
	headings = df_view_faces_headings(&hcount);
	const int32_t y = (int32_t)headings[hcount - 1].bounds.y - df_view_faces_scroll_y_for_tests();
	df_expect_i32_eq(t, 20, y, "the heading starts in view", __FILE__, __LINE__);
	const int32_t c12_15[4] = {12, 13, 14, 15};
	df_view_faces_select_cells(&fx->state, (dd_view_i32){c12_15, 4});
	df_view_faces_confirm(&fx->state);
	df_view_faces_layout_for_tests(&fx->state, (ld_size){720, 440});
	headings = df_view_faces_headings(&hcount);
	df_expect_size_eq(t, 16, headings[hcount - 1].before, "confirmation adds a row above Suggested", __FILE__,
	                  __LINE__);
	df_expect_bool_eq(t, true, (int32_t)headings[hcount - 1].bounds.y > heading_top,
	                  "the header's content position really changed", __FILE__, __LINE__);
	df_expect_i32_eq(t, y, (int32_t)headings[hcount - 1].bounds.y - df_view_faces_scroll_y_for_tests(),
	                 "the header's screen position survives even though the cursor moved above it", __FILE__, __LINE__);

	/* Synthetic overview (16, 80). */
	df_overview* ov2 = (df_overview*)df_shared_alloc(sizeof(df_overview), DF_SHARED_FACE_OVERVIEW, NULL);
	ov2->store = df_face_store_retain(store);
	ov2->book_generation = df_face_book_generation(book);
	df_array_init(&ov2->people, sizeof(df_face_person));
	df_array_init(&ov2->unknown, sizeof(uint32_t));
	df_array_init(&ov2->hidden, sizeof(uint32_t));
	df_array_init(&ov2->not_faces, sizeof(uint32_t));
	df_array_init(&ov2->unknown_by_similarity, sizeof(uint32_t));
	df_array_init(&ov2->unknown_runs, sizeof(uint32_t));
	df_array_init(&ov2->probably_not_faces, sizeof(uint32_t));
	df_array_init(&ov2->members, sizeof(df_face_membership));
	df_hash_init(&ov2->members_by_face);
	df_array_init(&ov2->ruled_out, sizeof(df_face_ruled_out));
	df_hash_init(&ov2->ruled_out_by_face);
	df_array_init(&ov2->picture_people, sizeof(df_picture_people_entry));
	df_hash_init(&ov2->picture_people_by_path);
	df_array_init(&ov2->contradicted, sizeof(df_contradicted_entry));
	df_hash_init(&ov2->contradicted_by_path);
	df_array_init(&ov2->count_adjustments, sizeof(df_count_adjustment));
	df_hash_init(&ov2->count_adjustments_by_name);

	df_face_person p2;
	memset(&p2, 0, sizeof p2);
	p2.id = ann;
	p2.name = df_intern(df_cs("Ann"));
	df_array_init(&p2.confirmed, sizeof(df_person_member));
	df_array_init(&p2.suggested, sizeof(df_person_member));
	df_array_init(&p2.samples, sizeof(uint32_t));
	df_array_init(&p2.positive, sizeof(df_face_exemplar));
	df_array_init(&p2.negative, sizeof(df_face_exemplar));
	for (uint32_t i = 0; i < 80; ++i)
	{
		const bool held = i < 16;
		df_array* list = held ? &p2.confirmed : &p2.suggested;
		const df_face_membership mem = {i, 0, (uint32_t)list->count, held};
		(void)df_hash_put(&ov2->members_by_face, (uint64_t)i + 1u, ov2->members.count);
		(void)df_array_append(&ov2->members, dd_view_of(&mem, sizeof mem));
		const df_person_member pm = {i, 1.0f - (float)i / 100.0f, held ? DF_MEMBER_CONFIRMED : DF_MEMBER_SUGGESTED};
		(void)df_array_append(list, dd_view_of(&pm, sizeof pm));
	}
	(void)df_array_append(&ov2->people, dd_view_of(&p2, sizeof p2));

	const df_faces_view_model* m2 = make_test_view_model(store, ov2);
	df_view_faces_model_arrived_for_tests(&fx->state, m2);
	df_view_faces_layout_for_tests(&fx->state, (ld_size){720, 440});
	size_t ccount = 0;
	(void)df_view_faces_cells(&ccount);
	df_expect_size_eq(t, 80, ccount, "the refreshed overview adds new suggestions", __FILE__, __LINE__);
	headings = df_view_faces_headings(&hcount);
	df_expect_i32_eq(t, y, (int32_t)headings[hcount - 1].bounds.y - df_view_faces_scroll_y_for_tests(),
	                 "the new suggestions don't move the heading either", __FILE__, __LINE__);

	const int32_t r0 = 0;
	df_view_faces_select_rows(&fx->state, (dd_view_i32){&r0, 1});
	df_view_faces_layout_for_tests(&fx->state, (ld_size){720, 440});
	df_expect_i32_eq(t, 0, df_view_faces_scroll_y_for_tests(), "switching to another page starts at its top",
	                 __FILE__, __LINE__);

	df_shared_release(&m2->shared);
	df_array_free(&p2.confirmed);
	df_array_free(&p2.suggested);
	df_array_free(&p2.samples);
	df_array_free(&p2.positive);
	df_array_free(&p2.negative);
	df_array_free(&ov2->people);
	df_array_free(&ov2->unknown);
	df_array_free(&ov2->hidden);
	df_array_free(&ov2->not_faces);
	df_array_free(&ov2->unknown_by_similarity);
	df_array_free(&ov2->unknown_runs);
	df_array_free(&ov2->probably_not_faces);
	df_array_free(&ov2->members);
	df_hash_free(&ov2->members_by_face);
	df_array_free(&ov2->ruled_out);
	df_hash_free(&ov2->ruled_out_by_face);
	df_array_free(&ov2->picture_people);
	df_hash_free(&ov2->picture_people_by_path);
	df_array_free(&ov2->contradicted);
	df_hash_free(&ov2->contradicted_by_path);
	df_array_free(&ov2->count_adjustments);
	df_hash_free(&ov2->count_adjustments_by_name);
	df_face_store_release(ov2->store);
	df_shared_release(&ov2->shared);

	df_shared_release(&m1->shared);
	df_array_free(&p1.confirmed);
	df_array_free(&p1.suggested);
	df_array_free(&p1.samples);
	df_array_free(&p1.positive);
	df_array_free(&p1.negative);
	df_array_free(&ov1->people);
	df_array_free(&ov1->unknown);
	df_array_free(&ov1->hidden);
	df_array_free(&ov1->not_faces);
	df_array_free(&ov1->unknown_by_similarity);
	df_array_free(&ov1->unknown_runs);
	df_array_free(&ov1->probably_not_faces);
	df_array_free(&ov1->members);
	df_hash_free(&ov1->members_by_face);
	df_array_free(&ov1->ruled_out);
	df_hash_free(&ov1->ruled_out_by_face);
	df_array_free(&ov1->picture_people);
	df_hash_free(&ov1->picture_people_by_path);
	df_array_free(&ov1->contradicted);
	df_hash_free(&ov1->contradicted_by_path);
	df_array_free(&ov1->count_adjustments);
	df_hash_free(&ov1->count_adjustments_by_name);
	df_face_store_release(ov1->store);
	df_shared_release(&ov1->shared);
	df_face_store_release(store);
	df_setting()->faces.tile_size = saved_tile;
	df_view_faces_reset();
	df_test_fixture_destroy(fx);
}

static df_overview* make_unknown_overview(const df_face_store* store, uint64_t book_gen,
                                          const uint32_t* const* runs, const uint32_t* run_lens, size_t run_count,
                                          const uint32_t* alone, size_t alone_count)
{
	df_overview* ov = (df_overview*)df_shared_alloc(sizeof(df_overview), DF_SHARED_FACE_OVERVIEW, NULL);
	ov->store = df_face_store_retain(store);
	ov->book_generation = book_gen;
	df_array_init(&ov->people, sizeof(df_face_person));
	df_array_init(&ov->unknown, sizeof(uint32_t));
	df_array_init(&ov->hidden, sizeof(uint32_t));
	df_array_init(&ov->not_faces, sizeof(uint32_t));
	df_array_init(&ov->unknown_by_similarity, sizeof(uint32_t));
	df_array_init(&ov->unknown_runs, sizeof(uint32_t));
	df_array_init(&ov->probably_not_faces, sizeof(uint32_t));
	df_array_init(&ov->members, sizeof(df_face_membership));
	df_hash_init(&ov->members_by_face);
	df_array_init(&ov->ruled_out, sizeof(df_face_ruled_out));
	df_hash_init(&ov->ruled_out_by_face);
	df_array_init(&ov->picture_people, sizeof(df_picture_people_entry));
	df_hash_init(&ov->picture_people_by_path);
	df_array_init(&ov->contradicted, sizeof(df_contradicted_entry));
	df_hash_init(&ov->contradicted_by_path);
	df_array_init(&ov->count_adjustments, sizeof(df_count_adjustment));
	df_hash_init(&ov->count_adjustments_by_name);

	for (size_t r = 0; r < run_count; ++r)
	{
		(void)df_array_append(&ov->unknown_runs, dd_view_of(&run_lens[r], sizeof(uint32_t)));
		for (uint32_t i = 0; i < run_lens[r]; ++i)
		{
			(void)df_array_append(&ov->unknown_by_similarity, dd_view_of(&runs[r][i], sizeof(uint32_t)));
		}
	}
	for (size_t i = 0; i < alone_count; ++i)
	{
		(void)df_array_append(&ov->unknown_by_similarity, dd_view_of(&alone[i], sizeof(uint32_t)));
	}
	ov->unclear_from = ov->unknown_by_similarity.count;
	(void)df_array_copy(&ov->unknown, &ov->unknown_by_similarity);
	return ov;
}

static void free_synthetic_overview(df_overview* ov)
{
	df_array_free(&ov->people);
	df_array_free(&ov->unknown);
	df_array_free(&ov->hidden);
	df_array_free(&ov->not_faces);
	df_array_free(&ov->unknown_by_similarity);
	df_array_free(&ov->unknown_runs);
	df_array_free(&ov->probably_not_faces);
	df_array_free(&ov->members);
	df_hash_free(&ov->members_by_face);
	df_array_free(&ov->ruled_out);
	df_hash_free(&ov->ruled_out_by_face);
	df_array_free(&ov->picture_people);
	df_hash_free(&ov->picture_people_by_path);
	df_array_free(&ov->contradicted);
	df_hash_free(&ov->contradicted_by_path);
	df_array_free(&ov->count_adjustments);
	df_hash_free(&ov->count_adjustments_by_name);
	df_face_store_release(ov->store);
	df_shared_release(&ov->shared);
}

static const df_face_heading* find_heading_by_key(dd_string key)
{
	size_t hcount = 0;
	const df_face_heading* headings = df_view_faces_headings(&hcount);
	for (size_t i = 0; i < hcount; ++i)
	{
		if (dd_string_eq(headings[i].key, key))
		{
			return &headings[i];
		}
	}
	return NULL;
}

// docs/faces.md#91-people: naming faces in Unknown closes the list up below the top of the page rather than moving what
// is above them; the overview that follows, its runs re-formed as the name took lookalikes as suggestions, keeps the
// runs in the order they were shown, each under its heading; and choosing Unknown again sorts them afresh.
static void should_keep_unknown_in_place_as_its_faces_are_named(dd_test* t)
{
	df_test_fixture* fx = df_test_fixture_create(t, DF_ASYNC_DEFERRED);
	df_face_book* book = &fx->index.faces->book;
	const int32_t saved_tile = df_setting()->faces.tile_size;
	const int32_t saved_width = df_setting()->faces.groups_width;
	df_setting()->faces.tile_size = 104;
	df_setting()->faces.groups_width = 200;

	df_face_store* store = df_face_store_create();
	for (uint32_t i = 0; i < 40; ++i)
	{
		uint8_t nbuf[32];
		const int len = snprintf((char*)nbuf, sizeof nbuf, "face-%u.jpg", i);
		const df_faces_vector v = axis_vector((int32_t)i, 0.02f, (int32_t)i);
		df_faces_record record;
		df_faces_record_init(&record);
		record.model = df_faces_model_id();
		df_faces_found_face ff = face_like(&v, (df_rectd){0.1, 0.2, 0.2, 0.3}, true);
		(void)df_array_append(&record.faces, dd_view_of(&ff, sizeof ff));
		df_face_store_add(store, recognition_path((dd_string){nbuf, len > 0 ? (size_t)len : 0}), &record);
		df_faces_record_free(&record);
	}
	df_face_store_publish(store);

	uint32_t seq[40];
	for (uint32_t i = 0; i < 40; ++i)
	{
		seq[i] = i;
	}
	const uint32_t* runs1[4] = {&seq[0], &seq[10], &seq[19], &seq[24]};
	const uint32_t rlen1[4] = {10, 9, 5, 3};
	df_overview* ov1 = make_unknown_overview(store, df_face_book_generation(book), runs1, rlen1, 4, &seq[27], 13);
	const df_faces_view_model* m1 = make_test_view_model(store, ov1);
	df_view_faces_model_arrived_for_tests(&fx->state, m1);
	df_view_faces_layout_for_tests(&fx->state, (ld_size){720, 640});

	size_t hcount = 0;
	const df_face_heading* headings = df_view_faces_headings(&hcount);
	df_expect_bool_eq(t, true,
	                  hcount == 5 && dd_string_eq(headings[0].key, df_cs("run:0")) &&
	                      dd_string_eq(headings[1].key, df_cs("run:10")) &&
	                      dd_string_eq(headings[2].key, df_cs("run:19")) &&
	                      dd_string_eq(headings[3].key, df_cs("run:24")) &&
	                      dd_string_eq(headings[4].key, df_cs("other")),
	                  "Unknown lists its runs largest first, then the faces alone", __FILE__, __LINE__);

	const df_face_heading* h10 = find_heading_by_key(df_cs("run:10"));
	df_expect_bool_eq(t, true, h10 != NULL, "run:10 heading exists", __FILE__, __LINE__);
	if (h10 != NULL)
	{
		df_expect_bool_eq(t, true, df_view_faces_wheel_for_tests(&fx->state, -(int32_t)h10->bounds.y),
		                  "the second run can be brought to the top of the page", __FILE__, __LINE__);
		h10 = find_heading_by_key(df_cs("run:10"));
		df_expect_i32_eq(t, 0, (int32_t)h10->bounds.y - df_view_faces_scroll_y_for_tests(),
		                 "its heading starts the page", __FILE__, __LINE__);
		const df_face_heading* h19 = find_heading_by_key(df_cs("run:19"));
		const int32_t next_y = h19 != NULL ? (int32_t)h19->bounds.y - df_view_faces_scroll_y_for_tests() : -1;
		const size_t first = h10->before;
		size_t ccount = 0;
		const df_face_cell* cells = df_view_faces_cells(&ccount);
		int32_t first_row[16];
		size_t first_row_count = 0;
		for (size_t i = first; i < ccount && cells[i].bounds.y == cells[first].bounds.y && first_row_count < 16; ++i)
		{
			first_row[first_row_count++] = (int32_t)i;
		}
		df_expect_bool_eq(t, true, first_row_count > 1 && first_row_count < 9 && next_y > 0 && next_y < 640,
		                  "the run fills more than a row, and the next run's heading is in view", __FILE__, __LINE__);
		df_view_faces_move_cells_to_name(&fx->state, (dd_view_i32){first_row, first_row_count}, df_cs("Bea"));
		df_view_faces_layout_for_tests(&fx->state, (ld_size){720, 640});
		h10 = find_heading_by_key(df_cs("run:10"));
		h19 = find_heading_by_key(df_cs("run:19"));
		df_expect_bool_eq(t, true, h10 != NULL && (int32_t)h10->bounds.y - df_view_faces_scroll_y_for_tests() == 0,
		                  "naming the faces at the top of the page leaves the run they were in where it was",
		                  __FILE__, __LINE__);
		df_expect_bool_eq(t, true, h19 != NULL && (int32_t)h19->bounds.y - df_view_faces_scroll_y_for_tests() < next_y,
		                  "and the runs below close up into the room they left", __FILE__, __LINE__);
	}

	const uint32_t* runs2[4] = {&seq[0], &seq[24], &seq[14], &seq[21]};
	const uint32_t rlen2[4] = {10, 9, 5, 3};
	df_overview* ov2 = make_unknown_overview(store, df_face_book_generation(book), runs2, rlen2, 4, &seq[33], 7);
	const df_faces_view_model* m2 = make_test_view_model(store, ov2);
	df_view_faces_model_arrived_for_tests(&fx->state, m2);
	df_view_faces_layout_for_tests(&fx->state, (ld_size){720, 640});
	headings = df_view_faces_headings(&hcount);
	df_expect_bool_eq(t, true,
	                  hcount == 5 && dd_string_eq(headings[0].key, df_cs("run:0")) &&
	                      dd_string_eq(headings[1].key, df_cs("run:10")) &&
	                      dd_string_eq(headings[2].key, df_cs("run:19")) &&
	                      dd_string_eq(headings[3].key, df_cs("run:24")) &&
	                      dd_string_eq(headings[4].key, df_cs("other")),
	                  "the runs keep the order they were shown in, and their headings, though their first faces left them",
	                  __FILE__, __LINE__);
	h10 = find_heading_by_key(df_cs("run:10"));
	df_expect_bool_eq(t, true, h10 != NULL && (int32_t)h10->bounds.y - df_view_faces_scroll_y_for_tests() == 0,
	                  "and the run at the top of the page stays there", __FILE__, __LINE__);

	const int32_t r0 = 0;
	df_view_faces_select_rows(&fx->state, (dd_view_i32){&r0, 1});
	df_view_faces_layout_for_tests(&fx->state, (ld_size){720, 640});
	headings = df_view_faces_headings(&hcount);
	df_expect_bool_eq(t, true, hcount == 5 && dd_string_eq(headings[1].key, df_cs("run:24")),
	                  "choosing Unknown again sorts it afresh, the largest runs first", __FILE__, __LINE__);

	df_shared_release(&m2->shared);
	free_synthetic_overview(ov2);
	df_shared_release(&m1->shared);
	free_synthetic_overview(ov1);
	df_face_store_release(store);
	df_setting()->faces.tile_size = saved_tile;
	df_setting()->faces.groups_width = saved_width;
	df_view_faces_reset();
	df_test_fixture_destroy(fx);
}

static void should_scroll_resize_and_mark_the_people_list(dd_test* t)
{
	df_test_fixture* fx = df_test_fixture_create(t, DF_ASYNC_DEFERRED);
	const int32_t saved = df_setting()->faces.groups_width;
	df_setting()->faces.groups_width = 200;

	df_faces_view_model* model = make_test_view_model(NULL, NULL);
	for (int32_t i = 0; i < 24; ++i)
	{
		uint8_t nbuf[32];
		const int len = snprintf((char*)nbuf, sizeof nbuf, "Person %d", i);
		df_faces_view_person p;
		memset(&p, 0, sizeof p);
		p.name = df_intern((dd_string){nbuf, len > 0 ? (size_t)len : 0});
		df_array_init(&p.named, sizeof(df_faces_shown));
		(void)df_array_append(&model->people, dd_view_of(&p, sizeof p));
	}
	df_view_faces_model_arrived_for_tests(&fx->state, model);
	df_shared_release(&model->shared);
	df_view_faces_layout_for_tests(&fx->state, (ld_size){800, 401});

	const int32_t sel[3] = {0, 11, 21};
	df_view_faces_select_rows(&fx->state, (dd_view_i32){sel, 3});
	df_array srows;
	df_array_init(&srows, sizeof(int32_t));
	(void)df_view_faces_selected_rows(&srows);
	df_expect_bool_eq(t, true, i32_array_eq(&srows, sel, 3), "people rows selected", __FILE__, __LINE__);
	df_array_free(&srows);

	df_view_faces_filter_people(&fx->state, df_cs("Person 21"));
	size_t rcount = 0;
	(void)df_view_faces_rows(&rcount);
	df_expect_bool_eq(t, true, find_row_by_title(df_cs("Person 21")) >= 0 && rcount == 3u,
	                  "filtering shows Person 21", __FILE__, __LINE__);
	df_view_faces_select_rows(&fx->state, (dd_view_i32){NULL, 0});
	df_array_init(&srows, sizeof(int32_t));
	(void)df_view_faces_selected_rows(&srows);
	df_expect_size_eq(t, 0, srows.count, "clearing the selection clears the marks", __FILE__, __LINE__);
	df_array_free(&srows);

	df_setting()->faces.groups_width = saved;
	df_view_faces_reset();
	df_test_fixture_destroy(fx);
}

// docs/faces.md#91-people: a name too long for the People list ends in an ellipsis, as a cell too narrow for its text
// does, rather than being cut with nothing to say so; one that fits is drawn whole.
static void should_end_a_name_too_long_for_the_people_list_in_an_ellipsis(dd_test* t)
{
	df_test_fixture* fx = df_test_fixture_create(t, DF_ASYNC_DEFERRED);
	const int32_t saved = df_setting()->faces.groups_width;
	df_setting()->faces.groups_width = 200;

	df_faces_view_model* model = make_test_view_model(NULL, NULL);
	const char* const pnames[2] = {"Maximiliana Konstantinopoulou-Papadopoulos", "Ann"};
	for (size_t i = 0; i < 2; ++i)
	{
		df_faces_view_person p;
		memset(&p, 0, sizeof p);
		p.name = df_intern(dd_string_cstr(pnames[i]));
		df_array_init(&p.named, sizeof(df_faces_shown));
		(void)df_array_append(&model->people, dd_view_of(&p, sizeof p));
	}
	df_view_faces_model_arrived_for_tests(&fx->state, model);
	df_shared_release(&model->shared);

	uint8_t drawn_long[DF_NAME_CAP];
	uint8_t drawn_short[DF_NAME_CAP];
	const bool ok = df_view_faces_render_people_for_tests(
		&fx->state, (ld_size){800, 400}, dd_slice_of(drawn_long, sizeof drawn_long),
		dd_slice_of(drawn_short, sizeof drawn_short));
	const dd_string sl = dd_string_cstr((const char*)drawn_long);
	const dd_string ss = dd_string_cstr((const char*)drawn_short);
	df_expect_bool_eq(t, true,
	                  ok && txt_str_starts(sl, df_cs("Maximiliana")) &&
	                      txt_str_ends(sl, df_cs("\xE2\x80\xA6")) &&
	                      sl.len < dd_string_cstr(pnames[0]).len,
	                  "the long name ends in an ellipsis within its line", __FILE__, __LINE__);
	df_expect_text_eq(t, df_cs("Ann"), ss, "a short name is drawn whole", __FILE__, __LINE__);

	df_setting()->faces.groups_width = saved;
	df_view_faces_reset();
	df_test_fixture_destroy(fx);
}

static bool write_picture_names(dd_string path, const df_metadata_edits* edits)
{
	df_files ff;
	(void)df_files_init(&ff);
	df_file_update_result result = df_files_update(&ff, path, path, edits, NULL, NULL, false, df_string_empty(),
	                                               df_string_empty(), NULL, NULL);
	const bool ok = !df_file_op_result_failed(&result.op);
	df_file_update_result_free(&result);
	df_files_free(&ff);
	return ok;
}

// docs/faces.md#92-faces: pointing at a face shows its whole picture, and when and where the picture was taken - which
// tell who a face is as often as the face does.
static void should_say_when_and_where_a_faces_picture_was_taken(dd_test* t)
{
	struct
	{
		uint8_t fbuf[DF_PATH_CAP];
		uint8_t pbuf[DF_PATH_CAP];
		df_metadata_edits edits;
	}* storage = dd_alloc(t->alloc, sizeof *storage);
	if (!DD_EXPECT(t, storage != NULL))
	{
		return;
	}

	const dd_string folder =
		df_test_temps_next_folder(df_cs("faces-bubble"), dd_slice_of(storage->fbuf, sizeof storage->fbuf));
	const dd_string path =
		df_path_combine(folder, df_cs("test-bubble.jpg"), dd_slice_of(storage->pbuf, sizeof storage->pbuf));
	if (!df_expect_bool_eq(t, true, copy_test_jpg_to(path), "copy Test.jpg", __FILE__, __LINE__))
	{
		dd_free(t->alloc, storage, sizeof *storage);
		return;
	}

	// Ann, named in a picture taken in Prague on 14 September 2012.
	df_metadata_edits_init(&storage->edits);
	storage->edits.has_faces = true;
	df_face_name_edit edit;
	memset(&edit, 0, sizeof edit);
	edit.what = DF_FACE_EDIT_NAME;
	edit.has_area = true;
	edit.area = (df_rectd){0.1, 0.1, 0.2, 0.2};
	(void)df_text_copy(dd_slice_of((uint8_t*)edit.name, sizeof edit.name), df_cs("Ann"));
	(void)df_array_append(&storage->edits.faces.edits, dd_view_of(&edit, sizeof edit));
	storage->edits.faces.orientation = DD_ORIENTATION_TOP_LEFT;

	df_expect_bool_eq(t, true, write_picture_names(path, &storage->edits), "the name is written", __FILE__, __LINE__);
	df_metadata_edits_free(&storage->edits);

	df_test_fixture* fx = df_test_fixture_create(t, DF_ASYNC_INLINE);
	df_index_roots roots;
	df_index_roots_init(&roots);
	const dd_string ifolder = df_intern(folder);
	(void)df_array_append(&roots.folders, dd_view_of(&ifolder, sizeof ifolder));
	df_index_state_index_roots(&fx->index, &roots, dd_view_string_make(NULL, 0));
	df_index_state_index_folders(&fx->index, &df_test_cancel, df_test_cancel_gen, false);
	load_item_for_test(&fx->index, path);
	df_index_roots_free(&roots);

	const df_faces_view_model* model = df_make_faces_view_model(&fx->index, NULL, NULL, never_cancel, NULL,
	                                                            (df_faces_scope){0}, false);
	df_view_faces_model_arrived_for_tests(&fx->state, model);
	df_faces_view_model_release(model);

	const int32_t ann_row = find_row_by_title(df_cs("Ann"));
	df_expect_bool_eq(t, true, ann_row >= 0, "a row for Ann", __FILE__, __LINE__);
	if (ann_row >= 0)
	{
		df_view_faces_select_rows(&fx->state, (dd_view_i32){&ann_row, 1});
		size_t ccount = 0;
		(void)df_view_faces_cells(&ccount);
		df_expect_size_eq(t, 1, ccount, "her region of the picture", __FILE__, __LINE__);

		uint8_t bbuf[512];
		const dd_string bubble = df_view_faces_bubble_cell_for_tests(&fx->state, 0, dd_slice_of(bbuf, sizeof bbuf));
		df_expect_bool_eq(t, true,
		                  txt_contains(bubble, sys_path_file_name(path)) &&
		                      txt_contains(bubble, df_cs("Ann")) &&
		                      txt_contains(bubble, df_cs("Prague, Hlavn\xC3\xAD Mesto Praha, Czech Republic")),
		                  "bubble shows person, picture name, date and place", __FILE__, __LINE__);
	}

	df_view_faces_reset();
	df_test_fixture_destroy(fx);
	dd_free(t->alloc, storage, sizeof *storage);
}

static void should_outline_the_hovered_face_on_an_upright_preview(dd_test* t)
{
	df_image* stored = df_image_create(DD_PIXEL_BGRX8, 300, 200);
	stored->orientation = DD_ORIENTATION_RIGHT_TOP;
	const bool saved = df_setting()->show_rotated;
	df_setting()->show_rotated = false;

	const df_rectd areas[3] = {{0.1, 0.2, 0.25, 0.3}, {0.8, 0.7, 0.25, 0.4}, {0.0, 0.0, 0.0, 0.0}};
	const ld_rect expected[3] = {{50, 140, 150, 320}, {330, 440, 410, 620}, {0, 0, 0, 0}};
	for (size_t i = 0; i < 3; ++i)
	{
		ld_rect outline = {0};
		uint32_t color = 0;
		const ld_size size = df_surface_preview_outline_for_tests(
			stored, (ld_size){600, 600}, areas[i], (ld_point){10, 20}, &outline, &color);
		df_expect_bool_eq(t, true, size.width == 400 && size.height == 600,
		                  "the rotated preview fits the whole photo, not a square crop", __FILE__, __LINE__);
		df_expect_bool_eq(t, true,
		                  outline.left == expected[i].left && outline.top == expected[i].top &&
		                      outline.right == expected[i].right && outline.bottom == expected[i].bottom,
		                  "the upright face box follows the hover, clipped to the picture", __FILE__, __LINE__);
		if (expected[i].right > expected[i].left)
		{
			const uint8_t b = (uint8_t)((color >> 16) & 0xffu);
			const uint8_t g = (uint8_t)((color >> 8) & 0xffu);
			const uint8_t r = (uint8_t)(color & 0xffu);
			df_expect_bool_eq(t, true, b > g && g > r, "the outline is blue", __FILE__, __LINE__);
		}
	}

	df_setting()->show_rotated = saved;
	df_image_release(stored);
}

// docs/faces.md#9-the-faces-view: the groups are made again after every change, and while they are the Faces view
// says so.
static void should_say_while_the_face_suggestions_are_made_again(dd_test* t)
{
	df_test_fixture* fx = df_test_fixture_create(t, DF_ASYNC_DEFERRED);
	df_face_search_configure(fx->index.faces, true, true, false);

	df_view_faces_faces_changed(&fx->state);
	df_expect_bool_eq(t, false, txt_contains(df_view_faces_status_detail(), df_tt(DF_T_FACES_UPDATING)),
	                  "nothing being made", __FILE__, __LINE__);

	df_face_search_queue_overview(fx->index.faces);
	df_view_faces_faces_changed(&fx->state);
	df_expect_bool_eq(t, true,
	                  df_face_search_is_grouping(fx->index.faces) &&
	                      txt_contains(df_view_faces_status_detail(), df_tt(DF_T_FACES_UPDATING)),
	                  "a pass waiting to run", __FILE__, __LINE__);

	(void)df_async_drain(1024);
	df_view_faces_faces_changed(&fx->state);
	df_expect_bool_eq(t, false,
	                  df_face_search_is_grouping(fx->index.faces) ||
	                      txt_contains(df_view_faces_status_detail(), df_tt(DF_T_FACES_UPDATING)),
	                  "and done", __FILE__, __LINE__);

	df_view_faces_reset();
	df_test_fixture_destroy(fx);
}

static void should_preview_face_search_targets_and_open_the_picture_in_its_folder(dd_test* t)
{
	struct
	{
		df_search folder_search;
		df_search exp_person;
		df_search exp_face;
	}* storage = dd_alloc(t->alloc, sizeof *storage);
	if (!DD_EXPECT(t, storage != NULL))
	{
		return;
	}

	uint8_t fbuf[DF_PATH_CAP];
	uint8_t pbuf[DF_PATH_CAP];
	const dd_string folder = df_test_temps_next_folder(df_cs("faces-search-target"), dd_slice_of(fbuf, sizeof fbuf));
	const dd_string path = df_path_combine(folder, df_cs("test-target.jpg"), dd_slice_of(pbuf, sizeof pbuf));
	if (!df_expect_bool_eq(t, true, copy_test_jpg_to(path), "copy Test.jpg", __FILE__, __LINE__))
	{
		dd_free(t->alloc, storage, sizeof *storage);
		return;
	}

	df_test_fixture* fx = df_test_fixture_create(t, DF_ASYNC_INLINE);
	df_index_roots roots;
	df_index_roots_init(&roots);
	const dd_string ifolder = df_intern(folder);
	(void)df_array_append(&roots.folders, dd_view_of(&ifolder, sizeof ifolder));
	df_index_state_index_roots(&fx->index, &roots, dd_view_string_make(NULL, 0));
	df_index_state_index_folders(&fx->index, &df_test_cancel, df_test_cancel_gen, false);
	load_item_for_test(&fx->index, path);
	df_index_roots_free(&roots);

	const df_rectd box = {0.1, 0.1, 0.2, 0.2};
	df_face_store* store = df_face_store_create();
	df_faces_record record;
	df_faces_record_init(&record);
	record.model = df_faces_model_id();
	const df_faces_vector v2 = axis_vector(2, 0.02f, 1);
	const df_faces_vector v1 = axis_vector(1, 0.02f, 2);
	df_faces_found_face ff0 = face_like(&v2, (df_rectd){0.5, 0.1, 0.2, 0.2}, true);
	df_faces_found_face ff1 = face_like(&v1, box, true);
	(void)df_array_append(&record.faces, dd_view_of(&ff0, sizeof ff0));
	(void)df_array_append(&record.faces, dd_view_of(&ff1, sizeof ff1));
	df_face_store_add(store, path, &record);
	df_faces_record_free(&record);
	df_face_store_publish(store);

	df_face_book* book = &fx->index.faces->book;
	const uint32_t ann = df_face_book_create(book, df_cs("Ann Smith"));
	const df_face_ref ref = {df_intern(path), box, 1, false, {0}};
	edit_faces(book, (df_face_ref_view){&ref, 1}, DF_FACE_ACTION_ASSIGN, ann);

	const df_overview* ov = df_faces_make_overview(store, no_regions, NULL, book, never_cancel, NULL,
	                                               df_faces_defaults(), NULL, NULL);
	const df_faces_view_model* model = make_test_view_model(store, ov);
	df_view_faces_model_arrived_for_tests(&fx->state, model);
	const int32_t ann_row = find_row_by_title(df_cs("Ann Smith"));
	df_view_faces_select_rows(&fx->state, (dd_view_i32){&ann_row, 1});
	size_t ccount = 0;
	(void)df_view_faces_cells(&ccount);
	df_expect_size_eq(t, 1, ccount, "Ann's face is shown", __FILE__, __LINE__);

	df_search_init(&storage->folder_search);
	(void)df_search_add_selector_text(&storage->folder_search, folder);
	df_expect_bool_eq(t, true, df_view_state_open(&fx->state, &storage->folder_search, dd_view_string_make(NULL, 0)),
	                  "start in the face's folder", __FILE__, __LINE__);

	df_view_faces_open(&fx->state, df_string_empty());
	df_expect_bool_eq(t, true, df_view_faces_can_search_person() && !df_view_faces_can_search_face(),
	                  "the named group is targeted", __FILE__, __LINE__);

	uint8_t tbuf[DF_LINE_CAP];
	const dd_string ptip = df_view_faces_search_tooltip(DF_CMD_FACE_PERSON_SEARCH, dd_slice_of(tbuf, sizeof tbuf));
	df_expect_bool_eq(t, true, txt_contains(ptip, df_cs("Ann Smith")),
	                  "the bubble identifies the search target", __FILE__, __LINE__);

	df_view_faces_search_person(&fx->state);
	df_search_init(&storage->exp_person);
	(void)df_search_add_prop_text(&storage->exp_person, DF_PROP_PERSON, df_cs("Ann Smith"));
	df_expect_bool_eq(t, true,
	                  fx->state.view_mode == DF_VIEW_TYPE_ITEMS &&
	                      df_search_eq(&fx->state.search, &storage->exp_person),
	                  "Person search goes to an exact name search in Items", __FILE__, __LINE__);
	df_view_state_browse_back(&fx->state);
	df_expect_bool_eq(t, true, fx->state.view_mode == DF_VIEW_TYPE_FACES && df_view_faces_can_search_person(),
	                  "Back keeps the group", __FILE__, __LINE__);

	const int32_t c0 = 0;
	df_view_faces_select_cells(&fx->state, (dd_view_i32){&c0, 1});
	df_expect_bool_eq(t, true,
	                  df_view_faces_can_open_in_folder() && df_view_faces_can_search_face() &&
	                      !df_view_faces_can_search_person(),
	                  "the face, not the person's name, is targeted", __FILE__, __LINE__);
	const dd_string ftip = df_view_faces_search_tooltip(DF_CMD_FACE_SEARCH, dd_slice_of(tbuf, sizeof tbuf));
	df_expect_bool_eq(t, true, txt_contains(ftip, sys_path_file_name(path)),
	                  "the bubble identifies the face search target", __FILE__, __LINE__);

	df_view_faces_search_face(&fx->state);
	df_search_init(&storage->exp_face);
	(void)df_search_for_face(sys_path_file_name(path), 2, &storage->exp_face);
	df_expect_bool_eq(t, true,
	                  fx->state.view_mode == DF_VIEW_TYPE_ITEMS && df_search_eq(&fx->state.search, &storage->exp_face),
	                  "Face search opens Items directly and uses the selected face's position", __FILE__, __LINE__);
	df_view_state_browse_back(&fx->state);
	df_expect_bool_eq(t, true, fx->state.view_mode == DF_VIEW_TYPE_FACES && df_view_faces_is_cell_selected(0),
	                  "Back keeps the face", __FILE__, __LINE__);

	df_view_state_browse_back(&fx->state);
	df_expect_bool_eq(t, true,
	                  fx->state.view_mode == DF_VIEW_TYPE_ITEMS &&
	                      df_search_eq(&fx->state.search, &storage->folder_search),
	                  "the original folder is still in history", __FILE__, __LINE__);

	df_view_faces_open(&fx->state, df_string_empty());
	df_view_faces_open_in_folder(&fx->state);
	df_expect_bool_eq(t, true,
	                  fx->state.view_mode == DF_VIEW_TYPE_ITEMS &&
	                      df_search_eq(&fx->state.search, &storage->folder_search),
	                  "the face's folder is opened inside Items", __FILE__, __LINE__);
	uint8_t sel_pbuf[DF_PATH_CAP];
	df_expect_bool_eq(
		t, true,
		fx->state.selected.items.count == 1 &&
			df_text_ieq(df_item_path((const df_item*)df_array_at(&fx->state.selected.items, 0),
	                                 dd_slice_of(sel_pbuf, sizeof sel_pbuf)),
	                    path),
		"the picture is selected", __FILE__, __LINE__);
	df_view_state_browse_back(&fx->state);
	df_expect_bool_eq(t, true, fx->state.view_mode == DF_VIEW_TYPE_FACES && df_view_faces_is_cell_selected(0),
	                  "Back returns to Faces even when opening the same folder", __FILE__, __LINE__);

	df_shared_release(&model->shared);
	df_overview_release(ov);
	df_face_store_release(store);
	df_view_faces_reset();
	df_test_fixture_destroy(fx);
	dd_free(t->alloc, storage, sizeof *storage);
}

// docs/faces.md#92-faces: a named person's page leads to their years in Explore - its header ends in Their years, which
// the keyboard and an agent reach, and their row's menu offers it - and no other page does.
static void should_lead_a_named_persons_page_to_their_years(dd_test* t)
{
	df_test_fixture* fx = df_test_fixture_create(t, DF_ASYNC_DEFERRED);
	const dd_string path = recognition_path(df_cs("portrait.jpg"));
	const df_rectd box = {0.1, 0.1, 0.2, 0.2};
	df_face_store* store = df_face_store_create();
	df_faces_record record;
	df_faces_record_init(&record);
	record.model = df_faces_model_id();
	const df_faces_vector v = axis_vector(1, 0.04f, 1);
	df_faces_found_face ff = face_like(&v, box, true);
	(void)df_array_append(&record.faces, dd_view_of(&ff, sizeof ff));
	df_face_store_add(store, path, &record);
	df_faces_record_free(&record);
	df_face_store_publish(store);

	df_face_book* book = &fx->index.faces->book;
	const uint32_t ann = df_face_book_create(book, df_cs("Ann Smith"));
	const df_face_ref ref = {df_intern(path), box, 0, false, {0}};
	edit_faces(book, (df_face_ref_view){&ref, 1}, DF_FACE_ACTION_ASSIGN, ann);

	const df_overview* ov = df_faces_make_overview(store, no_regions, NULL, book, never_cancel, NULL,
	                                               df_faces_defaults(), NULL, NULL);
	const df_faces_view_model* model = make_test_view_model(store, ov);
	df_view_faces_model_arrived_for_tests(&fx->state, model);

	const int32_t ann_row = find_row_by_title(df_cs("Ann Smith"));
	df_view_faces_select_rows(&fx->state, (dd_view_i32){&ann_row, 1});
	df_expect_text_eq(t, df_cs("Ann Smith"), df_view_faces_years_person(),
	                  "a named person's page leads to their years", __FILE__, __LINE__);

	size_t rcount = 0;
	const df_face_row* rows = df_view_faces_rows(&rcount);
	int32_t unk_row = -1;
	for (size_t i = 0; i < rcount; ++i)
	{
		if (rows[i].what == DF_FACE_ROW_UNKNOWN)
		{
			unk_row = (int32_t)i;
			break;
		}
	}
	df_expect_bool_eq(t, true, unk_row >= 0, "Unknown is listed", __FILE__, __LINE__);
	if (unk_row >= 0)
	{
		df_view_faces_select_rows(&fx->state, (dd_view_i32){&unk_row, 1});
		df_expect_bool_eq(t, true, df_view_faces_years_person().len == 0, "Unknown has no years of its own", __FILE__,
		                  __LINE__);
	}

	df_shared_release(&model->shared);
	df_overview_release(ov);
	df_face_store_release(store);
	df_view_faces_reset();
	df_test_fixture_destroy(fx);
}

static void should_open_a_newly_named_picture_face_on_its_person_page(dd_test* t)
{
	df_test_fixture* fx = df_test_fixture_create(t, DF_ASYNC_DEFERRED);
	df_face_book* book = &fx->index.faces->book;
	const dd_string path = recognition_path(df_cs("portrait.jpg"));
	const df_rectd box = {0.1, 0.1, 0.2, 0.2};

	df_face_store* store = df_face_store_create();
	df_faces_record record;
	df_faces_record_init(&record);
	record.model = df_faces_model_id();
	const df_faces_vector v = axis_vector(1, 0.04f, 1);
	df_faces_found_face ff = face_like(&v, box, true);
	(void)df_array_append(&record.faces, dd_view_of(&ff, sizeof ff));
	df_face_store_add(store, path, &record);
	df_faces_record_free(&record);
	df_face_store_publish(store);

	const df_overview* ov_prev = df_faces_make_overview(store, no_regions, NULL, book, never_cancel, NULL,
	                                                    df_faces_defaults(), NULL, NULL);
	const df_faces_view_model* previous = make_test_view_model(store, ov_prev);
	df_view_faces_model_arrived_for_tests(&fx->state, previous);

	df_placement_batch batch;
	memset(&batch, 0, sizeof batch);
	batch.name = df_cs("Avery");
	df_array_init(&batch.faces, sizeof(df_face_ref));
	const df_face_ref ref = {df_intern(path), box, 0, false, {0}};
	(void)df_array_append(&batch.faces, dd_view_of(&ref, sizeof ref));
	df_placed_faces placed;
	df_placed_faces_init(&placed);
	(void)df_face_book_place(book, (df_placement_batch_view){&batch, 1}, DF_FACE_ACTION_ASSIGN,
	                         df_face_book_generation(book), &placed);
	df_placed_faces_free(&placed);
	df_array_free(&batch.faces);

	df_view_faces_open_at_face(&fx->state, 0);
	df_view_faces_model_arrived_for_tests(&fx->state, previous);

	const df_overview* ov_now = df_faces_make_overview(store, no_regions, NULL, book, never_cancel, NULL,
	                                                   df_faces_defaults(), NULL, NULL);
	const df_faces_view_model* now = make_test_view_model(store, ov_now);
	df_view_faces_model_arrived_for_tests(&fx->state, now);

	df_array srows;
	df_array scells;
	df_array_init(&srows, sizeof(int32_t));
	df_array_init(&scells, sizeof(int32_t));
	(void)df_view_faces_selected_rows(&srows);
	(void)df_view_faces_selected_cells(&scells);
	size_t rcount = 0;
	const df_face_row* rows = df_view_faces_rows(&rcount);
	size_t ccount = 0;
	const df_face_cell* cells = df_view_faces_cells(&ccount);

	df_expect_bool_eq(t, true,
	                  srows.count == 1 &&
	                      dd_string_eq(dd_string_cstr(rows[*(const int32_t*)df_array_at(&srows, 0)].title),
	                                   df_cs("Avery")),
	                  "opening the name selects its person, not the page from a previous visit", __FILE__, __LINE__);
	df_expect_bool_eq(t, true,
	                  df_view_faces_faces_targeted() && scells.count == 1 &&
	                      df_text_ieq(cells[*(const int32_t*)df_array_at(&scells, 0)].shown.path, path),
	                  "the face clicked on the picture is selected on that page", __FILE__, __LINE__);

	df_array_free(&srows);
	df_array_free(&scells);
	df_shared_release(&now->shared);
	df_overview_release(ov_now);
	df_shared_release(&previous->shared);
	df_overview_release(ov_prev);
	df_face_store_release(store);
	df_view_faces_reset();
	df_test_fixture_destroy(fx);
}

// docs/faces.md#9-the-faces-view: a picture naming two people is a picture of each, a name with a space in it whole,
// and each is shown by the region that names them.
static void should_list_each_person_a_picture_names(dd_test* t)
{
	struct
	{
		uint8_t fbuf[DF_PATH_CAP];
		uint8_t pbuf[DF_PATH_CAP];
		df_metadata_edits edits;
	}* storage = dd_alloc(t->alloc, sizeof *storage);
	if (!DD_EXPECT(t, storage != NULL))
	{
		return;
	}

	const dd_string folder =
		df_test_temps_next_folder(df_cs("faces-people"), dd_slice_of(storage->fbuf, sizeof storage->fbuf));
	const dd_string path =
		df_path_combine(folder, df_cs("test-people.jpg"), dd_slice_of(storage->pbuf, sizeof storage->pbuf));
	if (!df_expect_bool_eq(t, true, copy_test_jpg_to(path), "copy Test.jpg", __FILE__, __LINE__))
	{
		dd_free(t->alloc, storage, sizeof *storage);
		return;
	}

	df_metadata_edits_init(&storage->edits);
	storage->edits.has_faces = true;
	df_face_name_edit e0;
	memset(&e0, 0, sizeof e0);
	e0.what = DF_FACE_EDIT_NAME;
	e0.has_area = true;
	e0.area = (df_rectd){0.1, 0.1, 0.2, 0.2};
	(void)df_text_copy(dd_slice_of((uint8_t*)e0.name, sizeof e0.name), df_cs("Jane Doe"));
	df_face_name_edit e1;
	memset(&e1, 0, sizeof e1);
	e1.what = DF_FACE_EDIT_NAME;
	e1.has_area = true;
	e1.area = (df_rectd){0.6, 0.1, 0.2, 0.2};
	(void)df_text_copy(dd_slice_of((uint8_t*)e1.name, sizeof e1.name), df_cs("Ann"));
	(void)df_array_append(&storage->edits.faces.edits, dd_view_of(&e0, sizeof e0));
	(void)df_array_append(&storage->edits.faces.edits, dd_view_of(&e1, sizeof e1));
	storage->edits.faces.orientation = DD_ORIENTATION_TOP_LEFT;

	df_expect_bool_eq(t, true, write_picture_names(path, &storage->edits), "the names are written", __FILE__, __LINE__);
	df_metadata_edits_free(&storage->edits);

	df_test_fixture* fx = df_test_fixture_create(t, DF_ASYNC_INLINE);
	df_index_roots roots;
	df_index_roots_init(&roots);
	const dd_string ifolder = df_intern(folder);
	(void)df_array_append(&roots.folders, dd_view_of(&ifolder, sizeof ifolder));
	df_index_state_index_roots(&fx->index, &roots, dd_view_string_make(NULL, 0));
	df_index_state_index_folders(&fx->index, &df_test_cancel, df_test_cancel_gen, false);
	load_item_for_test(&fx->index, path);
	df_index_roots_free(&roots);

	const df_faces_view_model* model = df_make_faces_view_model(&fx->index, NULL, NULL, never_cancel, NULL,
	                                                            (df_faces_scope){0}, false);
	df_expect_bool_eq(t, true, model != NULL, "the model is made", __FILE__, __LINE__);
	if (model != NULL)
	{
		df_expect_size_eq(t, 2, model->people.count, "two people", __FILE__, __LINE__);
		const dd_string both_names[2] = {DD_STR("Jane Doe"), DD_STR("Ann")};
		for (size_t i = 0; i < 2; ++i)
		{
			const df_faces_view_person* person = df_faces_view_model_find_person(model, both_names[i]);
			df_expect_bool_eq(t, true, person != NULL, "each named whole", __FILE__, __LINE__);
			if (person != NULL)
			{
				df_expect_u32_eq(t, 1u, person->pictures, "in the one picture", __FILE__, __LINE__);
				df_expect_bool_eq(t, true,
				                  person->named.count == 1 &&
				                      df_faces_shown_has_area((const df_faces_shown*)df_array_at(&person->named, 0)),
				                  "by their region", __FILE__, __LINE__);
			}
		}
		const df_faces_view_person* ann_p = df_faces_view_model_find_person(model, df_cs("Ann"));
		if (ann_p != NULL)
		{
			df_expect_near(t, 0.6, ann_p->face.area.x, 1e-4, "Ann is shown by hers", __FILE__, __LINE__);
		}
		df_faces_view_model_release(model);
	}

	df_array before;
	df_array_init(&before, sizeof(uint8_t));
	(void)df_test_read_file(path, &before);
	df_face_book* book = &fx->index.faces->book;
	df_book_edit cedit;
	df_book_edit_init(&cedit);
	const bool merged = df_face_book_combine(book, df_cs("Jane Doe"), df_cs("Ann"),
	                                         df_face_book_generation(book), &cedit);
	df_expect_bool_eq(t, true, merged, "two people named only by the file can be combined locally", __FILE__, __LINE__);
	df_book_edit_free(&cedit);

	const df_faces_view_model* combined = df_make_faces_view_model(&fx->index, NULL, NULL, never_cancel, NULL,
	                                                               (df_faces_scope){0}, false);
	const df_faces_view_person* ann_c =
		combined != NULL ? df_faces_view_model_find_person(combined, df_cs("Ann")) : NULL;
	df_expect_bool_eq(t, true,
	                  combined != NULL && combined->people.count == 1 && ann_c != NULL && ann_c->pictures == 1 &&
	                      ann_c->named.count == 2,
	                  "one person keeps both regions without counting the same picture twice", __FILE__, __LINE__);
	if (combined != NULL)
	{
		df_faces_view_model_release(combined);
	}

	df_array after;
	df_array_init(&after, sizeof(uint8_t));
	(void)df_test_read_file(path, &after);
	df_expect_bool_eq(t, true,
	                  before.count == after.count && memcmp(before.p, after.p, before.count) == 0,
	                  "combining never edits the source picture", __FILE__, __LINE__);
	df_array_free(&before);
	df_array_free(&after);

	df_test_fixture_destroy(fx);
	dd_free(t->alloc, storage, sizeof *storage);
}

static void unmatched_region_cb(void* ctx, dd_string p, df_picture_evidence* out)
{
	const dd_string* target = (const dd_string*)ctx;
	df_picture_evidence_init(out);
	if (df_text_ieq(p, *target))
	{
		const df_faces_named_region reg = {df_intern(df_cs("Alice")), {0.15, 0.2, 0.25, 0.25}};
		(void)df_array_append(&out->regions, dd_view_of(&reg, sizeof reg));
		out->year = 2024;
		out->names = df_intern(df_cs("Alice"));
	}
}

// Issue #258 - a photo with an XMP face region the detector did not match still appears under Confirmed with
// shown.face empty; rejecting, hiding, marking not a face or renaming it must work in the face book without
// touching the photo file, and contradict the file name in the overview.
static void should_reject_hide_and_reassign_unmatched_file_metadata_face_region(dd_test* t)
{
	struct
	{
		uint8_t fbuf[DF_PATH_CAP];
		uint8_t pbuf[DF_PATH_CAP];
		df_metadata_edits edits;
	}* storage = dd_alloc(t->alloc, sizeof *storage);
	if (!DD_EXPECT(t, storage != NULL))
	{
		return;
	}

	const dd_string folder = df_test_temps_next_folder(df_cs("faces-unmatched-file-region"),
	                                                   dd_slice_of(storage->fbuf, sizeof storage->fbuf));
	dd_string path =
		df_path_combine(folder, df_cs("test-unmatched.jpg"), dd_slice_of(storage->pbuf, sizeof storage->pbuf));
	if (!df_expect_bool_eq(t, true, copy_test_jpg_to(path), "copy Test.jpg", __FILE__, __LINE__))
	{
		dd_free(t->alloc, storage, sizeof *storage);
		return;
	}

	const df_rectd region_box = {0.15, 0.2, 0.25, 0.25};
	df_metadata_edits_init(&storage->edits);
	storage->edits.has_faces = true;
	df_face_name_edit e;
	memset(&e, 0, sizeof e);
	e.what = DF_FACE_EDIT_NAME;
	e.has_area = true;
	e.area = region_box;
	(void)df_text_copy(dd_slice_of((uint8_t*)e.name, sizeof e.name), df_cs("Alice"));
	(void)df_array_append(&storage->edits.faces.edits, dd_view_of(&e, sizeof e));
	storage->edits.faces.orientation = DD_ORIENTATION_TOP_LEFT;

	df_expect_bool_eq(t, true, write_picture_names(path, &storage->edits), "the file region is written", __FILE__,
	                  __LINE__);
	df_metadata_edits_free(&storage->edits);

	df_array original_bytes;
	df_array_init(&original_bytes, sizeof(uint8_t));
	(void)df_test_read_file(path, &original_bytes);

	recognition_fixture f;
	recognition_fixture_init(&f);
	faces_view_fixture v;
	faces_view_fixture_init(&v, t, &f, no_regions, NULL);

	df_index_roots roots;
	df_index_roots_init(&roots);
	const dd_string ifolder = df_intern(folder);
	(void)df_array_append(&roots.folders, dd_view_of(&ifolder, sizeof ifolder));
	df_index_state_index_roots(&v.fx->index, &roots, dd_view_string_make(NULL, 0));
	df_index_state_index_folders(&v.fx->index, &df_test_cancel, df_test_cancel_gen, false);
	load_item_for_test(&v.fx->index, path);
	df_index_roots_free(&roots);

	const df_faces_view_model* model = df_make_faces_view_model(&v.fx->index, NULL, NULL, never_cancel, NULL,
	                                                            (df_faces_scope){0}, false);
	df_view_faces_model_arrived_for_tests(&v.fx->state, model);
	df_faces_view_model_release(model);

	faces_view_fixture_select_row(&v, DF_FACE_ROW_FILE_PERSON);
	size_t ccount = 0;
	const df_face_cell* cells = df_view_faces_cells(&ccount);
	df_expect_size_eq(t, 1, ccount, "Alice shows her unmatched file region", __FILE__, __LINE__);
	df_expect_bool_eq(t, false, cells[0].shown.has_face, "it has no detected store face", __FILE__, __LINE__);
	df_expect_bool_eq(t, true, df_faces_shown_has_area(&cells[0].shown), "it carries the file region box", __FILE__,
	                  __LINE__);

	const int32_t c0 = 0;
	df_view_faces_select_cells(&v.fx->state, (dd_view_i32){&c0, 1});
	df_expect_bool_eq(t, true,
	                  df_view_faces_can_reject(&v.fx->state) && df_view_faces_can_hide(&v.fx->state) &&
	                      df_view_faces_can_mark_not_a_face(&v.fx->state) && df_view_faces_can_name_faces(&v.fx->state),
	                  "unmatched file region enables reject, hide, not a face, and name", __FILE__, __LINE__);

	df_view_faces_reject(&v.fx->state);
	const df_faces_view_model* after_reject = df_make_faces_view_model(&v.fx->index, NULL, NULL, never_cancel, NULL,
	                                                                   (df_faces_scope){0}, false);
	df_expect_bool_eq(t, true, df_faces_view_model_find_person(after_reject, df_cs("Alice")) == NULL,
	                  "rejecting removes it from Alice", __FILE__, __LINE__);
	df_faces_view_model_release(after_reject);

	const df_overview* ov = df_faces_make_overview(f.store, unmatched_region_cb, &path, &v.fx->index.faces->book,
	                                               never_cancel, NULL, df_faces_defaults(), NULL, NULL);
	df_expect_bool_eq(t, true, ov != NULL && df_overview_file_name_contradicted(ov, path, df_cs("Alice")),
	                  "overview contradicts the rejected unmatched file region", __FILE__, __LINE__);
	df_overview_release(ov);

	df_expect_bool_eq(t, true, df_view_faces_can_undo_placement(&v.fx->state), "rejecting can be undone", __FILE__,
	                  __LINE__);
	df_view_faces_undo_placement(&v.fx->state);
	const df_faces_view_model* after_undo = df_make_faces_view_model(&v.fx->index, NULL, NULL, never_cancel, NULL,
	                                                                 (df_faces_scope){0}, false);
	df_expect_bool_eq(t, true, df_faces_view_model_find_person(after_undo, df_cs("Alice")) != NULL,
	                  "undo restores the region under Alice", __FILE__, __LINE__);

	df_view_faces_model_arrived_for_tests(&v.fx->state, after_undo);
	df_faces_view_model_release(after_undo);
	faces_view_fixture_select_row(&v, DF_FACE_ROW_FILE_PERSON);
	df_view_faces_select_cells(&v.fx->state, (dd_view_i32){&c0, 1});
	df_view_faces_mark_not_a_face(&v.fx->state);
	const df_faces_view_model* after_not_face = df_make_faces_view_model(&v.fx->index, NULL, NULL, never_cancel, NULL,
	                                                                     (df_faces_scope){0}, false);
	df_expect_bool_eq(t, true, df_faces_view_model_find_person(after_not_face, df_cs("Alice")) == NULL,
	                  "marking not a face removes the unmatched file region from Alice", __FILE__, __LINE__);
	df_faces_view_model_release(after_not_face);

	df_array now_bytes;
	df_array_init(&now_bytes, sizeof(uint8_t));
	(void)df_test_read_file(path, &now_bytes);
	df_expect_bool_eq(t, true,
	                  original_bytes.count == now_bytes.count &&
	                      memcmp(original_bytes.p, now_bytes.p, original_bytes.count) == 0,
	                  "face book decisions never modify the photo file on disk", __FILE__, __LINE__);
	df_array_free(&original_bytes);
	df_array_free(&now_bytes);

	faces_view_fixture_free(&v);
	recognition_fixture_free(&f);
	dd_free(t->alloc, storage, sizeof *storage);
}

static bool face_term_matches(dd_string query, dd_string folder, dd_string name)
{
	df_search search;
	df_search_init(&search);
	(void)df_search_parse(query, &search);
	df_search_matcher matcher;
	const uint32_t now_days = txt_date_to_days(txt_date_from_day((txt_day){2000, 1, 1, 0, 0, 0}));
	(void)df_search_matcher_init(&matcher, &search, now_days, NULL, NULL);
	df_index_file item;
	memset(&item, 0, sizeof item);
	item.name = df_intern(name);
	item.ft = df_files_file_type_from_name(name);
	const df_search_result res = df_search_matcher_match_all_terms(&matcher, folder, &item);
	df_search_matcher_free(&matcher);
	return res.type != DF_SEARCH_RESULT_NO_MATCH;
}

static void should_search_for_faces_by_face_terms(dd_test* t)
{
	struct
	{
		df_search s;
		df_search s_brackets;
		df_search search;
		df_search read;
	}* storage = dd_alloc(t->alloc, sizeof *storage);
	if (!DD_EXPECT(t, storage != NULL))
	{
		return;
	}

	uint8_t fbuf[DF_LINE_CAP];
	df_search_init(&storage->s);
	(void)df_search_parse(df_cs("face:IMG_1.jpg:1"), &storage->s);
	df_expect_text_ieq(t, df_cs("face:IMG_1.jpg"), df_search_format_terms(&storage->s, dd_slice_of(fbuf, sizeof fbuf)),
	                   "the first face is the file", __FILE__, __LINE__);

	df_search_init(&storage->s);
	(void)df_search_parse(df_cs("@face:IMG_1.jpg:2"), &storage->s);
	df_expect_text_ieq(t, df_cs("face:IMG_1.jpg:2"),
	                   df_search_format_terms(&storage->s, dd_slice_of(fbuf, sizeof fbuf)), "@face: is face:", __FILE__,
	                   __LINE__);

	df_search_init(&storage->s);
	(void)df_search_parse(df_cs("@face"), &storage->s);
	df_expect_text_ieq(t, df_cs("@face"), df_search_format_terms(&storage->s, dd_slice_of(fbuf, sizeof fbuf)),
	                   "a picture with a face", __FILE__, __LINE__);

	df_search_init(&storage->s_brackets);
	(void)df_search_for_face(df_cs("IMG_1234(1).jpg"), 2, &storage->s_brackets);
	df_expect_text_ieq(t, df_cs("face:\"IMG_1234(1).jpg:2\""),
	                   df_search_format_terms(&storage->s_brackets, dd_slice_of(fbuf, sizeof fbuf)),
	                   "a name with brackets is quoted", __FILE__, __LINE__);

	const char* const quoted_names[4] = {"IMG_1234(1).jpg", "Bob's.jpg", "Paris,France.jpg", "a b.jpg"};
	for (size_t i = 0; i < 4; ++i)
	{
		df_search_init(&storage->search);
		(void)df_search_for_face(dd_string_cstr(quoted_names[i]), 2, &storage->search);
		const dd_string formatted = df_search_format_terms(&storage->search, dd_slice_of(fbuf, sizeof fbuf));
		df_search_init(&storage->read);
		(void)df_search_parse(formatted, &storage->read);
		df_expect_bool_eq(t, true, df_search_eq(&storage->read, &storage->search),
		                  "reads back as the one face it names", __FILE__, __LINE__);
	}

	const dd_string here = df_cs("C:\\pictures");
	const dd_string there = df_cs("C:\\elsewhere");
	df_face_store* store = df_face_store_create();

	const df_faces_vector v1 = axis_vector(1, 0.04f, 1);
	const df_faces_vector v2 = axis_vector(2, 0.04f, 2);
	const df_faces_vector v3 = axis_vector(2, 0.04f, 3);
	const df_faces_vector v4 = axis_vector(1, 0.04f, 4);

	df_faces_record r;
	df_faces_record_init(&r);
	r.model = df_faces_model_id();
	df_faces_found_face ff0 = face_like(&v1, (df_rectd){0.1, 0.1, 0.2, 0.2}, true);
	df_faces_found_face ff1 = face_like(&v2, (df_rectd){0.5, 0.1, 0.2, 0.2}, true);
	(void)df_array_append(&r.faces, dd_view_of(&ff0, sizeof ff0));
	(void)df_array_append(&r.faces, dd_view_of(&ff1, sizeof ff1));
	df_face_store_add(store, recognition_path_in(here, df_cs("IMG_1.jpg")), &r);
	df_faces_record_free(&r);

	df_faces_record_init(&r);
	r.model = df_faces_model_id();
	ff0 = face_like(&v3, (df_rectd){0.3, 0.3, 0.2, 0.2}, true);
	(void)df_array_append(&r.faces, dd_view_of(&ff0, sizeof ff0));
	df_face_store_add(store, recognition_path_in(here, df_cs("IMG_2.jpg")), &r);
	df_faces_record_free(&r);

	df_faces_record_init(&r);
	r.model = df_faces_model_id();
	ff0 = face_like(&v4, (df_rectd){0.3, 0.3, 0.2, 0.2}, true);
	(void)df_array_append(&r.faces, dd_view_of(&ff0, sizeof ff0));
	df_face_store_add(store, recognition_path_in(there, df_cs("IMG_3.jpg")), &r);
	df_faces_record_free(&r);

	df_faces_record_init(&r);
	r.model = df_faces_model_id();
	df_face_store_add(store, recognition_path_in(there, df_cs("nobody.jpg")), &r);
	df_faces_record_free(&r);
	df_face_store_publish(store);

	const df_face_store* old_store = df_faces_active_store();
	df_faces_set_active_store(store);
	df_expect_bool_eq(t, true, face_term_matches(df_cs("face:IMG_1.jpg:2"), here, df_cs("IMG_2.jpg")),
	                  "the second face's likeness", __FILE__, __LINE__);
	df_expect_bool_eq(t, false, face_term_matches(df_cs("face:IMG_1.jpg:2"), there, df_cs("IMG_3.jpg")),
	                  "not the first face's", __FILE__, __LINE__);
	df_expect_bool_eq(t, true, face_term_matches(df_cs("face:img_1.JPG"), there, df_cs("IMG_3.jpg")),
	                  "a file name whatever its case", __FILE__, __LINE__);
	df_expect_bool_eq(t, true, face_term_matches(df_cs("face:IMG_1.jpg"), here, df_cs("IMG_1.jpg")),
	                  "the face's own picture", __FILE__, __LINE__);
	df_expect_bool_eq(t, false, face_term_matches(df_cs("face:IMG_9.jpg"), here, df_cs("IMG_1.jpg")),
	                  "a file nobody has lists nothing", __FILE__, __LINE__);
	df_expect_bool_eq(t, false, face_term_matches(df_cs("face:IMG_2.jpg:2"), here, df_cs("IMG_2.jpg")),
	                  "nor a position past its faces", __FILE__, __LINE__);
	df_expect_bool_eq(t, true, face_term_matches(df_cs("@face"), here, df_cs("IMG_2.jpg")),
	                  "a picture with a face", __FILE__, __LINE__);
	df_expect_bool_eq(t, false, face_term_matches(df_cs("@face"), there, df_cs("nobody.jpg")), "not one with none",
	                  __FILE__, __LINE__);
	df_expect_bool_eq(t, true, face_term_matches(df_cs("-@face"), there, df_cs("nobody.jpg")), "which -@face finds",
	                  __FILE__, __LINE__);

	df_faces_set_active_store(NULL);
	df_expect_bool_eq(t, false, face_term_matches(df_cs("@face"), here, df_cs("IMG_2.jpg")),
	                  "with face search off, nothing", __FILE__, __LINE__);
	df_expect_bool_eq(t, false, face_term_matches(df_cs("face:IMG_1.jpg"), here, df_cs("IMG_1.jpg")),
	                  "for either term", __FILE__, __LINE__);

	df_faces_set_active_store(old_store);
	df_face_store_release(old_store);
	df_face_store_release(store);
	dd_free(t->alloc, storage, sizeof *storage);
}

static bool spans_eq(dd_string query, dd_string path, const df_faces_time_span* expected, size_t count)
{
	df_search s;
	df_search_init(&s);
	(void)df_search_parse(query, &s);
	df_array spans;
	df_array_init(&spans, sizeof(df_faces_time_span));
	(void)df_face_spans_found(&s, path, &spans);
	bool ok = spans.count == count;
	for (size_t i = 0; ok && i < count; ++i)
	{
		const df_faces_time_span* sp = (const df_faces_time_span*)df_array_at(&spans, i);
		ok = sp->start == expected[i].start && sp->end == expected[i].end;
	}
	df_array_free(&spans);
	return ok;
}

// docs/faces.md#8-searching: a video a search finds by its faces is marked where they are seen - the faces of the person
// a term names, those like a face: term's face, every face for @face - and nowhere a search found it by anything else.
static void should_mark_where_a_video_shows_the_faces_a_search_found(dd_test* t)
{
	const dd_string folder =
		sys_environment_facts_now().family == SYS_FAMILY_WINDOWS ? df_cs("C:\\videos") : df_cs("/videos");
	const dd_string clip = recognition_path_in(folder, df_cs("clip.mp4"));
	const dd_string still = recognition_path_in(folder, df_cs("still.jpg"));

	const df_faces_vector v1 = axis_vector(1, 0.04f, 1);
	const df_faces_vector v2 = axis_vector(2, 0.04f, 2);
	const df_faces_vector v3 = axis_vector(2, 0.04f, 3);

	df_faces_record video;
	df_faces_record_init(&video);
	video.model = df_faces_model_id();
	video.video = true;
	df_faces_found_face vf0 = face_like(&v1, (df_rectd){0.1, 0.1, 0.2, 0.2}, true);
	vf0.time_ms = 2000;
	const df_faces_time_span s0a = {0, 4000};
	const df_faces_time_span s0b = {30000, 36000};
	(void)df_array_append(&vf0.seen, dd_view_of(&s0a, sizeof s0a));
	(void)df_array_append(&vf0.seen, dd_view_of(&s0b, sizeof s0b));
	df_faces_found_face vf1 = face_like(&v2, (df_rectd){0.5, 0.1, 0.2, 0.2}, true);
	vf1.time_ms = 10000;
	const df_faces_time_span s1 = {8000, 31000};
	(void)df_array_append(&vf1.seen, dd_view_of(&s1, sizeof s1));
	(void)df_array_append(&video.faces, dd_view_of(&vf0, sizeof vf0));
	(void)df_array_append(&video.faces, dd_view_of(&vf1, sizeof vf1));

	df_faces_record photo;
	df_faces_record_init(&photo);
	photo.model = df_faces_model_id();
	df_faces_found_face pf = face_like(&v3, (df_rectd){0.3, 0.3, 0.2, 0.2}, true);
	(void)df_array_append(&photo.faces, dd_view_of(&pf, sizeof pf));

	df_face_store* store = df_face_store_create();
	df_face_store_add(store, clip, &video);
	df_face_store_add(store, still, &photo);
	df_faces_record_free(&video);
	df_faces_record_free(&photo);
	df_face_store_publish(store);

	df_face_book book;
	df_face_book_init(&book);
	const uint32_t ann = df_face_book_create(&book, df_cs("Ann Smith"));
	const df_face_ref ref = {
		clip, (df_rectd){0.1, 0.1, 0.2, 0.2}, 0, true, df_face_store_signature(store, 0)};
	edit_faces(&book, (df_face_ref_view){&ref, 1}, DF_FACE_ACTION_ASSIGN, ann);

	const df_face_store* old_store = df_faces_active_store();
	const df_overview* old_overview = df_faces_active_overview();
	const df_overview* ov = df_faces_make_overview(store, no_regions, NULL, &book, never_cancel, NULL,
	                                               df_faces_defaults(), NULL, NULL);
	df_faces_set_active_store(store);
	df_faces_set_active_overview(ov);

	const df_faces_time_span exp_ann[2] = {{0, 4000}, {30000, 36000}};
	const df_faces_time_span exp_all[2] = {{0, 4000}, {8000, 36000}};
	const df_faces_time_span exp_still[1] = {{8000, 31000}};
	df_expect_bool_eq(t, true, spans_eq(df_cs("person:\"Ann Smith\""), clip, exp_ann, 2),
	                  "where the person a term names is seen, each part apart", __FILE__, __LINE__);
	df_expect_bool_eq(t, true, spans_eq(df_cs("ann"), clip, exp_ann, 2), "as plain text naming her finds", __FILE__,
	                  __LINE__);
	df_expect_bool_eq(t, true, spans_eq(df_cs("@face"), clip, exp_all, 2),
	                  "every face for @face, parts that overlap made one", __FILE__, __LINE__);
	df_expect_bool_eq(t, true, spans_eq(df_cs("face:still.jpg"), clip, exp_still, 1), "a face like a picture's",
	                  __FILE__, __LINE__);
	df_expect_bool_eq(t, true,
	                  spans_eq(df_cs("clip"), clip, NULL, 0) && spans_eq(df_cs("-person:ann"), clip, NULL, 0),
	                  "nothing where the search found it by its name, or by a face it does not hold", __FILE__,
	                  __LINE__);
	df_expect_bool_eq(t, true, spans_eq(df_cs("@face"), still, NULL, 0), "and nothing on a picture", __FILE__,
	                  __LINE__);

	df_faces_set_active_store(old_store);
	df_faces_set_active_overview(old_overview);
	df_face_store_release(old_store);
	df_overview_release(old_overview);
	df_overview_release(ov);
	df_face_book_free(&book);
	df_face_store_release(store);
}

/* ---- Suite registration -------------------------------------------------------------------------------------- */

/* A person named in a file with no face counts as confirmed there, is found by name, follows the file, goes and comes
   with the CSV, and leaves what faces are compared with alone. */
static void should_keep_a_person_named_in_a_file_with_no_face(dd_test* t)
{
	recognition_fixture f;
	recognition_fixture_init(&f);
	df_face_book* book = &f.book;
	const bool windows = sys_environment_facts_now().family == SYS_FAMILY_WINDOWS;
	const dd_string folder = windows ? df_cs("C:\\pictures") : df_cs("/pictures");
	const dd_string clip = recognition_path_in(folder, df_cs("clip.mp4"));
	const dd_string moved = recognition_path_in(folder, df_cs("moved.mp4"));
	df_book_edit edit;
	df_book_edit_init(&edit);

	DD_EXPECT(t, df_face_book_name_file(book, clip, df_cs(" Ann Lee "), true, &edit));
	df_expect_bool_eq(t, false, df_face_book_name_file(book, clip, df_cs("ann lee"), true, &edit),
	                  "nobody is named twice in one file", __FILE__, __LINE__);
	const df_roster* people = df_face_book_people(book);
	const df_kept_person* ann = df_roster_named(people, df_cs("Ann Lee"));
	DD_EXPECT(t, ann != NULL && people->people.count == 1);
	df_expect_bool_eq(t, true, df_face_book_unportable_count(book) == 0, "an export leaves nothing out", __FILE__,
	                  __LINE__);

	const df_overview* o = df_faces_make_overview(f.store, no_regions, NULL, book, never_cancel, NULL,
	                                              df_faces_defaults(), NULL, NULL);
	if (DD_EXPECT(t, o != NULL && o->people.count == 1))
	{
		const df_face_person* p = (const df_face_person*)df_array_at(&o->people, 0);
		const df_array* there = df_overview_find_picture_people(o, clip);
		DD_EXPECT(t, p->confirmed_pictures == 1 && p->confirmed.count == 0 && p->positive.count == 0);
		DD_EXPECT(t, there != NULL && there->count == 1 && ((const df_picture_person*)there->p)->confirmed);
	}
	df_overview_release(o);

	df_array csv;
	df_array_init(&csv, sizeof(uint8_t));
	DD_EXPECT_OK(t, df_face_book_to_csv(book, &csv, NULL));
	df_face_book other;
	df_face_book_init(&other);
	const dd_string csv_text = {csv.p, csv.count};
	DD_EXPECT(t, df_face_book_import_csv(&other, csv_text).ok);
	DD_EXPECT(t, df_face_book_import_csv(&other, csv_text).ok);
	df_array names;
	df_array_init(&names, sizeof(dd_string));
	DD_EXPECT_OK(t, df_face_book_file_names(&other, clip, &names));
	df_expect_bool_eq(t, true, names.count == 1 && dd_string_eq(*(const dd_string*)names.p, df_cs("Ann Lee")),
	                  "read back twice, named once", __FILE__, __LINE__);
	df_array_free(&csv);
	df_face_book_free(&other);

	const df_file_move move = {clip, moved};
	df_face_book_moved_files(book, (df_file_move_view){&move, 1});
	df_array_clear(&names);
	DD_EXPECT_OK(t, df_face_book_file_names(book, clip, &names));
	DD_EXPECT(t, names.count == 0);
	DD_EXPECT_OK(t, df_face_book_file_names(book, moved, &names));
	DD_EXPECT(t, names.count == 1);

	DD_EXPECT(t, df_face_book_name_file(book, moved, df_cs("Ann Lee"), false, &edit));
	df_expect_bool_eq(t, false, df_face_book_name_file(book, moved, df_cs("Ann Lee"), false, &edit), "taken off once",
	                  __FILE__, __LINE__);
	DD_EXPECT(t, df_face_book_undo(book, &edit));
	df_array_clear(&names);
	DD_EXPECT_OK(t, df_face_book_file_names(book, moved, &names));
	df_expect_bool_eq(t, true, names.count == 1, "and undo puts it back", __FILE__, __LINE__);

	df_array_free(&names);
	df_roster_release(people);
	df_book_edit_free(&edit);
	recognition_fixture_free(&f);
}

static const dd_test_case faces_2_cases[] = {
	{"Should make the same face overview on one thread as on several",
     should_make_the_same_overview_on_one_thread_as_on_several},
	{"Should list unknown faces as runs of lookalikes, largest first",
     should_list_unknown_faces_as_runs_of_lookalikes_largest_first},
	{"Should keep unclear lookalikes out of runs", should_keep_unclear_lookalikes_out_of_runs},
	{"Should group small and turned faces only when very alike",
     should_group_small_and_turned_faces_only_when_very_alike},
	{"Should name or hide a whole unknown group from its heading",
     should_name_or_hide_a_whole_unknown_group_from_its_heading},
	{"Should order Unknown faces by date taken within their groups",
     should_order_unknown_faces_by_date_taken_within_their_groups},
	{"Should list hidden faces and not faces apart, and mark not faces with N",
     should_list_hidden_faces_and_not_faces_apart_and_mark_not_faces_with_n},
	{"Should list Unknown faces like one marked not a face apart as probably not faces",
     should_list_unknown_faces_like_one_marked_not_a_face_apart_as_probably_not_faces},
	{"Should delete the pictures of the selected faces through the delete path",
     should_delete_the_pictures_of_the_selected_faces_through_the_delete_path},
	{"Should limit Unknown faces to a folder and show all of them again",
     should_limit_unknown_faces_to_a_folder_and_show_all_of_them_again},
	{"Should offer a folder's name for the one group of faces that fills it",
     should_offer_a_folders_name_for_the_one_group_of_faces_that_fills_it},
	{"Should offer the one face of a picture to the one person it names",
     should_offer_the_one_face_of_a_picture_to_the_one_person_it_names},
	{"Should show a clear face as a person's portrait", should_show_a_clear_face_as_a_persons_portrait},
	{"Should search for faces by face terms", should_search_for_faces_by_face_terms},
	{"Should mark where a video shows the faces a search found",
     should_mark_where_a_video_shows_the_faces_a_search_found},
	{"Should leave faces marked not a face out of every count of faces",
     should_leave_faces_marked_not_a_face_out_of_every_count_of_faces},
	{"Should reject hide and reassign an unmatched file metadata face region",
     should_reject_hide_and_reassign_unmatched_file_metadata_face_region},
	{"Should offer only clear face matches using positive and negative evidence",
     should_offer_only_clear_face_matches_using_positive_and_negative_evidence},
	{"Should compare and show different looks without training on suggested faces",
     should_compare_and_show_different_looks_without_training_on_suggested_faces},
	{"Should offer whom a face most likely is when naming it", should_offer_whom_a_face_most_likely_is_when_naming_it},
	{"Should not offer whom a face cannot be when naming it", should_not_offer_whom_a_face_cannot_be_when_naming_it},
	{"Should list whom to name a face most likely first", should_list_whom_to_name_a_face_most_likely_first},
	{"Should list people in the order chosen", should_list_people_in_the_order_chosen},
	{"Should stack a person's faces by clip", should_stack_a_persons_faces_by_clip},
	{"Should list suggestions in someones own clips last", should_list_suggestions_in_someones_own_clips_last},
	{"Should order a person's page by filename or likeness", should_order_a_persons_page_by_filename_or_likeness},
	{"Should name the only face of a picture", should_name_the_only_face_of_a_picture},
	{"Should keep faces below half similarity in Unknown", should_keep_faces_below_half_similarity_in_unknown},
	{"Should offer someone confirmed in a video for their other faces there",
     should_offer_someone_confirmed_in_a_video_for_their_other_faces_there},
	{"Should favour whoever is confirmed in a video for its other faces",
     should_favour_whoever_is_confirmed_in_a_video_for_its_other_faces},
	{"Should offer someone in a video past a coarse time and a rejected face",
     should_offer_someone_in_a_video_past_a_coarse_time_and_a_rejected_face},
	{"Should compare only what changed since the last overview",
     should_compare_only_what_changed_since_the_last_overview},
	{"Should group the faces of one person in one video", should_group_the_faces_of_one_person_in_one_video},
	{"Should group similar Unknown faces for selection", should_group_similar_unknown_faces_for_selection},
	{"Should review, name and undo selected faces without naming neighbours",
     should_review_name_and_undo_selected_faces},
	{"Should keep Faces scrolled at Suggested after review", should_keep_faces_scrolled_at_suggested_after_review},
	{"Should keep Unknown in place as its faces are named", should_keep_unknown_in_place_as_its_faces_are_named},
	{"Should head only families of two or more in the Faces People list", should_head_only_families_of_two_or_more},
	{"Should collapse surnames independently in the Faces People list", should_collapse_surnames_independently},
	{"Should scroll resize and mark the Faces People list", should_scroll_resize_and_mark_the_people_list},
	{"Should end a face name too long for the People list in an ellipsis",
     should_end_a_name_too_long_for_the_people_list_in_an_ellipsis},
	{"Should say when and where a face's picture was taken", should_say_when_and_where_a_faces_picture_was_taken},
	{"Should outline the hovered face on an upright preview", should_outline_the_hovered_face_on_an_upright_preview},
	{"Should say while the face suggestions are made again", should_say_while_the_face_suggestions_are_made_again},
	{"Should preview face search targets and open the picture in its folder",
     should_preview_face_search_targets_and_open_the_picture_in_its_folder},
	{"Should lead a named person's page to their years", should_lead_a_named_persons_page_to_their_years},
	{"Should open a newly named picture face on its person page",
     should_open_a_newly_named_picture_face_on_its_person_page},
	{"Should list each person a picture names, each shown by their face region",
     should_list_each_person_a_picture_names},
	{"Should keep a person named in a file with no face", should_keep_a_person_named_in_a_file_with_no_face},
};

const dd_test_suite df_test_faces_2_suite = {
	"faces_2",
	faces_2_cases,
	sizeof faces_2_cases / sizeof faces_2_cases[0],
};
