// This file is part of the Diffractor photo and video organizer
// Copyright 2026  Zac Walker
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Purpose: The Duplicate clips page: the collection's sets of clips that are the same film, side by side at one moment
// of it, and what can be done with a set. The sets are model_duplicates.c's. docs/collections.md owns it.

#ifndef DF_VIEW_DUPLICATES_H
#define DF_VIEW_DUPLICATES_H

#include "model.h"
#include "model_duplicates.h"
#include "ui_view.h"

#ifdef __cplusplus
extern "C"
{
#endif

extern const df_view_ops df_view_duplicates_ops;

/* Opens the page, as an entry of the history that Back leads to. */
void df_duplicates_open(df_view_state* s);
/* From the clips it opened, with nothing else opened since: back to the page, where it was left. Else false. */
bool df_duplicates_return(df_view_state* s);
/* The clips in its sets, once it has found them this session. Any thread. */
bool df_duplicates_clip_count(uint32_t* out);

void df_duplicates_reset(void);

/* For tests */
/* Keeps what is remembered in the file path, in place of the user's own. */
void df_duplicates_remember_in_for_test(dd_string path);
void df_duplicates_tick_for_test(void);
size_t df_duplicates_set_count_for_test(void);
const df_clip_set* df_duplicates_set_for_test(size_t i);
/* The words of the clip'th cell of the set'th card: its name, facts and tags. */
dd_string df_duplicates_cell_text_for_test(size_t set, size_t clip, uint32_t line);
void df_duplicates_combine_for_test(size_t set, size_t clip);
/* Asks to delete a clip, as its button does. */
void df_duplicates_delete_for_test(size_t set, size_t clip);
/* As the Not duplicates button; at once: as the second click of a double click. */
void df_duplicates_apart_for_test(size_t set, bool at_once);
/* What a card says its clips differ in. */
dd_string df_duplicates_differs_for_test(size_t set);
/* Where its picture is, in the page's dips. */
ld_rectf df_duplicates_picture_for_test(size_t set, size_t clip);
/* Ends the wait for a second click on a clip. */
void df_duplicates_open_waiting_for_test(void);

#ifdef __cplusplus
}
#endif

#endif
