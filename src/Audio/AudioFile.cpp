#include <Audio/AudioFile.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <spawn.h>
#include <fcntl.h>
#include <cerrno>
#include <cstdlib>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

namespace fs = std::filesystem;

namespace LV
{

namespace
{

struct File
{
    FILE *f { nullptr };
    ~File() { if (f) fclose(f); }
    bool read(void *dst, size_t n) noexcept { return fread(dst, 1, n, f) == n; }
    bool skip(int64_t n) noexcept { return fseeko(f, n, SEEK_CUR) == 0; }
};

uint16_t LE16(const uint8_t *p) noexcept { return uint16_t(p[0] | (p[1] << 8)); }
uint32_t LE32(const uint8_t *p) noexcept { return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24); }
uint16_t BE16(const uint8_t *p) noexcept { return uint16_t((p[0] << 8) | p[1]); }
uint32_t BE32(const uint8_t *p) noexcept { return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]); }

enum class Encoding { Int, UInt8, Float };

// One sample of `bytes` bytes at p, as a float
inline float Decode(const uint8_t *p, int bytes, Encoding enc, bool bigEndian) noexcept
{
    uint8_t tmp[8];

    if (bigEndian)
    {
        for (int i = 0; i < bytes; i++)
            tmp[i] = p[bytes - 1 - i];

        p = tmp;
    }

    switch (enc)
    {
    case Encoding::UInt8:
        return (float(p[0]) - 128.f) / 128.f;
    case Encoding::Float:
        if (bytes == 4) { float v; memcpy(&v, p, 4); return v; }
        else { double v; memcpy(&v, p, 8); return float(v); }
    case Encoding::Int:
        switch (bytes)
        {
        case 1: return float(int8_t(p[0])) / 128.f;
        case 2: return float(int16_t(LE16(p))) / 32768.f;
        case 3: return float((int32_t(p[0] | (p[1] << 8) | (p[2] << 16)) << 8) >> 8) / 8388608.f;
        case 4: return float(double(int32_t(LE32(p))) / 2147483648.0);
        }
    }

    return 0.f;
}

// Reads `frames` interleaved frames from the file's current position
bool ReadSamples(File &file, AudioData &out, int fileChannels, int64_t frames, int bytes, Encoding enc, bool bigEndian, std::string &error)
{
    if (fileChannels < 1 || frames < 0 || bytes < 1 || bytes > 8)
    {
        error = "Unsupported sample format";
        return false;
    }

    const int kept { std::min(fileChannels, 2) };
    out.channels.assign(kept, {});

    for (auto &c : out.channels)
        c.resize(size_t(frames));

    const size_t frameBytes { size_t(fileChannels) * size_t(bytes) };
    constexpr int64_t Block { 16384 };
    std::vector<uint8_t> buf(size_t(Block) * frameBytes);
    int64_t done { 0 };

    while (done < frames)
    {
        const int64_t n { std::min(Block, frames - done) };
        const size_t got { fread(buf.data(), frameBytes, size_t(n), file.f) };

        for (size_t i = 0; i < got; i++)
            for (int c = 0; c < kept; c++)
                out.channels[size_t(c)][size_t(done) + i] = Decode(buf.data() + i * frameBytes + size_t(c) * size_t(bytes), bytes, enc, bigEndian);

        done += int64_t(got);

        // Truncated file: keep what's there
        if (got < size_t(n))
        {
            for (auto &c : out.channels)
                c.resize(size_t(done));

            break;
        }
    }

    // Garbage in float files would poison the whole mix
    for (auto &c : out.channels)
        for (float &s : c)
            if (!std::isfinite(s))
                s = 0.f;

    return true;
}

