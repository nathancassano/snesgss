// SongEditor tests: expected values follow the original editor's code.
#include <cstdio>
#include <memory>

#include "song_editor.h"

static int failures = 0;
#define CHECK(c)                                                         \
	do {                                                                 \
		if (!(c)) {                                                      \
			std::printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); \
			++failures;                                                  \
		}                                                                \
	} while (0)

using namespace gss;

int main()
{
	auto m = std::make_unique<Module>();
	SongEditor ed(*m);
	Song& s = m->songs[0];

	// note entry: octave 4, Q-row semitone 12 is C-5 (note 2+5*12)
	ed.octave = 4;
	CHECK(ed.note_for_key(12) == 2 + 60);
	CHECK(ed.note_for_key(-1) == 1);
	ed.octave = 8;
	CHECK(ed.note_for_key(28) == 97);  // clamped to B-7
	ed.octave = 4;

	ed.move_cursor(0, 2, false);
	ed.enter_note(ed.note_for_key(0));  // C-4
	CHECK(s.row(0).chn[0].note == 2 + 48);
	CHECK(ed.undo_available());

	// two digit volume entry
	ed.move_cursor(0, 4, false);
	ed.type_digit(4);
	ed.type_digit(2);
	CHECK(s.row(0).chn[0].volume == 42);

	// instrument digits roll and select the instrument
	ed.move_cursor(0, 3, false);
	ed.type_digit(1);
	ed.type_digit(2);
	CHECK(s.row(0).chn[0].instrument == 12);
	CHECK(ed.ins_cur == 11);

	// effect letter sets a 0 value
	ed.move_cursor(0, 5, false);
	CHECK(ed.type_effect('V'));
	CHECK(s.row(0).chn[0].effect == 'V' && s.row(0).chn[0].value == 0);

	// transpose the block, clamped to the note range
	ed.move_cursor(0, 2, false);
	ed.transpose(12, true, false, false, 0);
	CHECK(s.row(0).chn[0].note == 2 + 60);
	ed.transpose(96, true, false, false, 0);
	CHECK(s.row(0).chn[0].note == 97);

	// undo swaps with the previous state, so it also redoes
	ed.undo();
	CHECK(s.row(0).chn[0].note == 2 + 60);
	ed.undo();
	CHECK(s.row(0).chn[0].note == 97);

	// insert and delete shift the whole channel
	ed.move_cursor(0, 2, false);
	ed.insert_shift();
	CHECK(s.row(0).chn[0].note == 0 && s.row(1).chn[0].note == 97 && s.row(1).chn[0].volume == 42);
	ed.move_cursor(1, 2, false);
	ed.delete_shift();
	CHECK(s.row(0).chn[0].note == 97 && s.row(1).chn[0].note == 0);
	CHECK(ed.row_cur == 0);

	// copy a 2x1 block (note + instrument) and paste it on channel 2
	ed.move_cursor(0, 2, false);
	ed.shift_down = true;
	ed.move_cursor(0, 3, false);
	ed.shift_down = false;
	CHECK(ed.sel_width == 2 && ed.sel_height == 1);
	ed.copy_cut(true, false, false);
	ed.move_cursor(5, 7, false);
	ed.paste(false, false);
	CHECK(s.row(5).chn[1].note == 97 && s.row(5).chn[1].instrument == 12);

	// mix paste only fills empty fields
	s.row_mut(6).chn[1].note = 30;
	ed.move_cursor(6, 7, false);
	ed.paste(false, true);
	CHECK(s.row(6).chn[1].note == 30 && s.row(6).chn[1].instrument == 12);

	// sections
	ed.move_cursor(8, 2, false);
	ed.toggle_marker();
	ed.set_section_name(10, "chorus");
	CHECK(s.row(8).name == "chorus");
	CHECK(ed.section_name(12) == "chorus");
	CHECK(ed.section_list().size() == 1 && ed.section_list()[0].label == "0008: chorus");

	// solo, then solo again unmutes all
	ed.toggle_mute(2, true);
	CHECK(!ed.channel_mute[2] && ed.channel_mute[0] && ed.channel_mute[7]);
	ed.toggle_mute(2, true);
	CHECK(!ed.channel_mute[0] && !ed.channel_mute[2]);

	// the row preview is a 2-row song carrying the last instrument and volume
	Song p = ed.preview_row(5);
	CHECK(p.length == 2 && p.loop_start == 1 && p.row(0).speed == 99);
	CHECK(p.row(0).chn[1].note == 97 && p.row(0).chn[1].instrument == 12 && p.row(0).chn[1].volume == 99);

	if (failures) {
		std::printf("editor_test: %d failure(s)\n", failures);
		return 1;
	}
	std::printf("editor_test: all checks passed\n");
	return 0;
}
