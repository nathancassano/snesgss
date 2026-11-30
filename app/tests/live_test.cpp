// Live updates: moving a playing preview onto a newer compile, with the
// driver running in the emulator.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <vector>

#include "compiler.h"
#include "gsm_io.h"
#include "live.h"
#include "song.h"
#include "spc_player.h"

static int failures = 0;
#define CHECK(c)                                                                \
	do {                                                                        \
		if (!(c)) {                                                             \
			std::printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); \
			++failures;                                                         \
		}                                                                       \
	} while (0)

using namespace gss;

constexpr int RATE = 32000;              // the SPC700's own rate, as the app plays it: a tick is 200 frames
constexpr double FRAMES_PER_TICK = 200;  // 32000 / 160

// A looped sine instrument, and a song looping over 64 rows with a C-4 on
// channel 1 every 4 rows (repeats the compiler compresses into references).
static void make_module(Module& m)
{
	Instrument& ins = m.instruments[0];
	ins.name = "sine";
	ins.source.resize(512);
	for (int i = 0; i < 512; ++i) ins.source[i] = (int16_t)(12000 * std::sin(2 * 3.14159265358979 * 4 * i / 512));
	ins.source_length = ins.length = 512;
	ins.source_rate = 8344;
	ins.loop_enable = true;
	ins.loop_start = 0;
	ins.loop_end = 511;

	Song& s = m.songs[0];
	s.length = 64;
	s.loop_start = 0;
	s.row_mut(0).speed = 20;
	for (int row = 0; row < 64; row += 4) {
		s.row_mut(row).chn[0].note = 50;
		s.row_mut(row).chn[0].instrument = 1;
	}
}

static LiveSong compile(Compiler& c, Module& m, Song& s)
{
	c.all_channels = true;
	std::string error;
	const bool ok = c.spc_compile(m, s, 0, true, false, -1, &error);
	c.all_channels = false;
	CHECK(ok);
	const LiveSong live(c.aram(), c.stats().mem_top + c.stats().music_size, SongTiming(s, 0));
	CHECK(live.valid());
	return live;
}

static void render(SpcPlayer& p, int frames)
{
	std::vector<int16_t> buf(2048);
	while (frames > 0) {
		const int n = frames < 1024 ? frames : 1024;
		p.render(buf.data(), n);
		frames -= n;
	}
}

static double rms(const std::vector<int16_t>& v)
{
	double s = 0;
	for (int16_t x : v) s += (double)x * x;
	return std::sqrt(s / (double)v.size());
}

static DriverIdle idle_of_driver()
{
	DriverIdle idle;
	CHECK(driver_idle(idle));
	return idle;
}
static const DriverIdle IDLE = idle_of_driver();
// A patch as the app queues it: render() makes it when the driver idles.
static bool queued_patch(SpcPlayer& p, const std::function<void(uint8_t* ram, long long frames)>& f)
{
	bool ran = false;
	p.queue_patch([&](uint8_t* ram, int pc, long long frames) {
		if (!IDLE.contains(pc)) return false;
		f(ram, frames);
		return ran = true;
	});
	render(p, 1024);  // well over a tick: the driver idles in it
	return ran;
}

// The song's time from the driver's state, by each channel: all agree.
static double driver_time(SpcPlayer& p, const LiveSong& song)
{
	double t = -1;
	bool agree = false;
	CHECK(queued_patch(p, [&](uint8_t* ram, long long) {
		agree = true;
		for (int c = 0; c < CHANNELS; ++c) {
			const DriverPlace place{ram[0x48 + c] | (ram[0x50 + c] << 8), ram[0xb8 + c], ram[0xc0 + c] | (ram[0xc8 + c] << 8)};
			double tick;
			if (!song.walks[(size_t)c].time_of(place, ram[0x58 + c] | (ram[0x60 + c] << 8), tick)) {
				agree = false;
				return;
			}
			if (c == 0) t = tick;
			else if (tick != t) agree = false;
		}
	}));
	CHECK(agree);
	return agree ? t : -1;
}