bool ReadWav(File &file, AudioData &out, std::string &error)
{
    uint8_t hdr[12];

    if (!file.read(hdr, 12) || memcmp(hdr + 8, "WAVE", 4) != 0)
    {
        error = "Not a WAVE file";
        return false;
    }

    int format { 0 }, channels { 0 }, bits { 0 }, blockAlign { 0 };
    bool haveFmt { false };

    for (;;)
    {
        uint8_t ch[8];

        if (!file.read(ch, 8))
            break;

        const uint32_t size { LE32(ch + 4) };

        if (memcmp(ch, "fmt ", 4) == 0)
        {
            uint8_t fmt[40] {};
            const size_t n { std::min<size_t>(size, sizeof(fmt)) };

            if (n < 16 || !file.read(fmt, n))
                break;

            format = LE16(fmt);
            channels = LE16(fmt + 2);
            out.sampleRate = int(LE32(fmt + 4));
            blockAlign = LE16(fmt + 12);
            bits = LE16(fmt + 14);

            // WAVE_FORMAT_EXTENSIBLE: the real format is the first two bytes of the sub format GUID
            if (format == 0xFFFE && n >= 26)
                format = LE16(fmt + 24);

            haveFmt = true;
            file.skip(int64_t(size) - int64_t(n) + (size & 1));
        }
        else if (memcmp(ch, "data", 4) == 0)
        {
            if (!haveFmt || channels < 1 || out.sampleRate < 1)
                break;

            if (format != 1 && format != 3)
            {
                error = "Compressed WAVE files aren't supported";
                return false;
            }

            const int bytes { blockAlign > 0 ? blockAlign / channels : (bits + 7) / 8 };
            const Encoding enc { format == 3 ? Encoding::Float : (bytes == 1 ? Encoding::UInt8 : Encoding::Int) };

            // Streamed files may have a zero or bogus size: read up to the end of the file
            int64_t dataSize { size };
            const off_t here { ftello(file.f) };
            fseeko(file.f, 0, SEEK_END);
            const int64_t left { int64_t(ftello(file.f) - here) };
            fseeko(file.f, here, SEEK_SET);

            if (dataSize == 0 || dataSize > left)
                dataSize = left;

            return ReadSamples(file, out, channels, dataSize / (int64_t(bytes) * channels), bytes, enc, false, error);
        }
        else if (!file.skip(int64_t(size) + (size & 1)))
            break;
    }

    if (error.empty())
        error = "Damaged WAVE file";

    return false;
}

// 80 bit IEEE 754 extended (AIFF's sample rate)
double Extended(const uint8_t *p) noexcept
{
    const int exp { ((p[0] & 0x7F) << 8) | p[1] };
    uint64_t mant { 0 };

    for (int i = 0; i < 8; i++)
        mant = (mant << 8) | p[2 + i];

    if (exp == 0 && mant == 0)
        return 0.0;

    return std::ldexp(double(mant), exp - 16383 - 63);
}

bool ReadAiff(File &file, AudioData &out, std::string &error)
{
    uint8_t hdr[12];

    if (!file.read(hdr, 12))
        return false;

    const bool aifc { memcmp(hdr + 8, "AIFC", 4) == 0 };

    if (!aifc && memcmp(hdr + 8, "AIFF", 4) != 0)
    {
        error = "Not an AIFF file";
        return false;
    }

    int channels { 0 }, bits { 0 };
    int64_t frames { 0 };
    Encoding enc { Encoding::Int };
    bool bigEndian { true }, haveComm { false };

    for (;;)
    {
        uint8_t ch[8];

        if (!file.read(ch, 8))
            break;

        const uint32_t size { BE32(ch + 4) };

        if (memcmp(ch, "COMM", 4) == 0)
        {
            uint8_t comm[22] {};
            const size_t n { std::min<size_t>(size, sizeof(comm)) };

            if (n < 18 || !file.read(comm, n))
                break;

            channels = BE16(comm);
            frames = BE32(comm + 2);
            bits = BE16(comm + 6);
            out.sampleRate = int(std::lround(Extended(comm + 8)));

            if (aifc && n >= 22)
            {
                if (memcmp(comm + 18, "sowt", 4) == 0)
                    bigEndian = false;
                else if (memcmp(comm + 18, "fl32", 4) == 0 || memcmp(comm + 18, "FL32", 4) == 0)
                {
                    enc = Encoding::Float;
                    bits = 32;
                }
                else if (memcmp(comm + 18, "fl64", 4) == 0 || memcmp(comm + 18, "FL64", 4) == 0)
                {
                    enc = Encoding::Float;
                    bits = 64;
                }
                else if (memcmp(comm + 18, "NONE", 4) != 0 && memcmp(comm + 18, "twos", 4) != 0)
                {
                    error = "Compressed AIFF files aren't supported";
                    return false;
                }
            }

            haveComm = true;
            file.skip(int64_t(size) - int64_t(n) + (size & 1));
        }
        else if (memcmp(ch, "SSND", 4) == 0)
        {
            uint8_t ssnd[8];

            if (!haveComm || channels < 1 || out.sampleRate < 1 || !file.read(ssnd, 8))
                break;

            file.skip(BE32(ssnd)); // Offset to the first sample
            return ReadSamples(file, out, channels, frames, (bits + 7) / 8, enc, bigEndian, error);
        }
        else if (!file.skip(int64_t(size) + (size & 1)))
            break;
    }

    if (error.empty())
        error = "Damaged AIFF file";

    return false;
}

