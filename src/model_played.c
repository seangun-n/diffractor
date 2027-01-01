// This file is part of the Diffractor photo and video organizer
// Copyright 2026  Zac Walker
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Purpose: Reads and writes the hidden file that keeps when a folder's videos were last played to their end. It is
// UTF-8 text: a heading with the format's version, then a line for each video, its time and its name. One played more than
// once has a second line after that, x, how often and its name, which versions that keep only times pass over.

#include "model_played.h"

#include "libdesktop/sys/file.h"
#include "libdesktop/sys/path.h"
#include "libdesktop/text/compare.h"
#include "libdesktop/text/strings.h"

#include <inttypes.h>
#include <stdio.h>

#define PLAYED_HEADING "Diffractor last played 1"

enum
{
	PLAYED_MAX_BYTES = 64 * 1024 * 1024 /* far beyond any folder's: a larger file is not ours */
};

bool df_played_is_own_file(dd_string name)
{
	const dd_string own = df_cs(DF_PLAYED_FILE_NAME);
	return name.len >= own.len && txt_icmp((dd_string){name.p, own.len}, own) == 0;
}

static dd_string played_path(dd_string folder, dd_slice_u8 out)
{
	return df_path_combine(folder, df_cs(DF_PLAYED_FILE_NAME), out);
}

/* The line at *pos without its end, *pos moved past it. */
static dd_string next_line(dd_string text, size_t* pos)
{
	const size_t start = *pos;
	size_t end = start;
	while (end < text.len && text.p[end] != '\n')
	{
		++end;
	}
	*pos = end < text.len ? end + 1 : end;
	if (end > start && text.p[end - 1] == '\r')
	{
		--end;
	}
	return (dd_string){text.p + start, end - start};
}

/* The number line starts with, *at moved past its digits; 0 where there is none. */
static int64_t leading_number(dd_string line, size_t* at)
{
	int64_t n = 0;
	while (*at < line.len && line.p[*at] >= '0' && line.p[*at] <= '9' && n <= (INT64_MAX - 9) / 10)
	{
		n = n * 10 + (line.p[(*at)++] - '0');
	}
	return n;
}

static dd_status parse_entries(dd_string text, df_array* out_entries)
{
	size_t pos = 0;
	if (!dd_string_eq(next_line(text, &pos), df_cs(PLAYED_HEADING)))
	{
		return DD_UNSUPPORTED;
	}
	while (pos < text.len)
	{
		const dd_string line = next_line(text, &pos);
		const bool counts = line.len > 0 && line.p[0] == 'x';
		size_t i = counts ? 1 : 0;
		const int64_t number = leading_number(line, &i);
		if (number == 0 || i + 1 >= line.len || line.p[i] != ' ')
		{
			continue; /* not a time and a name: a damaged line loses only itself */
		}
		const dd_string name = {line.p + i + 1, line.len - i - 1};
		if (counts)
		{
			df_played_entry* above = out_entries->count > 0
			                             ? (df_played_entry*)df_array_at(out_entries, out_entries->count - 1)
			                             : NULL;
			if (above != NULL && dd_string_eq(above->name, name))
			{
				above->plays = number < UINT32_MAX ? (uint32_t)number : UINT32_MAX;
			}
			continue;
		}
		df_played_entry* entry = (df_played_entry*)df_array_push(out_entries);
		if (entry == NULL)
		{
			return DD_NO_MEMORY;
		}
		entry->name = df_intern(name);
		entry->played = number;
		entry->plays = 1;
	}
	return DD_OK;
}

dd_status df_played_read(dd_string folder, df_array* out_entries)
{
	uint8_t path_buf[DF_PATH_CAP];
	const dd_string path = played_path(folder, dd_slice_of(path_buf, sizeof path_buf));
	if (path.len == 0)
	{
		return DD_INVALID_ARGUMENT;
	}
	size_t size = 0;
	dd_status st = sys_file_read_all(path, dd_slice_of(NULL, 0), &size, NULL);
	if (st == DD_NOT_FOUND)
	{
		return DD_OK;
	}
	if (st != DD_TOO_SMALL)
	{
		return st == DD_OK ? DD_UNSUPPORTED : st; /* empty: it has no heading */
	}
	if (size > PLAYED_MAX_BYTES)
	{
		return DD_UNSUPPORTED;
	}
	const size_t room = size;
	uint8_t* bytes = (uint8_t*)dd_alloc(df_alloc(), room);
	if (bytes == NULL)
	{
		return DD_NO_MEMORY;
	}
	st = sys_file_read_all(path, dd_slice_of(bytes, room), &size, NULL);
	if (st == DD_OK)
	{
		st = parse_entries((dd_string){bytes, size}, out_entries);
	}
	else if (st == DD_TOO_SMALL)
	{
		st = DD_CHANGED; /* it grew between the two reads */
	}
	dd_free(df_alloc(), bytes, room);
	return st;
}