static void test_walk()
{
	auto m = std::make_unique<Module>();
	make_module(*m);
	Compiler c;
	const LiveSong song = compile(c, *m, m->songs[0]);
	CHECK(song.walks.size() == CHANNELS);  // all eight, the empty ones as rests

	for (int ch = 0; ch < CHANNELS; ++ch) {
		const ChannelWalk& w = song.walks[(size_t)ch];
		CHECK(w.loop_ticks == 64 * 20);  // the whole song loops
		CHECK(w.sounds == (ch == 0));
		CHECK(w.points.front().tick == 0);
	}

	// the data is compressed: channel 1 reads references
	const ChannelWalk& w0 = song.walks[0];
	bool in_reference = false;
	for (const ChannelWalk::Point& pt : w0.points) in_reference = in_reference || pt.place.ref_len > 0;
	CHECK(in_reference);

	// a place in the walk gives its time back, and a time its place
	DriverPlace place;
	int wait;
	CHECK(w0.place_at(250, place, wait));
	double t;
	CHECK(w0.time_of(place, wait, t));
	CHECK(t == 250);
	CHECK(w0.place_at(250 + 64 * 20 * 3, place, wait));  // three loops on: the same place
	CHECK(w0.time_of(place, wait, t));
	CHECK(t == 250);

	CHECK(IDLE.loop_lo == 0x022a && IDLE.loop_hi == 0x024d);  // mainLoop up to the frame's update calls
	CHECK(IDLE.sub_lo == 0x0721 && IDLE.sub_hi == 0x0735);    // updateBRRStreamerPos
}

static void test_live_patch()
{
	auto m = std::make_unique<Module>();
	make_module(*m);
	Compiler c;
	const LiveSong a = compile(c, *m, m->songs[0]);

	SpcPlayer p(RATE);
	CHECK(p.play(c.spc_image(), SPC_FILE_SIZE));
	render(p, 22400);  // 0.7 s: row 5 or so

	// the edit: channel 2 plays at rows 20 and 24, ahead of the song, and
	// from row 32 on rows are half as long
	Song& s = m->songs[0];
	s.row_mut(20).chn[1].note = 50;
	s.row_mut(20).chn[1].instrument = 1;
	s.row_mut(24).chn[1].note = 50;
	s.row_mut(32).speed = 10;
	const LiveSong b = compile(c, *m, s);
	const SongTiming& timing_b = b.timing;
	CHECK(!b.same_as(a));

	const double before = driver_time(p, a);
	CHECK(before > 90 && before < 135);

	double t_new = -1;
	long long frames_at = 0;
	bool moved = false;
	CHECK(queued_patch(p, [&](uint8_t* ram, long long frames) {
		frames_at = frames;
		moved = live_patch(ram, a, b, &t_new);
	}));
	CHECK(moved);
	CHECK(t_new > before && t_new < before + 8);  // the same place, a tick or so on: nothing changed before row 32

	// one second on, every channel (the new one too) is where song B says
	render(p, 32000);
	double now = driver_time(p, b);
	// at the time the place was read, which a queued read takes a little after its render
	double expected = t_new + (double)(p.frames_played() - frames_at) / FRAMES_PER_TICK;
	CHECK(now >= 0 && now <= expected && now >= expected - 1024 / FRAMES_PER_TICK - 1);

	// rows 21-23: channel 2's note joins channel 1's; the sound doubles
	auto level_at = [&](double tick) {
		now = driver_time(p, b);
		render(p, (int)((tick - now) * FRAMES_PER_TICK));
		std::vector<int16_t> buf(2 * 1024);
		p.render(buf.data(), 1024);
		return rms(buf);
	};
	const double one = level_at(timing_b.time_of(17, 10)), two = level_at(timing_b.time_of(21, 10));
	CHECK(two > one * 1.6);

	// past row 32, into the half-length rows: still in step
	render(p, (int)((timing_b.time_of(36, 0) - driver_time(p, b)) * FRAMES_PER_TICK));
	now = driver_time(p, b);
	int row;
	double into;
	timing_b.locate(now, row, into);
	CHECK(row >= 35 && row <= 37);

	// muting channel 1: keyed off at once
	c.channel_mute[0] = true;
	const LiveSong muted = compile(c, *m, s);
	c.channel_mute[0] = false;
	bool keyed_off = false;
	CHECK(queued_patch(p, [&](uint8_t* ram, long long) {
		keyed_off = live_patch(ram, b, muted) && (ram[0x09] & 1) != 0;
	}));
	CHECK(keyed_off);
}

