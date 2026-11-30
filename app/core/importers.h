// Importers and the source WAV exporter, lifted out of the original
// editor's UI handlers. Each one works on in-memory file data so the UI owns
// file dialogs and the core stays free of I/O policy.
#pragma once

#include <string>
#include <vector>

#include "model.h"

namespace gss {

// File > Import WAV into an instrument slot (SpeedButtonImportWavClick).
// file_name is the path the user picked; the instrument is named after it
// (directory and extension stripped), as the original did. On failure the
// instrument is left unchanged. The caller re-encodes the BRR afterwards.
bool import_wav(const std::string& data, const std::string& file_name, Instrument& ins, std::string* error = nullptr);

// Instrument > Extract source wave (MExtractSourceWaveClick).
std::string export_source_wav(const Instrument& ins);

// File > Import XM: as_songs=false imports all orders as one song (Import XM >
// Song); as_songs=true imports each order as its own song, a sound effect
// (Import XM > Sound effects). See ImportXM. A song replaces the song in use
// with the same name (not blank or "untitled"), so importing an XM again
// replaces it; the others go from song_cur on (the app passes
// song_append_slot(); MAX_SONGS if none is free). On failure message holds
// the status text and no song is changed.
//
// With samples, each XM instrument's sample (the one its keymap plays for
// C-4) is also imported, retuned so the XM's C-4 plays on the editor's C-4,
// and the notes keep their written octave. An instrument replaces the one
// with a sample and the same name, taking the XM's sample, loop and volume
// and keeping its envelope, EQ, resample, downsample and ramp settings; the
// others go into the slots after the last one in use. The imported notes are
// renumbered to them; the import fails, changing nothing, if there aren't
// enough slots. If the samples don't fit in the SPC700's memory with the
// imported songs, the largest are left out until the rest does (see
// instruments_excluded). Without, notes go two
// octaves up, as in the original, for samples prepared the SNES GSS way.
// Row speeds follow the XM's ticks per row and BPM (header and Fxx), rounded
// to the driver's 1/160 s steps. Volumes, pan, pitch slides, portamento and
// vibrato convert into the editor's volumes and effects, the order list is
// followed through Bxx/Dxx (a jump back is the loop point), and what has no
// equivalent is listed in info->not_converted.
struct XmImportInfo {
	// 0-based slots, in the XM's order
	std::vector<int> songs;                 // written
	std::vector<int> songs_replaced;        // of those, replacing a song of the same name
	std::vector<int> instruments;           // added, with the XM's samples
	std::vector<int> instruments_replaced;  // replaced, having the same name
	// Left out, largest first, because the samples didn't fit in the SPC700's
	// memory with the imported songs: "name (N bytes)". Their slots are as
	// they were, and their notes keep the slot's number.
	std::vector<std::string> instruments_excluded;
	std::string not_converted;   // what the driver can't play, e.g. "arpeggio (12), tremolo (3)"
};
bool import_xm(const std::string& data, Module& m, int song_cur, bool as_songs, bool samples,
               std::string* message = nullptr, XmImportInfo* info = nullptr);

// File > Import IT (not in the original): an Impulse Tracker module's orders
// as one song, converted as import_xm does (IT's effects become their XM
// counterparts first), with the same rules for where the song and, with
// samples, the instruments go. An instrument's sample is the one its keyboard
// plays for C-5, IT-compressed or not; of the 64 channels the first 8 are
// imported.
//
// Echo: the commands EDL <delay 0-15>, EFB <feedback>, EVOL <left> [right],
// EFIR <up to 8 taps> and EON <channels 1-8> in the song message set the
// song's echo (an EDL is what switches it on). The channels of EON get E01
// on the song's first row, and in the patterns S01/S02, which switch a
// channel's echo off/on, become E00/E01, as do S03/S04 on all channels.
bool import_it(const std::string& data, Module& m, int song_cur, bool samples, std::string* message = nullptr,
               XmImportInfo* info = nullptr);

// File > Import MIDI into song_cur (MImportMidiClick); the app passes
// song_append_slot(). The song is cleared first; on an error after that it
// keeps what was imported so far, as the original did.
bool import_midi(const std::string& data, Module& m, int song_cur, std::string* error = nullptr);

// File > Import FamiTracker text export, sub song number subsong (1-based),
// into song_cur (MImportFamiTrackerClick); the app passes song_append_slot().
// The song's name and effect flag are kept; on failure the song is unchanged.
bool import_famitracker_text(const std::string& data, int subsong, Module& m, int song_cur, std::string* error = nullptr);
// The names of a FamiTracker text export's tracks (sub songs), in order;
// "" for one without a name.
std::vector<std::string> famitracker_track_names(const std::string& data);

// File > Import SPC bank (.bnk) into the instrument slots (MImportSPCBankClick).
// Needs all 64 records; on failure no instrument is changed.
bool import_spc_bank(const std::string& data, Module& m, std::string* error = nullptr);

}  // namespace gss
