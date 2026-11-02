// Song queries shared by the compiler, file I/O and the editor.
#pragma once

#include "model.h"

namespace gss {

bool row_is_empty(const Song& s, int row, bool marker);
bool song_is_empty(const Song& s);  // rows 0..length-1, markers count
bool channel_is_empty(const Song& s, int chn);  // no notes in 0..length-1
int song_find_last_row(const Song& s);  // markers ignored, 0 if empty
void song_clean_up(Song& s);  // drop repeated instrument/volume values
int song_duration_seconds(const Song& s);

// Instrument slot moves. Every note in every song is renumbered so it keeps
// playing the same instrument. Slots are 0-based.
void swap_instruments(Module& m, int a, int b);
void move_instrument(Module& m, int from, int to);  // the slots in between shift

}  // namespace gss
