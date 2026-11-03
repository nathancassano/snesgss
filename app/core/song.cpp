#include "song.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace gss {

const Row& Song::blank_row()
{
	static const Row row;
	return row;
}

Song Song::zeroed()
{
	Song s;
	s.length = 0;
	s.loop_start = 0;
	s.measure = 0;
	s.effect = false;
	s.compiled_size = 0;
	s.name.clear();
	s.allocate();
	for (int r = 0; r < MAX_ROWS; ++r)
		for (NoteField& n : s.rows_[r].chn) n = NoteField{0, 0, 0, 0, 0};
	return s;
}

bool row_is_empty(const Song& s, int row, bool marker)
{
	const Row& r = s.row(row);
	int sum = r.speed;

	if (marker && r.marker) ++sum;

	for (const NoteField& n : r.chn) {
		sum += n.note;
		sum += n.instrument;
		sum += (n.volume == 255 ? 0 : 1);
		sum += n.effect;
		sum += (n.value == 255 ? 0 : 1);
	}

	return sum == 0;
}

bool song_is_empty(const Song& s)
{
	if (!s.allocated()) return true;
	for (int row = 0; row < s.length; ++row)
		if (!row_is_empty(s, row, true)) return false;
	return true;
}

bool channel_is_empty(const Song& s, int chn)
{
	if (!s.allocated()) return true;
	for (int row = 0; row < s.length; ++row)
		if (s.row(row).chn[chn].note) return false;
	return true;
}

int song_find_last_row(const Song& s)
{
	if (!s.allocated()) return 0;
	for (int row = MAX_ROWS - 1; row >= 0; --row)
		if (!row_is_empty(s, row, false)) return row;
	return 0;
}

void song_clean_up(Song& s)
{
	if (!s.allocated()) return;

	const int song_length = song_find_last_row(s);

	for (int chn = 0; chn < CHANNELS; ++chn) {
		int prev_ins = -1;
		int prev_vol = -1;

		for (int row = 0; row < song_length; ++row) {
			NoteField& n = s.row_mut(row).chn[chn];

			if (n.instrument) {
				if (n.instrument != prev_ins) prev_ins = n.instrument;
				else n.instrument = 0;
			}

			if (n.volume != prev_vol) {
				if (n.volume != 255) prev_vol = n.volume;
			} else {
				n.volume = 255;
			}

			// set instrument and volume at the loop point, just in case
			if (row == s.loop_start && s.loop_start > 0) {
				if (!n.instrument && prev_ins > 0) n.instrument = prev_ins;
				if (prev_vol >= 0) n.volume = prev_vol;
			}
		}
	}
}

bool song_used(const Song& s) { return !song_is_empty(s) || s.effect || s.name != "untitled"; }

int song_append_slot(const Module& m)
{
	for (int i = MAX_SONGS - 1; i >= 0; --i)
		if (song_used(m.songs[i])) return i + 1;
	return 0;
}

int song_named(const Module& m, const std::string& name)
{
	if (name.empty() || name == Song().name) return -1;
	for (int i = 0; i < MAX_SONGS; ++i)
		if (song_used(m.songs[i]) && m.songs[i].name == name) return i;
	return -1;
}

int song_duration_seconds(const Song& s)
{
	const int length = song_find_last_row(s);
	int duration = 0;
	int speed = DEFAULT_SPEED;

	for (int row = 0; row < length; ++row) {
		if (s.row(row).speed) speed = s.row(row).speed;
		duration += speed;
	}

	if (!duration) return 0;
	if (duration < UPDATE_RATE_HZ) return 1;
	return duration / UPDATE_RATE_HZ;
}

int song_play_row(const Song& s, int start_row, double ticks)
{
	// the length and loop as Compiler::channel_compile sets them
	int length = s.length;
	int loop_start = s.loop_start;
	if (!loop_start && length == MAX_ROWS - 1) {
		length = song_find_last_row(s) + 2;
		loop_start = length - 1;
	}
	if (length > MAX_ROWS) length = MAX_ROWS;
	if (start_row < 0 || start_row >= length || ticks < 0) return start_row;
	if (loop_start < 0 || loop_start >= length) loop_start = 0;

	// each row lasts the speed set at or above it
	std::vector<int> speed((size_t)length);
	int sp = DEFAULT_SPEED;
	for (int row = 0; row < length; ++row) {
		if (s.row(row).speed) sp = s.row(row).speed;
		speed[(size_t)row] = sp;
	}

	for (int row = start_row; row < length; ++row) {
		if (ticks < speed[(size_t)row]) return row;
		ticks -= speed[(size_t)row];
	}

	double loop = 0;
	for (int row = loop_start; row < length; ++row) loop += speed[(size_t)row];
	ticks = std::fmod(ticks, loop);
	for (int row = loop_start; row < length; ++row) {
		if (ticks < speed[(size_t)row]) return row;
		ticks -= speed[(size_t)row];
	}
	return length - 1;
}

