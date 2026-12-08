// Headless checks of the audio and model code: no window, no sound device.
#include <Audio/AudioFile.h>
#include <Audio/Bounce.h>
#include <Audio/Engine.h>
#include <Core/Json.h>
#include <Model/Project.h>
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

    fs::remove_all(dir);
    printf(failures ? "%d checks failed\n" : "All checks passed\n", failures);
    return failures ? 1 : 0;
}
