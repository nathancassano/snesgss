// Importers and the source WAV exporter, lifted out of the original
// editor's UI handlers. Each one works on in-memory file data so the UI owns
// file dialogs and the core stays free of I/O policy.
#pragma once

#include <string>

#include "model.h"

namespace gss {

// File > Import WAV into an instrument slot (SpeedButtonImportWavClick).
// file_name is the path the user picked; the instrument is named after it
// (directory and extension stripped), as the original did. On failure the
// instrument is left unchanged. The caller re-encodes the BRR afterwards.
bool import_wav(const std::string& data, const std::string& file_name, Instrument& ins, std::string* error = nullptr);

// Instrument > Extract source wave (MExtractSourceWaveClick).
std::string export_source_wav(const Instrument& ins);

// File > Import XM: as_songs=false imports all orders into song_cur as one
// song (Import XM > Song); as_songs=true imports each order into its own song
// starting at song_cur, as sound effects (Import XM > Sound effects). See
// ImportXM. On failure message holds the status text the original showed
// and no song is changed.
//
// With samples, each XM instrument's sample (the one its keymap plays for
// C-4) is also imported, retuned so the XM's C-4 plays on the editor's C-4,
// and the notes keep their written octave. The instruments go into the slots
// after the last one in use, and the imported notes are renumbered to them;
// the import fails, changing nothing, if they don't fit. Without, notes go two
// octaves up, as in the original, for samples prepared the SNES GSS way.
// Row speeds follow the XM's ticks per row and BPM (header and Fxx), rounded
// to the driver's 1/160 s steps. Volumes, pan, pitch slides, portamento and
// vibrato convert into the editor's volumes and effects, the order list is
// followed through Bxx/Dxx (a jump back is the loop point), and what has no
// equivalent is listed in info->not_converted.
struct XmImportInfo {
	int instruments_filled = 0;  // slots set from the XM's samples
	int first_slot = -1, last_slot = -1;  // 0-based, the slots the XM's instruments took
	int songs = 0;                        // songs written, from song_cur on
	std::string not_converted;   // what the driver can't play, e.g. "arpeggio (12), tremolo (3)"
};
bool import_xm(const std::string& data, Module& m, int song_cur, bool as_songs, bool samples,
               std::string* message = nullptr, XmImportInfo* info = nullptr);

// File > Import MIDI into song_cur (MImportMidiClick); the app passes
// song_append_slot(). The song is cleared first; on an error after that it
// keeps what was imported so far, as the original did.
bool import_midi(const std::string& data, Module& m, int song_cur, std::string* error = nullptr);

// File > Import FamiTracker text export, sub song number subsong (1-based),
// into song_cur (MImportFamiTrackerClick); the app passes song_append_slot().
// The song's name and effect flag are kept; on failure the song is unchanged.
bool import_famitracker_text(const std::string& data, int subsong, Module& m, int song_cur, std::string* error = nullptr);

// File > Import SPC bank (.bnk) into the instrument slots (MImportSPCBankClick).
// Needs all 64 records; on failure no instrument is changed.
bool import_spc_bank(const std::string& data, Module& m, std::string* error = nullptr);

}  // namespace gss
