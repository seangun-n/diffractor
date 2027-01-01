// This file is part of the Diffractor photo and video organizer
// Copyright 2026  Zac Walker
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Purpose: When each video was last played to its end, and how often, kept in one hidden file in the video's own folder
// so both go wherever the folder goes: the file's name, reading it, and the two changes made to it.

#ifndef DF_MODEL_PLAYED_H
#define DF_MODEL_PLAYED_H

#include "util_interfaces.h"

#define DF_PLAYED_FILE_NAME ".diffractor-played"

/* One video of a folder, when it last reached its end and how often it has. */
typedef struct df_played_entry
{
	dd_string name; /* interned: the file's name in the folder */
	int64_t played; /* sys time, UTC */
	uint32_t plays; /* at least 1 */
} df_played_entry;

/* Whether a file of this name is the times' own, or a copy of it being written: neither is shown as an item. */
bool df_played_is_own_file(dd_string name);

/* Appends the folder's times to out_entries (an initialized df_array of df_played_entry). DD_OK with nothing appended
   where the folder has no such file; DD_UNSUPPORTED where a later version wrote it. Reads the disk: not on the UI
   thread. */
dd_status df_played_read(dd_string folder, df_array* out_entries);

/* Writes that the video at path reached its end plays times more, last at when. Reads and rewrites the folder's file, so its callers take
   turns: DF_QUEUE_WORK runs one at a time. */
dd_status df_played_record(dd_string path, int64_t when, uint32_t plays);

/* Moves the times and counts of files renamed or moved, all of them together, so two that swap names swap times. A file with no
   time changes nothing. Turns as df_played_record's. *out_changed: whether any time moved. */
dd_status df_played_move(df_folder_move_view files, bool* out_changed);

#endif
