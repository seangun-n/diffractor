// This file is part of the Diffractor photo and video organizer
// Copyright 2026  Zac Walker
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Purpose: Find similar looks - measures a video's frames, compares clips by them, holds the collection's measures in
// memory and reads its videos for them on DF_QUEUE_LOOKS. Owned by docs/looks.md.

#include "model_looks.h"

#include "app.h"
#include "av_format.h"
#include "df_async.h"
#include "files.h"
#include "libdesktop/draw/surface.h"
#include "libdesktop/sys/atomic.h"
#include "libdesktop/sys/file.h"
#include "libdesktop/sys/path.h"
#include "libdesktop/sys/volume.h"
#include "libdesktop/text/compare.h"
#include "model_db.h"
#include "model_faces_search.h"
#include "model_index.h"
#include "model_items.h"

#include <math.h>
#include <string.h>

/* ---- Measuring a frame --------------------------------------------------------------------------------------- */

enum
{
	LOOK_SAMPLE_SIZE = 128, /* the size a frame is decoded to fit before it is measured */
	LOOK_BAR_LEVEL = 20,    /* the brightest channel of a letterbox bar's pixels */
	LOOK_FORMAT = 2,        /* the packed record's: a record of another is read again */
	LOOK_FORMAT_PLAIN = 1,  /* one with no layout, which serves until its clip is read again */
	LOOK_PLAIN_BYTES = 25,  /* a frame's in it */
	LOOK_CELLS = 6          /* the rows and columns the layout is compared in: finer, and a small move of the camera
	                           sets two pictures apart; coarser, and different ones are alike */
};

/* The chroma a pixel is wholly counted in its hue from. Below it, it is partly counted as of no color. */
static const float LOOK_FULL_CHROMA = 24.0f;

static float linear_of(uint8_t v)
{
	const float c = (float)v / 255.0f;
	return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f);
}

static float lab_curve(float t)
{
	return t > 0.008856f ? cbrtf(t) : 7.787f * t + 16.0f / 116.0f;
}

static uint8_t to_byte(float v)
{
	return v <= 0.0f ? 0u : v >= 255.0f ? 255u : (uint8_t)(v + 0.5f);
}

static const uint8_t* pixel_at(const dd_image_slice* px, int32_t x, int32_t y)
{
	return px->pixels + (ptrdiff_t)y * px->stride + (ptrdiff_t)x * 4;
}

/* Whether the row or column at i is all bar: as dark as the black a picture is set in. */
static bool line_is_bar(const dd_image_slice* px, bool row, int32_t i)
{
	const int32_t n = row ? px->width : px->height;
	for (int32_t k = 0; k < n; ++k)
	{
		const uint8_t* p = row ? pixel_at(px, k, i) : pixel_at(px, i, k);
		if (p[0] > LOOK_BAR_LEVEL || p[1] > LOOK_BAR_LEVEL || p[2] > LOOK_BAR_LEVEL)
		{
			return false;
		}
	}
	return true;
}

/* The width of the bars at both ends: the narrower of the two, as a bar comes in pairs and a dark scene need not. */
static int32_t bar_width(const dd_image_slice* px, bool row)
{
	const int32_t n = row ? px->height : px->width;
	const int32_t most = n * 2 / 5;
	int32_t width = 0;
	while (width < most && line_is_bar(px, row, width) && line_is_bar(px, row, n - 1 - width))
	{
		++width;
	}
	return width < most ? width : 0;
}

/* The cell of the picture as shown that the stored cell at row and col is. */
static void shown_cell(dd_orientation o, int32_t* row, int32_t* col)
{
	const int32_t last = DF_LOOK_GRID - 1;
	const int32_t r = *row;
	const int32_t c = *col;
	switch (o)
	{
	case DD_ORIENTATION_NONE:
	case DD_ORIENTATION_TOP_LEFT: break;
	case DD_ORIENTATION_TOP_RIGHT: *col = last - c; break;
	case DD_ORIENTATION_BOTTOM_RIGHT:
		*row = last - r;
		*col = last - c;
		break;
	case DD_ORIENTATION_BOTTOM_LEFT: *row = last - r; break;
	case DD_ORIENTATION_LEFT_TOP:
		*row = c;
		*col = r;
		break;
	case DD_ORIENTATION_RIGHT_TOP:
		*row = c;
		*col = last - r;
		break;
	case DD_ORIENTATION_RIGHT_BOTTOM:
		*row = last - c;
		*col = last - r;
		break;
	case DD_ORIENTATION_LEFT_BOTTOM:
		*row = last - c;
		*col = r;
		break;
	}
}

