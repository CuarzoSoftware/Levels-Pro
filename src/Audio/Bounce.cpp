#include <Audio/Bounce.h>
#include <map>
#include <vector>

namespace LV
{

static std::shared_ptr<ChannelParams> Clone(const ChannelParams &p)
{
    auto c { std::make_shared<ChannelParams>() };
    c->gain.store(p.gain.load());
    c->pan.store(p.pan.load());
    c->mute.store(p.mute.load());
    c->solo.store(p.solo.load());
    return c;
}

void DetachParams(MixSnapshot &snapshot)
{
    // The solo chains point at the params: they're pointed at the copies
    std::map<const ChannelParams*, std::shared_ptr<ChannelParams>> copies;

    for (auto *list : { &snapshot.tracks, &snapshot.auxes })
        for (auto &t : *list)
        {
            auto copy { Clone(*t.params) };
            copies[t.params.get()] = copy;
            t.params = std::move(copy);

            // Delay lines of its own (compensation), starting silent
            if (t.delay)
                t.delay = std::make_shared<DelayLine>(t.delay->maxDelay());

            for (auto &send : t.sends)
            {
                auto sp { std::make_shared<SendParams>() };
                sp->gain.store(send.params->gain.load());
                sp->bypass.store(send.params->bypass.load());
                send.params = std::move(sp);
            }
        }

    for (auto *list : { &snapshot.tracks, &snapshot.auxes })
        for (auto &t : *list)
            for (auto *chain : { &t.downstream, &t.upstream })
                for (const ChannelParams *&p : *chain)
                    if (const auto it { copies.find(p) }; it != copies.end())
                        p = it->second.get();

    // Its automation plays as it's written: nothing held by the user
    for (auto *list : { &snapshot.tracks, &snapshot.auxes })
        for (auto &t : *list)
            for (MixAuto &a : t.automation)
                a.live = std::make_shared<AutoLive>();

    snapshot.master = Clone(*snapshot.master);
}

bool Bounce(MixSnapshot &snapshot, int64_t start, int64_t end, const std::filesystem::path &path, WavFormat format, std::string &error)
{
    if (end <= start)
    {
        error = "There's nothing to bounce";
        return false;
    }

    const int64_t frames { end - start };
    std::vector<float> l(static_cast<size_t>(frames)), r(static_cast<size_t>(frames));
    auto mixer { std::make_unique<Mixer>() };

    // The instruments start silent (what they played before is cut, not let ring into the file),
    // and are left that way for the engine
    const auto silence = [&snapshot]{
        for (const MixTrack &t : snapshot.tracks)
            if (t.instrument)
                t.instrument->panic();
    };

    silence();

    // Plug-ins with latency: it starts early (what comes out then is dropped), so they've played the
    // start of the range by the time the file starts
    std::vector<float> scrap[2] { std::vector<float>(Mixer::MaxBlock), std::vector<float>(Mixer::MaxBlock) };
    mixer->setFloor(start); // Only what's in the range: what comes before doesn't ring into the file

    for (int64_t t = start - snapshot.latency; t < start; )
    {
        const int n { int(std::min<int64_t>(Mixer::MaxBlock, start - t)) };
        mixer->process(snapshot, t, n, scrap[0].data(), scrap[1].data());
        t += n;
    }

    for (int64_t done = 0; done < frames; )
    {
        const int n { int(std::min<int64_t>(Mixer::MaxBlock, frames - done)) };
        mixer->process(snapshot, start + done, n, l.data() + done, r.data() + done);
        done += n;
    }

    silence();

    const float *channels[2] { l.data(), r.data() };
    return WriteWav(path, channels, 2, frames, snapshot.sampleRate, format, error);
}

}
