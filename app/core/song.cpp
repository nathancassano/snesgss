#include "song.h"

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

}  // namespace gss