bool df_look_measure(const df_image* img, uint32_t time_ms, df_look_frame* out)
{
	memset(out, 0, sizeof *out);
	if (img == NULL || img->pixels.width <= 0 || img->pixels.height <= 0 || !draw_pixel_is_packed(img->pixels.format))
	{
		return false;
	}

	float linear[256];
	for (int32_t i = 0; i < 256; ++i)
	{
		linear[i] = linear_of((uint8_t)i);
	}

	const dd_image_slice* px = &img->pixels;
	const int32_t bar_y = bar_width(px, true);
	const int32_t bar_x = bar_width(px, false);

	uint32_t lights[256] = {0};
	double hues[DF_LOOK_HUES] = {0};
	double none = 0.0;
	double sum_l = 0.0;
	double sum_ll = 0.0;
	double sum_a = 0.0;
	double sum_b = 0.0;
	uint32_t n = 0;
	float cells[DF_LOOK_GRID][DF_LOOK_GRID][3] = {{{0}}};
	uint32_t cell_counts[DF_LOOK_GRID][DF_LOOK_GRID] = {{0}};
	const int32_t rows = px->height - 2 * bar_y;
	const int32_t cols = px->width - 2 * bar_x;

	for (int32_t y = bar_y; y < px->height - bar_y; ++y)
	{
		for (int32_t x = bar_x; x < px->width - bar_x; ++x)
		{
			const uint8_t* p = pixel_at(px, x, y);
			const float b8 = linear[p[0]];
			const float g8 = linear[p[1]];
			const float r8 = linear[p[2]];
			const float fx = lab_curve((0.4124f * r8 + 0.3576f * g8 + 0.1805f * b8) / 0.95047f);
			const float fy = lab_curve(0.2126f * r8 + 0.7152f * g8 + 0.0722f * b8);
			const float fz = lab_curve((0.0193f * r8 + 0.1192f * g8 + 0.9505f * b8) / 1.08883f);
			const float l = 116.0f * fy - 16.0f;
			const float a = 500.0f * (fx - fy);
			const float b = 200.0f * (fy - fz);
			const float chroma = sqrtf(a * a + b * b);
			const float colored = chroma < LOOK_FULL_CHROMA ? chroma / LOOK_FULL_CHROMA : 1.0f;

			++lights[to_byte(l * 2.55f)];
			sum_l += (double)l;
			sum_ll += (double)l * (double)l;
			sum_a += (double)a;
			sum_b += (double)b;
			none += 1.0 - (double)colored;

			const int32_t row = (y - bar_y) * DF_LOOK_GRID / rows;
			const int32_t col = (x - bar_x) * DF_LOOK_GRID / cols;
			cells[row][col][0] += l;
			cells[row][col][1] += a;
			cells[row][col][2] += b;
			++cell_counts[row][col];

			/* A hue counts in the two parts it lies between, so a small shift is a small difference. */
			float turn = atan2f(b, a) / 6.2831853f;
			turn -= floorf(turn);
			const float at = turn * (float)DF_LOOK_HUES;
			const int32_t first = (int32_t)at % DF_LOOK_HUES;
			const float share = at - floorf(at);
			hues[first] += (double)(colored * (1.0f - share));
			hues[(first + 1) % DF_LOOK_HUES] += (double)(colored * share);
			++n;
		}
	}
	if (n == 0)
	{
		return false;
	}

	const double mean = sum_l / n;
	const double variance = sum_ll / n - mean * mean;
	const double spread = variance > 0.0 ? sqrt(variance) : 0.0;
	uint32_t seen = 0;
	const uint32_t marks[3] = {n / 10u, n / 2u, n - 1u - n / 10u};
	uint8_t levels[3] = {0};
	size_t mark = 0;
	for (int32_t i = 0; i < 256 && mark < 3; ++i)
	{
		seen += lights[i];
		while (mark < 3 && seen > marks[mark])
		{
			levels[mark++] = (uint8_t)i;
		}
	}

	out->time_ms = time_ms;
	out->light_mean = to_byte((float)mean * 2.55f);
	out->light_low = levels[0];
	out->light_median = levels[1];
	out->light_high = levels[2];
	out->light_spread = to_byte((float)spread * 5.1f);
	out->tint = to_byte((float)(sum_a / n) + 128.0f);
	out->warmth = to_byte((float)(sum_b / n) + 128.0f);
	for (size_t i = 0; i < DF_LOOK_HUES; ++i)
	{
		out->color[i] = to_byte((float)(hues[i] / n) * 255.0f);
	}
	out->color[DF_LOOK_HUES] = to_byte((float)(none / n) * 255.0f);
	for (int32_t row = 0; row < DF_LOOK_GRID; ++row)
	{
		for (int32_t col = 0; col < DF_LOOK_GRID; ++col)
		{
			int32_t to_row = row;
			int32_t to_col = col;
			shown_cell(img->orientation, &to_row, &to_col);
			uint8_t* cell = out->layout[to_row][to_col];
			const float count = (float)cell_counts[row][col];
			/* A picture of fewer pixels than cells leaves some empty: they are as the whole is. */
			cell[0] = count > 0.0f ? to_byte(cells[row][col][0] / count * 2.55f) : out->light_mean;
			cell[1] = count > 0.0f ? to_byte(cells[row][col][1] / count + 128.0f) : out->tint;
			cell[2] = count > 0.0f ? to_byte(cells[row][col][2] / count + 128.0f) : out->warmth;
		}
	}
	out->blank = spread < 2.0 && (mean < 4.0 || mean > 97.0);
	return true;
}

/* ---- Packing ------------------------------------------------------------------------------------------------- */

dd_status df_look_pack(const df_look_clip* clip, df_array* out)
{
	const uint32_t count = clip->count < DF_LOOK_FRAMES ? clip->count : DF_LOOK_FRAMES;
	uint8_t bytes[DF_LOOK_RECORD_HEADER + DF_LOOK_FRAMES * DF_LOOK_FRAME_BYTES];
	size_t at = 0;
	bytes[at++] = LOOK_FORMAT;
	bytes[at++] = (uint8_t)count;
	for (uint32_t i = 0; i < count; ++i)
	{
		const df_look_frame* f = &clip->frames[i];
		for (uint32_t shift = 0; shift < 32; shift += 8)
		{
			bytes[at++] = (uint8_t)(f->time_ms >> shift);
		}
		bytes[at++] = f->light_mean;
		bytes[at++] = f->light_median;
		bytes[at++] = f->light_low;
		bytes[at++] = f->light_high;
		bytes[at++] = f->light_spread;
		bytes[at++] = f->tint;
		bytes[at++] = f->warmth;
		memcpy(bytes + at, f->color, DF_LOOK_COLORS);
		at += DF_LOOK_COLORS;
		bytes[at++] = f->blank ? 1u : 0u;
		memcpy(bytes + at, f->layout, sizeof f->layout);
		at += sizeof f->layout;
	}
	df_array_clear(out);
	return df_array_append(out, (dd_view_u8){bytes, at});
}

dd_status df_look_unpack(dd_view_u8 bytes, df_look_clip* out)
{
	memset(out, 0, sizeof *out);
	if (bytes.len < DF_LOOK_RECORD_HEADER || (bytes.p[0] != LOOK_FORMAT && bytes.p[0] != LOOK_FORMAT_PLAIN) ||
	    bytes.p[1] == 0 || bytes.p[1] > DF_LOOK_FRAMES)
	{
		return DD_MALFORMED;
	}
	out->has_layout = bytes.p[0] == LOOK_FORMAT;
	const size_t frame_bytes = out->has_layout ? DF_LOOK_FRAME_BYTES : LOOK_PLAIN_BYTES;
	if (bytes.len != DF_LOOK_RECORD_HEADER + (size_t)bytes.p[1] * frame_bytes)
	{
		return DD_MALFORMED;
	}
	out->count = bytes.p[1];
	const uint8_t* p = bytes.p + DF_LOOK_RECORD_HEADER;
	for (uint32_t i = 0; i < out->count; ++i)
	{
		df_look_frame* f = &out->frames[i];
		for (uint32_t shift = 0; shift < 32; shift += 8)
		{
			f->time_ms |= (uint32_t)*p++ << shift;
		}
		f->light_mean = *p++;
		f->light_median = *p++;
		f->light_low = *p++;
		f->light_high = *p++;
		f->light_spread = *p++;
		f->tint = *p++;
		f->warmth = *p++;
		memcpy(f->color, p, DF_LOOK_COLORS);
		p += DF_LOOK_COLORS;
		f->blank = *p++ != 0;
		if (out->has_layout)
		{
			memcpy(f->layout, p, sizeof f->layout);
			p += sizeof f->layout;
		}
	}
	return DD_OK;
}