// Anything else: converted to a float WAVE in a temporary file by ffmpeg
bool ReadWithFFmpeg(const fs::path &path, AudioData &out, std::string &error)
{
    std::error_code ec;
    std::string tmp { (fs::temp_directory_path(ec) / "levels-pro-XXXXXX.wav").string() };
    const int fd { mkstemps(tmp.data(), 4) };

    if (fd < 0)
    {
        error = "Can't create a temporary file";
        return false;
    }

    close(fd);

    // No shell involved: the path is passed as it is
    const std::string in { path.string() };
    const char *argv[] { "ffmpeg", "-v", "error", "-nostdin", "-y", "-i", in.c_str(), "-vn", "-map", "0:a:0",
                         "-c:a", "pcm_f32le", "-f", "wav", tmp.c_str(), nullptr };
    pid_t pid {};
    bool ok { false };

    if (posix_spawnp(&pid, "ffmpeg", nullptr, nullptr, const_cast<char *const *>(argv), environ) == 0)
    {
        int status { 0 };

        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}

        if (WIFEXITED(status) && WEXITSTATUS(status) == 0)
        {
            File file;
            file.f = fopen(tmp.c_str(), "rb");
            ok = file.f && ReadWav(file, out, error);
        }
        else
            error = WIFEXITED(status) && WEXITSTATUS(status) == 127 ? "This format needs ffmpeg, which isn't installed" : "ffmpeg couldn't read the file";
    }
    else
        error = "This format needs ffmpeg, which isn't installed";

    unlink(tmp.c_str());
    return ok;
}

}

bool ReadAudioFileLength(const fs::path &path, int &sampleRate, int64_t &frames)
{
    sampleRate = 0;
    frames = 0;

    if (File file; (file.f = fopen(path.c_str(), "rb")))
    {
        uint8_t hdr[12];
        fseeko(file.f, 0, SEEK_END);
        const int64_t total { int64_t(ftello(file.f)) };
        rewind(file.f);

        if (file.read(hdr, 12) && memcmp(hdr, "RIFF", 4) == 0 && memcmp(hdr + 8, "WAVE", 4) == 0)
        {
            int blockAlign { 0 };

            for (uint8_t ch[8]; file.read(ch, 8);)
            {
                const uint32_t size { LE32(ch + 4) };

                if (memcmp(ch, "fmt ", 4) == 0)
                {
                    uint8_t fmt[16];

                    if (size < 16 || !file.read(fmt, 16))
                        break;

                    sampleRate = int(LE32(fmt + 4));
                    blockAlign = LE16(fmt + 12);
                    file.skip(int64_t(size) - 16 + (size & 1));
                }
                else if (memcmp(ch, "data", 4) == 0)
                {
                    // Streamed files may have a zero or bogus size: up to the end of the file
                    const int64_t left { total - int64_t(ftello(file.f)) };
                    const int64_t data { size == 0 || int64_t(size) > left ? left : int64_t(size) };

                    if (blockAlign > 0 && sampleRate > 0)
                        frames = data / blockAlign;

                    return frames > 0;
                }
                else if (!file.skip(int64_t(size) + (size & 1)))
                    break;
            }

            return false;
        }

        if (memcmp(hdr, "FORM", 4) == 0 && (memcmp(hdr + 8, "AIFF", 4) == 0 || memcmp(hdr + 8, "AIFC", 4) == 0))
        {
            for (uint8_t ch[8]; file.read(ch, 8);)
            {
                const uint32_t size { BE32(ch + 4) };

                if (memcmp(ch, "COMM", 4) == 0)
                {
                    uint8_t comm[18];

                    if (size < 18 || !file.read(comm, 18))
                        break;

                    frames = BE32(comm + 2);
                    sampleRate = int(std::lround(Extended(comm + 8)));
                    return frames > 0 && sampleRate > 0;
                }

                if (!file.skip(int64_t(size) + (size & 1)))
                    break;
            }

            return false;
        }
    }

    // Anything else: its duration, as ffprobe reads it (no shell: the path is passed as it is)
    int out[2];

    if (pipe2(out, O_CLOEXEC) != 0)
        return false;

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, out[1], STDOUT_FILENO);
    const std::string in { path.string() };
    const char *argv[] { "ffprobe", "-v", "error", "-select_streams", "a:0", "-show_entries", "stream=sample_rate:format=duration",
                         "-of", "default=noprint_wrappers=1", in.c_str(), nullptr };
    pid_t pid {};
    const bool spawned { posix_spawnp(&pid, "ffprobe", &actions, nullptr, const_cast<char *const *>(argv), environ) == 0 };
    posix_spawn_file_actions_destroy(&actions);
    close(out[1]);
    std::string text;

    if (spawned)
    {
        char buf[512];

        for (ssize_t n; (n = read(out[0], buf, sizeof(buf))) > 0 || (n < 0 && errno == EINTR);)
            if (n > 0)
                text.append(buf, size_t(n));

        int status { 0 };

        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    }

    close(out[0]);
    double seconds { 0.0 };

    for (size_t at { 0 }; at < text.size();)
    {
        size_t end { text.find('\n', at) };

        if (end == std::string::npos)
            end = text.size();

        const std::string line { text.substr(at, end - at) };
        at = end + 1;

        if (line.rfind("sample_rate=", 0) == 0)
            sampleRate = std::atoi(line.c_str() + 12);
        else if (line.rfind("duration=", 0) == 0)
            seconds = std::atof(line.c_str() + 9);
    }

    if (sampleRate <= 0 || !(seconds > 0.0))
        return false;

    frames = int64_t(std::llround(seconds * double(sampleRate)));
    return frames > 0;
}