void delete_song(Module& m, int i)
{
	if (i < 0 || i >= MAX_SONGS) return;
	std::rotate(m.songs + i, m.songs + i + 1, m.songs + MAX_SONGS);
	m.songs[MAX_SONGS - 1] = Song();
}

bool effect_channel_check(const Song& s, std::string* error)
{
	bool has_notes[CHANNELS] = {};
	if (s.allocated())
		for (int row = 0; row < MAX_ROWS; ++row)
			for (int chn = 0; chn < CHANNELS; ++chn)
				if (s.row(row).chn[chn].note) has_notes[chn] = true;

	int count = 0, only = -1;
	for (int chn = 0; chn < CHANNELS; ++chn)
		if (has_notes[chn]) {
			++count;
			only = chn;
		}

	if (count > 1) {
		if (error)
			*error = "A sound effect can use only one channel, and this song has notes in " + std::to_string(count) + " channels.";
		return false;
	}
	if (count == 1 && only > 0) {
		if (error)
			*error = "A sound effect plays from channel 1. Move the notes in channel " + std::to_string(only + 1) + " to channel 1 first.";
		return false;
	}
	return true;
}

namespace {

// Rewrites the instrument number of every note in every song through map,
// indexed by instrument number (0, no instrument, maps to itself).
void renumber_instruments(Module& m, const uint8_t (&map)[256])
{
	for (Song& s : m.songs) {
		if (!s.allocated()) continue;
		for (Row& r : s.rows())
			for (NoteField& n : r.chn) n.instrument = map[n.instrument];
	}
}

void identity(uint8_t (&map)[256])
{
	for (int i = 0; i < 256; ++i) map[i] = (uint8_t)i;
}

}  // namespace

void swap_instruments(Module& m, int a, int b)
{
	if (a == b || a < 0 || b < 0 || a >= MAX_INSTRUMENTS || b >= MAX_INSTRUMENTS) return;
	std::swap(m.instruments[a], m.instruments[b]);

	uint8_t map[256];
	identity(map);
	map[a + 1] = (uint8_t)(b + 1);
	map[b + 1] = (uint8_t)(a + 1);
	renumber_instruments(m, map);
}

void move_instrument(Module& m, int from, int to)
{
	if (from == to || from < 0 || to < 0 || from >= MAX_INSTRUMENTS || to >= MAX_INSTRUMENTS) return;

	Instrument* ins = m.instruments;
	uint8_t map[256];
	identity(map);

	// slots are 0-based, note instrument numbers 1-based
	if (from < to) {
		std::rotate(ins + from, ins + from + 1, ins + to + 1);
		for (int slot = from + 1; slot <= to; ++slot) map[slot + 1] = (uint8_t)slot;  // each moves up one slot
	} else {
		std::rotate(ins + to, ins + from, ins + from + 1);
		for (int slot = to; slot < from; ++slot) map[slot + 1] = (uint8_t)(slot + 2);  // each moves down one slot
	}
	map[from + 1] = (uint8_t)(to + 1);
	renumber_instruments(m, map);
}

int instrument_uses(const Module& m, int slot)
{
	int count = 0;
	for (const Song& s : m.songs) {
		if (!s.allocated()) continue;
		for (int r = 0; r < MAX_ROWS; ++r)
			for (const NoteField& n : s.row(r).chn)
				if (n.instrument == slot + 1) ++count;
	}
	return count;
}

void delete_instrument(Module& m, int slot)
{
	if (slot < 0 || slot >= MAX_INSTRUMENTS) return;

	Instrument* ins = m.instruments;
	std::rotate(ins + slot, ins + slot + 1, ins + MAX_INSTRUMENTS);
	ins[MAX_INSTRUMENTS - 1] = Instrument();

	uint8_t map[256];
	identity(map);
	map[slot + 1] = 0;  // the removed instrument
	for (int n = slot + 2; n <= MAX_INSTRUMENTS; ++n) map[n] = (uint8_t)(n - 1);
	renumber_instruments(m, map);
}

}  // namespace gss