// Echo: the song's first channel sets the DSP up, the DSP writes the echo
// into the reserved buffer and nowhere else, and the echo is heard.
struct EchoRun {
	bool ok = false;
	bool buffer_written = false;  // the echo buffer holds sound
	bool ram_intact = false;      // nothing else changed, from the driver up to the streaming buffers
	double tail = 0;              // level after the notes have died away
};

static EchoRun run_echo(Module& m, Song& s, int start_row = 0)
{
	EchoRun r;
	Compiler c;
	std::string error;
	r.ok = c.spc_compile(m, s, start_row, false, false, -1, &error);
	if (!r.ok) return r;
	std::vector<uint8_t> image(c.aram(), c.aram() + 65536);

	SpcPlayer p(RATE);
	CHECK(p.play(c.spc_image(), SPC_FILE_SIZE));
	render(p, RATE);  // a second: the 80 ticks of notes, and their echo
	std::vector<int16_t> buf(2048);
	p.render(buf.data(), 1024);
	r.tail = rms(buf);

	const int lo = ECHO_BUFFER_END - c.stats().echo_size;  // the buffer the compiler reserved
	CHECK(queued_patch(p, [&](uint8_t* ram, long long) {
		r.ram_intact = true;
		for (int adr = 0x200; adr < 0xf6e4; ++adr) {  // up to the streaming buffers, which the driver clears
			if (adr >= lo && adr < ECHO_BUFFER_END) r.buffer_written = r.buffer_written || ram[adr] != 0;
			else if (ram[adr] != image[(size_t)adr]) r.ram_intact = false;
		}
	}));
	return r;
}