bool ReadAudioFile(const fs::path &path, AudioData &out, std::string &error)
{
    out = {};
    error.clear();
    uint8_t magic[4] {};

    {
        File file;
        file.f = fopen(path.c_str(), "rb");

        if (!file.f)
        {
            error = std::string("Can't open the file: ") + strerror(errno);
            return false;
        }

        const bool gotMagic { file.read(magic, 4) };
        rewind(file.f);
        bool native { false }, ok { false };

        if (gotMagic && memcmp(magic, "RIFF", 4) == 0)
        {
            native = true;
            ok = ReadWav(file, out, error);
        }
        else if (gotMagic && memcmp(magic, "FORM", 4) == 0)
        {
            native = true;
            ok = ReadAiff(file, out, error);
        }

        if (ok && out.frames() > 0)
            return true;

        if (native && ok)
        {
            error = "The file has no audio";
            return false;
        }
    }

    // Not a format read natively, or one of its compressed variants
    std::string ffError;

    if (ReadWithFFmpeg(path, out, ffError) && out.frames() > 0)
    {
        error.clear();
        return true;
    }

    if (error.empty())
        error = ffError.empty() ? "The file has no audio" : ffError;

    return false;
}

bool WriteWav(const fs::path &path, const float *const *channels, int channelCount, int64_t frames, int sampleRate, WavFormat format, std::string &error)
{
    const int bytes { format == WavFormat::PCM16 ? 2 : format == WavFormat::PCM24 ? 3 : 4 };
    const uint64_t dataSize { uint64_t(frames) * uint64_t(channelCount) * uint64_t(bytes) };

    if (dataSize > 0xFFFFFF00ull)
    {
        error = "Too long for a WAVE file";
        return false;
    }

    File file;
    file.f = fopen(path.c_str(), "wb");

    if (!file.f)
    {
        error = std::string("Can't create the file: ") + strerror(errno);
        return false;
    }

    const auto put32 = [](uint8_t *p, uint32_t v){ p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); p[2] = uint8_t(v >> 16); p[3] = uint8_t(v >> 24); };
    const auto put16 = [](uint8_t *p, uint16_t v){ p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); };

    uint8_t h[44];
    memcpy(h, "RIFF", 4);
    put32(h + 4, uint32_t(36 + dataSize));
    memcpy(h + 8, "WAVEfmt ", 8);
    put32(h + 16, 16);
    put16(h + 20, format == WavFormat::Float32 ? 3 : 1);
    put16(h + 22, uint16_t(channelCount));
    put32(h + 24, uint32_t(sampleRate));
    put32(h + 28, uint32_t(sampleRate * channelCount * bytes));
    put16(h + 32, uint16_t(channelCount * bytes));
    put16(h + 34, uint16_t(bytes * 8));
    memcpy(h + 36, "data", 4);
    put32(h + 40, uint32_t(dataSize));

    bool ok { fwrite(h, 1, 44, file.f) == 44 };
    constexpr int64_t Block { 8192 };
    std::vector<uint8_t> buf(size_t(Block) * size_t(channelCount) * size_t(bytes));

    for (int64_t done = 0; ok && done < frames; )
    {
        const int64_t n { std::min(Block, frames - done) };
        uint8_t *p { buf.data() };

        for (int64_t i = 0; i < n; i++)
            for (int c = 0; c < channelCount; c++)
            {
                const float s { channels[c][done + i] };

                if (format == WavFormat::Float32)
                    memcpy(p, &s, 4);
                else if (format == WavFormat::PCM16)
                    put16(p, uint16_t(int16_t(std::lrint(std::clamp(s, -1.f, 1.f) * 32767.f))));
                else
                {
                    const int32_t v { int32_t(std::lrint(double(std::clamp(s, -1.f, 1.f)) * 8388607.0)) };
                    p[0] = uint8_t(v);
                    p[1] = uint8_t(v >> 8);
                    p[2] = uint8_t(v >> 16);
                }

                p += bytes;
            }

        ok = fwrite(buf.data(), 1, size_t(p - buf.data()), file.f) == size_t(p - buf.data());
        done += n;
    }

    if (ok && (dataSize & 1))
        fputc(0, file.f);

    if (!ok)
        error = "Couldn't write the file (disk full?)";

    return ok;
}

