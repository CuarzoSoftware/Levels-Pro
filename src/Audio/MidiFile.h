#ifndef LV_MIDIFILE_H
#define LV_MIDIFILE_H

#include <Audio/Midi.h>
#include <filesystem>
#include <string>
#include <vector>

namespace LV
{

/// A track of a Standard MIDI File: its notes (ticks at Ppq), its name and the sound it asks for.
struct MidiFileTrack
{
    std::string name;
    std::vector<Note> notes;
    int program { -1 };   ///< General MIDI program (0 … 127) of its first Program Change, -1 if none
    bool drums { false }; ///< Its notes are on channel 10 (General MIDI's drums)
};

/// What a Standard MIDI File holds that Levels Pro uses.
struct MidiFileData
{
    double tempo { 120.0 };       ///< Its first tempo
    int sigNum { 4 }, sigDen { 4 };  ///< Its first time signature
    std::vector<MidiFileTrack> tracks; ///< Only those with notes
};

/// Reads a Standard MIDI File (formats 0 and 1, metrical time). False, with @p error, if it can't.
bool ReadMidiFile(const std::filesystem::path &path, MidiFileData &out, std::string &error);

/// The same, from the file's bytes.
bool ParseMidiFile(const std::vector<uint8_t> &bytes, MidiFileData &out, std::string &error);

/// The built-in sound closest to a General MIDI program (drums: the drum kit).
std::string PatchForProgram(int program, bool drums);

}

#endif