static dd_status append_text(df_array* bytes, dd_string text)
{
	const size_t at = bytes->count;
	const dd_status st = df_array_reserve(bytes, at + text.len);
	if (st == DD_OK && text.len > 0)
	{
		memcpy((uint8_t*)bytes->p + at, text.p, text.len);
		bytes->count = at + text.len;
	}
	return st;
}

static dd_status append_line(df_array* bytes, const char* number, dd_string name)
{
	dd_status st = append_text(bytes, df_cs(number));
	st = st == DD_OK ? append_text(bytes, name) : st;
	return st == DD_OK ? append_text(bytes, df_cs("\n")) : st;
}

/* Writes bytes beside path and puts them in its place, hidden before they arrive, so the folder never shows them. */
static dd_status write_hidden(dd_string path, dd_view_u8 bytes)
{
	uint8_t staged_buf[DF_PATH_CAP];
	dd_string staged = df_string_empty();
	sys_file file = {0};
	dd_status st = sys_temp_file_beside(path, df_cs(".tmp"), dd_slice_of(staged_buf, sizeof staged_buf), &staged, &file,
	                                    NULL);
	if (st != DD_OK)
	{
		return st;
	}
	size_t written = 0;
	st = sys_file_write_at(&file, 0, bytes, &written, NULL);
	if (st == DD_OK && written != bytes.len)
	{
		st = DD_IO;
	}
	if (st == DD_OK)
	{
		st = sys_file_flush(&file, NULL);
	}
	(void)sys_file_close(&file);
	if (st == DD_OK)
	{
		(void)sys_path_set_attributes(staged, SYS_ATTR_HIDDEN, NULL); /* where unsupported, its dot hides it */
		st = sys_path_replace(staged, path, NULL);
	}
	if (st != DD_OK)
	{
		(void)sys_path_delete(staged, NULL);
	}
	return st;
}

static dd_status write_entries(dd_string folder, const df_array* entries)
{
	uint8_t path_buf[DF_PATH_CAP];
	const dd_string path = played_path(folder, dd_slice_of(path_buf, sizeof path_buf));
	if (path.len == 0)
	{
		return DD_INVALID_ARGUMENT;
	}
	df_array bytes;
	df_array_init(&bytes, sizeof(uint8_t));
	dd_status st = append_text(&bytes, df_cs(PLAYED_HEADING "\n"));
	for (size_t i = 0; st == DD_OK && i < entries->count; ++i)
	{
		const df_played_entry* entry = (const df_played_entry*)df_array_at(entries, i);
		char number[32];
		(void)snprintf(number, sizeof number, "%" PRId64 " ", entry->played);
		st = append_line(&bytes, number, entry->name);
		if (st == DD_OK && entry->plays > 1)
		{
			(void)snprintf(number, sizeof number, "x%" PRIu32 " ", entry->plays);
			st = append_line(&bytes, number, entry->name);
		}
	}
	if (st == DD_OK)
	{
		st = write_hidden(path, dd_view_u8_make((const uint8_t*)bytes.p, bytes.count));
	}
	df_array_free(&bytes);
	return st;
}

static size_t find_entry(const df_array* entries, dd_string name)
{
	for (size_t i = 0; i < entries->count; ++i)
	{
		if (txt_icmp(((const df_played_entry*)df_array_at(entries, i))->name, name) == 0)
		{
			return i;
		}
	}
	return entries->count;
}

static dd_status set_entry(df_array* entries, dd_string name, int64_t played, uint32_t plays)
{
	for (size_t i = 0; i < name.len; ++i)
	{
		if (name.p[i] == '\n' || name.p[i] == '\r')
		{
			return DD_UNSUPPORTED; /* a name of two lines, which only Linux allows */
		}
	}
	const size_t at = find_entry(entries, name);
	df_played_entry* entry = at < entries->count ? (df_played_entry*)df_array_at(entries, at)
	                                             : (df_played_entry*)df_array_push(entries);
	if (entry == NULL)
	{
		return DD_NO_MEMORY;
	}
	entry->name = df_intern(name);
	entry->played = played;
	entry->plays = plays;
	return DD_OK;
}