static void test_echo()
{
	auto m = std::make_unique<Module>();
	make_module(*m);
	Song& s = m->songs[0];
	for (int row = 4; row < 64; ++row) s.row_mut(row).chn[0] = NoteField{};  // one note, rows 0 to 3: the echo is what remains
	s.row_mut(4).chn[0].note = 1;

	// without echo: silence after the note, nothing reserved or written
	const EchoRun dry = run_echo(*m, s);
	CHECK(dry.ok && !dry.buffer_written && dry.ram_intact);
	{
		Compiler c;
		CHECK(c.spc_compile(*m, s, 0, false, false, -1) && c.stats().echo_size == 0);
	}

	s.echo.delay = 5;
	s.echo.feedback = 100;
	s.echo.volume_l = s.echo.volume_r = 100;

	// the song has echo but no channel does: the buffer is there, and stays silent
	const EchoRun unsent = run_echo(*m, s);
	CHECK(unsent.ok && !unsent.buffer_written && unsent.ram_intact);

	// E01 gives the channel echo
	s.row_mut(0).chn[0].effect = 'E';
	s.row_mut(0).chn[0].value = 1;
	const EchoRun wet = run_echo(*m, s);
	CHECK(wet.ok && wet.buffer_written && wet.ram_intact);
	CHECK(wet.tail > dry.tail + 20);
	{
		Compiler c;
		CHECK(c.spc_compile(*m, s, 0, false, false, -1) && c.stats().echo_size == 5 * 2048);
		// the first channel's data sets the echo up: delay, buffer, filter, feedback, volume
		CHECK(walk_channel(c.aram(), c.aram()[c.stats().mem_top + 1] | (c.aram()[c.stats().mem_top + 2] << 8)).echo.size() >= 2 * 14);
	}

	// started mid-song, as the editor does
	const EchoRun mid = run_echo(*m, s, 2);
	CHECK(mid.ok && mid.ram_intact);

	// on a later row it still catches the note that is sounding
	s.row_mut(0).chn[0].effect = 0;
	s.row_mut(0).chn[0].value = 255;
	s.row_mut(1).chn[0].effect = 'E';
	s.row_mut(1).chn[0].value = 1;
	const EchoRun later = run_echo(*m, s);
	CHECK(later.ok && later.buffer_written && later.ram_intact);
	s.row_mut(1).chn[0] = NoteField{};

	// E00 switches it off again, and it stays off: for the next note, and
	// for another instrument. The first note plays without echo throughout.
	s.row_mut(0).chn[0].effect = 'E';
	s.row_mut(0).chn[0].value = 0;
	m->instruments[1] = m->instruments[0];
	s.row_mut(2).chn[0].note = 52;
	s.row_mut(2).chn[0].instrument = 2;
	const EchoRun off = run_echo(*m, s);
	CHECK(off.ok && !off.buffer_written && off.ram_intact);
	// as E01 stays on
	s.row_mut(0).chn[0].value = 1;
	s.row_mut(1).chn[0].note = 1;  // the first note ends before the second, which is what echoes
	const EchoRun kept = run_echo(*m, s);
	CHECK(kept.ok && kept.buffer_written && kept.tail > dry.tail + 20);
	s.row_mut(1).chn[0] = NoteField{};
	s.row_mut(2).chn[0] = NoteField{};
	m->instruments[1] = Instrument();

	// another song with a longer delay: this one waits before it writes, and still echoes
	Song& longer = m->songs[1];
	longer = s;
	longer.echo.delay = 15;
	const EchoRun held = run_echo(*m, s);
	CHECK(held.ok && held.buffer_written && held.ram_intact && held.tail > dry.tail + 20);
	const EchoRun big = run_echo(*m, longer);
	CHECK(big.ok && big.buffer_written && big.ram_intact);

	// music that reaches the echo buffer doesn't compile
	{
		Compiler c;
		c.spc_compile(*m, longer, 0, false, false, -1);
		CHECK(c.song_compile(longer, 0, longer.echo.buffer_start() - 8, false) < 0);
		CHECK(c.song_compile(longer, 0, longer.echo.buffer_start() - 4096, false) > 0);
	}

	// A song too short to wait out the longer delay gets that delay's buffer
	// instead, so the DSP's old length can't run past it; and it still echoes.
	{
		Song& jingle = m->songs[2];
		jingle = s;
		jingle.length = 2;
		jingle.loop_start = 0;
		jingle.row_mut(0).speed = 6;
		jingle.echo.delay = 2;
		Compiler c;
		CHECK(c.spc_compile(*m, jingle, 0, false, false, -1));
		CHECK(c.stats().echo_size == 15 * 2048);
		const ChannelWalk w = walk_channel(c.aram(), c.aram()[c.stats().mem_top + 1] | (c.aram()[c.stats().mem_top + 2] << 8));
		bool off_first = false;  // FLG with the echo off: the hold, which this song has no time for
		for (size_t i = 0; i + 1 < w.echo.size(); i += 2) off_first = off_first || (w.echo[i] == 0x6c && w.echo[i + 1] == 0x20);
		CHECK(!off_first);
		const EchoRun run = run_echo(*m, jingle);
		CHECK(run.ok && run.ram_intact);
		// long enough to wait, it keeps its own
		jingle.length = 40;
		CHECK(c.spc_compile(*m, jingle, 0, false, false, -1) && c.stats().echo_size == 2 * 2048);
		jingle = Song();
	}

	// A song with no notes sets no echo up: nothing is reserved, and clearing
	// the buffer doesn't reach the samples, wherever they end.
	{
		Song& blank = m->songs[2];
		blank.echo.delay = 15;
		blank.row_mut(0).speed = 10;
		Compiler c;
		CHECK(c.spc_compile(*m, s, 0, false, false, -1));
		const std::vector<uint8_t> before(c.aram(), c.aram() + 65536);
		CHECK(c.spc_compile(*m, blank, 0, false, false, -1) && c.stats().echo_size == 0);
		CHECK(std::equal(before.begin() + 0x200, before.begin() + c.stats().mem_top, c.aram() + 0x200));
		blank = Song();
	}

	// a delay out of range is the nearest the DSP has
	{
		Echo e;
		e.delay = 40;
		CHECK(e.steps() == 15 && e.buffer_size() == 15 * 2048 && e.buffer_start() == 0x7e00);
		e.delay = -3;
		CHECK(!e.on() && e.buffer_size() == 0);
	}

	// sound effects have no echo
	longer.effect = true;
	CHECK(run_echo(*m, longer).ok);
	{
		Compiler c;
		CHECK(c.spc_compile(*m, longer, 0, false, false, -1) && c.stats().echo_size == 0);
	}

	// the project file keeps the echo, and has no line for a song without
	Module back;
	const std::string text = format_module(*m);
	CHECK(parse_module(text.data(), text.size(), back));
	CHECK(back.songs[0].echo == s.echo && back.songs[1].echo == longer.echo && back.songs[2].echo == Echo());
	CHECK(text.find("Song0Echo=5,100,100,100,127,0,0,0,0,0,0,0\r") != std::string::npos);
	CHECK(text.find("Song2Echo=") == std::string::npos);
	CHECK(back.songs[0].row(0).chn[0].effect == 'E' && back.songs[0].row(0).chn[0].value == 1);
}