/* ---- Comparing ----------------------------------------------------------------------------------------------- */

df_look_options df_look_options_default(void)
{
	return (df_look_options){.brightness = true,
	                         .warmth = true,
	                         .colors = true,
	                         .contrast = true,
	                         .whole_clip = false,
	                         .looseness = 40.0};
}

bool df_look_options_eq(const df_look_options* a, const df_look_options* b)
{
	return a->brightness == b->brightness && a->warmth == b->warmth && a->colors == b->colors &&
	       a->contrast == b->contrast && a->layout == b->layout && a->whole_clip == b->whole_clip &&
	       fabs(a->looseness - b->looseness) < 0.001;
}

float df_look_limit(double looseness)
{
	/* The near end is where the choice is fine, so the slider moves slowly there. Set on a collection of 6,900 clips,
	   where the four switches on at the start list about 200 clips in the middle and two in three at the far end. */
	const double at = looseness <= 0.0 ? 0.0 : looseness >= 100.0 ? 1.0 : looseness / 100.0;
	return (float)(3.0 + 27.0 * pow(at, 1.3));
}

static float apart(uint8_t a, uint8_t b)
{
	return (float)(a > b ? a - b : b - a);
}

static float at_most_one(float v)
{
	return v < 1.0f ? v : 1.0f;
}

/* A frame's layout in the cells it is compared in, each as it differs from the whole, so that a darker or a warmer
   picture laid out alike is alike: that difference is the other switches'. */
typedef struct look_cells
{
	float v[LOOK_CELLS * LOOK_CELLS][3];
} look_cells;

static void cells_of(const df_look_frame* f, look_cells* out)
{
	enum
	{
		SIDE = DF_LOOK_GRID / LOOK_CELLS
	};
	memset(out, 0, sizeof *out);
	float mean[3] = {0};
	for (size_t row = 0; row < DF_LOOK_GRID; ++row)
	{
		for (size_t col = 0; col < DF_LOOK_GRID; ++col)
		{
			float* cell = out->v[row / SIDE * LOOK_CELLS + col / SIDE];
			for (size_t i = 0; i < 3; ++i)
			{
				const float v = (float)f->layout[row][col][i] * (i == 0 ? 1.0f / 2.55f : 1.0f);
				cell[i] += v / (float)(SIDE * SIDE);
				mean[i] += v / (float)(DF_LOOK_GRID * DF_LOOK_GRID);
			}
		}
	}
	for (size_t c = 0; c < LOOK_CELLS * LOOK_CELLS; ++c)
	{
		for (size_t i = 0; i < 3; ++i)
		{
			out->v[c][i] -= mean[i];
		}
	}
}

/* 0 to 1, on the scale of the other switches: two moments of one clip are about 0.05 away, and most pairs of unlike
   pictures 0.15 or more. */
static float cells_apart(const look_cells* a, const look_cells* b)
{
	float sum = 0.0f;
	for (size_t c = 0; c < LOOK_CELLS * LOOK_CELLS; ++c)
	{
		for (size_t i = 0; i < 3; ++i)
		{
			const float d = a->v[c][i] - b->v[c][i];
			sum += d * d;
		}
	}
	return at_most_one(sqrtf(sum / (float)(LOOK_CELLS * LOOK_CELLS)) / 135.0f);
}

/* The greatest difference of any switch that is on: each has to match by itself, and none makes up for another.
   a_cells and b_cells are read only where the layout is compared. */
static float frames_apart(const df_look_frame* a, const look_cells* a_cells, const df_look_frame* b,
                          const look_cells* b_cells, const df_look_options* options)
{
	float worst = 0.0f;
	if (options->brightness)
	{
		/* Half the range from black to white is as far apart as two frames are called. */
		const float d = at_most_one((apart(a->light_mean, b->light_mean) + apart(a->light_median, b->light_median)) /
		                            255.0f);
		worst = d > worst ? d : worst;
	}
	if (options->warmth)
	{
		const float warm = apart(a->warmth, b->warmth) / 40.0f;
		const float tint = apart(a->tint, b->tint) / 60.0f;
		const float d = at_most_one(sqrtf(warm * warm + tint * tint));
		worst = d > worst ? d : worst;
	}
	if (options->colors)
	{
		uint32_t moved = 0;
		for (size_t i = 0; i < DF_LOOK_COLORS; ++i)
		{
			moved += (uint32_t)(a->color[i] > b->color[i] ? a->color[i] - b->color[i] : b->color[i] - a->color[i]);
		}
		const float d = at_most_one((float)moved / 510.0f);
		worst = d > worst ? d : worst;
	}
	if (options->contrast)
	{
		const float spread = apart(a->light_spread, b->light_spread) / 5.1f / 25.0f;
		const float range = fabsf((float)(a->light_high - a->light_low) - (float)(b->light_high - b->light_low)) /
		                    2.55f / 80.0f;
		const float d = at_most_one((spread + range) * 0.5f);
		worst = d > worst ? d : worst;
	}
	if (options->layout)
	{
		const float d = cells_apart(a_cells, b_cells);
		worst = d > worst ? d : worst;
	}
	return 100.0f * worst;
}

float df_look_frame_distance(const df_look_frame* a, const df_look_frame* b, const df_look_options* options)
{
	look_cells a_cells;
	look_cells b_cells;
	cells_of(a, &a_cells);
	cells_of(b, &b_cells);
	return frames_apart(a, &a_cells, b, &b_cells, options);
}

