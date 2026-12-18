// Headless checks of the audio and model code: no window, no sound device.
#include <Audio/MidiFile.h>
#include <Audio/AudioFile.h>
#include <Audio/Bounce.h>
#include <Audio/Engine.h>
#include <Core/Json.h>
#include <Model/Project.h>
#include <Model/Presets.h>
#include <Audio/Flex.h>
#include <Model/Settings.h>
#include <cstdlib>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <unistd.h>

using namespace LV;
namespace fs = std::filesystem;

static int failures { 0 };

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static std::vector<float> Sine(double freq, int rate, double seconds, float amp = 0.5f)
{
    std::vector<float> v(size_t(rate * seconds));

    for (size_t i = 0; i < v.size(); i++)
        v[i] = amp * float(std::sin(2.0 * M_PI * freq * double(i) / rate));

    return v;
}

/// A drum beat: a kick on 1 and 3, a snare on 2 and 4, hi-hats on the eighths, from @p start (seconds).
static std::vector<float> DrumBeat(double bpm, double start, int rate, double seconds)
{
    std::vector<float> d(size_t(double(rate) * seconds), 0.f);
    uint32_t seed { 7 };
    const auto noise { [&seed]{ seed = seed * 1664525u + 1013904223u; return float(seed >> 8) / float(1 << 23) - 1.f; } };
    const double eighth { 60.0 / bpm * rate / 2.0 };

    for (int k = 0; ; k++)
    {
        const int64_t at { int64_t(start * rate + k * eighth) };

        if (at >= int64_t(d.size()))
            break;

        const int beat { k / 2 };

        for (int i = 0; i < rate / 6 && at + i < int64_t(d.size()); i++)
        {
            float v { 0.08f * std::exp(-float(i) / 300.f) * noise() };

            if (k % 2 == 0 && beat % 2 == 0)
                v += 0.9f * std::exp(-float(i) / 4000.f) * std::sin(2.f * 3.14159265f * (50.f + 80.f * std::exp(-float(i) / 800.f)) * float(i) / float(rate));

            if (k % 2 == 0 && beat % 2 == 1)
                v += 0.5f * std::exp(-float(i) / 1500.f) * noise();

            d[size_t(at + i)] += v;
        }
    }

    return d;
}

static float Rms(const float *d, int64_t n)
{
    double acc { 0 };

    for (int64_t i = 0; i < n; i++)
        acc += double(d[i]) * d[i];

    return float(std::sqrt(acc / double(n)));
}