bool WriteAiff(const fs::path &path, const float *const *channels, int channelCount, int64_t frames, int sampleRate, WavFormat format, std::string &error)
{
    // AIFF for PCM; AIFF-C ("fl32") for floats
    const bool aifc { format == WavFormat::Float32 };
    const int bytes { format == WavFormat::PCM16 ? 2 : format == WavFormat::PCM24 ? 3 : 4 };
    const uint64_t dataSize { uint64_t(frames) * uint64_t(channelCount) * uint64_t(bytes) };

    if (dataSize > 0xFFFFFF00ull)
    {
        error = "Too long for an AIFF file";
        return false;
    }

    File file;
    file.f = fopen(path.c_str(), "wb");

    if (!file.f)
    {
        error = std::string("Can't create the file: ") + strerror(errno);
        return false;
    }

    const auto be32 = [](uint8_t *p, uint32_t v){ p[0] = uint8_t(v >> 24); p[1] = uint8_t(v >> 16); p[2] = uint8_t(v >> 8); p[3] = uint8_t(v); };
    const auto be16 = [](uint8_t *p, uint16_t v){ p[0] = uint8_t(v >> 8); p[1] = uint8_t(v); };

    std::vector<uint8_t> h;
    const auto put = [&h](const void *data, size_t n){ h.insert(h.end(), static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + n); };
    uint8_t b[32] {};

    const uint32_t commSize { aifc ? 24u : 18u };
    const uint32_t formSize { 4 + (aifc ? 12u : 0u) + 8 + commSize + 8 + 8 + uint32_t(dataSize) + uint32_t(dataSize & 1) };
    put("FORM", 4);
    be32(b, formSize);
    put(b, 4);
    put(aifc ? "AIFC" : "AIFF", 4);

    if (aifc)
    {
        put("FVER", 4);
        be32(b, 4);
        be32(b + 4, 0xA2805140u); // AIFF-C version 1
        put(b, 8);
    }

    put("COMM", 4);
    be32(b, commSize);
    be16(b + 4, uint16_t(channelCount));
    be32(b + 6, uint32_t(frames));
    be16(b + 10, uint16_t(bytes * 8));

    // The rate as an 80 bit extended float
    {
        uint8_t *e { b + 12 };
        std::memset(e, 0, 10);
        uint32_t rate { uint32_t(std::max(sampleRate, 1)) };
        int exponent { 31 };

        while (!(rate & 0x80000000u))
        {
            rate <<= 1;
            exponent--;
        }

        be16(e, uint16_t(16383 + exponent));
        be32(e + 2, rate);
    }

    put(b, 22);

    if (aifc)
    {
        put("fl32", 4);
        const uint8_t name[2] { 0, 0 }; // Empty Pascal string, padded
        put(name, 2);
    }

    put("SSND", 4);
    be32(b, uint32_t(8 + dataSize));
    be32(b + 4, 0);
    be32(b + 8, 0);
    put(b, 12);

    bool ok { fwrite(h.data(), 1, h.size(), file.f) == h.size() };
    constexpr int64_t Block { 8192 };
    std::vector<uint8_t> buf(size_t(Block) * size_t(channelCount) * size_t(bytes));

    for (int64_t done = 0; ok && done < frames; )
    {
        const int64_t n { std::min(Block, frames - done) };
        uint8_t *p { buf.data() };

        for (int64_t i = 0; i < n; i++)
            for (int c = 0; c < channelCount; c++)
            {
                const float s { channels[c][done + i] };

                if (format == WavFormat::Float32)
                {
                    uint32_t v;
                    memcpy(&v, &s, 4);
                    be32(p, v);
                }
                else if (format == WavFormat::PCM16)
                    be16(p, uint16_t(int16_t(std::lrint(std::clamp(s, -1.f, 1.f) * 32767.f))));
                else
                {
                    const int32_t v { int32_t(std::lrint(double(std::clamp(s, -1.f, 1.f)) * 8388607.0)) };
                    p[0] = uint8_t(v >> 16);
                    p[1] = uint8_t(v >> 8);
                    p[2] = uint8_t(v);
                }

                p += bytes;
            }

        ok = fwrite(buf.data(), 1, size_t(p - buf.data()), file.f) == size_t(p - buf.data());
        done += n;
    }

    if (ok && (dataSize & 1))
        fputc(0, file.f);

    if (!ok)
        error = "Couldn't write the file (disk full?)";

    return ok;
}