/* Whether frame i of clip takes part: a fade's black does not, unless the clip is nothing else. */
static bool frame_counts(const df_look_clip* clip, uint32_t i, bool all_blank)
{
	return all_blank || !clip->frames[i].blank;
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

/* start_cells holds start's frames' layouts, read only where the layout is compared. */
static df_look_distance clips_apart(const df_look_clip* start, const look_cells* start_cells, const df_look_clip* clip,
                                    const df_look_options* options)
{
	df_look_distance best = {-1.0f, 0, 0};
	if (options->layout && !clip->has_layout)
	{
		return best;
	}
	const bool start_blank = is_all_blank(start);
	const bool clip_blank = is_all_blank(clip);

	/* For each frame, how close the other clip comes to it. */
	float near_start[DF_LOOK_FRAMES];
	float near_clip[DF_LOOK_FRAMES];
	for (size_t i = 0; i < DF_LOOK_FRAMES; ++i)
	{
		near_start[i] = -1.0f;
		near_clip[i] = -1.0f;
	}

	for (uint32_t c = 0; c < clip->count; ++c)
	{
		if (!frame_counts(clip, c, clip_blank))
		{
			continue;
		}
		look_cells cells;
		if (options->layout)
		{
			cells_of(&clip->frames[c], &cells);
		}
		for (uint32_t s = 0; s < start->count; ++s)
		{
			if (!frame_counts(start, s, start_blank))
			{
				continue;
			}
			const float d = frames_apart(&start->frames[s], &start_cells[s], &clip->frames[c], &cells, options);
			if (best.distance < 0.0f || d < best.distance)
			{
				best.distance = d;
				best.time_ms = clip->frames[c].time_ms;
				best.start_ms = start->frames[s].time_ms;
			}
			if (near_clip[c] < 0.0f || d < near_clip[c])
			{
				near_clip[c] = d;
			}
			if (near_start[s] < 0.0f || d < near_start[s])
			{
				near_start[s] = d;
			}
		}
	}
	if (!options->whole_clip || best.distance < 0.0f)
	{
		return best;
	}

	/* Each clip's frames against the nearest of the other's, and the worse way counts, so neither may hold a look the other
	   lacks. */
	float sums[2] = {0};
	uint32_t counts[2] = {0};
	for (size_t i = 0; i < DF_LOOK_FRAMES; ++i)
	{
		if (near_start[i] >= 0.0f)
		{
			sums[0] += near_start[i];
			++counts[0];
		}
		if (near_clip[i] >= 0.0f)
		{
			sums[1] += near_clip[i];
			++counts[1];
		}
	}
	const float to_clip = sums[0] / (float)counts[0];
	const float to_start = sums[1] / (float)counts[1];
	return (df_look_distance){to_clip > to_start ? to_clip : to_start, 0, 0};
}

/* Fills cells for start; false where the layout is to be compared and it has none. */
static bool prepare_start(const df_look_clip* start, const df_look_options* options, look_cells cells[DF_LOOK_FRAMES])
{
	for (uint32_t i = 0; options->layout && i < start->count; ++i)
	{
		cells_of(&start->frames[i], &cells[i]);
	}
	return !options->layout || start->has_layout;
}

df_look_distance df_look_compare(const df_look_clip* start, const df_look_clip* clip, const df_look_options* options)
{
	look_cells cells[DF_LOOK_FRAMES];
	return prepare_start(start, options, cells) ? clips_apart(start, cells, clip, options)
	                                            : (df_look_distance){-1.0f, 0, 0};
}

/* ---- Reading a clip ------------------------------------------------------------------------------------------ */

static uint32_t ms_of(double seconds)
{
	return seconds > 0.0 ? (uint32_t)(seconds * 1000.0 + 0.5) : 0u;
}

static df_av_format_decoder* open_decoder(dd_string path)
{
	df_av_format_decoder* decoder = df_av_format_decoder_create();
	if (decoder != NULL && !df_av_format_decoder_open_path(decoder, path, DF_MEDIA_INTENT_THUMBNAIL))
	{
		df_av_format_decoder_destroy(decoder);
		return NULL;
	}
	if (decoder != NULL)
	{
		df_av_format_decoder_init_streams(decoder, -1, -1, false, true, false);
	}
	return decoder;
}

/* Measures the frame if it differs in time from the last one kept. */
static void keep_frame(df_look_clip* clip, const df_image* img, uint32_t time_ms)
{
	if (clip->count < DF_LOOK_FRAMES && df_look_measure(img, time_ms, &clip->frames[clip->count]))
	{
		++clip->count;
	}
}

bool df_look_read_clip(dd_string path, int64_t stamp, df_look_clip* out)
{
	memset(out, 0, sizeof *out);
	out->stamp = stamp;
	out->has_layout = true;
	df_av_format_decoder* decoder = open_decoder(path);
	if (decoder == NULL)
	{
		return false;
	}
	const ld_size bound = {LOOK_SAMPLE_SIZE, LOOK_SAMPLE_SIZE};
	const double begin = df_av_format_decoder_start_time(decoder);
	const double end = df_av_format_decoder_end_time(decoder);
	const double length = end > begin ? end - begin : 0.0;
	const uint32_t halves = (uint32_t)(length * 2.0) + 1u;
	const uint32_t wanted = halves < DF_LOOK_FRAMES ? halves : DF_LOOK_FRAMES;
	const double step = length / wanted;

	/* A key frame decodes alone, so it is far the cheapest to read: one from each part of the clip. */
	const df_av_key_frame_codec* codec = df_av_format_decoder_key_frame_codec(decoder);
	double last = -1.0;
	for (uint32_t i = 0; codec != NULL && i < wanted && !df_app_is_closing(); ++i)
	{
		const double from = begin + step * i;
		if (last >= from + step)
		{
			continue; /* the frame kept last lies beyond this part: no key frame is in it */
		}
		df_av_key_frame key;
		df_av_key_frame_init(&key);
		const bool found = df_av_format_decoder_read_key_frame(decoder, from, false, &key);
		if (found && key.time > last + 0.001)
		{
			const df_image* img = df_av_decode_key_frame(codec, &key, bound);
			last = key.time;
			keep_frame(out, img, ms_of(key.time));
			df_image_release(img);
		}
		df_av_key_frame_free(&key);
		if (!found)
		{
			break;
		}
	}
	df_av_key_frame_codec_release(codec);

	/* Few key frames would leave most of the clip unseen, so its parts are decoded up to instead. */
	if (out->count * 2u < wanted && !df_app_is_closing())
	{
		df_look_clip whole;
		memset(&whole, 0, sizeof whole);
		whole.stamp = stamp;
		whole.has_layout = true;
		const uint32_t parts = wanted < DF_LOOK_FRAMES / 2 ? wanted : DF_LOOK_FRAMES / 2;
		for (uint32_t i = 0; i < parts && !df_app_is_closing(); ++i)
		{
			df_image* img = NULL;
			const double at = begin + length * (i + 0.5) / parts;
			if (df_av_format_decoder_extract_frame_at(decoder, &img, bound, at, 0.05, NULL, 0))
			{
				keep_frame(&whole, img, ms_of(at));
			}
			df_image_release(img);
		}
		if (whole.count > out->count)
		{
			*out = whole;
		}
	}
	df_av_format_decoder_destroy(decoder);
	return out->count > 0;
}

const df_image* df_look_read_frame(dd_string path, uint32_t time_ms, ld_size bound)
{
	df_av_format_decoder* decoder = open_decoder(path);
	if (decoder == NULL)
	{
		return NULL;
	}
	const double at = (double)time_ms / 1000.0;
	const df_image* result = NULL;
	const df_av_key_frame_codec* codec = df_av_format_decoder_key_frame_codec(decoder);
	df_av_key_frame key;
	df_av_key_frame_init(&key);
	if (codec != NULL && df_av_format_decoder_read_key_frame(decoder, at - 0.0005, false, &key) &&
	    fabs(key.time - at) < 0.002)
	{
		result = df_av_decode_key_frame(codec, &key, bound);
	}
	df_av_key_frame_free(&key);
	df_av_key_frame_codec_release(codec);
	if (result == NULL)
	{
		df_image* img = NULL;
		if (df_av_format_decoder_extract_frame_at(decoder, &img, bound, at, 0.05, NULL, 0))
		{
			result = img;
		}
		else
		{
			df_image_release(img);
		}
	}
	df_av_format_decoder_destroy(decoder);
	return result;
}

/* ---- The store ----------------------------------------------------------------------------------------------- */

typedef struct look_entry
{
	uint64_t key;
	dd_string path; /* interned */
	df_look_clip clip;
} look_entry;

void df_looks_init(df_looks* self, struct df_index_state* index)
{
	memset(self, 0, sizeof *self);
	self->index = index;
	self->options = df_look_options_default();
	df_array_init(&self->clips, sizeof(look_entry));
	df_hash_init(&self->by_key);
	df_hash_init(&self->unreadable);
	const dd_status st = sys_event_init(&self->wake, false, false, NULL);
	if (st != DD_OK)
	{
		df_log(df_cs("df_looks_init"), dd_status_name(st));
	}
}

void df_looks_free(df_looks* self)
{
	df_array_free(&self->clips);
	df_hash_free(&self->by_key);
	df_hash_free(&self->unreadable);
	sys_event_destroy(&self->wake);
}

void df_looks_configure(df_looks* self, bool enabled)
{
	sys_atomic_store_u32(&self->enabled, enabled ? 1u : 0u);
}

bool df_looks_is_enabled(const df_looks* self)
{
	return sys_atomic_load_u32(&self->enabled) != 0;
}

uint32_t df_looks_generation(const df_looks* self)
{
	return sys_atomic_load_u32(&self->generation);
}

static void answers_changed(df_looks* self)
{
	sys_atomic_add_u32(&self->generation, 1u);
}

df_look_progress df_looks_progress(const df_looks* self)
{
	df_looks* const s = (df_looks*)(uintptr_t)self;
	sys_mutex_lock_shared(&s->rw);
	df_look_progress result = s->progress;
	sys_mutex_unlock_shared(&s->rw);
	result.running = sys_atomic_load_u32(&s->scanning) != 0 || sys_atomic_load_u32(&s->loading) != 0;
	result.held = sys_atomic_load_u32(&s->held) != 0;
	return result;
}

bool df_looks_set_options(df_looks* self, const df_look_options* options)
{
	sys_mutex_lock_exclusive(&self->rw);
	const bool changed = !df_look_options_eq(&self->options, options);
	self->options = *options;
	sys_mutex_unlock_exclusive(&self->rw);
	return changed;
}

df_look_options df_looks_options(const df_looks* self)
{
	df_looks* const s = (df_looks*)(uintptr_t)self;
	sys_mutex_lock_shared(&s->rw);
	const df_look_options result = s->options;
	sys_mutex_unlock_shared(&s->rw);
	return result;
}

dd_status df_looks_add(df_looks* self, dd_string path, const df_look_clip* clip)
{
	const uint64_t key = df_item_key(path);
	dd_status st = DD_OK;
	sys_mutex_lock_exclusive(&self->rw);
	uint64_t at = 0;
	if (df_hash_get(&self->by_key, key, &at))
	{
		((look_entry*)df_array_at(&self->clips, (size_t)at))->clip = *clip;
	}
	else
	{
		st = df_hash_put(&self->by_key, key, self->clips.count);
		look_entry* e = st == DD_OK ? (look_entry*)df_array_push(&self->clips) : NULL;
		if (e != NULL)
		{
			*e = (look_entry){.key = key, .path = df_intern(path), .clip = *clip};
		}
		else if (st == DD_OK)
		{
			(void)df_hash_remove(&self->by_key, key);
			st = DD_NO_MEMORY;
		}
	}
	(void)df_hash_remove(&self->unreadable, key);
	sys_mutex_unlock_exclusive(&self->rw);
	return st;
}

bool df_looks_find(const df_looks* self, dd_string path, df_look_clip* out)
{
	df_looks* const s = (df_looks*)(uintptr_t)self;
	const uint64_t key = df_item_key(path);
	uint64_t at = 0;
	sys_mutex_lock_shared(&s->rw);
	const bool found = df_hash_get(&s->by_key, key, &at);
	if (found && out != NULL)
	{
		*out = ((const look_entry*)df_array_at(&s->clips, (size_t)at))->clip;
	}
	sys_mutex_unlock_shared(&s->rw);
	return found;
}

size_t df_looks_count(const df_looks* self)
{
	df_looks* const s = (df_looks*)(uintptr_t)self;
	sys_mutex_lock_shared(&s->rw);
	const size_t result = s->clips.count;
	sys_mutex_unlock_shared(&s->rw);
	return result;
}

/* The look the search began with, copied into out: start's own, or its frame's at *moment_ms. */
static bool find_start(const df_looks* self, dd_string start, const uint32_t* moment_ms, df_look_clip* out)
{
	if (moment_ms == NULL)
	{
		return df_looks_find(self, start, out);
	}
	df_looks* const s = (df_looks*)(uintptr_t)self;
	sys_mutex_lock_shared(&s->rw);
	const bool found = s->from_moment && s->moment_ms == *moment_ms && s->moment.count > 0 &&
	                   df_item_key(s->start) == df_item_key(start);
	if (found && out != NULL)
	{
		*out = s->moment;
	}
	sys_mutex_unlock_shared(&s->rw);
	return found;
}

bool df_looks_start_is_read(const df_looks* self, dd_string path, const uint32_t* moment_ms)
{
	df_look_clip start;
	const df_look_options options = df_looks_options(self);
	return find_start(self, path, moment_ms, &start) && (start.has_layout || !options.layout);
}

dd_status df_looks_query(const df_looks* self, dd_string start, const uint32_t* moment_ms, const df_cancel* cancel,
                         uint32_t cancel_gen, df_array* out)
{
	enum
	{
		CHUNK = 64
	};
	df_looks* const s = (df_looks*)(uintptr_t)self;
	df_look_clip from;
	if (!find_start(self, start, moment_ms, &from))
	{
		return DD_NOT_FOUND;
	}
	const uint64_t start_key = df_item_key(start);
	df_look_options options = df_looks_options(self);
	options.whole_clip = options.whole_clip && moment_ms == NULL; /* a moment has no whole to compare */
	look_cells from_cells[DF_LOOK_FRAMES];
	if (!prepare_start(&from, &options, from_cells))
	{
		return DD_NOT_FOUND;
	}
	const float limit = df_look_limit(options.looseness);
	look_entry* chunk = (look_entry*)dd_alloc(df_alloc(), CHUNK * sizeof(look_entry));
	if (chunk == NULL)
	{
		return DD_NO_MEMORY;
	}

	/* The clips are copied out in pieces, so the scan never waits for the comparing. */
	dd_status st = DD_OK;
	for (size_t at = 0; st == DD_OK && !df_cancelled(cancel, cancel_gen);)
	{
		sys_mutex_lock_shared(&s->rw);
		const size_t left = at < s->clips.count ? s->clips.count - at : 0;
		const size_t n = left < CHUNK ? left : CHUNK;
		if (n > 0)
		{
			memcpy(chunk, df_array_at(&s->clips, at), n * sizeof(look_entry));
		}
		sys_mutex_unlock_shared(&s->rw);
		if (n == 0)
		{
			break;
		}
		at += n;
		for (size_t i = 0; i < n; ++i)
		{
			if (chunk[i].key == start_key)
			{
				continue;
			}
			const df_look_distance d = clips_apart(&from, from_cells, &chunk[i].clip, &options);
			if (d.distance < 0.0f || d.distance > limit)
			{
				continue;
			}
			df_look_match* m = (df_look_match*)df_array_push(out);
			if (m == NULL)
			{
				st = DD_NO_MEMORY;
				break;
			}
			*m = (df_look_match){chunk[i].path, d.distance, d.time_ms, d.start_ms};
		}
	}
	dd_free(df_alloc(), chunk, CHUNK * sizeof(look_entry));
	return st;
}

/* ---- What the index keeps ------------------------------------------------------------------------------------ */

static void write_batch_release(void* block)
{
	df_array* writes = (df_array*)block;
	for (size_t i = 0; i < writes->count; ++i)
	{
		df_array_free(&((df_look_write*)df_array_at(writes, i))->record);
	}
	df_array_free(writes);
	dd_free(df_alloc(), writes, sizeof *writes);
}

static void write_batch_task(void* block)
{
	const df_array* writes = (const df_array*)block;
	df_database_write_looks(df_app_database(), (const df_look_write*)writes->p, writes->count);
	write_batch_release(block);
}

static df_array* write_batch_make(void)
{
	df_array* writes = (df_array*)dd_alloc(df_alloc(), sizeof *writes);
	if (writes != NULL)
	{
		df_array_init(writes, sizeof(df_look_write));
	}
	return writes;
}

/* Hands writes to the database's thread, leaving *writes null. Refused, the clips are read again another day. */
static void write_batch_post(df_array** writes)
{
	df_array* const batch = *writes;
	*writes = NULL;
	if (batch == NULL)
	{
		return;
	}
	const dd_status st = df_async_post_owned(DF_QUEUE_DATABASE, write_batch_task, batch, write_batch_release);
	if (st != DD_OK)
	{
		df_log(df_cs("similar looks"), dd_status_name(st));
	}
}

static void write_one(const df_look_write* write)
{
	df_array* batch = write_batch_make();
	df_look_write* slot = batch != NULL ? (df_look_write*)df_array_push(batch) : NULL;
	if (slot == NULL)
	{
		if (batch != NULL)
		{
			write_batch_release(batch);
		}
		return;
	}
	*slot = *write;
	df_array_init(&slot->record, sizeof(uint8_t));
	write_batch_post(&batch);
}

void df_looks_load(df_looks* self, dd_string path, int64_t stamp, dd_view_u8 record)
{
	df_look_clip clip;
	if (df_look_unpack(record, &clip) != DD_OK)
	{
		return; /* another version's: the scan reads the clip again */
	}
	clip.stamp = stamp;
	if (!df_looks_find(self, path, NULL))
	{
		(void)df_looks_add(self, path, &clip);
	}
}

void df_looks_loaded(df_looks* self)
{
	sys_atomic_store_u32(&self->loaded, 1u);
	sys_atomic_store_u32(&self->loading, 0u);
	answers_changed(self);
}

static void load_task(dd_view_u8 payload)
{
	df_looks* self = *(df_looks* const*)payload.p;
	df_database_load_looks(df_app_database(), self);
	df_looks_loaded(self);
	df_looks_start_scan(self);
}

void df_looks_restamp(df_looks* self, dd_string path, int64_t from, int64_t to)
{
	bool held = false;
	uint64_t at = 0;
	const uint64_t key = df_item_key(path);
	sys_mutex_lock_exclusive(&self->rw);
	if (df_hash_get(&self->by_key, key, &at))
	{
		df_look_clip* clip = &((look_entry*)df_array_at(&self->clips, (size_t)at))->clip;
		held = clip->stamp == from;
		if (held)
		{
			clip->stamp = to;
		}
	}
	sys_mutex_unlock_exclusive(&self->rw);
	/* Nothing in the store may still mean something in the index, where this session has not read it. */
	if (held || (df_looks_is_enabled(self) && sys_atomic_load_u32(&self->loaded) == 0))
	{
		const df_look_write write = {.path = df_intern(path), .stamp = to, .from = from};
		write_one(&write);
	}
}

void df_looks_moved(df_looks* self, dd_string from, dd_string to)
{
	const uint64_t key_from = df_item_key(from);
	const uint64_t key_to = df_item_key(to);
	uint64_t at = 0;
	bool moved = false;
	if (key_from == key_to)
	{
		return;
	}
	const dd_string path = df_intern(to);
	sys_mutex_lock_exclusive(&self->rw);
	if (df_hash_get(&self->by_key, key_from, &at) && !df_hash_get(&self->by_key, key_to, NULL) &&
	    df_hash_put(&self->by_key, key_to, at) == DD_OK)
	{
		(void)df_hash_remove(&self->by_key, key_from);
		look_entry* e = (look_entry*)df_array_at(&self->clips, (size_t)at);
		e->key = key_to;
		e->path = path;
		moved = true;
	}
	if (self->start.len > 0 && df_item_key(self->start) == key_from)
	{
		self->start = path;
	}
	sys_mutex_unlock_exclusive(&self->rw);
	if (moved)
	{
		const df_look_write write = {.path = df_intern(from), .moved_to = path};
		write_one(&write);
		answers_changed(self);
	}
}

/* ---- The scan ------------------------------------------------------------------------------------------------ */

typedef struct look_candidate
{
	dd_string path; /* interned */
	int64_t modified;
	bool near_start; /* in the starting clip's folder: read before the rest */
} look_candidate;

typedef struct look_visit
{
	df_looks* looks;
	df_array* candidates;
	dd_string start_folder;
	df_look_progress* counted;
} look_visit;

static void visit_video(void* ctx, dd_string path, const df_index_file* file, bool video)
{
	look_visit* v = (look_visit*)ctx;
	if (!video)
	{
		return;
	}
	++v->counted->eligible;
	const uint64_t key = df_item_key(path);
	uint64_t at = 0;
	uint64_t stamp = 0;
	sys_mutex_lock_shared(&v->looks->rw);
	const look_entry* e = df_hash_get(&v->looks->by_key, key, &at)
	                          ? (const look_entry*)df_array_at(&v->looks->clips, (size_t)at)
	                          : NULL;
	bool known = e != NULL && e->clip.stamp == file->file_modified && e->clip.has_layout;
	known = known || (df_hash_get(&v->looks->unreadable, key, &stamp) && (int64_t)stamp == file->file_modified);
	sys_mutex_unlock_shared(&v->looks->rw);
	if (known)
	{
		++v->counted->done;
		return;
	}
	look_candidate* c = (look_candidate*)df_array_push(v->candidates);
	if (c != NULL)
	{
		*c = (look_candidate){df_intern(path), file->file_modified,
		                      df_text_ieq(sys_path_folder(path), v->start_folder)};
	}
}

static int32_t cmp_candidate(void* ctx, const void* a, const void* b)
{
	(void)ctx;
	const look_candidate* l = (const look_candidate*)a;
	const look_candidate* r = (const look_candidate*)b;
	if (l->near_start != r->near_start)
	{
		return l->near_start ? -1 : 1;
	}
	return txt_icmp(l->path, r->path);
}

static bool path_is_there(dd_string path)
{
	sys_file_info info;
	return sys_path_info(path, &info, NULL) == DD_OK;
}

static bool may_read(const df_looks* self)
{
	return !df_app_is_closing() && df_looks_is_enabled(self) && sys_atomic_load_u32(&self->held) == 0;
}

/* Reads path, puts it in the store and in batch. */
static void read_into_store(df_looks* self, dd_string path, int64_t modified, df_array** batch)
{
	df_look_clip clip;
	if (!df_look_read_clip(path, modified, &clip))
	{
		/* A drive pulled out while it was read is no fault of the file's. */
		if (!df_app_is_closing() && path_is_there(path))
		{
			sys_mutex_lock_exclusive(&self->rw);
			(void)df_hash_put(&self->unreadable, df_item_key(path), (uint64_t)modified);
			sys_mutex_unlock_exclusive(&self->rw);
		}
		return;
	}
	if (df_app_is_closing() || df_looks_add(self, path, &clip) != DD_OK)
	{
		return; /* cut short, it holds only the first of the clip */
	}
	answers_changed(self);

	if (*batch == NULL)
	{
		*batch = write_batch_make();
	}
	df_look_write* write = *batch != NULL ? (df_look_write*)df_array_push(*batch) : NULL;
	if (write != NULL)
	{
		*write = (df_look_write){.path = path, .stamp = modified};
		df_array_init(&write->record, sizeof(uint8_t));
		(void)df_look_pack(&clip, &write->record);
	}
}

/* Reads the frame the search began with, if it began with one and it has not been read. */
static void read_moment(df_looks* self)
{
	sys_mutex_lock_shared(&self->rw);
	const dd_string start = self->start;
	const uint32_t at = self->moment_ms;
	const bool wanted = self->from_moment && self->moment.count == 0 && !self->moment_failed;
	sys_mutex_unlock_shared(&self->rw);
	if (!wanted || df_app_is_closing())
	{
		return;
	}
	const ld_size bound = {LOOK_SAMPLE_SIZE, LOOK_SAMPLE_SIZE};
	const df_image* img = df_look_read_frame(start, at, bound);
	df_look_frame frame;
	const bool ok = df_look_measure(img, at, &frame);
	df_image_release(img);
	sys_mutex_lock_exclusive(&self->rw);
	if (self->from_moment && self->moment_ms == at && dd_string_eq(self->start, start)) /* else it began again */
	{
		self->moment_failed = !ok;
		self->moment.count = ok ? 1u : 0u;
		self->moment.has_layout = true;
		self->moment.frames[0] = frame;
	}
	sys_mutex_unlock_exclusive(&self->rw);
	answers_changed(self);
}

/* The starting clip is what everything is compared with, so it is read whatever plays, and wherever it is. */
static void read_start(df_looks* self, df_array** batch)
{
	read_moment(self);
	sys_mutex_lock_shared(&self->rw);
	const dd_string start = self->start;
	sys_mutex_unlock_shared(&self->rw);
	if (start.len == 0 || df_app_is_closing())
	{
		return;
	}
	sys_file_info info;
	if (sys_path_info(start, &info, NULL) != DD_OK)
	{
		return;
	}
	df_index_file file;
	const int64_t modified = df_index_state_find_item(self->index, start, &file) ? file.file_modified : info.modified;
	df_look_clip held;
	if (!df_looks_find(self, start, &held) || held.stamp != modified || !held.has_layout)
	{
		read_into_store(self, start, modified, batch);
		write_batch_post(batch);
	}
}

static void scan_pass(df_looks* self)
{
	enum
	{
		WRITE_BATCH = 8,
		WAIT_MS = 100
	};
	df_array* batch = NULL;
	read_start(self, &batch);

	df_look_progress counted;
	memset(&counted, 0, sizeof counted);
	df_array candidates;
	df_array_init(&candidates, sizeof(look_candidate));
	sys_mutex_lock_shared(&self->rw);
	const dd_string start = self->start;
	sys_mutex_unlock_shared(&self->rw);
	look_visit visit = {self, &candidates, sys_path_folder(start), &counted};
	df_index_state_visit_collection_pictures(self->index, false, true, visit_video, &visit);
	(void)df_array_sort(&candidates, cmp_candidate, NULL);
	/* Counted while held too, so the strip can say what waits. */
	sys_mutex_lock_exclusive(&self->rw);
	self->progress = counted;
	sys_mutex_unlock_exclusive(&self->rw);

	df_scan_io_gate* gate = self->index->faces != NULL ? &self->index->faces->scan_io : NULL;
	dd_arena scratch;
	dd_arena_init_growable(&scratch, df_alloc(), 1024);
	dd_string folder = df_string_empty();
	bool folder_there = false;
	bool seek_free = false;

	for (size_t i = 0; i < candidates.count && may_read(self); ++i)
	{
		if (sys_atomic_load_u32(&self->wanted) != 0)
		{
			break; /* another starting clip, or a changed collection: the next pass begins with it */
		}
		const look_candidate* c = (const look_candidate*)df_array_at(&candidates, i);
		const dd_string its_folder = sys_path_folder(c->path);
		if (!dd_string_eq(its_folder, folder))
		{
			folder = its_folder;
			folder_there = path_is_there(folder);
			sys_storage storage;
			memset(&storage, 0, sizeof storage);
			seek_free = folder_there && sys_storage_of(folder, &scratch, &storage, NULL) == DD_OK && storage.seek_free;
		}
		if (!folder_there)
		{
			continue; /* its drive is not connected: another pass reads it */
		}

		/* The index's own reading comes first, and a disk that seeks serves one reader at a time. */
		df_scan_io_permit permit;
		bool may_start = false;
		while (may_read(self) && sys_atomic_load_u32(&self->wanted) == 0)
		{
			may_start = sys_atomic_load_u32(&self->index->scanning_items) == 0 &&
			            (gate == NULL || df_scan_io_gate_try_start_face(gate, seek_free, &permit));
			if (may_start)
			{
				break;
			}
			(void)sys_event_wait(&self->wake, WAIT_MS);
		}
		if (!may_start)
		{
			break;
		}

		df_index_file file;
		if (df_index_state_find_scanned_item(self->index, c->path, &file) && file.file_modified == c->modified)
		{
			read_into_store(self, c->path, c->modified, &batch);
		}
		if (gate != NULL)
		{
			df_scan_io_permit_release(&permit);
		}
		if (batch != NULL && batch->count >= WRITE_BATCH)
		{
			write_batch_post(&batch);
		}
		sys_mutex_lock_exclusive(&self->rw);
		++self->progress.done;
		sys_mutex_unlock_exclusive(&self->rw);
	}
	write_batch_post(&batch);
	dd_arena_free(&scratch);
	df_array_free(&candidates);
}

static void scan_task(dd_view_u8 payload)
{
	df_looks* self = *(df_looks* const*)payload.p;
	sys_atomic_store_u32(&self->wanted, 0u);
	scan_pass(self);
	sys_atomic_store_u32(&self->scanning, 0u);
	answers_changed(self);
	if (sys_atomic_load_u32(&self->wanted) != 0 && !df_app_is_closing())
	{
		df_looks_start_scan(self);
	}
}

void df_looks_start_scan(df_looks* self)
{
	if (!df_looks_is_enabled(self) || df_app_is_closing())
	{
		return;
	}
	if (sys_atomic_load_u32(&self->loaded) == 0)
	{
		if (sys_atomic_exchange_u32(&self->loading, 1u) == 0)
		{
			const dd_status st = df_async_post(DF_QUEUE_DATABASE, load_task, DF_PAYLOAD(self));
			if (st != DD_OK)
			{
				df_log(df_cs("similar looks"), dd_status_name(st));
				sys_atomic_store_u32(&self->loading, 0u);
			}
		}
		return;
	}
	sys_atomic_store_u32(&self->wanted, 1u);
	if (sys_atomic_exchange_u32(&self->scanning, 1u) != 0)
	{
		sys_event_set(&self->wake);
		return;
	}
	const dd_status st = df_async_post(DF_QUEUE_LOOKS, scan_task, DF_PAYLOAD(self));
	if (st != DD_OK)
	{
		df_log(df_cs("similar looks"), dd_status_name(st));
		sys_atomic_store_u32(&self->scanning, 0u);
	}
}

void df_looks_begin(df_looks* self, dd_string path, const uint32_t* moment_ms)
{
	const dd_string start = df_intern(path);
	sys_mutex_lock_exclusive(&self->rw);
	self->start = start;
	self->from_moment = moment_ms != NULL;
	self->moment_failed = false;
	self->moment_ms = moment_ms != NULL ? *moment_ms : 0u;
	self->moment.count = 0;
	(void)df_hash_remove(&self->unreadable, df_item_key(start));
	sys_mutex_unlock_exclusive(&self->rw);
	sys_atomic_store_u32(&self->enabled, 1u);
	df_looks_start_scan(self);
}

void df_looks_hold(df_looks* self, bool held)
{
	if ((sys_atomic_exchange_u32(&self->held, held ? 1u : 0u) != 0) == held)
	{
		return;
	}
	sys_event_set(&self->wake);
	if (!held)
	{
		df_looks_start_scan(self);
	}
}
