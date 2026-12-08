#include <Audio/Source.h>
#include <Audio/AudioFile.h>
#include <algorithm>
#include <cmath>

namespace LV
{

std::shared_ptr<Source> Source::Load(const std::filesystem::path &path, int projectRate, std::string &error)
{
    AudioData file;

    if (!ReadAudioFile(path, file, error))
        return nullptr;

    auto src { std::make_shared<Source>() };
    src->path = path;
    src->name = path.stem().string();
    src->fileRate = file.sampleRate;
    src->sampleRate = projectRate;
    src->channels = int(std::min<size_t>(file.channels.size(), 2));

    for (int c = 0; c < src->channels; c++)
        src->data[c] = file.sampleRate == projectRate ? std::move(file.channels[size_t(c)]) : Resample(file.channels[size_t(c)], file.sampleRate, projectRate);

    src->frames = int64_t(src->data[0].size());

    if (src->channels == 2)
        src->frames = std::min(src->frames, int64_t(src->data[1].size()));

    if (src->frames <= 0)
    {
        error = "The file has no audio";
        return nullptr;
    }

    src->buildPeaks();
    return src;
}

std::shared_ptr<Source> Source::FromSamples(std::vector<std::vector<float>> channels, int rate, const std::string &name)
{
    if (channels.empty() || channels[0].empty())
        return nullptr;

    auto src { std::make_shared<Source>() };
    src->name = name;
    src->fileRate = src->sampleRate = rate;
    src->channels = int(std::min<size_t>(channels.size(), 2));

    for (int c = 0; c < src->channels; c++)
        src->data[c] = std::move(channels[size_t(c)]);

    src->frames = int64_t(src->data[0].size());

    if (src->channels == 2)
        src->frames = std::min(src->frames, int64_t(src->data[1].size()));

    src->buildPeaks();
    return src;
}

void Source::buildPeaks()
{
    // Level 0 from the samples (both channels folded into one overview)
    const int64_t blocks { (frames + BaseBlock - 1) / BaseBlock };
    m_levels[0].resize(size_t(blocks));
    m_maxAmplitude = 0.f;

    for (int64_t b = 0; b < blocks; b++)
    {
        const int64_t s { b * BaseBlock }, e { std::min(frames, s + BaseBlock) };
        float mn { 1e9f }, mx { -1e9f };

        for (int c = 0; c < channels; c++)
        {
            const float *d { data[c].data() };

            for (int64_t i = s; i < e; i++)
            {
                mn = std::min(mn, d[i]);
                mx = std::max(mx, d[i]);
            }
        }

        m_levels[0][size_t(b)] = { mn, mx };
        m_maxAmplitude = std::max({ m_maxAmplitude, -mn, mx });
    }

    // Each level above from the one below
    for (int l = 1; l < Levels; l++)
    {
        const auto &below { m_levels[l - 1] };
        auto &level { m_levels[l] };
        level.resize((below.size() + Factor - 1) / Factor);

        for (size_t b = 0; b < level.size(); b++)
        {
            Peak p { 1e9f, -1e9f };

            for (size_t i = b * Factor; i < std::min(below.size(), (b + 1) * Factor); i++)
            {
                p.min = std::min(p.min, below[i].min);
                p.max = std::max(p.max, below[i].max);
            }

            level[b] = p;
        }
    }
}

void Source::peak(int64_t start, int64_t end, float &min, float &max) const noexcept
{
    start = std::clamp<int64_t>(start, 0, frames);
    end = std::clamp<int64_t>(end, start, frames);

    if (start >= end)
    {
        min = max = 0.f;
        return;
    }

    float mn { 1e9f }, mx { -1e9f };

    const auto samples = [&](int64_t s, int64_t e){
        for (int c = 0; c < channels; c++)
        {
            const float *d { data[c].data() };

            for (int64_t i = s; i < e; i++)
            {
                mn = std::min(mn, d[i]);
                mx = std::max(mx, d[i]);
            }
        }
    };

    // The coarsest level with at least two whole blocks inside the range
    int level { -1 };
    int64_t block { BaseBlock };

    for (int l = 0; l < Levels; l++, block *= Factor)
        if (end - start >= block * 2)
            level = l;

    if (level < 0)
    {
        samples(start, end);
    }
    else
    {
        block = BaseBlock;

        for (int l = 0; l < level; l++)
            block *= Factor;

        const int64_t first { (start + block - 1) / block }, last { end / block };

        // Whole blocks from the overview, the ragged ends from the level below (approximated by the
        // enclosing blocks of level 0, which is at most 63 frames off: invisible at this zoom)
        for (int64_t b = first; b < last; b++)
        {
            mn = std::min(mn, m_levels[level][size_t(b)].min);
            mx = std::max(mx, m_levels[level][size_t(b)].max);
        }

        const auto coarse = [&](int64_t s, int64_t e){
            for (int64_t b = s / BaseBlock; b < (e + BaseBlock - 1) / BaseBlock && b < int64_t(m_levels[0].size()); b++)
            {
                mn = std::min(mn, m_levels[0][size_t(b)].min);
                mx = std::max(mx, m_levels[0][size_t(b)].max);
            }
        };

        if (start < first * block)
            coarse(start, first * block);

        if (last * block < end)
            coarse(last * block, end);
    }

    min = mn;
    max = mx;
}

}