// An echo change can't be patched in: the song has to start again.
static void test_echo_live()
{
	auto m = std::make_unique<Module>();
	make_module(*m);
	Compiler c;
	Song s = m->songs[0];
	const LiveSong a = compile(c, *m, s);
	s.echo.delay = 4;
	s.row_mut(0).chn[0].effect = 'E';
	s.row_mut(0).chn[0].value = 1;
	const LiveSong b = compile(c, *m, s);
	s.row_mut(8).chn[0].effect = 'E';  // which channels echo isn't the setup
	s.row_mut(8).chn[0].value = 0;
	const LiveSong b2 = compile(c, *m, s);
	s.echo.feedback = 10;
	const LiveSong d = compile(c, *m, s);
	CHECK(a.echo().empty() && !b.echo().empty() && b.echo() == b2.echo() && b.echo() != d.echo());
	// An E effect typed in changes which channels echo, not the setup: still
	// another echo, so the song starts again and the channels are heard. Even
	// one that changes them for the whole song, which no row in it writes.
	CHECK(b.same_echo(b) && !b.same_echo(b2) && !a.same_echo(b));
	{
		Song all = m->songs[0], none = m->songs[0];
		all.echo.delay = none.echo.delay = 4;
		all.row_mut(0).chn[0].effect = 'E';
		all.row_mut(0).chn[0].value = 1;
		const LiveSong with = compile(c, *m, all), without = compile(c, *m, none);
		CHECK(with.echo() == without.echo() && !with.same_echo(without));
	}
	compile(c, *m, s);  // the image the player gets below
	CHECK(b.echo_buffer() == ECHO_BUFFER_END - 4 * 2048);
	for (const ChannelWalk& w : b2.walks) CHECK(w.loop_ticks == 64 * 20);
	CHECK(b2.walks[0].sounds && !b2.walks[1].sounds);

	SpcPlayer p(RATE);
	CHECK(p.play(c.spc_image(), SPC_FILE_SIZE));
	render(p, 4000);
	bool refused = false, moved = false;
	CHECK(queued_patch(p, [&](uint8_t* ram, long long) {
		refused = !live_patch(ram, d, a) && !live_patch(ram, d, b);
		ram[b2.echo_buffer()] = 0x5a;  // the DSP's: a patch leaves it
		moved = live_patch(ram, d, d) && ram[b2.echo_buffer()] == 0x5a;
	}));
	CHECK(refused && moved);
}

int main()
{
	test_walk();
	test_live_patch();
	test_echo();
	test_echo_live();
	if (failures) {
		std::printf("live_test: %d check(s) failed\n", failures);
		return 1;
	}
	std::printf("live_test: all checks passed\n");
	return 0;
}
