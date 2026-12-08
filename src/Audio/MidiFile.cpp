#include <Audio/MidiFile.h>
#include <algorithm>
#include <cmath>
#include <deque>
#include <fstream>
#include <iterator>
#include <map>

namespace LV
{

namespace
{

/// Reads big endian numbers and variable length quantities, never past the end.
struct Reader
{
    const uint8_t *p, *end;
    bool ok { true };

    uint32_t byte() noexcept
    {
        if (p >= end)
        {
            ok = false;
            return 0;
        }

        return *p++;
    }

    uint32_t be(int bytes) noexcept
    {
        uint32_t v { 0 };

        for (int i = 0; i < bytes; i++)
            v = (v << 8) | byte();

        return v;
    }

    uint32_t vlq() noexcept
    {
        uint32_t v { 0 };

        for (int i = 0; i < 4; i++)
        {
            const uint32_t b { byte() };
            v = (v << 7) | (b & 0x7F);

            if (!(b & 0x80))
                return v;
        }

        ok = false;
        return v;
    }

    void skip(size_t n) noexcept
    {
        if (size_t(end - p) < n)
        {
            ok = false;
            p = end;
        }
        else
            p += n;
    }
};

}

bool ParseMidiFile(const std::vector<uint8_t> &bytes, MidiFileData &out, std::string &error)
{
    out = {};
    Reader r { bytes.data(), bytes.data() + bytes.size() };

    if (bytes.size() < 14 || r.be(4) != 0x4D546864) // "MThd"
    {
        error = "It isn't a MIDI file";
        return false;
    }

    const uint32_t headerLength { r.be(4) };
    const uint32_t format { r.be(2) }, trackCount { r.be(2) }, division { r.be(2) };
    r.skip(headerLength > 6 ? headerLength - 6 : 0);

    if (format > 1)
    {
        error = "Only MIDI files of format 0 or 1 can be imported (this one is format " + std::to_string(format) + ")";
        return false;
    }

    if (division & 0x8000 || division == 0)
    {
        error = "MIDI files timed in SMPTE frames can't be imported";
        return false;
    }

    bool tempoSet { false }, signatureSet { false };

    for (uint32_t t = 0; t < trackCount && r.ok && r.p < r.end; t++)
    {
        const uint32_t id { r.be(4) }, length { r.be(4) };

        if (!r.ok || size_t(r.end - r.p) < length)
            break;

        // Other chunks are skipped, as the standard says
        if (id != 0x4D54726B) // "MTrk"
        {
            r.skip(length);
            t--;
            continue;
        }

        Reader tr { r.p, r.p + length };
        r.skip(length);

        MidiFileTrack track;
        std::map<int, std::deque<std::pair<uint64_t, uint8_t>>> open; // (channel << 8 | key) → when it started, how hard
        uint64_t tick { 0 };
        uint8_t status { 0 };
        int channels { 0 }; // Bits of the channels its notes use

        const auto finish = [&](int channel, int key, uint64_t at){
            auto it { open.find(channel << 8 | key) };

            if (it == open.end() || it->second.empty())
                return;

            const auto [start, velocity] { it->second.front() };
            it->second.pop_front();
            Note n;
            n.start = int64_t(start * uint64_t(Ppq) / division);
            n.length = std::max<int64_t>(1, int64_t(at * uint64_t(Ppq) / division) - n.start);
            n.pitch = uint8_t(key);
            n.velocity = std::max<uint8_t>(1, velocity);
            track.notes.push_back(n);
        };

        while (tr.ok && tr.p < tr.end)
        {
            tick += tr.vlq();
            uint32_t b { tr.byte() };

            if (b == 0xFF)
            {
                // Meta events: the name, the first tempo and time signature
                const uint32_t type { tr.byte() }, len { tr.vlq() };
                const uint8_t *data { tr.p };
                tr.skip(len);

                if (!tr.ok)
                    break;

                if (type == 0x03 && track.name.empty())
                    track.name.assign(reinterpret_cast<const char*>(data), len);
                else if (type == 0x51 && len == 3 && !tempoSet)
                {
                    const uint32_t us { uint32_t(data[0]) << 16 | uint32_t(data[1]) << 8 | data[2] };

                    if (us > 0)
                    {
                        out.tempo = std::round(60000000.0 / us * 100.0) / 100.0;
                        tempoSet = true;
                    }
                }
                else if (type == 0x58 && len >= 2 && !signatureSet)
                {
                    out.sigNum = std::max(1, int(data[0]));
                    out.sigDen = 1 << std::min(4, int(data[1]));
                    signatureSet = true;
                }
                else if (type == 0x2F)
                    break;

                continue;
            }

            if (b == 0xF0 || b == 0xF7)
            {
                tr.skip(tr.vlq());
                continue;
            }

            // Running status: a data byte goes with the last status
            uint32_t d1;

            if (b & 0x80)
            {
                status = uint8_t(b);
                d1 = tr.byte();
            }
            else
            {
                if (!status)
                    break;

                d1 = b;
            }

            const int kind { status >> 4 }, channel { status & 0x0F };

            switch (kind)
            {
            case 0x8:
                tr.byte();
                finish(channel, int(d1 & 0x7F), tick);
                break;
            case 0x9:
            {
                const uint32_t velocity { tr.byte() & 0x7F };

                if (velocity == 0)
                    finish(channel, int(d1 & 0x7F), tick);
                else
                {
                    open[channel << 8 | int(d1 & 0x7F)].emplace_back(tick, uint8_t(velocity));
                    channels |= 1 << channel;
                }
                break;
            }
            case 0xA: case 0xB: case 0xE:
                tr.byte();
                break;
            case 0xC:
                if (track.program < 0 && channel != 9)
                    track.program = int(d1 & 0x7F);
                break;
            case 0xD:
                break;
            default:
                break;
            }
        }

        // Notes never stopped end where the track does
        for (auto &[key, starts] : open)
            while (!starts.empty())
                finish(key >> 8, key & 0xFF, tick);

        if (track.notes.empty())
            continue;

        track.drums = channels == (1 << 9);
        std::stable_sort(track.notes.begin(), track.notes.end(), [](const Note &a, const Note &b){ return a.start < b.start; });
        out.tracks.emplace_back(std::move(track));
    }

    if (out.tracks.empty())
    {
        error = "The MIDI file has no notes";
        return false;
    }

    return true;
}

bool ReadMidiFile(const std::filesystem::path &path, MidiFileData &out, std::string &error)
{
    std::ifstream file { path, std::ios::binary };

    if (!file)
    {
        error = "It couldn't be opened";
        return false;
    }

    const std::vector<uint8_t> bytes { std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
    return ParseMidiFile(bytes, out, error);
}

std::string PatchForProgram(int program, bool drums)
{
    if (drums)
        return "Electronic Kit";

    if (program < 0)
        return "Electric Piano";

    // General MIDI's families, to the closest built-in sound
    switch (program / 8)
    {
    case 0: return program >= 4 ? "Electric Piano" : "Bell Piano"; // Pianos
    case 1: return "Mallets";        // Chromatic percussion
    case 2: return "Drawbar Organ";  // Organs
    case 3: return "Pluck";          // Guitars
    case 4: return "Synth Bass";     // Basses
    case 5: case 6: return "String Pad"; // Strings, ensembles
    case 7: case 9: return "Soft Lead";  // Brass, pipes
    case 8: return program % 8 == 0 ? "Acid Bass" : "Soft Lead"; // Reeds
    case 10: return "Classic Lead";  // Synth leads
    case 11: return "Warm Pad";      // Synth pads
    default: return "Electric Piano";
    }
}

}