int main()
{
    char tmpl[] { "/tmp/levels-tests-XXXXXX" };
    const fs::path dir { mkdtemp(tmpl) };
    std::string error;

    /* WAVE: each format written is read back */
    {
        const auto l { Sine(440, 44100, 0.5) }, r { Sine(660, 44100, 0.5) };
        const float *ch[2] { l.data(), r.data() };

        for (const auto format : { WavFormat::PCM16, WavFormat::PCM24, WavFormat::Float32 })
        {
            CHECK(WriteWav(dir / "a.wav", ch, 2, int64_t(l.size()), 44100, format, error));
            AudioData back;
            CHECK(ReadAudioFile(dir / "a.wav", back, error));
            CHECK(back.sampleRate == 44100 && back.channels.size() == 2 && back.frames() == int64_t(l.size()));
            float worst { 0 };

            for (size_t i = 0; i < l.size() && back.frames() == int64_t(l.size()); i++)
                worst = std::max({ worst, std::abs(back.channels[0][i] - l[i]), std::abs(back.channels[1][i] - r[i]) });

            CHECK(worst < 1e-4f);
        }
    }

    /* Resampling keeps the level and the pitch of a tone, and removes what can't be represented */
    {
        const auto in { Sine(1000, 44100, 1.0) };
        const auto out { Resample(in, 44100, 48000) };
        CHECK(std::abs(int64_t(out.size()) - 48000) <= 1);
        CHECK(std::abs(Rms(out.data() + 2000, 44000) - 0.5f / std::sqrt(2.f)) < 0.003f);

        // Zero crossings: 2 per cycle
        int crossings { 0 };

        for (size_t i = 2001; i < 46000; i++)
            crossings += (out[i - 1] < 0) != (out[i] < 0);

        CHECK(std::abs(crossings - 2000 * 44000 / 48000) <= 2);

        // 20 kHz can't exist at 22.05 kHz: it must be gone, not aliased
        const auto down { Resample(Sine(20000, 96000, 0.5), 96000, 22050) };
        CHECK(Rms(down.data() + 1000, int64_t(down.size()) - 2000) < 0.002f);
    }

    /* Fader law: there and back, 0 dB at about 78% */
    {
        CHECK(std::abs(FaderToDb(DbToFader(0.f))) < 0.01f);
        CHECK(std::abs(FaderToDb(DbToFader(-20.f)) + 20.f) < 0.01f);
        CHECK(std::abs(DbToFader(6.f) - 1.f) < 1e-4f);
        CHECK(std::abs(DbToFader(0.f) - 0.782f) < 0.005f);
        CHECK(DbToFader(MinGainDb) == 0.f && FaderToDb(0.f) == MinGainDb);
    }

    /* Peaks: the overview agrees with the samples */
    {
        auto src { Source::FromSamples({ Sine(100, 48000, 2.0, 0.8f) }, 48000, "sine") };
        float mn, mx;
        src->peak(0, src->frames, mn, mx);
        CHECK(std::abs(mx - 0.8f) < 0.01f && std::abs(mn + 0.8f) < 0.01f);
        src->peak(0, 10, mn, mx);
        CHECK(mn >= 0.f && mx < 0.1f);
        CHECK(std::abs(src->maxAmplitude() - 0.8f) < 0.01f);
    }

    /* Project: editing, undo, the mix, and its file */
    {
        const auto tone { Sine(440, 48000, 2.0) };
        const float *ch[1] { tone.data() };
        CHECK(WriteWav(dir / "tone.wav", ch, 1, int64_t(tone.size()), 48000, WavFormat::Float32, error));
        auto src { Source::Load(dir / "tone.wav", 48000, error) };
        CHECK(src && src->frames == 96000 && src->channels == 1);

        Project p;
        Track &t { p.addTrack() };
        const uint64_t tid { t.id };
        const uint64_t rid { p.addRegion(tid, src, 48000) };
        CHECK(p.length() == 144000);

        // Split in two, delete the second half, undo both
        p.selectRegion(rid);
        CHECK(p.splitAt(96000));
        CHECK(p.track(tid)->regions.size() == 2);
        CHECK(p.track(tid)->regions[1].offset == 48000 && p.track(tid)->regions[1].length == 48000);
        p.selectRegion(p.track(tid)->regions[1].id);
        p.deleteSelectedRegions();
        CHECK(p.length() == 96000);
        p.undo();
        p.undo();
        CHECK(p.track(tid)->regions.size() == 1 && p.length() == 144000);
        p.redo();
        CHECK(p.track(tid)->regions.size() == 2);
        p.undo();

        // A region dropped in the middle of another cuts it in two
        auto shortSrc { Source::FromSamples({ Sine(880, 48000, 0.5) }, 48000, "short") };
        p.addRegion(tid, shortSrc, 72000);
        CHECK(p.track(tid)->regions.size() == 3);
        CHECK(p.track(tid)->regions[0].length == 24000 && p.track(tid)->regions[2].position == 96000 && p.track(tid)->regions[2].offset == 48000);
        p.undo();

        // Mono, panned centre at 0 dB: -3 dB on each side
        auto snap { p.makeSnapshot() };
        DetachParams(*snap);
        std::vector<float> l(4096), r(4096);
        Mixer mixer;
        mixer.process(*snap, 60000, 4096, l.data(), r.data());
        const float expected { 0.5f / std::sqrt(2.f) * 0.7079f };
        CHECK(std::abs(Rms(l.data(), 4096) - expected) < 0.01f);
        CHECK(std::abs(Rms(r.data(), 4096) - expected) < 0.01f);

        // Before the region: silence. Its first samples fade in
        mixer.process(*snap, 0, 4096, l.data(), r.data());
        CHECK(Rms(l.data(), 4096) == 0.f);
        mixer.process(*snap, 48000, 64, l.data(), r.data());
        CHECK(l[0] == 0.f);

        // Hard left: all of it on the left, nothing on the right
        p.setTrackPan(tid, -1.f);
        snap = p.makeSnapshot();
        DetachParams(*snap);
        mixer.process(*snap, 60000, 4096, l.data(), r.data());
        CHECK(std::abs(Rms(l.data(), 4096) - 0.5f / std::sqrt(2.f)) < 0.01f);
        CHECK(Rms(r.data(), 4096) < 1e-4f);

        // Mute silences it, another track's solo too
        p.setTrackPan(tid, 0.f);
        p.setTrackMute(tid, true);
        snap = p.makeSnapshot();
        DetachParams(*snap);
        mixer.process(*snap, 60000, 4096, l.data(), r.data());
        CHECK(Rms(l.data(), 4096) == 0.f);
        p.setTrackMute(tid, false);
        const uint64_t other { p.addTrack().id };
        p.setTrackSolo(other, true);
        snap = p.makeSnapshot();
        DetachParams(*snap);
        mixer.process(*snap, 60000, 4096, l.data(), r.data());
        CHECK(Rms(l.data(), 4096) == 0.f);
        p.setTrackSolo(other, false);

        // Looped: it sounds past its end, up to the project's end (or the next region), and undo stops it
        {
            const int64_t plainEnd { p.length() };
            p.selectAllRegions();
            p.toggleLoopSelectedRegions();
            CHECK(p.length() == p.loopLimit() && p.length() > plainEnd);
            snap = p.makeSnapshot();
            DetachParams(*snap);

            for (int i = 0; i < 40; i++) // Lets the gains settle after the solo
                mixer.process(*snap, plainEnd + 20000, 4096, l.data(), r.data());

            CHECK(Rms(l.data(), 4096) > 0.1f);
            mixer.process(*snap, p.length() + 4096, 4096, l.data(), r.data());
            CHECK(Rms(l.data(), 4096) == 0.f);
            p.undo();
            CHECK(p.length() == plainEnd);
        }

        // Save, read back
        p.setTempo(97.5);
        p.setSignature(3, 4);
        p.setTrackGain(tid, -6.f);
        p.setCycle(true, 1000, 5000);
        CHECK(p.dirty());
        CHECK(p.save(dir / "song.levels", error));
        CHECK(!p.dirty() && p.name() == "song");

        ProjectState state;
        std::vector<std::string> warnings;
        CHECK(Project::ReadFile(dir / "song.levels", state, error, warnings));
        CHECK(warnings.empty());
        CHECK(state.tempo == 97.5 && state.sigNum == 3 && state.sigDen == 4 && state.cycle && state.cycleEnd == 5000);
        CHECK(state.tracks.size() == 2 && state.tracks[0].regions.size() == 1);
        CHECK(std::abs(state.tracks[0].gainDb + 6.f) < 1e-4f);
        CHECK(state.tracks[0].regions[0].position == 48000 && state.tracks[0].regions[0].source->frames == 96000);

        // A bounce of it: the right length and level (-6 dB, -3 dB of pan)
        Project q;
        q.reset(std::move(state), dir / "song.levels");
        auto bounce { q.makeSnapshot() };
        DetachParams(*bounce);
        CHECK(Bounce(*bounce, 0, q.length(), dir / "bounce.wav", WavFormat::PCM24, error));
        AudioData mix;
        CHECK(ReadAudioFile(dir / "bounce.wav", mix, error));
        CHECK(mix.frames() == 144000 && mix.channels.size() == 2);
        CHECK(std::abs(Rms(mix.channels[0].data() + 60000, 4096) - expected * 0.5012f) < 0.005f);

        // Not a project
        CHECK(!Project::ReadFile(dir / "tone.wav", state, error, warnings));
    }

    // Routing: formats, buses and auxes, device outputs, solo through buses
    {
        Project p;
        const uint64_t a { p.addTrack("A").id };
        auto tone { Source::FromSamples({ Sine(440, 48000, 1.0) }, 48000, "tone") };
        p.addRegion(a, tone, 0);
        CHECK(!p.track(a)->stereo); // A mono file: a mono track

        // A stereo file on an empty track makes it stereo
        const uint64_t b { p.addTrack("B").id };
        p.addRegion(b, Source::FromSamples({ Sine(440, 48000, 1.0), Sine(440, 48000, 1.0, 0.f) }, 48000, "left"), 0);
        CHECK(p.track(b)->stereo);
        p.setTrackMute(b, true);

        // To a bus no aux plays: an aux is made, playing it, to Stereo Out
        const uint64_t aux { p.setTrackOutput(a, { Route::Bus, 2 }) };
        CHECK(aux != 0 && p.auxes().size() == 1);
        CHECK(p.track(aux)->aux() && p.track(aux)->input == (Route { Route::Bus, 2 }) && p.track(aux)->output.kind == Route::Master);
        CHECK(p.destination(a) == aux && p.busReceiver(2)->id == aux);

        // Another channel to the same bus: no new aux
        CHECK(p.setTrackOutput(b, { Route::Bus, 2 }) == 0 && p.auxes().size() == 1);

        Mixer mixer;
        std::vector<float> l(4096), r(4096), l2(4096), r2(4096);
        const auto render { [&](int channels = 2) {
            auto snap { p.makeSnapshot() };
            DetachParams(*snap);
            float *out[4] { l.data(), r.data(), l2.data(), r2.data() };

            for (int i = 0; i < 20; i++) // Lets the gains settle
                mixer.process(*snap, 4096, 4096, out, channels);
        } };

        // Through the aux (mono track: -3 dB each side; aux: stereo, centred, unity)
        render();
        const float centre { 0.5f / std::sqrt(2.f) * 0.7079f };
        CHECK(std::abs(Rms(l.data(), 4096) - centre) < 0.01f && std::abs(Rms(r.data(), 4096) - centre) < 0.01f);

        // The aux muted: silence. Unmuted, but the track to no output: silence too
        p.setTrackMute(aux, true);
        render();
        CHECK(Rms(l.data(), 4096) < 1e-4f);
        p.setTrackMute(aux, false);
        p.setTrackOutput(a, { Route::None, 0 });
        render();
        CHECK(Rms(l.data(), 4096) < 1e-4f);

        // To the interface's outputs 3-4: there, not in 1-2 (and nowhere with only 2 channels)
        p.setTrackOutput(a, { Route::Device, 2 });
        render(4);
        CHECK(Rms(l.data(), 4096) < 1e-4f && std::abs(Rms(l2.data(), 4096) - centre) < 0.01f);

        // Stereo, a file only on the left: a balance pan leaves it there. Mono sums it, centred
        p.setTrackOutput(a, { Route::Master, 0 });
        p.setTrackMute(a, true);
        p.setTrackMute(b, false);
        p.setTrackOutput(b, { Route::Master, 0 });
        render();
        CHECK(std::abs(Rms(l.data(), 4096) - 0.5f / std::sqrt(2.f)) < 0.01f && Rms(r.data(), 4096) < 1e-4f);
        p.setTrackStereo(b, false);
        render();
        CHECK(std::abs(Rms(l.data(), 4096) - centre * 0.5f) < 0.01f && std::abs(Rms(r.data(), 4096) - centre * 0.5f) < 0.01f);

        // Solo: a soloed track's aux keeps playing; soloing the aux keeps what feeds it
        p.setTrackMute(a, false);
        p.setTrackOutput(a, { Route::Bus, 2 });
        p.setTrackSolo(a, true);
        render();
        CHECK(std::abs(Rms(l.data(), 4096) - centre) < 0.01f);
        p.setTrackSolo(a, false);
        p.setTrackSolo(aux, true);
        render();
        CHECK(std::abs(Rms(l.data(), 4096) - centre) < 0.01f); // A, through the aux; B (not to the aux) silenced
        p.setTrackSolo(aux, false);

        // An aux to the bus another aux plays comes before it; a loop of buses is never fed back
        p.setTrackMute(b, true);
        const uint64_t aux2 { p.setTrackOutput(aux, { Route::Bus, 5 }) };
        CHECK(aux2 != 0 && p.auxes().back().id == aux2);
        render();
        CHECK(std::abs(Rms(l.data(), 4096) - centre) < 0.01f); // A → aux → aux2 → Stereo Out
        p.setTrackOutput(aux2, { Route::Bus, 2 });
        render();
        CHECK(Rms(l.data(), 4096) < 1e-4f && std::isfinite(l[0]));

        // Saved and read back
        p.setTrackOutput(aux2, { Route::Master, 0 });
        std::string error;
        CHECK(p.save(dir / "routing.levels", error));
        ProjectState state;
        std::vector<std::string> warnings;
        CHECK(Project::ReadFile(dir / "routing.levels", state, error, warnings));
        CHECK(state.auxes.size() == 2 && state.auxes[0].input == (Route { Route::Bus, 2 }) && state.auxes[0].output == (Route { Route::Bus, 5 }));
        CHECK(state.tracks[0].output == (Route { Route::Bus, 2 }) && !state.tracks[1].stereo);

        // Sends: A to Stereo Out and, at -6 dB, to Bus 2 (Aux 1). Aux 2 (Bus 5) off for this
        p.setTrackMute(aux2, true);
        p.setTrackOutput(aux, { Route::Master, 0 });
        p.setTrackOutput(a, { Route::Master, 0 });
        const uint64_t send { p.addSend(a, 2) };
        CHECK(send != 0 && p.auxes().size() == 2); // Bus 3 has an aux already
        p.setSendLevel(a, send, -6.02f);
        render();
        CHECK(std::abs(Rms(l.data(), 4096) - centre * 1.5f) < 0.01f); // Direct, plus half through the aux

        // Post pan (the default): hard left sends only the left side; post fader ignores the pan
        p.setTrackPan(a, -1.f);
        p.setTrackOutput(a, { Route::None, 0 });
        render();
        CHECK(Rms(r.data(), 4096) < 1e-4f && std::abs(Rms(l.data(), 4096) - 0.5f / std::sqrt(2.f) * 0.5f) < 0.01f);
        p.setSendMode(a, send, SendMode::PostFader);
        render();
        CHECK(std::abs(Rms(r.data(), 4096) - 0.5f / std::sqrt(2.f) * 0.5f) < 0.01f);

        // Pre fader: heard with the fader all the way down; post fader not
        p.setTrackGain(a, MinGainDb);
        render();
        CHECK(Rms(r.data(), 4096) < 1e-4f);
        p.setSendMode(a, send, SendMode::PreFader);
        render();
        CHECK(std::abs(Rms(r.data(), 4096) - 0.5f / std::sqrt(2.f) * 0.5f) < 0.01f);

        // Muted or bypassed: no send
        p.setTrackMute(a, true);
        render();
        CHECK(Rms(r.data(), 4096) < 1e-4f);
        p.setTrackMute(a, false);
        p.setSendBypass(a, send, true);
        render();
        CHECK(Rms(r.data(), 4096) < 1e-4f);
        p.setSendBypass(a, send, false);

        // Soloing the aux keeps what sends to it
        p.setTrackSolo(aux, true);
        render();
        CHECK(Rms(r.data(), 4096) > 0.1f);
        p.setTrackSolo(aux, false);
        p.setTrackGain(a, 0.f);
        p.setTrackPan(a, 0.f);

        // Saved and read back
        CHECK(p.save(dir / "sends.levels", error));
        ProjectState sendsState;
        CHECK(Project::ReadFile(dir / "sends.levels", sendsState, error, warnings));
        CHECK(sendsState.tracks[0].sends.size() == 1 && sendsState.tracks[0].sends[0].bus == 2 &&
              sendsState.tracks[0].sends[0].mode == SendMode::PreFader && std::abs(sendsState.tracks[0].sends[0].levelDb + 6.02f) < 1e-3f);

        // Removed; undo brings it back
        p.removeSend(a, send);
        CHECK(p.track(a)->sends.empty());
        p.undo();
        CHECK(p.track(a)->sends.size() == 1);
        p.setTrackMute(aux2, false);
        p.setTrackOutput(aux, { Route::Bus, 5 });

        // Deleting an aux: what went to its bus stays there; undo brings it back
        p.removeTrack(aux2);
        CHECK(p.auxes().size() == 1 && p.track(aux)->output == (Route { Route::Bus, 5 }));
        p.undo();
        CHECK(p.auxes().size() == 2);
    }

    /* JSON: what's written is what's read */
    {
        Json o { Json::Object() };
        o.set("text", "a \"quoted\" line\nwith ñ and \t tabs");
        o.set("n", 0.1);
        o.set("big", 123456789012ll);
        const Json back { Json::Parse(o.dump(), error) };
        CHECK(back["text"].string() == "a \"quoted\" line\nwith ñ and \t tabs");
        CHECK(back["n"].number() == 0.1 && back["big"].number() == 123456789012.0);
        CHECK(Json::Parse("{\"a\": [1, 2,", error).type() == Json::Type::Null && !error.empty());
    }

    // Plug-ins, with whatever CLAP effect is installed (skipped if there's none)
    {
        fs::path file;

        for (const auto &f : FindClapFiles())
            if (f.filename().string().find("Dragonfly") != std::string::npos || file.empty())
                file = f;

        std::string error;
        PluginInfo info;

        if (!file.empty())
            for (const auto &p : ScanClapFile(file, error))
                if (p.effect() && info.id.empty())
                    info = p;

        if (info.id.empty())
            printf("No CLAP effect installed: plug-in checks skipped\n");
        else
        {
            printf("Plug-in checks with %s (%s)\n", info.name.c_str(), info.path.c_str());
            Project p;
            const uint64_t tid { p.addTrack().id };
            const uint64_t slot { p.addPlugin(tid, info, error) };
            CHECK(slot != 0);
            auto plugin { p.plugin(tid, slot)->instance };
            CHECK(plugin && !plugin->params().empty());

            // Added at a position (an insert point between slots), and moved by dragging
            {
                Project q;
                const uint64_t t { q.addTrack().id };
                const uint64_t a { q.addPlugin(t, info, error) };
                const uint64_t c { q.addPlugin(t, info, error) };
                const uint64_t b { q.addPlugin(t, info, error, 1) };  // Between a and c
                const uint64_t z { q.addPlugin(t, info, error, 0) };  // First
                const auto order { [&q, t]{ std::vector<uint64_t> ids; for (const auto &s : *q.plugins(t)) ids.push_back(s.id); return ids; } };
                CHECK(order() == (std::vector<uint64_t>{ z, a, b, c }));
                CHECK(q.undoName() == "Insert Plug-in");

                CHECK(!q.movePlugin(t, a, 1));                        // Before itself
                CHECK(!q.movePlugin(t, a, 2));                        // Before the one after it
                CHECK(q.movePlugin(t, z, 99));                        // Last
                CHECK(order() == (std::vector<uint64_t>{ a, b, c, z }));
                CHECK(q.undoName() == "Move Plug-in");
                CHECK(q.movePlugin(t, c, 0));                         // First
                CHECK(order() == (std::vector<uint64_t>{ c, a, b, z }));
                CHECK(q.movePlugin(t, c, 2));                         // Before b
                CHECK(order() == (std::vector<uint64_t>{ a, c, b, z }));
                q.undo();
                CHECK(order() == (std::vector<uint64_t>{ c, a, b, z }));
                q.undo();
                CHECK(order() == (std::vector<uint64_t>{ a, b, c, z }));

                // The output's inserts too
                const uint64_t m1 { q.addPlugin(0, info, error) };
                const uint64_t m2 { q.addPlugin(0, info, error, 0) };
                CHECK(q.plugins(0)->front().id == m2);
                CHECK(q.movePlugin(0, m2, 2));
                CHECK(q.plugins(0)->front().id == m1);
                CHECK(q.undoName() == "Move Plug-in");
            }

            // An impulse through it: something comes out, and it's finite
            std::vector<float> l(4096, 0.f), r(4096, 0.f);
            l[0] = r[0] = 1.f;
            float energy { 0.f };

            for (int block = 0; block < 8; block++)
            {
                plugin->process(l.data(), r.data(), 4096);

                for (int i = 0; i < 4096; i++)
                {
                    CHECK(std::isfinite(l[i]) && std::isfinite(r[i]));
                    energy += l[i] * l[i] + r[i] * r[i];
                }

                std::fill(l.begin(), l.end(), 0.f);
                std::fill(r.begin(), r.end(), 0.f);
            }

            CHECK(energy > 0.f);

            // A parameter change arrives with the next block, and is saved with the project
            size_t index { 0 };

            while (index < plugin->params().size() && (plugin->params()[index].readOnly || plugin->params()[index].stepped))
                index++;

            CHECK(index < plugin->params().size());
            const PluginParam &param { plugin->params()[index] };
            const double value { param.min + (param.max - param.min) * 0.3 };
            plugin->setParam(index, value);
            plugin->process(l.data(), r.data(), 256);
            CHECK(std::abs(plugin->paramValue(index) - value) < (param.max - param.min) * 1e-3);
            CHECK(!plugin->paramText(index, value).empty());

            p.setPluginBypass(tid, slot, true);
            CHECK(p.save(dir / "plugins.levels", error));
            ProjectState state;
            std::vector<std::string> warnings;
            CHECK(Project::ReadFile(dir / "plugins.levels", state, error, warnings));
            CHECK(state.tracks.size() == 1 && state.tracks[0].plugins.size() == 1 && !state.tracks[0].plugins[0].instance);
            Project q;
            q.reset(std::move(state), dir / "plugins.levels");
            CHECK(q.takePluginErrors().empty());
            const auto &loaded { q.tracks()[0].plugins[0] };
            CHECK(loaded.instance && loaded.bypass && loaded.instance->bypass.load());
            CHECK(loaded.instance && std::abs(loaded.instance->paramValue(index) - value) < (param.max - param.min) * 1e-3);

            // In the mix: its snapshot carries it. Removing it is undone with the same instance
            CHECK(p.makeSnapshot()->hasPlugins && p.makeSnapshot()->tracks[0].plugins.size() == 1);
            p.removePlugin(tid, slot);
            CHECK(p.tracks()[0].plugins.empty() && !p.makeSnapshot()->hasPlugins);
            p.undo();
            CHECK(p.tracks()[0].plugins.size() == 1 && p.tracks()[0].plugins[0].instance == plugin);
        }
    }


    /* Plug-in delay compensation, with a plug-in that has latency (AudioBox EQ in Linear Phase) */
    {
        PluginInfo eq;
        std::string error;

        for (const auto &f : FindClapFiles())
            if (f.filename() == "audiobox-eq.clap")
                for (const auto &p : ScanClapFile(f, error))
                    eq = p;

        if (eq.id.empty())
            printf("AudioBox EQ isn't installed: delay compensation checks skipped\n");
        else
        {
            printf("Delay compensation checks with %s (%s)\n", eq.name.c_str(), eq.path.c_str());

            // Its processing mode changed: it asks for a restart, its latency follows
            const auto linear = [](PluginInstance &plugin) {
                for (size_t i = 0; i < plugin.params().size(); i++)
                    if (plugin.params()[i].name == "Processing Mode")
                        plugin.setParam(i, 2.0);

                std::vector<float> l(256), r(256);

                for (int i = 0; i < 50 && plugin.latency() == 0; i++)
                {
                    plugin.process(l.data(), r.data(), 256);
                    plugin.idle();
                }

                return plugin.latency();
            };

            // An impulse at 10000
            std::vector<float> click(48000, 0.f);
            click[10000] = 0.5f;
            auto src { Source::FromSamples({ click }, 48000, "click") };

            const auto bounce = [&](Project &p, std::vector<float> &out) {
                auto snap { p.makeSnapshot() };
                DetachParams(*snap);
                CHECK(Bounce(*snap, 0, 24000, dir / "pdc.wav", WavFormat::Float32, error));
                AudioData back;
                CHECK(ReadAudioFile(dir / "pdc.wav", back, error) && back.frames() == 24000);
                out = back.channels.empty() ? std::vector<float>() : back.channels[0];
                return snap->latency;
            };

            const auto peakAt = [](const std::vector<float> &v) {
                size_t best { 0 };

                for (size_t i = 0; i < v.size(); i++)
                    if (std::abs(v[i]) > std::abs(v[best]))
                        best = i;

                return best;
            };

            // Two tracks playing the same: one through the EQ. They still add up at the same frame
            Project p;
            const uint64_t a { p.addTrack().id }, b { p.addTrack().id };
            p.addRegion(a, src, 0);
            p.addRegion(b, src, 0);
            const uint64_t slot { p.addPlugin(a, eq, error) };
            CHECK(slot != 0);
            auto plugin { p.plugin(a, slot)->instance };
            const uint32_t latency { plugin ? linear(*plugin) : 0 };
            CHECK(latency > 1000);

            std::vector<float> both, alone;
            CHECK(bounce(p, both) >= int64_t(latency));
            p.setTrackMute(a, true);
            bounce(p, alone);
            CHECK(peakAt(alone) == 10000 && peakAt(both) == 10000);
            CHECK(!both.empty() && !alone.empty() && std::abs(both[10000] - 2.f * alone[10000]) < 0.01f);

            // A bounce starting right at the click: the pre-roll gave the EQ its start, and nothing
            // before the range plays (a click just before it doesn't ring in)
            {
                std::vector<float> early(48000, 0.f);
                early[9000] = 0.5f;
                early[10000] = 0.5f;
                Project e;
                const uint64_t et { e.addTrack().id };
                e.addRegion(et, Source::FromSamples({ early }, 48000, "early"), 0);
                const uint64_t es { e.addPlugin(et, eq, error) };
                CHECK(es != 0 && linear(*e.plugin(et, es)->instance) == latency);
                auto snap { e.makeSnapshot() };
                DetachParams(*snap);
                CHECK(Bounce(*snap, 10000, 20000, dir / "pdc.wav", WavFormat::Float32, error));
                AudioData back;
                CHECK(ReadAudioFile(dir / "pdc.wav", back, error) && back.frames() == 10000);
                CHECK(!back.channels.empty() && std::abs(back.channels[0][0] - alone[10000]) < 0.01f);
                float rest { 0.f };

                for (size_t i = 1; !back.channels.empty() && i < back.channels[0].size(); i++)
                    rest = std::max(rest, std::abs(back.channels[0][i]));

                CHECK(rest < 1e-3f);
            }

            // Bypassed: just as late, nothing moves
            p.setTrackMute(a, false);
            p.setPluginBypass(a, slot, true);
            bounce(p, both);
            CHECK(peakAt(both) == 10000 && std::abs(both[10000] - 2.f * alone[10000]) < 0.01f);
            p.setPluginBypass(a, slot, false);

            // A send to an aux with the EQ, and straight to Stereo Out: both paths at once
            Project q;
            const uint64_t t { q.addTrack().id };
            q.addRegion(t, src, 0);
            q.addSend(t, 2);
            CHECK(q.auxes().size() == 1);
            const uint64_t auxSlot { q.addPlugin(q.auxes()[0].id, eq, error) };
            CHECK(auxSlot != 0 && linear(*q.plugin(q.auxes()[0].id, auxSlot)->instance) == latency);
            auto snap { q.makeSnapshot() };
            CHECK(snap->tracks[0].lead == int64_t(latency) && snap->tracks[0].outputDelay == int(latency) && snap->tracks[0].sends[0].delay == 0);
            std::vector<float> sent;
            bounce(q, sent);
            CHECK(peakAt(sent) == 10000 && std::abs(sent[10000] - 2.f * alone[10000]) < 0.01f);

            // In a cycle (0 to 24000) the track playing early goes round it ahead of the transport:
            // the second time round its click is where it should
            {
                auto cyc { p.makeSnapshot() };
                DetachParams(*cyc);
                Mixer mixer;
                std::vector<float> l(512), r(512);
                int64_t pos { 0 }, heard { -1 };

                for (int64_t played = 0; played < 48000; )
                {
                    if (pos >= 24000)
                        pos = 0;

                    const int n { int(std::min<int64_t>(512, 24000 - pos)) };
                    mixer.setCycle(true, 0, 24000);
                    mixer.process(*cyc, pos, n, l.data(), r.data());

                    for (int i = 0; i < n; i++)
                        if (played + i >= 24000 && std::abs(l[size_t(i)]) > std::abs(alone[10000]) * 1.5f && heard < 0)
                            heard = played + i;

                    pos += n;
                    played += n;
                }

                CHECK(heard == 24000 + 10000);
            }
        }
    }

    /* MIDI: a software instrument track plays the notes of its regions */
    {
        Project p;
        const uint64_t tid { p.addTrack({}, Track::Kind::Instrument, "Classic Lead").id };
        const Track *t { p.track(tid) };
        CHECK(t && t->instrumentTrack() && t->instrument.instance && t->name == "Classic Lead" && t->stereo);

        // A live note sounds until it's released, then its release dies away
        {
            auto &ins { *t->instrument.instance };
            std::vector<float> l(512), r(512);
            ins.liveNote(69, 100);
            float loud { 0 };

            for (int b = 0; b < 20; b++)
            {
                ins.render(nullptr, 0, l.data(), r.data(), 512);
                loud = std::max(loud, Rms(l.data(), 512));
            }

            CHECK(loud > 0.02f);
            ins.liveNote(69, 0);

            for (int b = 0; b < 200; b++)
                ins.render(nullptr, 0, l.data(), r.data(), 512);

            CHECK(Rms(l.data(), 512) < 1e-4f);
        }

        // A region at bar 2 with a quarter note on its first beat: heard there only
        const int64_t bar { int64_t(p.framesPerBar()) };
        Note n;
        n.start = 0;
        n.length = Ppq;
        n.pitch = 60;
        n.velocity = 110;
        const uint64_t rid { p.addMidiRegion(tid, bar, bar, { n }) };
        CHECK(rid != 0);
        CHECK(p.track(tid)->regions.size() == 1 && p.track(tid)->regions[0].midi);
        CHECK(p.makeSnapshot()->hasPlugins); // Instruments keep playing while stopped (live notes)

        const auto level = [&p](int64_t from, int64_t frames) {
            Mixer mixer;
            auto snap { p.makeSnapshot() };
            std::vector<float> l(static_cast<size_t>(frames)), r(static_cast<size_t>(frames));
            Mixer::ReleaseNotes(*snap);

            for (int64_t done = 0; done < frames; done += 512)
            {
                const int n { int(std::min<int64_t>(512, frames - done)) };
                mixer.process(*snap, from + done, n, l.data() + done, r.data() + done);
            }

            return l;
        };

        {
            const int64_t beat { int64_t(p.framesPerBeat()) };
            const auto l { level(0, bar * 3) };
            CHECK(Rms(l.data(), bar - 1000) < 1e-5f);                          // Bar 1: nothing
            CHECK(Rms(l.data() + bar + 2000, beat - 4000) > 0.02f);             // The note
            CHECK(Rms(l.data() + bar + beat + 30000, bar - beat - 30000) < 1e-3f); // Released and gone
            CHECK(Rms(l.data() + 2 * bar, bar) < 1e-5f);
        }

        // Looped, it plays again in the next bar
        p.findRegion(rid)->loop = true;
        p.findRegion(rid)->loopSpan = 2 * bar;
        p.changed(Project::Regions);
        {
            const auto l { level(0, bar * 4) };
            CHECK(Rms(l.data() + 2 * bar + 2000, 4000) > 0.02f);
            CHECK(Rms(l.data() + 3 * bar + 10000, bar - 10000) < 1e-3f); // Up to its loop span only
        }

        // Its start trimmed past the note: the note is hidden, not moved
        p.findRegion(rid)->loop = false;
        p.findRegion(rid)->offset = int64_t(p.framesPerBeat());
        p.findRegion(rid)->position = bar + int64_t(p.framesPerBeat());
        p.findRegion(rid)->length = bar - int64_t(p.framesPerBeat());
        {
            const auto l { level(0, bar * 3) };
            CHECK(Rms(l.data(), bar * 3) < 1e-5f);
        }

        p.findRegion(rid)->offset = 0;
        p.findRegion(rid)->position = bar;
        p.findRegion(rid)->length = bar;

        // A MIDI region can't go on an audio track, nor an audio file on an instrument track
        const uint64_t audio { p.addTrack("Audio").id };
        CHECK(!p.moveRegionToTrack(rid, audio));
        const auto tone { Sine(440, 48000, 0.2) };
        CHECK(p.addRegion(tid, Source::FromSamples({ tone }, 48000, "tone"), 0) == 0);

        // Saved and read back: the notes, the instrument and its settings
        const size_t cutoff { 8 };
        p.track(tid)->instrument.instance->setParam(cutoff, 0.33);
        CHECK(p.save(dir / "midi.levels", error));
        ProjectState state;
        std::vector<std::string> warnings;
        CHECK(Project::ReadFile(dir / "midi.levels", state, error, warnings));
        Project q;
        q.reset(std::move(state), dir / "midi.levels");
        const Track *qt { nullptr };

        for (const Track &x : q.tracks())
            if (x.instrumentTrack())
                qt = &x;

        CHECK(qt && qt->regions.size() == 1 && qt->regions[0].midi && qt->regions[0].notes.size() == 1);
        CHECK(qt && qt->regions[0].notes[0].pitch == 60 && qt->regions[0].notes[0].velocity == 110 && qt->regions[0].notes[0].length == Ppq);
        CHECK(qt && qt->instrument.instance && qt->instrument.patch == "Classic Lead");
        CHECK(qt && std::abs(qt->instrument.instance->paramValue(cutoff) - 0.33) < 1e-4);

        // Undo takes the region away
        const size_t before { p.track(tid)->regions.size() };
        p.addMidiRegion(tid, 3 * bar, bar);
        CHECK(p.track(tid)->regions.size() == before + 1);
        p.undo();
        CHECK(p.track(tid)->regions.size() == before);

        // Another patch: a drum kit, named after it. Its kick is heard
        p.setPatch(tid, *FindPatch("Electronic Kit"));
        CHECK(p.track(tid)->instrument.type == Instrument::Type::Drums && p.track(tid)->name == "Electronic Kit");
        CHECK(p.track(tid)->instrument.instance->keyName(36) == "Kick 1");
        p.findRegion(rid)->notes[0].pitch = 36;
        p.changed(Project::Notes);
        {
            const auto l { level(bar, bar) };
            CHECK(Rms(l.data(), 4000) > 0.02f);
        }
    }

    /* Musical time: ticks and frames at the tempo */
    {
        Project p;
        p.setTempo(120.0);
        CHECK(p.ticksToFrames(Ppq) == 24000); // A quarter at 120 BPM, 48 kHz
        CHECK(p.framesToTicks(48000) == 2 * Ppq);
        CHECK(NoteName(60) == "C3" && NoteName(61) == "C#3" && NoteName(0) == "C-2" && BlackKey(61) && !BlackKey(64));
    }

    /* Standard MIDI Files: running status, note-on velocity 0 as note-off, the tempo and signature */
    {
        const auto vlq = [](std::vector<uint8_t> &v, uint32_t n){
            uint8_t b[4]; int c { 0 };
            do { b[c++] = n & 0x7F; n >>= 7; } while (n);
            while (c--) v.push_back(uint8_t(b[c] | (c ? 0x80 : 0)));
        };
        const auto chunk = [](std::vector<uint8_t> &file, const char *id, const std::vector<uint8_t> &data){
            file.insert(file.end(), id, id + 4);
            const uint32_t n { uint32_t(data.size()) };
            for (int i = 3; i >= 0; i--) file.push_back(uint8_t(n >> (i * 8)));
            file.insert(file.end(), data.begin(), data.end());
        };

        std::vector<uint8_t> file;
        chunk(file, "MThd", { 0, 1, 0, 3, 0x01, 0xE0 }); // Format 1, 3 tracks, 480 per quarter

        std::vector<uint8_t> conductor; // 100 BPM (600000 µs), 3/4
        vlq(conductor, 0); conductor.insert(conductor.end(), { 0xFF, 0x51, 3, 0x09, 0x27, 0xC0 });
        vlq(conductor, 0); conductor.insert(conductor.end(), { 0xFF, 0x58, 4, 3, 2, 24, 8 });
        vlq(conductor, 0); conductor.insert(conductor.end(), { 0xFF, 0x2F, 0 });
        chunk(file, "MTrk", conductor);

        std::vector<uint8_t> bass; // Named, program 33 (a bass); C2 a quarter, then E2 (running status) an eighth
        vlq(bass, 0); bass.insert(bass.end(), { 0xFF, 0x03, 4, 'B', 'a', 's', 's' });
        vlq(bass, 0); bass.insert(bass.end(), { 0xC0, 33 });
        vlq(bass, 0); bass.insert(bass.end(), { 0x90, 48, 100 });
        vlq(bass, 480); bass.insert(bass.end(), { 48, 0 });
        vlq(bass, 0); bass.insert(bass.end(), { 52, 90 });
        vlq(bass, 240); bass.insert(bass.end(), { 0x80, 52, 0 });
        vlq(bass, 0); bass.insert(bass.end(), { 0xFF, 0x2F, 0 });
        chunk(file, "MTrk", bass);

        std::vector<uint8_t> drums; // Channel 10, a kick never stopped
        vlq(drums, 960); drums.insert(drums.end(), { 0x99, 36, 127 });
        vlq(drums, 480); drums.insert(drums.end(), { 0xFF, 0x2F, 0 });
        chunk(file, "MTrk", drums);

        MidiFileData data;
        std::string error;
        CHECK(ParseMidiFile(file, data, error));
        CHECK(data.tempo == 100.0 && data.sigNum == 3 && data.sigDen == 4);
        CHECK(data.tracks.size() == 2);

        if (data.tracks.size() == 2)
        {
            const auto &b { data.tracks[0] };
            CHECK(b.name == "Bass" && b.program == 33 && !b.drums && b.notes.size() == 2);
            CHECK(b.notes.size() == 2 && b.notes[0].start == 0 && b.notes[0].length == Ppq && b.notes[0].pitch == 48 && b.notes[0].velocity == 100);
            CHECK(b.notes.size() == 2 && b.notes[1].start == Ppq && b.notes[1].length == Ppq / 2 && b.notes[1].pitch == 52 && b.notes[1].velocity == 90);
            const auto &d { data.tracks[1] };
            CHECK(d.drums && d.notes.size() == 1 && d.notes[0].start == 2 * Ppq && d.notes[0].length == Ppq);
            CHECK(PatchForProgram(b.program, b.drums) == "Synth Bass" && PatchForProgram(-1, true) == "Electronic Kit");
        }

        // Garbage and truncated files are refused, not read past their end
        MidiFileData other;
        CHECK(!ParseMidiFile({ 'R', 'I', 'F', 'F' }, other, error));

        for (size_t n = 0; n < file.size(); n++)
            ParseMidiFile({ file.begin(), file.begin() + long(n) }, other, error);

        // Into an empty project: its tempo and signature, a track for each, one undo step
        Project p;
        CHECK(p.importMidi(data, 0) == 2);
        CHECK(p.tempo() == 100.0 && p.state().sigNum == 3);
        CHECK(p.tracks().size() == 2);

        if (p.tracks().size() == 2)
        {
            const Track &bt { p.tracks()[0] }, &dt { p.tracks()[1] };
            CHECK(bt.name == "Bass" && bt.instrumentTrack() && bt.instrument.patch == "Synth Bass");
            CHECK(dt.instrument.patch == "Electronic Kit");
            CHECK(bt.regions.size() == 1 && bt.regions[0].notes.size() == 2 && bt.regions[0].length == p.ticksToFrames(3 * Ppq)); // A 3/4 bar
            CHECK(dt.regions.size() == 1 && dt.regions[0].length == p.ticksToFrames(3 * Ppq));
        }

        p.undo();
        CHECK(p.tracks().empty() || std::none_of(p.tracks().begin(), p.tracks().end(), [](const Track &t){ return !t.regions.empty(); }));
        CHECK(!p.canUndo());
    }

    /* Automation: played in the mix (volume, mute), off, held by the user, saved, and following the tempo */
    {
        Project p;
        p.setTempo(120.0);
        const uint64_t tid { p.addTrack().id };
        auto dc { Source::FromSamples({ std::vector<float>(48000 * 4, 0.5f) }, 48000, "dc") };
        p.addRegion(tid, dc, 0);
        const float full { 0.5f * 0.7079f }; // Mono, centered, 0 dB

        // Full volume at the start, down to silence a second later
        AutoLane *l { p.autoLane(tid, { AutoTarget::Kind::Volume }) };
        l->points = { { 0, DbToFader(0.f) }, { 12000, DbToFader(0.f) }, { 48000, 0.f } };
        p.commitAutomation();

        std::vector<float> L(128), R(128);
        Mixer mixer;
        auto level { [&](int64_t at, bool detach = true) {
            auto snap { p.makeSnapshot() };

            if (detach)
                DetachParams(*snap);

            for (int i = 0; i < 60; i++) // Settled
                mixer.process(*snap, at, 128, L.data(), R.data());

            return Rms(L.data(), 128);
        } };

        CHECK(std::abs(level(1000) - full) < 0.01f);
        CHECK(level(60000) < 1e-4f);               // After the last point: its value
        const float half { level(30000) };          // Halfway down the fader: quieter, not silent
        CHECK(half > 0.001f && half < full * 0.8f);

        // Off: the fader as it's set
        p.setAutoMode(tid, AutoMode::Off);
        CHECK(std::abs(level(60000) - full) < 0.01f);
        p.setAutoMode(tid, AutoMode::Read);

        // Held by the user: their value, not the lane's (a bounce plays the lane)
        p.track(tid)->lane({ AutoTarget::Kind::Volume })->live->touched.store(true);
        CHECK(std::abs(level(60000, false) - full) < 0.01f);
        CHECK(level(60000) < 1e-4f);
        p.track(tid)->lane({ AutoTarget::Kind::Volume })->live->touched.store(false);

        // A long block is read in pieces: the fade is heard inside it
        {
            auto snap { p.makeSnapshot() };
            DetachParams(*snap);
            std::vector<float> bl(4096), br(4096);

            for (int i = 0; i < 4; i++)
                mixer.process(*snap, 20000, 4096, bl.data(), br.data());

            CHECK(Rms(bl.data(), 128) > Rms(bl.data() + 3968, 128) * 1.02f);
        }

        // Mute steps on: silent past its point (no line from off to on)
        p.clearAutomation(tid, {}, true);
        AutoLane *m { p.autoLane(tid, { AutoTarget::Kind::Mute }) };
        m->points = { { 0, 0.f }, { 48000, 1.f } };
        p.commitAutomation();
        CHECK(std::abs(level(40000) - full) < 0.01f);
        CHECK(level(50000) < 1e-4f);

        // Saved and read back
        CHECK(p.save(dir / "automation.levels", error));
        ProjectState state;
        std::vector<std::string> warnings;
        CHECK(Project::ReadFile(dir / "automation.levels", state, error, warnings));
        CHECK(state.tracks.size() == 1 && state.tracks[0].automates({ AutoTarget::Kind::Mute }));
        CHECK(state.tracks[0].lane({ AutoTarget::Kind::Mute })->points.size() == 2 &&
              state.tracks[0].lane({ AutoTarget::Kind::Mute })->points[1].frame == 48000);

        // A lane turned off: kept, not played (and saved so)
        p.setAutoLaneOff(tid, { AutoTarget::Kind::Mute }, true);
        CHECK(std::abs(level(50000) - full) < 0.01f);
        p.setAutoDisplayOff(tid, true);
        CHECK(p.save(dir / "automation-off.levels", error));
        ProjectState off;
        CHECK(Project::ReadFile(dir / "automation-off.levels", off, error, warnings));
        CHECK(off.tracks[0].lane({ AutoTarget::Kind::Mute })->off && off.tracks[0].autoDisplayOff);
        p.undo(); // Turning it off is an undo step
        CHECK(!p.track(tid)->lane({ AutoTarget::Kind::Mute })->off);
        CHECK(level(50000) < 1e-4f);

        // Half the tempo: the points twice as far
        p.setTempo(60.0);
        CHECK(p.track(tid)->lane({ AutoTarget::Kind::Mute })->points[1].frame == 96000);
    }

    /* Tracks moved among the tracks, auxes among the auxes */
    {
        Project p;
        const uint64_t a { p.addTrack("A", Track::Kind::Instrument).id }, b { p.addTrack("B", Track::Kind::Instrument).id }, c { p.addTrack("C", Track::Kind::Instrument).id };
        p.addSend(a, 0);
        p.addSend(a, 1);
        p.moveTrack(a, 2);
        CHECK(p.tracks()[0].id == b && p.tracks()[1].id == c && p.tracks()[2].id == a);
        CHECK(p.auxes().size() == 2);
        const uint64_t aux { p.auxes()[0].id };
        p.moveTrack(aux, 1);
        CHECK(p.auxes()[1].id == aux && p.tracks().size() == 3);
        p.undo();
        CHECK(p.auxes()[0].id == aux);
    }

    /* Region parameters: quantize, MIDI playback, mute, delay, fades */
    {
        const QuantizeGrid &sixteenth { QuantizeGrids[5] };
        CHECK(Project::QuantizeTick(250, sixteenth, 50, 100, 0) == 240);
        CHECK(Project::QuantizeTick(250, sixteenth, 50, 50, 0) == 245);
        CHECK(Project::QuantizeTick(250, sixteenth, 50, 100, 20) == 250);  // Near enough: stays
        CHECK(Project::QuantizeTick(300, sixteenth, 50, 100, -20) == 300); // Too far: stays
        CHECK(Project::QuantizeTick(250, sixteenth, 75, 100, 0) == 240 + 120); // Swing: the second 16th later

        Project p;
        const uint64_t keys { p.addTrack("Keys", Track::Kind::Instrument).id };
        const uint64_t rid { p.addMidiRegion(keys, 0, p.ticksToFrames(Ppq * 4), { { 10, 100, 60, 100 }, { 250, 100, 60, 40 }, { 480, 100, 127, 100 } }) };
        p.editRegions({ rid }, [](Track &, Region &r){ r.quantize = 5; r.transpose = 2; r.velocity = 10; });
        std::vector<Note> played { p.playedNotes(*p.track(keys), *p.findRegion(rid)) };
        CHECK(played.size() == 2); // 127 + 2 is out of range
        CHECK(played[0].start == 0 && played[0].pitch == 62 && played[0].velocity == 110);
        CHECK(played[1].start == 240 && played[1].velocity == 50);

        // Fixed dynamics, legato
        p.editRegions({ rid }, [](Track &, Region &r){ r.transpose = 0; r.velocity = 0; r.dynamics = 0; r.gate = int(std::size(GateValues)) - 1; });
        played = p.playedNotes(*p.track(keys), *p.findRegion(rid));
        CHECK(played.size() == 3 && played[0].velocity == 64 && played[0].length == 240 && played[1].length == 240);
        p.undo();
        CHECK(p.findRegion(rid)->transpose == 2);

        // The groove track's timing: the hits of another track
        const uint64_t drums { p.addTrack("Drums", Track::Kind::Instrument).id };
        p.addMidiRegion(drums, 0, p.ticksToFrames(Ppq * 4), { { 20, 60, 36, 100 }, { 255, 60, 38, 100 } });
        p.setGrooveTrack(drums);
        p.setMatchGroove(keys, true);
        CHECK(p.track(drums)->groove && p.track(keys)->matchGroove);
        played = p.playedNotes(*p.track(keys), *p.findRegion(rid));
        CHECK(played[0].start == 20 && played[1].start == 255);
        p.setGrooveTrack(0);
        CHECK(!p.track(drums)->groove);

        // An audio groove track: MIDI follows the hits found in its audio (a beat each, 120 ticks late)
        {
            Project ap;
            std::vector<float> beats(size_t(48000) * 4, 0.f);

            for (int k = 0; k < 8; k++)
                for (int i = 0; i < 9000; i++)
                    beats[size_t(k * 24000 + 3000 + i)] += 0.8f * std::exp(-float(i) / 1500.f) * std::sin(2.f * 3.14159265f * 180.f * float(i) / 48000.f);

            const uint64_t loop { ap.addTrack("Loop").id };
            ap.addRegion(loop, Source::FromSamples({ beats }, 48000, "beats"), 0);
            const uint64_t bass { ap.addTrack("Bass", Track::Kind::Instrument).id };
            std::vector<Note> onBeats;

            for (int k = 0; k < 8; k++)
                onBeats.push_back({ int64_t(k) * Ppq, Ppq / 2, 40, 100 });

            const uint64_t brid { ap.addMidiRegion(bass, 0, 8 * 24000, onBeats) };
            ap.setGrooveTrack(loop);
            ap.setMatchGroove(bass, true);
            const std::vector<Note> moved { ap.playedNotes(*ap.track(bass), *ap.findRegion(brid)) };
            CHECK(moved.size() == 8);

            for (size_t k = 0; k < moved.size(); k++)
                CHECK(std::abs(moved[k].start - (int64_t(k) * Ppq + 120)) <= 2); // Within a millisecond
        }

        // Muted: not played. Delayed: later
        p.editRegions({ rid }, [](Track &, Region &r){ r.muted = true; });
        CHECK(p.makeSnapshot()->tracks[0].midi.empty());
        p.editRegions({ rid }, [](Track &, Region &r){ r.muted = false; r.delay = Ppq; });
        CHECK(p.makeSnapshot()->tracks[0].midi[0].position == p.ticksToFrames(Ppq));

        CHECK(p.findRegion(rid)->delay == Ppq && p.findRegion(rid)->quantize == 5);

        // Audio: fades, reverse, a crossfade with the next region
        const uint64_t a { p.addTrack("Audio").id };
        auto src { Source::FromSamples({ std::vector<float>(48000, 0.5f) }, 48000, "flat") };
        const uint64_t r1 { p.addRegion(a, src, 0) };
        p.splitRegions({ r1 }, { 24000 });
        CHECK(p.track(a)->regions.size() == 2 && p.track(a)->regions[1].offset == 24000);
        const uint64_t r2 { p.track(a)->regions[1].id };
        p.editRegions({ r1 }, [](Track &, Region &r){ r.fadeOut = 4800; r.fadeOutType = FadeType::EqualPower; });
        {
            auto snap { p.makeSnapshot() };
            const MixTrack &mt { snap->tracks.back() };
            CHECK(mt.regions.size() == 2);
            CHECK(mt.regions[0].length == 24000 + 2400 && mt.regions[0].outShape == MixRegion::Shape::EqualPower);
            CHECK(mt.regions[1].position == 24000 - 2400 && mt.regions[1].fadeIn == 4800);
        }

        // Joined: one piece of the file again (a fade would be mixed into a new file)
        p.editRegions({ r1 }, [](Track &, Region &r){ r.fadeOut = 0; r.fadeOutType = FadeType::Out; });
        std::string error;
        CHECK(p.joinRegions({ r1, r2 }, error) == 1);
        CHECK(p.track(a)->regions.size() == 1 && p.track(a)->regions[0].length == 48000 && p.track(a)->regions[0].source == src);

        // Reversed, split: the first piece plays the end of what it played
        p.editRegions({ p.track(a)->regions[0].id }, [](Track &, Region &r){ r.reverse = true; r.fadeOut = 0; r.fadeOutType = FadeType::Out; });
        p.splitRegions({ p.track(a)->regions[0].id }, { 12000 });
        CHECK(p.track(a)->regions[0].offset == 36000 && p.track(a)->regions[1].offset == 0);

        // MIDI regions joined: their notes where they played
        const uint64_t m2 { p.addMidiRegion(keys, p.ticksToFrames(Ppq * 4), p.ticksToFrames(Ppq * 4), { { 0, 100, 64, 100 } }) };
        CHECK(p.joinRegions({ rid, m2 }, error) == 1);
        const Region &mj { p.track(keys)->regions[0] };
        CHECK(p.track(keys)->regions.size() == 1 && mj.notes.size() == 4 && mj.notes.back().start == Ppq * 4);

        // Rotated: what goes past the end comes back at the start
        p.rotateRegions({ mj.id }, Ppq * 4);
        CHECK(p.track(keys)->regions[0].notes.front().start == 0 && p.track(keys)->regions[0].notes.front().pitch == 64);
    }

    /* Mixer groups: linked changes, relative volume and pan, Editing, the clutch, saved */
    {
        Project p;
        const uint64_t a { p.addTrack("A", Track::Kind::Instrument).id }, b { p.addTrack("B", Track::Kind::Instrument).id }, c { p.addTrack("C", Track::Kind::Instrument).id };
        const int g { p.addGroup() };
        CHECK(g == 1 && p.group(1));
        p.setTrackGroup(a, g, true);
        p.setTrackGroup(b, g, true);
        p.setTrackGain(b, -6.f);   // Linked: A moves by as much
        CHECK(std::abs(p.track(a)->gainDb + 6.f) < 1e-4f && std::abs(p.track(b)->gainDb + 6.f) < 1e-4f);
        p.setTrackGain(a, -3.f);
        CHECK(std::abs(p.track(b)->gainDb + 3.f) < 1e-4f && p.track(c)->gainDb == 0.f);
        p.setTrackMute(a, true);
        CHECK(p.track(b)->mute && !p.track(c)->mute);
        p.setTrackPan(a, 0.5f);    // Pan isn't linked by default
        CHECK(p.track(b)->pan == 0.f);

        Group settings { *p.group(g) };
        settings.pan = true;
        settings.name = "Drums";
        p.setGroupSettings(settings);
        p.setTrackPan(a, 0.25f);
        CHECK(std::abs(p.track(b)->pan + 0.25f) < 1e-4f);

        p.groupClutch = true;
        p.setTrackMute(a, false);
        CHECK(p.track(b)->mute);
        p.groupClutch = false;
        p.setGroupsActive(false);
        p.setTrackMute(b, false);
        CHECK(!p.track(a)->mute);
        p.setGroupsActive(true);

        // Editing (Selection): a region selects the others' in the same range
        const uint64_t ra { p.addMidiRegion(a, 1000, 2000, {}) }, rb { p.addMidiRegion(b, 1500, 1000, {}) };
        p.addMidiRegion(b, 5000, 1000, {});
        const uint64_t rc { p.addMidiRegion(c, 1000, 2000, {}) };
        p.selectRegion(ra, false);
        CHECK(p.findRegion(rb)->selected && !p.findRegion(rc)->selected && p.selectedRegionIds().size() == 2);

        CHECK(p.save(dir / "groups.levels", error));
        ProjectState back;
        std::vector<std::string> warnings;
        CHECK(Project::ReadFile(dir / "groups.levels", back, error, warnings));
        CHECK(back.groups.size() == 1 && back.groups[0].name == "Drums" && back.groups[0].pan);
        CHECK(back.tracks[0].groups == std::vector<int> { 1 } && back.tracks[2].groups.empty());

        p.deleteGroup(g);
        CHECK(p.groups().empty() && p.track(a)->groups.empty());
        p.undo();
        CHECK(p.groups().size() == 1 && p.track(a)->groups.size() == 1);
    }

    /* Several tracks selected: a change of one changes them all (volume and pan by as much) */
    {
        Project p;
        const uint64_t a { p.addTrack("A").id }, b { p.addTrack("B").id }, c { p.addTrack("C").id };
        p.setTrackGain(b, -10.f);
        p.selectTrack(a);
        p.toggleTrackSelected(b);
        p.setTrackMute(a, true);
        CHECK(p.track(b)->mute && !p.track(c)->mute);
        p.setTrackSolo(b, true);
        CHECK(p.track(a)->solo && !p.track(c)->solo);
        p.setTrackGain(a, -6.f);   // A down 6 dB (half its level): B too, from where it was
        CHECK(std::abs(p.track(b)->gainDb + 16.f) < 1e-4f && p.track(c)->gainDb == 0.f);
        p.setTrackPan(b, -0.5f);
        CHECK(std::abs(p.track(a)->pan + 0.5f) < 1e-4f && p.track(c)->pan == 0.f);
        p.setTrackMute(c, true);   // Not selected: alone
        CHECK(p.track(a)->mute && p.track(c)->mute);
        p.selectTrack(c);          // One selected again: alone
        p.selectTrackRange(a);     // Shift-click: C back to A, C still the selected one
        CHECK(p.selectedTrackIds() == (std::vector<uint64_t> { a, b, c }) && p.selectedTrackId() == c);
        p.toggleTrackSelected(b);  // ⌃-click: just B out
        CHECK(p.selectedTrackIds() == (std::vector<uint64_t> { a, c }));
        p.selectTrackRange(b);     // From C again: B and C
        CHECK(p.selectedTrackIds() == (std::vector<uint64_t> { b, c }));
        p.selectTrack(c);
        p.setTrackMute(a, false);
        CHECK(!p.track(a)->mute && p.track(b)->mute);
    }

    /* Track stacks: folder (a VCA) and summing (an aux), open and closed, moved, flattened, saved */
    {
        Project p;
        const uint64_t a { p.addTrack("A").id }, b { p.addTrack("B").id }, c { p.addTrack("C").id }, d { p.addTrack("D").id };
        p.selectTrack(a);
        p.toggleTrackSelected(c);
        CHECK(p.selectedTrackIds() == (std::vector<uint64_t> { a, c }));

        // A and C gathered under a folder, B after them
        const uint64_t f { p.createStack(p.selectedTrackIds(), false) };
        CHECK(f && p.track(f)->folder() && p.selectedTrackId() == f);
        CHECK(p.tracks()[0].id == f && p.tracks()[1].id == a && p.tracks()[2].id == c && p.tracks()[3].id == b);
        CHECK(p.subtracks(f) == (std::vector<uint64_t> { a, c }));

        auto snap { p.makeSnapshot() };
        CHECK(snap->tracks.size() == 4 && snap->tracks[0].vca == p.track(f)->params && !snap->tracks[2].vca);

        // Closed: no room for its subtracks
        p.setStackOpen(f, false);
        CHECK(p.laneHeight(*p.track(a)) == 0.f && p.trackIndexAt(p.trackTop(1) + 1.0) == 3);
        p.setStackOpen(f, true);

        // A new track with a subtrack selected joins the stack
        p.selectTrack(c);
        const uint64_t e { p.addTrack("E").id };
        CHECK(p.track(e)->stack == f && p.trackIndex(e) == 3);

        // Moved out: it leaves; moved between subtracks: it joins
        p.moveTrack(e, 5);
        CHECK(p.track(e)->stack == 0);
        p.moveTrack(d, 2);
        CHECK(p.track(d)->stack == f);

        // Summing: B's output goes to the main track's bus, an aux among the tracks
        const uint64_t sum { p.createStack({ b }, true) };
        const Track &st { *p.track(sum) };
        CHECK(st.aux() && p.summingStack(st) && st.input.kind == Route::Bus && p.track(b)->output == st.input);
        CHECK(p.busReceiver(st.input.index) == &st);
        snap = p.makeSnapshot();
        CHECK(std::ranges::any_of(snap->auxes, [&st](const MixTrack &m){ return m.id == st.id && m.inputBus == st.input.index; }));
        CHECK(std::ranges::none_of(snap->tracks, [sum, f](const MixTrack &m){ return m.id == sum || m.id == f; }));

        // Saved and read back
        CHECK(p.save(dir / "stacks.levels", error));
        ProjectState back;
        std::vector<std::string> warnings;
        CHECK(Project::ReadFile(dir / "stacks.levels", back, error, warnings));
        CHECK(back.tracks.size() == 7 && back.tracks[0].kind == Track::Kind::Folder && back.tracks[1].stack == back.tracks[0].id);
        const auto sumAt { std::ranges::find_if(back.tracks, [](const Track &t){ return t.kind == Track::Kind::Aux; }) };
        CHECK(sumAt != back.tracks.end() && (sumAt + 1)->stack == sumAt->id && (sumAt + 1)->output == sumAt->input);

        // Flattened: B back to Stereo Out, the main track gone
        p.flattenStack(sum);
        CHECK(!p.track(sum) && p.track(b)->stack == 0 && p.track(b)->output.kind == Route::Master);

        // Several moved together: in their order, into the stack they're dropped in, and out again
        {
            Project q;
            const uint64_t t1 { q.addTrack("1").id }, t2 { q.addTrack("2").id }, t3 { q.addTrack("3").id }, t4 { q.addTrack("4").id }, t5 { q.addTrack("5").id };
            const uint64_t sm { q.createStack({ t1, t2 }, true) };    // Sum, 1, 2, 3, 4, 5
            q.moveTracks({ t5, t3 }, 2);                              // Sum, 1, 3, 5, 2, 4
            CHECK(q.tracks()[2].id == t3 && q.tracks()[3].id == t5 && q.tracks()[4].id == t2);
            CHECK(q.track(t3)->stack == sm && q.track(t5)->stack == sm && q.track(t5)->output == q.track(sm)->input);
            q.moveTracks({ t3, t5 }, 6);                              // Sum, 1, 2, 4, 3, 5
            CHECK(q.tracks()[4].id == t3 && q.tracks()[5].id == t5 && q.track(t3)->stack == 0 && q.track(t5)->output.kind == Route::Master);
            q.moveTracks({ sm }, 6);                                  // 4, 3, 5, Sum, 1, 2
            CHECK(q.tracks()[3].id == sm && q.tracks()[4].id == t1 && q.tracks()[5].id == t2 && q.track(t2)->stack == sm && q.tracks()[0].id == t4);
            q.undo();
            CHECK(q.tracks()[0].id == sm);
        }

        // Deleting a main track deletes its stack; undo brings it back
        const size_t count { p.tracks().size() };
        p.removeTrack(f);
        CHECK(p.tracks().size() == count - 4);
        p.undo();
        CHECK(p.tracks().size() == count && p.track(a)->stack == f);
    }

    /* Tracks duplicated: settings, or settings and content */
    {
        Project p;
        const uint64_t a { p.addTrack("Bass", Track::Kind::Instrument).id };
        p.addTrack("Bass 2");
        p.addSend(a, 0);
        p.addMidiRegion(a, 0, 1000, { { 0, 100, 60, 100 } });
        p.autoLane(a, { AutoTarget::Kind::Volume })->points = { { 0, 0.5f }, { 500, 0.8f } };
        p.autoLane(a, { AutoTarget::Kind::Send, p.track(a)->sends[0].id })->points = { { 0, 0.3f } };
        p.commitAutomation();
        p.selectTrack(a);

        const uint64_t d { p.duplicateTrack(a, false) };
        const Track &dt { *p.track(d) };
        CHECK(p.tracks()[1].id == d && p.selectedTrackId() == d);
        CHECK(dt.name == "Bass 3" && dt.kind == Track::Kind::Instrument);
        CHECK(dt.regions.empty() && dt.automation.empty());
        CHECK(dt.sends.size() == 1 && dt.sends[0].id != p.track(a)->sends[0].id && dt.sends[0].bus == p.track(a)->sends[0].bus);
        CHECK(dt.params != p.track(a)->params);

        const uint64_t c { p.duplicateTrack(a, true) };
        const Track &ct { *p.track(c) };
        CHECK(p.tracks()[1].id == c && ct.name == "Bass 4");
        CHECK(ct.regions.size() == 1 && ct.regions[0].id != p.track(a)->regions[0].id);
        CHECK(ct.lane({ AutoTarget::Kind::Volume }) && ct.lane({ AutoTarget::Kind::Volume })->points.size() == 2);
        CHECK(ct.lane({ AutoTarget::Kind::Send, ct.sends[0].id }));
        CHECK(!ct.lane({ AutoTarget::Kind::Send, p.track(a)->sends[0].id }));
        CHECK(p.duplicateTrack(p.auxes()[0].id, false) == 0);

        p.undo();
        p.undo();
        CHECK(p.tracks().size() == 2);
    }

    /* Track automation moved (and copied) with regions */
    {
        Project p;
        const uint64_t a { p.addTrack().id }, b { p.addTrack().id };
        using K = AutoTarget::Kind;

        // Volume: 0.5 up to 1000, a bump to 0.9 inside [1000, 2000), then 0.2 after
        p.autoLane(a, { K::Volume })->points = { { 0, 0.5f }, { 1000, 0.5f }, { 1500, 0.9f }, { 1999, 0.9f }, { 2000, 0.2f }, { 5000, 0.2f } };
        p.commitAutomation();
        CHECK(p.automationUnder({ { a, b, 1000, 2000, 2000 } }));
        CHECK(!p.automationUnder({ { a, b, 2100, 4000, 0 } }));

        // To the other track, 2000 later: the bump is there, the old place holds what it started with
        p.moveAutomation({ { a, b, 1000, 2000, 2000 } }, false, 100);
        const auto &to { p.track(b)->lane({ K::Volume })->points };
        CHECK(std::abs(AutoValueAt(to, 3500, false) - 0.9f) < 1e-4f);
        CHECK(std::abs(AutoValueAt(to, 2500, false) - p.autoControlValue(*p.track(b), { K::Volume })) < 1e-4f); // Before it: as it was
        CHECK(std::abs(AutoValueAt(to, 4200, false) - p.autoControlValue(*p.track(b), { K::Volume })) < 1e-4f); // After the ramp: back
        const auto &from { p.track(a)->lane({ K::Volume })->points };
        CHECK(std::abs(AutoValueAt(from, 1500, false) - 0.5f) < 1e-4f);
        CHECK(std::abs(AutoValueAt(from, 2500, false) - 0.2f) < 1e-4f);

        // Copied: both have it
        p.autoLane(a, { K::Pan })->points = { { 0, 0.5f }, { 300, 0.f }, { 600, 1.f } };
        p.moveAutomation({ { a, a, 200, 700, 10000 } }, true, 0);
        const auto &pan { p.track(a)->lane({ K::Pan })->points };
        CHECK(std::abs(AutoValueAt(pan, 300, false)) < 1e-4f && std::abs(AutoValueAt(pan, 10300, false)) < 1e-4f);
    }

    /* MIDI regions keep their bars and beats through tempo changes (audio regions their time) */
    {
        Project p;
        p.setTempo(120.0);
        const uint64_t tid { p.addTrack({}, Track::Kind::Instrument).id };
        const int64_t bar { p.ticksToFrames(4 * Ppq) };
        const uint64_t rid { p.addMidiRegion(tid, 2 * bar, bar) };
        p.setCycle(true, bar, 3 * bar);

        p.setTempo(60.0);
        const int64_t slowBar { p.ticksToFrames(4 * Ppq) };
        CHECK(slowBar == 2 * bar);
        CHECK(p.track(tid)->region(rid)->position == 2 * slowBar && p.track(tid)->region(rid)->length == slowBar);
        CHECK(p.state().cycleStart == slowBar && p.state().cycleEnd == 3 * slowBar);

        // Dragging the tempo through many values: back on the grid where it started
        for (double bpm = 61.0; bpm <= 187.0; bpm += 1.3)
            p.setTempo(bpm);

        p.setTempo(120.0);
        CHECK(p.track(tid)->region(rid)->position == 2 * bar && p.track(tid)->region(rid)->length == bar);
    }

    /* Notes edited in place keep their order until sorted (the Piano Roll's drags) */
    {
        Project p;
        const uint64_t tid { p.addTrack({}, Track::Kind::Instrument).id };
        Note a, b;
        a.start = 0; b.start = Ppq;
        const uint64_t rid { p.addMidiRegion(tid, 0, p.ticksToFrames(4 * Ppq), { a, b }) };
        p.findRegion(rid)->notes[0].start = 2 * Ppq;
        p.commitNotes(false, false);
        CHECK(p.findRegion(rid)->notes[0].start == 2 * Ppq);
        p.commitNotes();
        CHECK(p.findRegion(rid)->notes[0].start == Ppq && p.findRegion(rid)->notes[1].start == 2 * Ppq);
    }

    /* AIFF: each format written is read back */
    {
        const auto l { Sine(440, 48000, 0.25) }, r { Sine(660, 48000, 0.25) };
        const float *ch[2] { l.data(), r.data() };

        for (const auto format : { WavFormat::PCM16, WavFormat::PCM24, WavFormat::Float32 })
        {
            CHECK(WriteAiff(dir / "a.aif", ch, 2, int64_t(l.size()), 48000, format, error));
            AudioData back;
            CHECK(ReadAudioFile(dir / "a.aif", back, error));
            CHECK(back.sampleRate == 48000 && back.channels.size() == 2 && back.frames() == int64_t(l.size()));

            // Its length, from the header only (what a drag over the window shows); a WAVE's too
            int rate;
            int64_t frames;
            CHECK(ReadAudioFileLength(dir / "a.aif", rate, frames) && rate == 48000 && frames == int64_t(l.size()));
            CHECK(WriteWav(dir / "a.wav", ch, 2, int64_t(l.size()), 44100, format, error));
            CHECK(ReadAudioFileLength(dir / "a.wav", rate, frames) && rate == 44100 && frames == int64_t(l.size()));
            float worst { 0 };

            for (size_t i = 0; i < l.size() && back.frames() == int64_t(l.size()); i++)
                worst = std::max({ worst, std::abs(back.channels[0][i] - l[i]), std::abs(back.channels[1][i] - r[i]) });

            CHECK(worst < 1e-4f);
        }
    }

    /* RecordBuffer: what's written is read back in order, across the ring's end, starting where it began */
    {
        RecordBuffer rec { 2, 1, 1024 }; // Inputs 2-3
        std::vector<float> in0(300, 9.f), in1(300), in2(300);
        const float *in[3] { in0.data(), in1.data(), in2.data() };
        RecordedAudio out { 2, 1024 }; // Small chunks: the reads cross their ends
        CHECK(rec.start() == -1);
        int64_t written { 0 };

        for (int block = 0; block < 10; block++)
        {
            for (int i = 0; i < 300; i++)
            {
                in1[size_t(i)] = float(written + i);
                in2[size_t(i)] = -float(written + i);
            }

            rec.write(in, 3, 300, 5000 + written, 7);
            written += 300;
            rec.read(out);
        }

        CHECK(rec.start() == 5000 && rec.backlog() == 7 && rec.dropped() == 0);
        CHECK(out.frames() == 3000);
        const std::vector<float> left { out.copy(0, 0, out.frames()) }, right { out.copy(1, 0, out.frames()) };
        bool ordered { true };

        for (size_t i = 0; i < left.size(); i++)
            ordered &= left[i] == float(i) && right[i] == -float(i) && *out.at(0, int64_t(i)) == float(i);

        // Copies across chunks
        const std::vector<float> middle { out.copy(1, 1000, 2100) };
        ordered &= middle.size() == 1100 && middle.front() == -1000.f && middle.back() == -2099.f;

        CHECK(ordered);

        // Not read in time: what doesn't fit is dropped, not overwritten
        for (int block = 0; block < 5; block++)
            rec.write(in, 3, 300, 0, 0);

        CHECK(rec.dropped() == 5 * 300 - 1024);
    }

    /* Input monitoring: a monitored track plays its input, a track that isn't stays silent */
    {
        Project p;
        Track &t { p.addTrack("Mic") };
        t.input = { Route::Device, 1 };
        auto snap { p.makeSnapshot() };
        CHECK(snap->tracks.size() == 1 && snap->tracks[0].input == 1);
        CHECK(std::abs(snap->framesPerBeat - 24000.0) < 1e-6 && snap->beatsPerBar == 4);

        const auto tone { Sine(1000, 48000, 0.08) }; // Within a block (Mixer::MaxBlock)
        std::vector<float> zero(tone.size());
        const float *in[2] { zero.data(), tone.data() };
        std::vector<float> l(tone.size()), r(tone.size());
        Mixer mixer;
        mixer.setInputs(in, 2);

        mixer.process(*snap, 0, int(tone.size()), l.data(), r.data(), 1.f, 1.f, false);
        CHECK(Rms(l.data(), int64_t(l.size())) < 1e-6f);

        snap->tracks[0].monitor = true;
        mixer.process(*snap, 0, int(tone.size()), l.data(), r.data(), 1.f, 1.f, false);

        // Mono, centered: -3 dB on each side
        const float expected { 0.5f / std::sqrt(2.f) * 0.7071f };
        CHECK(std::abs(Rms(l.data() + 1000, int64_t(l.size()) - 1000) - expected) < 0.01f);
        CHECK(std::abs(Rms(r.data() + 1000, int64_t(r.size()) - 1000) - expected) < 0.01f);
    }

    /* Recording state: kept in the file, not undone; recordings are one undo step and move into the
       project's Audio Files folder when it's saved */
    {
        setenv("XDG_DATA_HOME", (dir / "data").c_str(), 1);
        Project p;
        const uint64_t a { p.addTrack("Mic").id }, b { p.addTrack("Guitar").id };
        p.setTrackRecordEnabled(a, true);
        p.setTrackInputMonitoring(b, true);
        CHECK(p.recordEnabledTracks() == std::vector<uint64_t> { a });

        // No input: can't record
        p.setTrackInput(b, { Route::None, 0 });
        p.setTrackRecordEnabled(b, true);
        CHECK(p.recordEnabledTracks() == std::vector<uint64_t> { a });
        p.undo(); // The input back; R and I stay as they are
        CHECK(p.track(a)->recordEnabled && p.track(b)->inputMonitoring && p.track(b)->canRecord());

        // Two takes, recorded before the project was saved
        const fs::path unsaved { Project::UnsavedRecordingsDir() / "today" };
        fs::create_directories(unsaved);
        std::vector<Project::Recording> takes;

        for (const uint64_t id : { a, b })
        {
            auto tone { Sine(id == a ? 440 : 220, 48000, 0.5) };
            const float *ch[1] { tone.data() };
            const fs::path file { unsaved / (p.track(id)->name + "#01.wav") };
            CHECK(WriteWav(file, ch, 1, int64_t(tone.size()), 48000, WavFormat::PCM24, error));
            auto src { Source::FromSamples({ tone }, 48000, p.track(id)->name + "#01") };
            src->path = file;
            takes.push_back({ id, src, 48000 });
        }

        p.addRecordings(takes);
        CHECK(p.track(a)->regions.size() == 1 && p.track(b)->regions.size() == 1);
        CHECK(p.track(a)->regions[0].selected && p.track(b)->regions[0].selected && p.track(a)->regions[0].position == 48000);
        p.undo();
        CHECK(p.track(a)->regions.empty() && p.track(b)->regions.empty());
        p.redo();
        CHECK(p.track(a)->regions.size() == 1 && p.track(b)->regions.size() == 1);

        fs::create_directories(dir / "song");
        CHECK(p.save(dir / "song" / "Song.levels", error));
        CHECK(fs::exists(dir / "song" / "Audio Files" / "Mic#01.wav") && fs::exists(dir / "song" / "Audio Files" / "Guitar#01.wav"));
        CHECK(!fs::exists(unsaved / "Mic#01.wav"));
        CHECK(p.track(a)->regions[0].source->path == dir / "song" / "Audio Files" / "Mic#01.wav");

        ProjectState state;
        std::vector<std::string> warnings;
        CHECK(Project::ReadFile(dir / "song" / "Song.levels", state, error, warnings));
        CHECK(warnings.empty() && state.tracks.size() == 2);
        CHECK(state.tracks.size() == 2 && state.tracks[0].recordEnabled && !state.tracks[0].inputMonitoring);
        CHECK(state.tracks.size() == 2 && !state.tracks[1].recordEnabled && state.tracks[1].inputMonitoring);
        CHECK(state.tracks.size() == 2 && state.tracks[0].regions.size() == 1 && state.tracks[0].regions[0].source &&
              state.tracks[0].regions[0].source->frames == 24000);
    }

    /* Pitch bend: +1 raises the built-in synth's notes 2 semitones; the modulation wheel is kept */
    {
        const auto crossings { [](float bend) {
            auto synth { CreateBuiltin(Instrument::Type::Synth, 48000) };
            synth->setPitchBend(bend);
            const NoteEvent on { 0, 57, 100 }; // A2, 110 Hz
            std::vector<float> l(4096), r(4096);
            int count { 0 };
            float prev { 0.f };

            for (int block = 0; block < 12; block++)
            {
                synth->render(block == 0 ? &on : nullptr, block == 0 ? 1 : 0, l.data(), r.data(), 4096);

                // Past the attack: rising zero crossings, one per period
                for (float x : l)
                {
                    if (block >= 2 && prev < 0.f && x >= 0.f)
                        count++;

                    prev = x;
                }
            }

            return count;
        } };

        const int flat { crossings(0.f) }, up { crossings(1.f) };
        const double ratio { double(up) / double(std::max(1, flat)) };
        CHECK(flat > 0 && std::abs(ratio - std::pow(2.0, 2.0 / 12.0)) < 0.03);

        auto synth { CreateBuiltin(Instrument::Type::Synth, 48000) };
        synth->setModulation(2.f);
        synth->setPitchBend(-3.f);
        CHECK(synth->modulation() == 1.f && synth->pitchBend() == -1.f);
    }

    /* MIDI recording: instrument tracks can be armed; a MIDI take becomes a region with its notes */
    {
        Project p;
        const uint64_t keys { p.addTrack("Keys", Track::Kind::Instrument).id };
        CHECK(p.track(keys)->canRecord() && !p.track(keys)->recordsAudio());
        p.setTrackRecordEnabled(keys, true);
        p.setTrackInputMonitoring(keys, true);
        CHECK(p.track(keys)->recordEnabled && p.track(keys)->inputMonitoring);
        CHECK(p.recordEnabledTracks() == std::vector<uint64_t> { keys });

        Project::Recording take;
        take.trackId = keys;
        take.midi = true;
        take.position = int64_t(p.framesPerBar());
        take.length = int64_t(p.framesPerBar() * 2);
        take.notes.push_back({ 0, Ppq, 60, 100 });
        take.notes.push_back({ Ppq, Ppq / 2, 64, 90 });
        p.addRecordings({ take });

        const Track &t { *p.track(keys) };
        CHECK(t.regions.size() == 1 && t.regions[0].midi && t.regions[0].selected);
        CHECK(t.regions.size() == 1 && t.regions[0].position == take.position && t.regions[0].length == take.length);
        CHECK(t.regions.size() == 1 && t.regions[0].notes.size() == 2 && t.regions[0].notes[1].pitch == 64);
        CHECK(t.regions.size() == 1 && t.regions[0].name == "Keys");

        auto snap { p.makeSnapshot() };
        CHECK(snap->tracks.size() == 1 && snap->tracks[0].id == keys && snap->tracks[0].instrument && snap->tracks[0].input < 0);

        p.undo();
        CHECK(p.track(keys)->regions.empty());
    }

    /* Overlapping MIDI recordings: merged (the bass, then the chords), on new tracks, or replacing */
    {
        const auto setUp { [](Project &p) {
            const uint64_t keys { p.addTrack("Keys", Track::Kind::Instrument).id };
            const int64_t bar { int64_t(p.framesPerBar()) };
            const uint64_t bass { p.addMidiRegion(keys, bar, bar * 2, { Note { 0, Ppq, 36, 100 }, Note { Ppq * 4, Ppq, 38, 100 } }) };
            p.editRegions({ bass }, [](Track&, Region &r){ r.transpose = 2; }, false);
            return keys;
        } };

        const auto chords { [](Project &p, uint64_t keys, MidiOverlap overlap) {
            const int64_t bar { int64_t(p.framesPerBar()) };
            Project::Recording take;
            take.trackId = keys;
            take.midi = true;
            take.position = bar * 2; // Over the bass's second bar, and one bar after it
            take.length = bar * 2;
            take.notes.push_back({ 0, Ppq * 4, 60, 90 });
            take.notes.push_back({ Ppq * 4, Ppq, 64, 90 });
            take.midiOverlap = overlap;
            p.addRecordings({ take });
        } };

        {
            Project p;
            const uint64_t keys { setUp(p) };
            const int64_t bar { int64_t(p.framesPerBar()) };
            chords(p, keys, MidiOverlap::Merge);
            const Track &t { *p.track(keys) };
            CHECK(t.regions.size() == 1 && t.regions[0].position == bar && t.regions[0].length == bar * 3);
            CHECK(t.regions.size() == 1 && t.regions[0].notes.size() == 4 && t.regions[0].selected && t.regions[0].transpose == 2);

            if (t.regions.size() == 1 && t.regions[0].notes.size() == 4)
            {
                const auto &n { t.regions[0].notes };
                CHECK(n[0].pitch == 36 && n[0].start == 0);
                CHECK(n[1].start == Ppq * 4 && n[2].start == Ppq * 4); // The bass's second note and the first chord
                CHECK(n[3].pitch == 64 && n[3].start == Ppq * 8);
            }

            p.undo();
            CHECK(p.track(keys)->regions.size() == 1 && p.track(keys)->regions[0].notes.size() == 2);
        }

        {
            Project p;
            const uint64_t keys { setUp(p) };
            chords(p, keys, MidiOverlap::CreateTracks);
            CHECK(p.tracks().size() == 2 && p.tracks()[0].id == keys && p.tracks()[0].regions.size() == 1 && !p.tracks()[0].regions[0].muted);
            CHECK(p.tracks().size() == 2 && p.tracks()[1].instrumentTrack() && p.tracks()[1].regions.size() == 1 && p.tracks()[1].regions[0].notes.size() == 2);
            p.undo();
            CHECK(p.tracks().size() == 1 && p.tracks()[0].regions.size() == 1);
        }

        {
            Project p;
            const uint64_t keys { setUp(p) };
            chords(p, keys, MidiOverlap::CreateTracksAndMute);
            CHECK(p.tracks().size() == 2 && p.tracks()[0].regions.size() == 1 && p.tracks()[0].regions[0].muted);
            p.undo();
            CHECK(p.tracks().size() == 1 && p.tracks()[0].regions.size() == 1 && !p.tracks()[0].regions[0].muted);
        }

        {
            Project p;
            const uint64_t keys { setUp(p) };
            const int64_t bar { int64_t(p.framesPerBar()) };
            chords(p, keys, MidiOverlap::Replace);
            const Track &t { *p.track(keys) };
            CHECK(t.regions.size() == 2 && t.regions[0].length == bar && t.regions[0].notes.size() >= 1 && t.regions[1].position == bar * 2);
        }
    }

    /* Project folders: Song/Song.levels, with the audio copied into Song/Audio Files */
    {
        CHECK(Project::FileInFolder("/m/Song.levels") == fs::path("/m/Song/Song.levels"));
        CHECK(Project::FileInFolder("/m/Song") == fs::path("/m/Song/Song.levels"));
        CHECK(Project::FileInFolder("/m/Song/Song.levels") == fs::path("/m/Song/Song.levels"));

        const auto tone { Sine(330, 48000, 0.3) };
        const float *ch[1] { tone.data() };
        fs::create_directories(dir / "elsewhere");
        CHECK(WriteWav(dir / "elsewhere" / "kick.wav", ch, 1, int64_t(tone.size()), 48000, WavFormat::PCM16, error));
        auto src { Source::Load(dir / "elsewhere" / "kick.wav", 48000, error) };
        CHECK(src != nullptr);

        Project p;
        const uint64_t id { p.addTrack("Drums").id };
        p.addRegion(id, src, 0);
        const fs::path file { Project::FileInFolder(dir / "Beat.levels") };
        fs::create_directories(file.parent_path());
        CHECK(p.save(file, error));
        CHECK(fs::exists(dir / "Beat" / "Beat.levels") && fs::is_directory(dir / "Beat" / "Bounces"));
        CHECK(fs::exists(dir / "Beat" / "Audio Files" / "kick.wav") && fs::exists(dir / "elsewhere" / "kick.wav"));
        CHECK(Project::ResolveProjectPath(dir / "Beat") == dir / "Beat" / "Beat.levels");

        // Moved elsewhere, the folder still opens whole: its audio goes by relative path
        fs::rename(dir / "Beat", dir / "Moved");
        fs::remove(dir / "elsewhere" / "kick.wav");
        ProjectState state;
        std::vector<std::string> warnings;
        CHECK(Project::ReadFile(Project::ResolveProjectPath(dir / "Moved"), state, error, warnings));
        CHECK(warnings.empty() && state.tracks.size() == 1 && state.tracks[0].regions.size() == 1);
    }

    /* Settings: saved and read back */
    {
        setenv("XDG_CONFIG_HOME", (dir / "config").c_str(), 1);
        Settings s;
        s.audio = { "alsa_output.usb", "alsa_input.usb", 128 };
        s.recordingDelay = -12;
        s.softwareMonitoring = false;
        s.focusedMonitoring = true;
        s.fileType = Settings::FileType::Aiff;
        s.bitDepth = WavFormat::Float32;
        s.countIn = true;
        s.countInBars = 2;
        s.metronome = true;
        CHECK(s.save());

        Settings back;
        back.load();
        CHECK(back.audio.output == "alsa_output.usb" && back.audio.input == "alsa_input.usb" && back.audio.bufferSize == 128);
        CHECK(back.recordingDelay == -12 && !back.softwareMonitoring && back.focusedMonitoring);
        CHECK(back.fileType == Settings::FileType::Aiff && back.bitDepth == WavFormat::Float32);
        CHECK(back.countIn && back.countInBars == 2 && back.metronome);
    }

    /* Project Settings: the key, Project End, and the sample rate (converting the project) */
    {
        const auto tone { Sine(440, 48000, 1.0) };
        const float *ch[1] { tone.data() };
        CHECK(WriteWav(dir / "rate.wav", ch, 1, int64_t(tone.size()), 48000, WavFormat::Float32, error));
        auto src { Source::Load(dir / "rate.wav", 48000, error) };
        CHECK(src && src->frames == 48000);

        Project p;
        const uint64_t a { p.addTrack("Audio").id };
        const uint64_t rid { p.addRegion(a, src, 96000) };
        p.editRegions({ rid }, [](Track &, Region &r){ r.fadeIn = 4800; });
        p.autoLane(a, { AutoTarget::Kind::Volume })->points = { { 48000, 0.5f }, { 96000, 0.8f } };
        p.setCycle(true, 48000, 144000);

        // Key: an undo step, in the file
        p.setKey(6, true);
        CHECK(p.state().keyRoot == 6 && p.state().keyMinor);
        CHECK(Project::KeyName(6, true) == "F♯ minor" && Project::KeyName(0, false, true) == "Cmaj");
        p.undo();
        CHECK(p.state().keyRoot == 0 && !p.state().keyMinor);
        p.redo();

        // Project End: 128 bars by default, never before the last region
        CHECK(p.projectEndBars() == Project::MinEndBars);
        p.setProjectEnd(200);
        CHECK(p.projectEndBars() == 200);
        p.setProjectEnd(1);
        CHECK(p.projectEndBars() == int(std::ceil(double(144000) / p.framesPerBar())));
        p.setProjectEnd(200);

        CHECK(p.save(dir / "props.levels", error));
        ProjectState state;
        std::vector<std::string> warnings;
        CHECK(Project::ReadFile(dir / "props.levels", state, error, warnings));
        CHECK(state.keyRoot == 6 && state.keyMinor && state.endBars == 200);

        // 48 kHz to 44.1 kHz: everything keeps its time, the audio is resampled
        p.setSampleRate(44100);
        const Region *r { &p.track(a)->regions[0] };
        CHECK(p.sampleRate() == 44100);
        CHECK(r->position == 88200 && r->length == 44100 && r->fadeIn == 4410);
        CHECK(r->source->sampleRate == 44100 && std::abs(r->source->frames - 44100) <= 1);
        CHECK(p.track(a)->automation[0].points[0].frame == 44100 && p.track(a)->automation[0].points[1].frame == 88200);
        CHECK(p.state().cycleStart == 44100 && p.state().cycleEnd == 132300);
        CHECK(p.projectEndBars() == 200);

        // Undone: back at 48 kHz, the cycle too
        p.undo();
        r = &p.track(a)->regions[0];
        CHECK(p.sampleRate() == 48000 && r->position == 96000 && r->source->sampleRate == 48000);
        CHECK(p.state().cycleStart == 48000 && p.state().cycleEnd == 144000);
    }


    /* Undo History: steps named after what they changed, undone and redone to a step; Note Pad and
       screensets: in the file, untouched by undo */
    {
        const auto tone { Sine(440, 48000, 0.5) };
        const float *ch[1] { tone.data() };
        CHECK(WriteWav(dir / "hist.wav", ch, 1, int64_t(tone.size()), 48000, WavFormat::Float32, error));
        auto src { Source::Load(dir / "hist.wav", 48000, error) };
        CHECK(src != nullptr);

        Project p;
        const uint64_t a { p.addTrack("Audio").id };                   // Create Track
        const uint64_t rid { p.addRegion(a, src, 0) };                 // Create Region
        p.editRegions({ rid }, [](Track &, Region &r){ r.position = 48000; }); // Move Region
        p.renameRegion(rid, "Take");                                    // Rename Region
        p.setKey(2, false);                                             // Key Signature Change
        p.deleteRegions({ rid });                                       // Delete Region

        auto steps { p.undoHistory() };
        CHECK(steps.size() == 6);

        if (steps.size() == 6)
        {
            CHECK(steps[0].name == "Create Track");
            CHECK(steps[1].name == "Create Region");
            CHECK(steps[2].name == "Move Region");
            CHECK(steps[3].name == "Rename Region");
            CHECK(steps[4].name == "Key Signature Change");
            CHECK(steps[5].name == "Delete Region");
        }

        CHECK(p.undoName() == "Delete Region" && p.redoName().empty());

        // Back to the step after the move: the region is there, not renamed, the key still C
        const std::string notes { "Verse: double the bass" };
        p.setNotes(notes);
        p.setTrackNotes(a, "Mic: SM7B");
        p.screensets()[2] = { .name = "Mixing", .pane = Screenset::Pane::Mixer, .paneHeight = 300.f };
        p.setScreenset(2);
        p.undoTo(3);
        CHECK(p.undoneTo() == 3 && p.canRedo());
        const Region *r { p.findRegion(rid) };
        CHECK(r && r->position == 48000 && r->name != "Take" && p.state().keyRoot == 0);
        steps = p.undoHistory();
        CHECK(steps.size() == 6 && steps[2].done && !steps[3].done && steps[5].name == "Delete Region");
        CHECK(p.redoName() == "Rename Region");

        // The notes and the screensets didn't go back with it
        CHECK(p.state().notes == notes && p.track(a)->notes == "Mic: SM7B");
        CHECK(p.screenset() == 2 && p.screensets().contains(2));

        // Redone to the end, and back to the very start
        p.undoTo(6);
        CHECK(p.findRegion(rid) == nullptr && p.state().keyRoot == 2 && !p.canRedo());
        p.undoTo(0);
        CHECK(p.tracks().empty() || p.track(a) == nullptr);
        p.undoTo(6);
        CHECK(p.track(a) && p.track(a)->notes == "Mic: SM7B");

        // A new step after undoing drops what could be redone
        p.undoTo(4);
        p.setKey(5, true);
        CHECK(!p.canRedo() && p.undoHistory().size() == 5 && p.undoHistory().back().name == "Key Signature Change");

        // In the file
        CHECK(p.save(dir / "notes.levels", error));
        CHECK(p.savedScreensets() == p.screensets());
        ProjectState state;
        std::vector<std::string> warnings;
        CHECK(Project::ReadFile(dir / "notes.levels", state, error, warnings));
        CHECK(state.notes == notes && !state.tracks.empty() && state.tracks[0].notes == "Mic: SM7B");
        CHECK(state.screenset == 2 && state.screensets.size() == 1 && state.screensets[2].name == "Mixing" &&
              state.screensets[2].pane == Screenset::Pane::Mixer && state.screensets[2].paneHeight == 300.f);

        // Delete Undo History: nothing to undo or redo
        p.clearUndoHistory();
        CHECK(!p.canUndo() && !p.canRedo() && p.undoHistory().empty());

        // Names found by comparing states
        ProjectState x, y;
        x.tempo = 120.0;
        y.tempo = 96.0;
        CHECK(Project::DescribeChange(x, y) == "Tempo Change");
        y = x;
        CHECK(Project::DescribeChange(x, y) == "Edit");
    }

    // Take folders (Logic's): recording over a region, cycle passes, Quick Swipe Comping, flatten
    {
        Project p;
        const uint64_t tid { p.addTrack("Vox").id };
        const int rate { p.sampleRate() };
        // Sources with their files (the project file points to them)
        const auto source { [&dir, rate](double freq, double seconds, const std::string &name){
            auto src { Source::FromSamples({ Sine(freq, rate, seconds) }, rate, name) };
            const float *ch[] { src->channel(0) };
            std::string error;
            WriteWav(dir / (name + ".wav"), ch, 1, src->frames, rate, WavFormat::Float32, error);
            src->path = dir / (name + ".wav");
            return src;
        } };

        auto first { source(220, 2.0, "first") };
        auto second { source(330, 2.0, "second") };
        p.addRegion(tid, first, rate); // 1 s … 3 s

        // Recorded over it: a take folder, the region its Take 1, the recording Take 2, playing
        Project::Recording rec;
        rec.trackId = tid;
        rec.source = second;
        rec.position = 2 * rate; // 2 s … 4 s
        p.addRecordings({ rec });
        const Track *t { p.track(tid) };
        CHECK(t->regions.size() == 1 && t->regions[0].takeFolder() && !t->regions[0].source);
        Region f { t->regions[0] };
        const uint64_t fid { f.id };
        CHECK(f.position == rate && f.offset == 0 && f.length == 3 * rate && f.takes.size() == 2);
        CHECK(f.takes[0].name == "Take 1" && f.takes[1].name == "Take 2" && f.takes[0].start == 0 && f.takes[1].start == rate);
        CHECK(p.undoName() == "Record");
        const uint64_t take1 { f.takes[0].id }, take2 { f.takes[1].id };

        // Take 2 plays where it was recorded, Take 1 before it, as it played: Comp A
        CHECK(f.activeTake == take2 && f.activeComp == 0 && f.comps.size() == 1 && f.comps[0].name == "Comp A" && f.shownName() == "Vox: Comp A");
        CHECK((f.comps[0].sections == std::vector<CompSection> { { take1, 0, rate }, { take2, rate, 3 * rate } }));
        std::vector<Region> pieces { p.compRegions(f, p.compCrossfade()) };
        CHECK(pieces.size() == 2 && pieces[1].source == second && pieces[1].position == 2 * rate && pieces[1].length == 2 * rate);

        // Swiping Take 1 over 1.5 s … 2.5 s: Take 1 up to there, then Take 2
        p.pushUndo("Quick Swipe Comping");
        p.swipeComp(fid, take1, rate * 3 / 2, rate * 5 / 2);
        f = *p.findRegion(fid);
        CHECK(f.activeComp == 0 && f.comps.size() == 1);
        CHECK((f.comps[0].sections == std::vector<CompSection> { { take1, 0, rate * 3 / 2 }, { take2, rate * 3 / 2, 3 * rate } }));

        // Two pieces, crossfaded where they meet; the engine gets them both
        pieces = p.compRegions(f, p.compCrossfade());
        CHECK(pieces.size() == 2 && pieces[0].source == first && pieces[0].position == rate && pieces[0].offset == 0);
        CHECK(pieces[0].fadeOut == p.compCrossfade() && pieces[0].fadeOutType == FadeType::EqualPower && pieces[1].offset == rate / 2);
        {
            auto snap { p.makeSnapshot() };
            DetachParams(*snap);
            CHECK(snap->tracks.size() == 1 && snap->tracks[0].regions.size() == 2);

            // No dip where they meet: the crossfade keeps the level up
            Mixer mixer;
            std::vector<float> l(2048), r(2048);
            mixer.process(*snap, rate * 5 / 2 - 1024, 2048, l.data(), r.data());
            CHECK(Rms(l.data(), 2048) > 0.15f);
        }

        // Past the take's end it stops at it; a Shift-click range leaves silence
        p.swipeComp(fid, take1, rate * 2, rate * 10);
        f = *p.findRegion(fid);
        CHECK((f.comps[0].sections == std::vector<CompSection> { { take1, 0, 2 * rate }, { take2, 2 * rate, 3 * rate } }));
        p.removeFromComp(fid, rate * 2, rate * 3);
        f = *p.findRegion(fid);
        CHECK((f.comps[0].sections == std::vector<CompSection> { { take1, 0, rate }, { take2, 2 * rate, 3 * rate } }));

        // The sections of a swipe: what was there is cut, pieces of one take joined
        const auto swiped { Project::SwipeSections({ { 1, 0, 100 } }, 2, 40, 60) };
        CHECK((swiped == std::vector<CompSection> { { 1, 0, 40 }, { 2, 40, 60 }, { 1, 60, 100 } }));
        CHECK((Project::SwipeSections(swiped, 1, 40, 60) == std::vector<CompSection> { { 1, 0, 100 } }));

        // Comps: a new one, renamed, the other deleted; a take selected plays alone
        p.newComp(fid);
        f = *p.findRegion(fid);
        CHECK(f.comps.size() == 2 && f.comps[1].name == "Comp B" && f.activeComp == 1 && f.comps[1].sections == f.comps[0].sections);
        p.renameComp(fid, 1, "Best");
        p.deleteOtherComps(fid);
        f = *p.findRegion(fid);
        CHECK(f.comps.size() == 1 && f.comps[0].name == "Best" && f.activeComp == 0);
        p.selectTake(fid, take1);
        CHECK(p.findRegion(fid)->shownName() == "Vox: Take 1" && p.undoName() == "Select Take");
        p.selectComp(fid, 0);

        // In the file: its takes and comps
        std::string error;
        CHECK(p.save(dir / "takes.levels", error));
        {
            ProjectState state;
            std::vector<std::string> warnings;
            CHECK(Project::ReadFile(dir / "takes.levels", state, error, warnings));
            CHECK(state.tracks.size() == 1 && state.tracks[0].regions.size() == 1);
            const Region &g { state.tracks[0].regions[0] };
            CHECK(g.takeFolder() && g.takes.size() == 2 && g.takes[1].name == "Take 2" && g.takes[1].start == rate && g.takes[1].source &&
                  g.takes[1].source->frames == 2 * rate);
            CHECK(g.comps.size() == 1 && g.comps[0].name == "Best" && g.activeComp == 0 && g.comps[0].sections.size() == 2 &&
                  g.comps[0].sections[1].take == g.takes[1].id && g.comps[0].sections[1].start == 2 * rate);
            CHECK(g.position == rate && g.length == 3 * rate);
        }

        // Flatten: the regions it plays, crossfaded, and no folder
        const std::vector<uint64_t> flat { p.flattenTakeFolder(fid) };
        CHECK(flat.size() == 2 && p.track(tid)->regions.size() == 2 && !p.track(tid)->regions[0].takeFolder());
        CHECK(p.track(tid)->regions[0].source == first && p.track(tid)->regions[1].source == second && p.undoName() == "Flatten Take Folder");
        p.undo();
        CHECK(p.track(tid)->regions.size() == 1 && p.track(tid)->regions[0].takeFolder());

        // Export the active comp to a new track below: the folder stays
        const uint64_t nt { p.exportActiveTake(fid, false) };
        CHECK(nt && p.tracks().size() == 2 && p.tracks()[1].id == nt && p.tracks()[1].regions.size() == 2 && p.track(tid)->regions[0].takeFolder());
        p.undo();

        // Recorded over the folder again: a third take
        Project::Recording again { rec };
        again.position = rate / 2; // 0.5 s … 2.5 s
        p.addRecordings({ again });
        f = p.track(tid)->regions[0];
        CHECK(p.track(tid)->regions.size() == 1 && f.id == fid && f.takes.size() == 3 && f.takes[2].name == "Take 3");
        CHECK(f.position == rate / 2 && f.length == rate * 7 / 2 && f.takes[0].start == rate / 2 && f.activeTake == f.takes[2].id);

        // Take 3 plays where it was recorded; the comp that played (Best) goes on after it
        CHECK(f.activeComp == 0 && f.comps.size() == 1 && f.comps[0].name == "Best");
        CHECK((f.comps[0].sections == std::vector<CompSection> { { f.takes[2].id, 0, 2 * rate }, { take2, rate * 5 / 2, rate * 7 / 2 } }));

        // A take deleted: out of the comps too
        p.deleteTake(fid, take1);
        f = *p.findRegion(fid);
        CHECK(f.takes.size() == 2 && f.comps[0].sections.size() == 2 && f.comps[0].sections[1].take == take2);

        // Cycle recording: each pass a take of a new folder, the last one playing
        auto cycle { source(440, 3.0, "cycle") };
        Project::Recording passes;
        passes.trackId = tid;
        passes.source = cycle;
        passes.position = 8 * rate;
        passes.passes = { { 8 * rate, 0, rate }, { 8 * rate, rate, rate }, { 8 * rate, 2 * rate, rate } };
        p.addRecordings({ passes });
        const Region *c { nullptr };

        for (const Region &r : p.track(tid)->regions)
            if (r.position == 8 * rate)
                c = &r;

        CHECK(c && c->takeFolder() && c->takes.size() == 3 && c->length == rate && c->takes[2].offset == 2 * rate && c->takes[2].name == "Take 3" &&
              c->activeTake == c->takes[2].id && c->activeComp < 0);

        // Replace (no take folders): a recording over a region cuts it away
        Project::Recording replace;
        replace.trackId = tid;
        replace.source = second;
        replace.position = 20 * rate;
        p.addRecordings({ replace });
        replace.position = 21 * rate;
        replace.takeFolder = false;
        p.addRecordings({ replace });
        size_t plain { 0 };

        for (const Region &r : p.track(tid)->regions)
            plain += r.position >= 20 * rate && !r.takeFolder();

        CHECK(plain == 2);
    }

    /* Flex Time and Flex Pitch */
    {
        constexpr int rate { 48000 };

        // Attacks every half a second: a decaying tone each
        std::vector<float> hits(size_t(rate) * 4, 0.f);

        for (int k = 0; k < 8; k++)
            for (int i = 0; i < rate / 3; i++)
                hits[size_t(k * rate / 2 + 1000 + i)] += 0.8f * std::exp(-float(i) / 2000.f) * std::sin(2.f * 3.14159265f * 220.f * float(i) / rate);

        auto drums { Source::FromSamples({ hits }, rate, "hits") };
        const auto transients { DetectTransients(*drums) };
        CHECK(transients.size() == 8);

        for (size_t k = 0; k < transients.size() && k < 8; k++)
            CHECK(std::abs(transients[k].frame - int64_t(k * rate / 2 + 1000)) < rate / 200);

        // The warp: before the first and after the last point at speed 1
        const Warp w { { { 0, 0 }, { 55000, 49000 }, { 192000, 192000 } } };
        CHECK(std::abs(w.src(55000) - 49000) < 1e-6 && std::abs(w.dst(49000) - 55000) < 1e-6);
        CHECK(std::abs(w.src(-10) + 10) < 1e-6 && std::abs(w.src(200000) - 200000) < 1e-6);
        CHECK(w.ratio(1000) > 1.1 && w.ratio(100000) < 0.96 && !w.identity());

        // Each mode puts the third attack (frame 49000) where its marker moved it (55000)
        for (int m = int(FlexMode::Slicing); m <= int(FlexMode::Tempophone); m++)
        {
            FlexJob job;
            job.source = drums;
            job.mode = FlexMode(m);
            job.warp = w;

            for (const Transient &t : transients)
                job.transients.push_back(t.frame);

            job.from = 0;
            job.to = 4 * rate;
            const auto out { RenderFlex(job) };
            CHECK(out.size() == 1 && out[0].size() == size_t(4 * rate));
            int64_t attack { -1 };
            float peak { 0.f };

            for (int64_t i = 0; i < int64_t(out[0].size()); i++)
            {
                if (attack < 0 && i > 40000 && std::abs(out[0][size_t(i)]) > 0.3f)
                    attack = i;

                peak = std::max(peak, std::abs(out[0][size_t(i)]));
            }

            CHECK(std::abs(attack - 55000) < rate / 100);
            CHECK(peak < 0.85f);
        }

        // Pitch: a melody's notes found; one moved up two semitones sounds there
        std::vector<float> voice(size_t(rate) * 2);
        const int melody[] { 57, 60, 64, 67 };
        double phase { 0.0 };

        for (size_t i = 0; i < voice.size(); i++)
        {
            phase += 2.0 * 3.14159265358979 * 440.0 * std::pow(2.0, (melody[i / (rate / 2)] - 69) / 12.0) / rate;
            voice[i] = float(0.5 * std::sin(phase) + 0.2 * std::sin(2.0 * phase));
        }

        auto sung { Source::FromSamples({ voice }, rate, "voice") };
        const PitchTrack pitch { TrackPitch(*sung) };
        CHECK(pitch.notes.size() == 4);

        for (size_t k = 0; k < pitch.notes.size() && k < 4; k++)
            CHECK(std::abs(pitch.notes[k].pitch - float(melody[k])) < 0.15f);

        CHECK(AutomaticFlexMode(pitch, DetectTransients(*sung), sung->frames, rate) == FlexMode::Monophonic);
        CHECK(ScalePitch(60.9f, 1, 0) == 60.f && ScalePitch(61.6f, 1, 0) == 62.f && ScalePitch(61.4f, 0, 0) == 61.f);

        // In a project: Flex on, a marker moved, what plays is rendered; saved and read back
        Project p;
        const uint64_t tid { p.addTrack().id };
        const uint64_t rid { p.addRegion(tid, drums, 0) };
        p.setFlexMode({ tid }, FlexMode::Speed);
        CHECK(p.track(tid)->flexActive() && p.track(tid)->flexMode == FlexMode::Speed);
        p.setFlexMarkers(rid, { { 49000, 55000, false } });
        const Region *r { p.findRegion(rid) };
        CHECK(r->flexMarkers.size() == 3 && r->flexMarkers.front().anchor && r->flexMarkers.back().anchor);
        CHECK(r->flexMarkers.back().dst == r->offset + r->length);

        const Track *ft { p.track(tid) };
        const auto audio { p.flexAudio(*ft, *r, true) };
        CHECK(audio.source && audio.current && audio.from == r->offset - rate);
        auto snap { p.makeSnapshot(true) };
        CHECK(snap->tracks.size() == 1 && snap->tracks[0].regions.size() == 1 && snap->tracks[0].regions[0].source == audio.source);

        // Quantize: the attacks moved to the grid of 1/4 notes (a beat: 24000 frames at 120)
        p.setFlexMarkers(rid, {});
        p.editRegions({ rid }, [](Track &, Region &x){ x.quantize = 3; });
        const auto q { p.quantizeMarkers(*p.track(tid), *p.findRegion(rid), true) };
        CHECK(q.size() == 2 + 7);

        for (const FlexMarker &m : q)
            CHECK(m.anchor || m.dst % 24000 == 0);

        // Match Groove Track: an audio track (Flex turned on with it) follows the groove track's
        // hits, a beat each, 120 ticks late (3000 frames)
        {
            Project p;
            std::vector<Note> hitsLate;

            for (int k = 0; k < 8; k++)
                hitsLate.push_back({ int64_t(k) * Ppq + 120, Ppq / 4, 36, 100 });

            const uint64_t gid { p.addTrack({}, Track::Kind::Instrument).id };
            p.addMidiRegion(gid, 0, 8 * 24000, hitsLate);
            p.setGrooveTrack(gid);
            const uint64_t atid { p.addTrack().id };
            const uint64_t arid { p.addRegion(atid, drums, 0) };
            CHECK(!p.track(atid)->flexActive());
            p.setMatchGroove(atid, true);
            CHECK(p.track(atid)->matchGroove && p.track(atid)->flexActive());
            const auto g { p.quantizeMarkers(*p.track(atid), *p.findRegion(arid), true) };
            CHECK(g.size() == 2 + 8); // The first hit too (it isn't on the groove's first one)

            for (const FlexMarker &m : g)
                CHECK(m.anchor || (m.dst - 3000) % 24000 == 0);

            p.undo();
            CHECK(!p.track(atid)->matchGroove && !p.track(atid)->flexActive());
        }

        // Flex Pitch notes edited, and Create MIDI Track from Flex Pitch Data
        const uint64_t vtid { p.addTrack().id };
        const uint64_t vrid { p.addRegion(vtid, sung, 0) };
        p.setFlexMode({ vtid }, FlexMode::Pitch);
        auto notes { p.pitchNotes(*p.findRegion(vrid), true) };
        CHECK(notes.size() == 4);

        if (notes.size() == 4)
        {
            notes[1].pitch = 62.f;
            p.setPitchNotes(vrid, notes);
            const uint64_t midi { p.createMidiFromFlexPitch(vtid) };
            const Track *mt { p.track(midi) };
            CHECK(mt && mt->instrumentTrack() && mt->regions.size() == 1 && mt->regions[0].notes.size() == 4);

            if (mt && !mt->regions.empty() && mt->regions[0].notes.size() == 4)
                CHECK(mt->regions[0].notes[0].pitch == 57 && mt->regions[0].notes[1].pitch == 62 && mt->regions[0].notes[3].pitch == 67);

            p.undo();
            CHECK(!p.track(midi));
        }

        p.setFlexView(true);
        p.setVarispeed({ true, 25.f, Varispeed::Mode::Tape });
        CHECK(p.save(dir / "flex.levels", error));
        ProjectState state;
        std::vector<std::string> warnings;
        CHECK(Project::ReadFile(dir / "flex.levels", state, error, warnings));
        CHECK(state.flexView && state.varispeed.on && state.varispeed.percent == 25.f && state.varispeed.mode == Varispeed::Mode::Tape);
        CHECK(state.tracks.size() == 2 && state.tracks[0].flexMode == FlexMode::Speed && state.tracks[1].flexMode == FlexMode::Pitch);

        if (state.tracks.size() == 2 && !state.tracks[1].regions.empty())
        {
            CHECK(state.tracks[0].regions[0].quantize == 3);
            CHECK(state.tracks[1].regions[0].pitchNotes.size() == 4 && state.tracks[1].regions[0].pitchNotes[1].pitch == 62.f);
        }
    }

    /* The groove view (the Piano Roll's): notes shown where the groove plays them; edited there
       (Flex shown) the original stays, else the original moves and the groove places it again */
    {
        Project p;
        std::vector<float> beats(size_t(48000) * 4, 0.f);

        for (int k = 0; k < 8; k++)
            for (int i = 0; i < 9000; i++)
                beats[size_t(k * 24000 + 3000 + i)] += 0.8f * std::exp(-float(i) / 1500.f) * std::sin(2.f * 3.14159265f * 180.f * float(i) / 48000.f);

        const uint64_t loop { p.addTrack("Loop").id };
        p.addRegion(loop, Source::FromSamples({ beats }, 48000, "beats"), 0);
        const uint64_t bass { p.addTrack("Bass", Track::Kind::Instrument).id };
        std::vector<Note> onBeats;

        for (int k = 0; k < 8; k++)
            onBeats.push_back({ int64_t(k) * Ppq, Ppq / 2, 40, 100 });

        const uint64_t rid { p.addMidiRegion(bass, 0, 8 * 24000, onBeats) };
        p.setGrooveTrack(loop);
        p.setMatchGroove(bass, true);
        const Project::Groove g { p.groove() };
        const Track &bt { *p.track(bass) };
        const Region &br { *p.findRegion(rid) };
        Note n { br.notes[2] };
        CHECK(std::abs(p.grooveTime(bt, br, n, g).start - (2 * Ppq + 120)) <= 2);

        // Flex: where it plays, its own timing kept
        const Note pressed { n };
        p.placeNote(bt, br, n, pressed, { 2 * Ppq + 300, Ppq }, g, true);
        CHECK(n.start == 2 * Ppq && n.length == Ppq / 2);
        CHECK(p.grooveTime(bt, br, n, g).start == 2 * Ppq + 300 && p.grooveTime(bt, br, n, g).length == Ppq);

        // No Flex: its own timing a beat later, where the groove puts it with the edit kept
        Note m { n };
        p.placeNote(bt, br, m, n, { 3 * Ppq + 300, Ppq }, g, false);
        CHECK(m.start == 3 * Ppq && m.grooveShift == n.grooveShift && m.length == Ppq / 2);
        CHECK(std::abs(p.grooveTime(bt, br, m, g).start - (3 * Ppq + 300)) <= 2);

        // Played as edited; not matching: as recorded. Saved with the project
        p.editRegions({ rid }, [&n](Track &, Region &r){ r.notes[2] = n; });
        const std::vector<Note> played { p.playedNotes(*p.track(bass), *p.findRegion(rid)) };
        CHECK(played.size() == 8 && played[2].start == 2 * Ppq + 300 && played[2].length == Ppq);
        p.setMatchGroove(bass, false);
        CHECK(p.playedNotes(*p.track(bass), *p.findRegion(rid))[2].start == 2 * Ppq);
        CHECK(p.save(dir / "groove.levels", error));
        ProjectState state;
        std::vector<std::string> warnings;
        CHECK(Project::ReadFile(dir / "groove.levels", state, error, warnings));
        CHECK(state.tracks.size() == 2 && state.tracks[1].regions.size() == 1);

        if (state.tracks.size() == 2 && state.tracks[1].regions.size() == 1)
        {
            const Note &back { state.tracks[1].regions[0].notes[2] };
            CHECK(back.start == 2 * Ppq && back.grooveShift == n.grooveShift && back.grooveExtend == Ppq / 2);
        }
    }

    /* Smart Tempo: the tempo of audio, the project's tempo mode, Flex & Follow */
    {
        const std::vector<float> beat { DrumBeat(100.0, 0.03, 48000, 14.4) };
        const float *beatData[1] { beat.data() };
        CHECK(WriteWav(dir / "drums.wav", beatData, 1, int64_t(beat.size()), 48000, WavFormat::Float32, error));
        const std::shared_ptr<Source> drums { Source::Load(dir / "drums.wav", 48000, error) };
        CHECK(drums != nullptr);
        const TempoAnalysis found { DetectTempo(*drums, 4) };
        CHECK(std::abs(found.bpm - 100.0) < 0.05);
        CHECK(std::abs(found.downbeat - 1440) < 600);
        CHECK(found.confidence > 0.3f);

        // Not a beat: noise, a held tone
        CHECK(DetectTempo(*Source::FromSamples({ Sine(220, 48000, 10.0) }, 48000, "tone")).bpm == 0.0);

        // A one-bar loop: its tempo from its length
        CHECK(std::abs(DetectTempo(*Source::FromSamples({ DrumBeat(90.0, 0.0, 48000, 240.0 / 90.0) }, 48000, "bar")).bpm - 90.0) < 0.01);

        // Auto, an empty project: it adapts, the file's downbeat on bar 1 (its start trimmed)
        {
            Project p;
            CHECK(p.tempoMode() == TempoMode::Auto);
            const uint64_t t { p.addTrack("Drums").id };
            const uint64_t r { p.addRegion(t, drums, 0) };
            CHECK(p.smartTempoImport(r, found));
            CHECK(std::abs(p.tempo() - 100.0) < 0.05);
            const Region &x { *p.findRegion(r) };
            CHECK(x.position == 0 && std::abs(x.offset - found.downbeat) <= 1);
            CHECK(std::abs(p.regionTempo(x) - found.bpm) < 1e-9);
            p.undo();
            CHECK(p.tempo() == 120.0 && p.findRegion(r)->offset == 0);
        }

        // Auto with something in the project: it keeps its tempo; Flex & Follow if Project Settings say so
        {
            Project p;
            const uint64_t keys { p.addTrack("Keys", Track::Kind::Instrument).id };
            p.addMidiRegion(keys, 0, 96000, {});
            p.setFollowImported(true);
            const uint64_t t { p.addTrack("Drums").id };
            const uint64_t r { p.addRegion(t, drums, 0) };
            CHECK(!p.smartTempoImport(r, found));
            CHECK(p.tempo() == 120.0);
            const Region *x { p.findRegion(r) };
            CHECK(x->follow == FlexFollow::On && p.track(t)->flexActive());
            CHECK(std::abs(double(x->length) - double(drums->frames) * found.bpm / 120.0) <= 2.0);

            // Beats: each beat on the project's beats (at 120, 24000 frames apart)
            p.setFlexFollow({ r }, FlexFollow::Beats);
            const std::vector<FlexMarker> markers { p.followMarkers(*p.track(t), *p.findRegion(r), true) };
            CHECK(markers.size() > 20);
            int onGrid { 0 };

            for (const FlexMarker &m : markers)
                if (!(&m == &markers.front() || &m == &markers.back()))
                    onGrid += std::abs((m.dst + 12000) % 24000 - 12000) <= 2 ? 1 : 0;

            CHECK(onGrid == int(markers.size()) - 2);

            // The tempo changes: it moves and resizes with it, like MIDI
            const int64_t before { p.findRegion(r)->length };
            p.setTempo(90.0);
            CHECK(std::abs(double(p.findRegion(r)->length) - double(before) * 120.0 / 90.0) <= 2.0);

            // Its tempo set by hand (and the project's to it); saved
            p.applyProjectTempoToRegions({ r });
            CHECK(p.findRegion(r)->tempo == 90.0);
            p.setTempoMode(TempoMode::Keep);
            CHECK(p.save(dir / "smart.levels", error));
            ProjectState state;
            std::vector<std::string> warnings;
            CHECK(Project::ReadFile(dir / "smart.levels", state, error, warnings));
            CHECK(state.tempoMode == TempoMode::Keep && state.followImported);
            CHECK(state.tracks.size() == 2 && state.tracks[1].regions.size() == 1);

            if (state.tracks.size() == 2 && state.tracks[1].regions.size() == 1)
                CHECK(state.tracks[1].regions[0].follow == FlexFollow::Beats && state.tracks[1].regions[0].tempo == 90.0);
        }

        // The Smart Tempo Editor: Set Downbeat moves the region (Adapt, not following) to have it on a bar; Reset forgets the edits
        {
            Project p;
            p.setTempo(100.0);
            p.setTempoMode(TempoMode::Adapt);
            const uint64_t t { p.addTrack("Drums").id };
            const uint64_t r { p.addRegion(t, drums, int64_t(p.framesPerBar())) };
            p.findRegion(r)->tempo = 0.0;
            CHECK(std::abs(p.regionTempo(*p.findRegion(r), true) - 100.0) < 0.05);
            const int64_t beat { 28800 }; // At 100 BPM
            const int64_t second { p.regionDownbeat(*p.findRegion(r), true) + beat };
            p.setRegionDownbeat(r, second);
            const Region *x { p.findRegion(r) };
            CHECK(x->downbeat == second && p.regionDownbeat(*x) == second);
            const double at { double(x->position - x->offset + second) };
            CHECK(std::abs(std::remainder(at, p.framesPerBar())) <= 1.0);

            // Doubled by hand, then reset (one undo step each)
            p.setRegionTempo({ r }, 200.0);
            CHECK(p.regionTempo(*p.findRegion(r)) == 200.0);
            p.resetRegionTempo(r);
            CHECK(p.findRegion(r)->tempo == 0.0 && p.findRegion(r)->downbeat < 0);
            p.undo();
            CHECK(p.findRegion(r)->tempo == 200.0 && p.findRegion(r)->downbeat == second);

            CHECK(p.save(dir / "downbeat.levels", error));
            ProjectState state;
            std::vector<std::string> warnings;
            CHECK(Project::ReadFile(dir / "downbeat.levels", state, error, warnings));
            CHECK(state.tracks.size() == 1 && state.tracks[0].regions.size() == 1 && state.tracks[0].regions[0].downbeat == second);
        }
    }

    /* The global tracks: tempo and signature changes (the time map), markers, the arrangement */
    {
        // The map: 120 BPM, 60 from bar 3 (tick 8 * Ppq); 3/4 from bar 5
        TimeMap map;
        map.build(48000, 120.0, { { Ppq * 8, 60.0 } }, 4, 4, { { 4, 3, 4 } });
        CHECK(map.frameAt(Ppq * 8) == 192000.0);          // Two bars at 120: 4 s
        CHECK(map.frameAt(Ppq * 9) == 192000.0 + 48000.0); // A beat at 60: 1 s
        CHECK(std::abs(map.tickAt(240000.0) - double(Ppq * 9)) < 1e-6);
        CHECK(map.barTick(4) == Ppq * 16 && map.barTick(5) == Ppq * 19); // Bar 6 a 3/4 bar after bar 5
        CHECK(map.barAt(double(Ppq * 18)) == 4 && map.barAt(double(Ppq * 19)) == 5);
        const TimeMap::Position pos { map.positionAt(double(Ppq * 17 + Ppq / 2)) };
        CHECK(pos.bar == 5 && pos.beat == 2 && std::abs(pos.ticks - Ppq / 2) < 1e-9 && pos.num == 3);
        CHECK(std::abs(map.bpmAt(double(Ppq * 10)) - 60.0) < 1e-9);

        Project p;
        const uint64_t keys { p.addTrack("Keys", Track::Kind::Instrument).id };
        const int64_t bar { int64_t(p.framesPerBar()) }; // 96000 at 120
        // A region at bar 5, with a note on its second beat
        const uint64_t r { p.addMidiRegion(keys, bar * 4, bar, { Note { Ppq, Ppq, 60, 100 } }) };
        const int64_t marker { int64_t(p.addMarker(Ppq * 16, "Chorus")) };

        // A tempo change at bar 3: the region keeps its bars (moves later), its note its beat
        p.setTempoChange(Ppq * 8, 60.0);
        CHECK(p.state().tempoChanges.size() == 1);
        const Region *x { p.findRegion(r) };
        CHECK(x->position == 192000 + 2 * 192000 && x->length == 192000);
        CHECK(p.contentFrame(*x, Ppq) - x->offset == 48000);
        CHECK(p.framesToTicks(x->position) == Ppq * 16);
        CHECK(p.marker(uint64_t(marker)) && p.marker(uint64_t(marker))->tick == Ppq * 16);

        // The snapshot plays the note a beat (at 60: a second) into the region; the metronome's beats follow
        auto snap { p.makeSnapshot() };
        CHECK(snap->clicks.size() == 2 && snap->clicks[1].frame == 192000.0);
        bool found { false };

        for (const MixTrack &t : snap->tracks)
            for (const MixMidiRegion &mr : t.midi)
                found |= mr.notes.size() == 1 && mr.notes[0].start - mr.offset == 48000;

        CHECK(found);
        CHECK(p.positionText(p.tickAt(double(x->position))) == "5 1 1 1");
        CHECK(std::abs(p.tempoAt(x->position) - 60.0) < 1e-9);
        p.undo();
        CHECK(p.state().tempoChanges.empty() && p.findRegion(r)->position == bar * 4);

        // A signature change at bar 3 (3/4): bars after it are shorter, regions keep their time
        p.setSignatureChange(2, 3, 4);
        CHECK(p.barFrame(3) == bar * 2 + bar * 3 / 4);
        CHECK(p.findRegion(r)->position == bar * 4);
        p.setKeyChange(2, 7, false);
        int root;
        bool minor;
        p.keyAt(3, root, minor);
        CHECK(root == 7 && !minor);
        p.keyAt(1, root, minor);
        CHECK(root == 0);
        p.undo();
        p.undo();
        CHECK(p.state().signatureChanges.empty() && p.state().keyChanges.empty());

        // Markers: named in turn, sorted, moved
        const uint64_t m2 { p.addMarker(Ppq * 4) };
        CHECK(p.marker(m2)->name == "Marker 1" && p.state().markers.front().id == m2);
        CHECK(p.nextMarker(0) && p.nextMarker(0)->id == m2 && p.previousMarker(Ppq * 8) && p.previousMarker(Ppq * 8)->id == m2);
        CHECK(p.markerEnd(*p.marker(m2)) == Ppq * 16);
        p.moveMarker(m2, Ppq * 20);
        CHECK(p.state().markers.back().id == m2);

        // The arrangement: Intro (bars 1-8), Verse (9-16); the region at bar 5 is in the Intro
        const uint64_t intro { p.addSection() }, verse { p.addSection() };
        CHECK(p.section(intro)->name == "Intro" && p.section(verse)->name == "Verse");
        CHECK(p.section(verse)->tick == Ppq * 32 && p.section(verse)->length == Ppq * 32);
        p.selectSection(intro, false);
        CHECK(p.findRegion(r)->selected);

        // The Intro moved after the Verse: the Verse first, the region with the Intro (bar 13)
        p.moveSection(intro, Ppq * 64, false);
        CHECK(p.section(verse)->tick == 0 && p.section(intro)->tick == Ppq * 32);
        CHECK(p.track(keys)->regions.size() == 1 && p.track(keys)->regions[0].position == bar * 12);

        // Copied in front: three sections, two copies of the region
        p.moveSection(intro, 0, true);
        CHECK(p.state().arrangement.size() == 3 && p.state().arrangement[0].name == "Intro");
        CHECK(p.track(keys)->regions.size() == 2 && p.track(keys)->regions[0].position == bar * 4 &&
              p.track(keys)->regions[1].position == bar * 20);

        // Deleted with its content: what's after it moves up
        p.deleteSection(p.state().arrangement[0].id, true);
        CHECK(p.state().arrangement.size() == 2 && p.state().arrangement[0].tick == 0);
        CHECK(p.track(keys)->regions.size() == 1 && p.track(keys)->regions[0].position == bar * 12);
        p.undo();
        CHECK(p.state().arrangement.size() == 3);

        // Saved and read back
        p.setTempoChange(Ppq * 8, 90.0);
        p.setSignatureChange(6, 7, 8);
        p.setGlobalTracksShown(true);
        CHECK(p.save(dir / "global.levels", error));
        ProjectState state;
        std::vector<std::string> warnings;
        CHECK(Project::ReadFile(dir / "global.levels", state, error, warnings));
        CHECK(state.tempoChanges.size() == 1 && state.tempoChanges[0].bpm == 90.0);
        CHECK(state.signatureChanges.size() == 1 && state.signatureChanges[0].num == 7 && state.signatureChanges[0].den == 8);
        CHECK(state.markers.size() == 4 && state.arrangement.size() == 3 && state.globalTracks); // The Intro's two markers copied with it
        CHECK(state.arrangement.size() == 3 && state.arrangement[0].name == "Intro");
    }

    /* Drummer: the generator plays every drummer's presets, in time, more when complex, louder when loud */
    {
        for (const DrummerInfo &d : Drummers())
        {
            CHECK(!d.presets.empty());

            for (const auto &[name, params] : d.presets)
            {
                const auto notes { GenerateDrummer(d, params, 0, Ppq * 4 * 8, 4, 4, 7) };
                CHECK(!notes.empty());
                CHECK(std::is_sorted(notes.begin(), notes.end(), [](const Note &a, const Note &b){ return a.start < b.start; }));
                CHECK(std::all_of(notes.begin(), notes.end(), [](const Note &n){ return n.start >= 0 && n.end() <= Ppq * 32 && n.velocity >= 1 && n.velocity <= 127; }));
                // The same settings, the same notes
                const auto again { GenerateDrummer(d, params, 0, Ppq * 4 * 8, 4, 4, 7) };
                CHECK(again.size() == notes.size() && std::equal(notes.begin(), notes.end(), again.begin(),
                      [](const Note &a, const Note &b){ return a.start == b.start && a.pitch == b.pitch && a.velocity == b.velocity; }));
            }
        }

        const DrummerInfo &rock { *FindDrummer("mason") };
        DrummerParams simple { rock.presets.front().second }, busy { simple };
        simple.complexity = 0.f;
        busy.complexity = 1.f;
        busy.pattern[int(KitPiece::KickSnare)] = 4;
        busy.pattern[int(KitPiece::HiHat)] = 4;
        CHECK(GenerateDrummer(rock, busy, 0, Ppq * 64, 4, 4).size() > GenerateDrummer(rock, simple, 0, Ppq * 64, 4, 4).size() * 3 / 2);

        DrummerParams soft { simple }, loud { simple };
        soft.loudness = 0.f;
        loud.loudness = 1.f;
        const auto mean { [](const std::vector<Note> &n) { double s { 0 }; for (const Note &x : n) s += x.velocity; return n.empty() ? 0.0 : s / double(n.size()); } };
        CHECK(mean(GenerateDrummer(rock, loud, 0, Ppq * 64, 4, 4)) > mean(GenerateDrummer(rock, soft, 0, Ppq * 64, 4, 4)) + 25.0);

        // The backbeat: snares on 2 and 4 (a few ticks of feel and humanizing)
        DrummerParams plain { simple };
        plain.fills = 0.f;
        plain.feel = 0.f;
        int onBackbeat { 0 }, snares { 0 };
        for (const Note &n : GenerateDrummer(rock, plain, 0, Ppq * 4 * 4, 4, 4))
            if (n.pitch == 38)
            {
                snares++;
                const int64_t inBar { n.start % (Ppq * 4) };
                onBackbeat += std::abs(inBar - Ppq) < 20 || std::abs(inBar - Ppq * 3) < 20;
            }
        CHECK(snares >= 8 && onBackbeat >= 8);

        // Fills: more of them with the Fills knob up, marked; none with it down
        DrummerParams noFills { simple }, fills { simple };
        noFills.fills = 0.f;
        fills.fills = 1.f;
        const auto countFills { [](const std::vector<Note> &n) { return std::count_if(n.begin(), n.end(), [](const Note &x){ return x.fill; }); } };
        CHECK(countFills(GenerateDrummer(rock, noFills, 0, Ppq * 4 * 16, 4, 4)) == 0);
        CHECK(countFills(GenerateDrummer(rock, fills, 0, Ppq * 4 * 16, 4, 4)) >= 8);

        // Swing moves the 8th upbeats toward the triplet
        DrummerParams straight { plain }, swung { plain };
        swung.swing = 1.f;
        const auto upbeats { [](const std::vector<Note> &n) { double s { 0 }; int c { 0 };
            for (const Note &x : n) if (x.pitch == 42) { const int64_t b { x.start % Ppq }; if (b > Ppq / 3 && b < Ppq * 5 / 6) { s += double(b); c++; } }
            return c ? s / c : 0.0; } };
        CHECK(upbeats(GenerateDrummer(rock, swung, 0, Ppq * 16, 4, 4)) > upbeats(GenerateDrummer(rock, straight, 0, Ppq * 16, 4, 4)) + 100.0);

        // Other meters, and a region starting mid-bar
        CHECK(!GenerateDrummer(rock, simple, 0, Ppq * 3 * 4, 3, 4).empty());
        CHECK(!GenerateDrummer(rock, simple, 0, Ppq * 6 * 4 / 2, 6, 8).empty());
        const auto mid { GenerateDrummer(rock, plain, Ppq * 2, Ppq * 8, 4, 4) };
        CHECK(!mid.empty() && mid.front().start >= 0);

        // A Drummer track (the built-in kit without AudioBox Drums): a region with notes, generated
        // again when its settings or length change, saved as its settings
        Project p;
        const uint64_t id { p.makeDrummerTrack(0, nullptr, "dex", error) };
        const Track *t { p.track(id) };
        CHECK(t && t->drummer == "dex" && t->regions.size() == 1 && t->regions[0].drummer && !t->regions[0].notes.empty());
        const uint64_t rid { t->regions[0].id };
        const size_t before { t->regions[0].notes.size() };
        DrummerParams dp { t->regions[0].drummerParams };
        dp.complexity = 1.f;
        dp.pattern[int(KitPiece::HiHat)] = 4;
        p.setDrummerParams(rid, dp);
        CHECK(p.track(id)->regions[0].notes.size() > before);
        p.undo();
        CHECK(p.track(id)->regions[0].notes.size() == before);
        p.setTrackDrummer(id, "walt");
        CHECK(p.track(id)->drummer == "walt" && p.track(id)->name == "Walt" &&
              std::any_of(p.track(id)->regions[0].notes.begin(), p.track(id)->regions[0].notes.end(), [](const Note &n){ return n.pitch == 51; }));
        CHECK(p.save(dir / "drummer.levels", error));
        ProjectState state;
        std::vector<std::string> warnings;
        CHECK(Project::ReadFile(dir / "drummer.levels", state, error, warnings));
        CHECK(state.tracks.size() == 1 && state.tracks[0].drummer == "walt" && state.tracks[0].regions.size() == 1 &&
              state.tracks[0].regions[0].drummer && state.tracks[0].regions[0].drummerParams == p.track(id)->regions[0].drummerParams);
        Project q;
        q.reset(std::move(state), dir / "drummer.levels");
        CHECK(q.tracks().size() == 1 && q.tracks()[0].regions[0].notes.size() == p.track(id)->regions[0].notes.size());
        q.convertDrummerToMidi(q.tracks()[0].regions[0].id);
        CHECK(!q.tracks()[0].regions[0].drummer && !q.tracks()[0].regions[0].notes.empty());
    }

    /* A Drummer track with AudioBox Drums (Multi-Output): an aux for each of its outputs, in a summing stack */
    {
        PluginInfo multi;
        std::string error;

        for (const auto &f : FindClapFiles())
            if (f.filename() == "audiobox-drums.clap")
                for (const auto &info : ScanClapFile(f, error))
                    if (info.id == "org.cuarzo.audiobox.drums.multi")
                        multi = info;

        if (multi.id.empty())
            printf("AudioBox Drums isn't installed: multi-output Drummer checks skipped\n");
        else
        {
            printf("Multi-output Drummer checks with %s (%s)\n", multi.name.c_str(), multi.path.c_str());

            // Its kit where it's downloaded (these checks moved XDG_DATA_HOME away)
            if (const char *home { getenv("HOME") }; home && !getenv("AUDIOBOX_DRUMS_SAMPLES"))
                setenv("AUDIOBOX_DRUMS_SAMPLES", (std::string(home) + "/.local/share/audiobox/drskit").c_str(), 1);

            Project p;
            const uint64_t id { p.makeDrummerTrack(0, &multi, "mason", error) };
            CHECK(id != 0 && error.empty());
            const Track *t { p.track(id) };
            CHECK(t && t->instrument.type == Instrument::Type::Clap && t->portBuses.size() == 10);

            // Kick In … Room, after it, in a summing stack named Drums
            int auxes { 0 };
            uint64_t stack { t ? t->stack : 0 };
            const Track *main { p.track(stack) };
            CHECK(main && main->sum && main->name == "Drums");

            for (const Track &x : p.tracks())
                if (x.aux() && !x.sum && x.stack == stack)
                    auxes++;

            CHECK(auxes == 10);
            CHECK(std::any_of(p.tracks().begin(), p.tracks().end(), [](const Track &x){ return x.name == "Snare Top"; }));

            // It plays once its kit is loaded (from AudioBox's cache: it may take a moment)
            const auto bounce = [&](float &peak) {
                auto snap { p.makeSnapshot() };
                DetachParams(*snap);
                peak = 0.f;

                if (!Bounce(*snap, 0, 48000 * 2, dir / "drummer-multi.wav", WavFormat::Float32, error))
                    return false;

                AudioData back;

                if (!ReadAudioFile(dir / "drummer-multi.wav", back, error))
                    return false;

                for (const auto &ch : back.channels)
                    for (float v : ch)
                        peak = std::max(peak, std::abs(v));

                return true;
            };

            float all { 0.f };

            for (int i = 0; i < 40 && all < 1e-4f; i++)
            {
                CHECK(bounce(all));

                if (all < 1e-4f)
                    usleep(250000);
            }

            if (all < 1e-4f)
                printf("AudioBox Drums' kit isn't downloaded: it played nothing (open it once to download it)\n");
            else
            {
                // The auxes carry the close mics: muted, less comes out
                for (const Track &x : p.tracks())
                    if (x.aux() && !x.sum && x.stack == stack)
                        p.setTrackMute(x.id, true);

                float overheads { 0.f };
                CHECK(bounce(overheads));
                CHECK(overheads > 1e-4f && overheads < all);
            }

            // Saved and read back: the stack and the ports' buses are kept
            CHECK(p.save(dir / "drummer-multi.levels", error));
            ProjectState state;
            std::vector<std::string> warnings;
            CHECK(Project::ReadFile(dir / "drummer-multi.levels", state, error, warnings));
            CHECK(std::any_of(state.tracks.begin(), state.tracks.end(), [](const Track &x){ return x.portBuses.size() == 10 && x.drummer == "mason"; }));
            CHECK(std::count_if(state.tracks.begin(), state.tracks.end(), [](const Track &x){ return x.aux() && !x.sum; }) == 10);
        }
    }

    /* Presets: plug-in settings, Drummer presets and patches, as files the Library and the menus list */
    {
        setenv("LEVELS_PRO_PRESETS", (dir / "presets").c_str(), 1);
        CHECK(Presets::PluginSettings("org.example.eq").empty());
        CHECK(Presets::SavePluginSetting("org.example.eq", "Bright Vocal", { 1, 2, 3, 250 }, error));
        CHECK(Presets::SavePluginSetting("org.example.eq", "a/b", { 9 }, error));
        const auto settings { Presets::PluginSettings("org.example.eq") };
        CHECK(settings.size() == 2 && settings[0].name == "a-b" && settings[1].name == "Bright Vocal");
        std::vector<uint8_t> state;
        CHECK(Presets::ReadPluginSetting(settings[1].path, state, error) && state == std::vector<uint8_t>({ 1, 2, 3, 250 }));
        CHECK(Presets::DefaultPluginState("org.example.eq").empty());
        CHECK(Presets::SavePluginSetting("org.example.eq", "#default", { 7 }, error));
        CHECK(Presets::DefaultPluginState("org.example.eq") == std::vector<uint8_t>({ 7 }) && Presets::PluginSettings("org.example.eq").size() == 2);
        CHECK(Presets::Delete(settings[0].path, error) && Presets::PluginSettings("org.example.eq").size() == 1);
        CHECK(!Presets::Delete("/etc/hostname", error));

        DrummerParams dp { FindDrummer("dex")->presets[1].second };
        dp.swing = 0.42f;
        CHECK(Presets::SaveDrummerPreset("dex", "My Pocket", dp, error));
        const auto drums { Presets::DrummerPresets("dex") };
        DrummerParams back;
        CHECK(drums.size() == 1 && Presets::ReadDrummerPreset(drums[0].path, back, error));
        CHECK(back.preset == "My Pocket" && std::abs(back.swing - 0.42f) < 1e-4f && back.pattern[int(KitPiece::KickSnare)] == dp.pattern[int(KitPiece::KickSnare)]);

        Project p;
        const uint64_t keys { p.addTrack("Keys", Track::Kind::Instrument, "Bell Piano").id };
        CHECK(Presets::SavePatch("My Strings", p.patchOf(keys), error));
        const uint64_t other { p.addTrack("Other", Track::Kind::Instrument, "Electric Piano").id };
        Json patch;
        CHECK(Presets::Patches().size() == 1 && Presets::ReadPatch(Presets::Patches()[0].path, patch, error));
        CHECK(p.applyPatch(other, patch, error) && p.track(other)->instrument.patch == "Bell Piano" && p.track(other)->instrument.instance);

        // The plug-in window's Settings: what a slot saves under, its state, and a setting loaded back
        CHECK(p.settingsIdOf(keys, 0) == "levels.synth" && p.settingsIdOf(keys, 12345).empty() && p.settingsIdOf(999, 0).empty());
        const auto saved { p.pluginState(keys, 0) };
        CHECK(!saved.empty() && Presets::SavePluginSetting(p.settingsIdOf(keys, 0), "Bell", saved, error));
        p.setPatch(keys, *FindPatch("Electric Piano"));
        CHECK(p.pluginState(keys, 0) != saved);
        CHECK(Presets::ReadPluginSetting(Presets::PluginSettings("levels.synth")[0].path, state, error) && p.loadPluginState(keys, 0, state));
        CHECK(p.pluginState(keys, 0) == saved && !p.loadPluginState(keys, 0, {}));
        unsetenv("LEVELS_PRO_PRESETS");
    }

    fs::remove_all(dir);
    printf(failures ? "%d checks failed\n" : "All checks passed\n", failures);
    return failures ? 1 : 0;
}