/* ------------------------------------------ Resampler ------------------------------------------ */

namespace
{

// Modified Bessel function of the first kind, order zero (for the Kaiser window)
double BesselI0(double x) noexcept
{
    double sum { 1.0 }, term { 1.0 };

    for (int k = 1; k < 32; k++)
    {
        term *= (x / (2.0 * k)) * (x / (2.0 * k));
        sum += term;

        if (term < 1e-12 * sum)
            break;
    }

    return sum;
}

}

std::vector<float> Resample(const std::vector<float> &in, int inRate, int outRate)
{
    if (inRate == outRate || in.empty() || inRate <= 0 || outRate <= 0)
        return in;

    // Windowed sinc, as many phases as needed looked up from a table (the closest one is used: with
    // 1024 of them the error is below the window's stop band)
    constexpr int ZeroCrossings { 16 }, Phases { 1024 };
    constexpr double Beta { 9.0 }; // Around -90 dB of stop band

    const double ratio { double(outRate) / double(inRate) };
    const double cutoff { std::min(1.0, ratio) * 0.97 };        // Of the input's Nyquist frequency
    const int half { int(std::ceil(ZeroCrossings / cutoff)) };   // Taps to each side
    const int taps { half * 2 };
    const double i0Beta { BesselI0(Beta) };

    std::vector<float> table(size_t(Phases + 1) * size_t(taps));

    for (int p = 0; p <= Phases; p++)
    {
        const double frac { double(p) / Phases };
        double sum { 0.0 };

        for (int t = 0; t < taps; t++)
        {
            // Distance from the output's instant to this input sample
            const double x { double(t - half + 1) - frac };
            const double w { std::abs(x) / half };
            const double window { w >= 1.0 ? 0.0 : BesselI0(Beta * std::sqrt(1.0 - w * w)) / i0Beta };
            const double arg { M_PI * x * cutoff };
            const double sinc { std::abs(arg) < 1e-9 ? 1.0 : std::sin(arg) / arg };
            const double v { cutoff * sinc * window };
            table[size_t(p) * size_t(taps) + size_t(t)] = float(v);
            sum += v;
        }

        // Unity gain at DC for every phase
        for (int t = 0; t < taps; t++)
            table[size_t(p) * size_t(taps) + size_t(t)] = float(table[size_t(p) * size_t(taps) + size_t(t)] / sum);
    }

    const int64_t inFrames { int64_t(in.size()) };
    const int64_t outFrames { int64_t(std::llround(double(inFrames) * ratio)) };
    std::vector<float> out(size_t(std::max<int64_t>(outFrames, 0)));
    const double step { double(inRate) / double(outRate) };

    for (int64_t i = 0; i < outFrames; i++)
    {
        const double pos { double(i) * step };
        const int64_t base { int64_t(pos) };
        const int phase { int(std::lround((pos - double(base)) * Phases)) };
        const float *k { &table[size_t(phase) * size_t(taps)] };
        const int64_t first { base - half + 1 };
        float acc { 0.f };

        if (first >= 0 && first + taps <= inFrames)
        {
            const float *s { &in[size_t(first)] };

            for (int t = 0; t < taps; t++)
                acc += s[t] * k[t];
        }
        else
        {
            for (int t = 0; t < taps; t++)
            {
                const int64_t idx { first + t };

                if (idx >= 0 && idx < inFrames)
                    acc += in[size_t(idx)] * k[t];
            }
        }

        out[size_t(i)] = acc;
    }

    return out;
}

}