dd_status df_played_record(dd_string path, int64_t when, uint32_t plays)
{
	const dd_string folder = sys_path_folder(path);
	const dd_string name = sys_path_file_name(path);
	if (folder.len == 0 || name.len == 0 || when <= 0 || plays == 0)
	{
		return DD_INVALID_ARGUMENT;
	}
	df_array entries;
	df_array_init(&entries, sizeof(df_played_entry));
	/* A file that cannot be read is left as it is: writing over it would lose every other time it holds. */
	dd_status st = df_played_read(folder, &entries);
	if (st == DD_OK)
	{
		const size_t at = find_entry(&entries, name);
		const uint32_t before = at < entries.count ? ((const df_played_entry*)df_array_at(&entries, at))->plays : 0;
		st = set_entry(&entries, name, when, plays < UINT32_MAX - before ? before + plays : UINT32_MAX);
	}
	if (st == DD_OK)
	{
		st = write_entries(folder, &entries);
	}
	df_array_free(&entries);
	return st;
}

/* A folder's times while a batch of moves changes them. */
typedef struct played_folder
{
	dd_string path;
	df_array entries; /* df_played_entry */
	dd_status read;
	bool changed;
} played_folder;

/* The folder's record in folders, read the first time it is asked for; null where it cannot be held. */
static played_folder* folder_of(df_array* folders, dd_string path)
{
	for (size_t i = 0; i < folders->count; ++i)
	{
		played_folder* held = (played_folder*)df_array_at(folders, i);
		if (txt_icmp(held->path, path) == 0)
		{
			return held;
		}
	}
	played_folder* added = (played_folder*)df_array_push(folders);
	if (added != NULL)
	{
		memset(added, 0, sizeof *added);
		added->path = path;
		df_array_init(&added->entries, sizeof(df_played_entry));
		added->read = df_played_read(path, &added->entries);
	}
	return added;
}

dd_status df_played_move(df_folder_move_view files, bool* out_changed)
{
	*out_changed = false;
	dd_status result = DD_OK;
	df_array folders;
	df_array_init(&folders, sizeof(played_folder));
	df_array taken; /* df_played_entry: name is the path the file has now */
	df_array_init(&taken, sizeof(df_played_entry));

	for (size_t i = 0; i < files.len; ++i)
	{
		played_folder* from = folder_of(&folders, sys_path_folder(files.p[i].from));
		if (from == NULL || from->read != DD_OK)
		{
			result = from == NULL ? DD_NO_MEMORY : from->read;
			continue;
		}
		const size_t at = find_entry(&from->entries, sys_path_file_name(files.p[i].from));
		if (at == from->entries.count)
		{
			continue;
		}
		df_played_entry* entry = (df_played_entry*)df_array_push(&taken);
		if (entry == NULL)
		{
			result = DD_NO_MEMORY;
			continue;
		}
		entry->name = files.p[i].to;
		entry->played = ((const df_played_entry*)df_array_at(&from->entries, at))->played;
		entry->plays = ((const df_played_entry*)df_array_at(&from->entries, at))->plays;
		df_array_remove(&from->entries, at);
		from->changed = true;
	}

	for (size_t i = 0; i < taken.count; ++i)
	{
		const df_played_entry* entry = (const df_played_entry*)df_array_at(&taken, i);
		played_folder* to = folder_of(&folders, sys_path_folder(entry->name));
		const dd_status st = to == NULL          ? DD_NO_MEMORY
		                     : to->read != DD_OK ? to->read
		                                         : set_entry(&to->entries, sys_path_file_name(entry->name),
		                                                     entry->played, entry->plays);
		if (st == DD_OK)
		{
			to->changed = true;
		}
		else
		{
			result = st;
		}
	}

	for (size_t i = 0; i < folders.count; ++i)
	{
		played_folder* folder = (played_folder*)df_array_at(&folders, i);
		if (folder->changed)
		{
			const dd_status st = write_entries(folder->path, &folder->entries);
			if (st == DD_OK)
			{
				*out_changed = true;
			}
			else
			{
				result = st;
			}
		}
		df_array_free(&folder->entries);
	}
	df_array_free(&taken);
	df_array_free(&folders);
	return result;
}
