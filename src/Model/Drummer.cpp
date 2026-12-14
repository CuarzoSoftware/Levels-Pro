#include <Model/Drummer.h>
#include <algorithm>
#include <array>
#include <cmath>

namespace LV
{

namespace
{

/* The kit's keys (General MIDI, AudioBox Drums') */
enum Key : uint8_t
{
    Kick = 36, Snare = 38, SideStick = 37,
    HatClosed = 42, HatPedal = 44, HatOpen = 46, HatSemi = 23,
    Ride = 51, RideBell = 53, Crash1 = 49, Crash2 = 57,
    Tom1 = 48, Tom2 = 45, Tom3 = 43,
    BrushSnare = 71, BrushSwirl = 69, BrushHat = 64, BrushRide = 67, BrushTom1 = 72, BrushTom2 = 74, BrushTom3 = 76,
};

/// A drummer's vocabulary: their grooves, ghost notes and fills.
enum Style { RockStyle, HardRockStyle, IndieStyle, BalladStyle, BrushStyle, SoulStyle, FunkStyle, JazzStyle, BossaStyle };

/// Kick and snare patterns, simple to busy (16 steps: 'x' a hit, '.' nothing).
struct Groove { const char *kick, *snare; };

const std::array<Groove, 5> &Grooves(int style) noexcept
{
    static const std::array<Groove, 5> Rock { { { "x.......x.......", "....x.......x..." },
                                                { "x.......x.x.....", "....x.......x..." },
                                                { "x......xx.x.....", "....x.......x..." },
                                                { "x.x....xx.x...x.", "....x.......x..." },
                                                { "x.x..x.xx.x..x.x", "....x..x....x..." } } };
    static const std::array<Groove, 5> HardRock { { { "x.......x.......", "....x.......x..." },
                                                    { "x.x.....x.x.....", "....x.......x..." },
                                                    { "x.x....xx.x.x...", "....x.......x..." },
                                                    { "xxx....xx.xx....", "....x.......x..x" },
                                                    { "xxx.x.xxxxx.x.x.", "....x.......x..." } } };
    static const std::array<Groove, 5> Indie { { { "x.......x.......", "....x.......x..." },
                                                 { "x.x.....x.......", "....x.......x..." },
                                                 { "x.x.....x.x.....", "....x.......x..x" },
                                                 { "x..x..x...x.....", "....x.......x..." },
                                                 { "x..x..x...x..x..", "....x..x....x..." } } };
    static const std::array<Groove, 5> Ballad { { { "x...............", "........x......." },
                                                  { "x.......x.......", "....x.......x..." },
                                                  { "x......x..x.....", "....x.......x..." },
                                                  { "x......xx.x.....", "....x.......x..." },
                                                  { "x.x....xx.x...x.", "....x.......x..." } } };
    static const std::array<Groove, 5> Soul { { { "x.......x.......", "....x.......x..." },
                                                { "x.......x..x....", "....x.......x..." },
                                                { "x......x...x....", "....x.......x..." },
                                                { "x..x...x..x.....", "....x.......x..." },
                                                { "x..x..xx..x..x..", "....x.......x..." } } };
    static const std::array<Groove, 5> Funk { { { "x.........x.....", "....x.......x..." },
                                                { "x..x......x.....", "....x.......x..." },
                                                { "x..x......x..x..", "....x.......x..." },
                                                { "x.xx.....xx..x..", "....x..x....x..." },
                                                { "x.xx.x...xx.xx.x", "....x..x.x..x..." } } };
    static const std::array<Groove, 5> Bossa { { { "x.......x.......", "................" },
                                                 { "x..x....x..x....", "x..x..x...x..x.." },
                                                 { "x..xx..xx..xx..x", "x..x..x...x..x.." },
                                                 { "x..xx..xx..xx..x", "x..x...x..x..x.." },
                                                 { "x..xx..xx..xx..x", "x..x..x.x.x..x.." } } };
    static const std::array<Groove, 5> Jazz { { { "x...x...x...x...", "................" },
                                                { "x...x...x...x...", "..........x....." },
                                                { "x...x...x...x...", "......x.......x." },
                                                { "x...x...x...x..x", "..x...x...x...x." },
                                                { "x..x....x...x..x", "..x..x.x..x.x..x" } } };

    switch (style)
    {
    case HardRockStyle: return HardRock;
    case IndieStyle: return Indie;
    case BalladStyle: case BrushStyle: return Ballad;
    case SoulStyle: return Soul;
    case FunkStyle: return Funk;
    case BossaStyle: return Bossa;
    case JazzStyle: return Jazz;
    default: return Rock;
    }
}

/// Deterministic randomness (SplitMix64).
struct Random
{
    uint64_t state;

    explicit Random(uint64_t seed) noexcept : state(seed * 0x9E3779B97F4A7C15ull + 0x632BE59BD9B4E019ull) {}

    uint64_t next() noexcept
    {
        uint64_t z { state += 0x9E3779B97F4A7C15ull };
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }

    float unit() noexcept { return float(next() >> 40) / float(1ull << 24); } ///< 0 … 1
    float range(float a, float b) noexcept { return a + (b - a) * unit(); }
    bool chance(float p) noexcept { return unit() < p; }
    int below(int n) noexcept { return n > 0 ? int(next() % uint64_t(n)) : 0; }
};

struct Hit
{
    int64_t tick;   ///< From the first bar's downbeat
    uint8_t key;
    int velocity;
    int64_t length { Ppq / 8 };
    bool fill { false };
    bool timeKeeper { false }; ///< Hi-hat or ride: feel and swing move them most
};

int Clamp(int v) noexcept { return std::clamp(v, 1, 127); }

}

int KitPiecePatterns(KitPiece piece) noexcept
{
    switch (piece)
    {
    case KitPiece::HiHat: return 5;
    case KitPiece::Ride: return 4;
    case KitPiece::KickSnare: return 5;
    case KitPiece::Toms: return 3;
    case KitPiece::Cymbals: return 3;
    default: return 1;
    }
}

const char *KitPieceName(KitPiece piece) noexcept
{
    switch (piece)
    {
    case KitPiece::HiHat: return "Hi-Hat";
    case KitPiece::Ride: return "Ride";
    case KitPiece::KickSnare: return "Kick & Snare";
    case KitPiece::Toms: return "Toms";
    case KitPiece::Cymbals: return "Cymbals";
    default: return "";
    }
}

KitPiece PieceOfNote(uint8_t pitch) noexcept
{
    switch (pitch)
    {
    case HatClosed: case HatPedal: case HatOpen: case HatSemi: case BrushHat: case 22: case 26: case 65: return KitPiece::HiHat;
    case Ride: case RideBell: case BrushRide: case 59: case 66: case 63: case 70: case 73: return KitPiece::Ride;
    case Tom1: case Tom2: case Tom3: case 50: case 47: case 41: case BrushTom1: case BrushTom2: case BrushTom3: return KitPiece::Toms;
    case Crash1: case Crash2: case 52: case 55: case 60: case 62: return KitPiece::Cymbals;
    default: return KitPiece::KickSnare;
    }
}

/* ------------------------------------------- Drummers ------------------------------------------ */

static DrummerParams Make(float complexity, float loudness, std::initializer_list<int> patterns, std::initializer_list<bool> on,
                          float fills, float swing = 0.f, float feel = 0.f, float ghosts = 0.5f, float open = 0.4f, bool half = false)
{
    DrummerParams p;
    p.complexity = complexity;
    p.loudness = loudness;
    int i { 0 };
    for (int v : patterns)
        p.pattern[i++] = v;
    i = 0;
    for (bool v : on)
        p.pieceOn[i++] = v;
    p.fills = fills;
    p.swing = swing;
    p.feel = feel;
    p.ghostNotes = ghosts;
    p.hiHatOpen = open;
    p.halfTime = half;
    return p;
}

const std::vector<DrummerInfo> &Drummers()
{
    //                                               hat ride k&s toms cym      hat   ride  k&s   toms  cym
    static const std::vector<DrummerInfo> list {
        { "mason", "Mason", "Rock", "Studio Kit", "Pop rock. Tight eighth notes on the hi-hat, a solid backbeat and tasteful fills.", 120, false, RockStyle, {
            { "Verse", Make(0.35f, 0.45f, { 2, 1, 1, 0, 1 }, { true, false, true, true, true }, 0.3f) },
            { "Chorus", Make(0.55f, 0.75f, { 3, 1, 2, 1, 2 }, { true, false, true, true, true }, 0.5f, 0.f, 0.f, 0.4f, 0.6f) },
            { "Intro", Make(0.2f, 0.35f, { 1, 1, 0, 0, 1 }, { true, false, true, false, true }, 0.2f) },
            { "Bridge", Make(0.5f, 0.6f, { 0, 1, 2, 1, 1 }, { false, true, true, true, true }, 0.45f) },
            { "Half Time", Make(0.4f, 0.6f, { 2, 1, 1, 0, 1 }, { true, false, true, true, true }, 0.4f, 0.f, 0.f, 0.4f, 0.4f, true) },
            { "Big Finish", Make(0.75f, 0.9f, { 3, 2, 3, 1, 2 }, { false, true, true, true, true }, 0.85f) } } },
        { "ruby", "Ruby", "Rock", "Arena Kit", "Hard rock. Driving eighths on the ride, double kicks and big tom fills.", 132, false, HardRockStyle, {
            { "Driving", Make(0.5f, 0.85f, { 2, 1, 2, 1, 2 }, { false, true, true, true, true }, 0.5f) },
            { "Verse", Make(0.4f, 0.7f, { 3, 1, 1, 0, 1 }, { true, false, true, true, true }, 0.4f, 0.f, 0.1f, 0.3f, 0.7f) },
            { "Pounding", Make(0.65f, 1.f, { 2, 0, 3, 2, 2 }, { false, true, true, true, true }, 0.65f) },
            { "Breakdown", Make(0.3f, 0.8f, { 1, 0, 1, 2, 1 }, { true, false, true, true, true }, 0.3f, 0.f, 0.f, 0.2f, 0.8f, true) } } },
        { "theo", "Theo", "Alternative", "Garage Kit", "Indie rock. Loose and roomy, floor tom grooves and washy open hats.", 112, false, IndieStyle, {
            { "Floor Tom Groove", Make(0.45f, 0.55f, { 2, 1, 1, 2, 1 }, { false, false, true, true, true }, 0.35f) },
            { "Washy", Make(0.4f, 0.65f, { 3, 1, 2, 0, 1 }, { true, false, true, true, true }, 0.4f, 0.f, 0.05f, 0.3f, 0.85f) },
            { "Sparse", Make(0.2f, 0.4f, { 1, 0, 0, 1, 0 }, { true, false, true, true, true }, 0.15f) },
            { "Anthem", Make(0.6f, 0.85f, { 2, 1, 3, 1, 2 }, { false, true, true, true, true }, 0.6f) } } },
        { "nora", "Nora", "Songwriter", "Studio Kit", "Singer-songwriter. Quiet side stick, light hats, everything in service of the song.", 92, false, BalladStyle, {
            { "Side Stick", Make(0.3f, 0.3f, { 2, 0, 1, 0, 0 }, { true, false, true, false, true }, 0.2f, 0.f, -0.2f, 0.3f, 0.2f) },
            { "Gentle Build", Make(0.45f, 0.5f, { 2, 1, 2, 1, 1 }, { true, false, true, true, true }, 0.35f) },
            { "Ballad", Make(0.25f, 0.45f, { 1, 1, 0, 0, 1 }, { true, false, true, true, true }, 0.25f, 0.f, -0.3f, 0.2f, 0.3f, true) } } },
        { "eli", "Eli", "Songwriter", "Brushes Kit", "Brushes. Swirls on the snare, soft feathered kick, a warm acoustic feel.", 84, true, BrushStyle, {
            { "Brushes", Make(0.35f, 0.4f, { 2, 0, 1, 0, 0 }, { true, false, true, false, false }, 0.2f, 0.3f, -0.2f, 0.5f, 0.2f) },
            { "Brush Ballad", Make(0.2f, 0.3f, { 1, 0, 0, 0, 0 }, { true, false, true, false, false }, 0.1f, 0.2f, -0.3f, 0.4f, 0.1f) },
            { "Brush Shuffle", Make(0.5f, 0.5f, { 2, 3, 2, 1, 1 }, { false, true, true, true, true }, 0.35f, 1.f, 0.f, 0.6f, 0.2f) } } },
        { "jalen", "Jalen", "R&B", "Vintage Kit", "Neo soul. Laid back behind the beat, ghost notes and a swung sixteenth feel.", 88, false, SoulStyle, {
            { "Laid Back", Make(0.5f, 0.5f, { 4, 1, 2, 0, 0 }, { true, false, true, false, true }, 0.3f, 0.35f, -0.6f, 0.75f, 0.3f) },
            { "Late Night", Make(0.35f, 0.35f, { 2, 1, 1, 0, 0 }, { true, false, true, false, false }, 0.2f, 0.45f, -0.7f, 0.6f, 0.2f) },
            { "Gospel Lift", Make(0.7f, 0.75f, { 4, 1, 3, 1, 1 }, { true, false, true, true, true }, 0.6f, 0.3f, -0.3f, 0.8f, 0.4f) } } },
        { "dex", "Dex", "R&B", "Funk Kit", "Funk. Sixteenth hats, syncopated kicks and lots of ghost notes, right on top of the beat.", 104, false, FunkStyle, {
            { "Pocket", Make(0.55f, 0.6f, { 4, 1, 2, 0, 0 }, { true, false, true, false, true }, 0.3f, 0.15f, 0.2f, 0.8f, 0.35f) },
            { "Syncopated", Make(0.75f, 0.7f, { 4, 1, 4, 0, 1 }, { true, false, true, true, true }, 0.45f, 0.15f, 0.3f, 0.85f, 0.45f) },
            { "Disco", Make(0.4f, 0.7f, { 3, 1, 0, 0, 1 }, { true, false, true, false, true }, 0.3f, 0.f, 0.1f, 0.3f, 0.9f) } } },
        { "walt", "Walt", "Jazz", "Jazz Kit", "Jazz. Swinging ride, hi-hat on two and four, feathered kick and snare comping.", 140, false, JazzStyle, {
            { "Swing", Make(0.4f, 0.4f, { 0, 3, 1, 0, 0 }, { true, true, true, false, true }, 0.3f, 1.f, 0.1f, 0.5f, 0.3f) },
            { "Up Tempo", Make(0.6f, 0.55f, { 0, 3, 2, 0, 1 }, { true, true, true, true, true }, 0.45f, 0.85f, 0.2f, 0.5f, 0.3f) },
            { "Ballad", Make(0.2f, 0.25f, { 0, 3, 0, 0, 0 }, { true, true, true, false, false }, 0.15f, 1.f, -0.1f, 0.3f, 0.2f) } } },
        { "lucia", "Lucia", "Latin", "Studio Kit", "Bossa nova. Cross-stick clave, the bossa kick, steady eighths on the hats.", 132, false, BossaStyle, {
            { "Bossa Nova", Make(0.4f, 0.4f, { 2, 1, 2, 0, 0 }, { true, false, true, false, false }, 0.2f) },
            { "Samba Feel", Make(0.65f, 0.6f, { 4, 1, 3, 1, 1 }, { true, false, true, true, true }, 0.35f) },
            { "Ride Bossa", Make(0.45f, 0.45f, { 0, 1, 2, 0, 0 }, { false, true, true, false, false }, 0.2f) } } },
    };

    return list;
}

std::vector<std::string> DrummerGenres()
{
    std::vector<std::string> genres;

    for (const auto &d : Drummers())
        if (std::find(genres.begin(), genres.end(), d.genre) == genres.end())
            genres.push_back(d.genre);

    return genres;
}

const DrummerInfo *FindDrummer(const std::string &id) noexcept
{
    for (const auto &d : Drummers())
        if (d.id == id)
            return &d;

    return nullptr;
}

const DrummerInfo &DefaultDrummer() noexcept
{
    return Drummers().front();
}

/* ------------------------------------------ Generating ----------------------------------------- */

std::vector<Note> GenerateDrummer(const DrummerInfo &drummer, const DrummerParams &p, int64_t startTick, int64_t length,
                                  int sigNum, int sigDen, uint64_t salt)
{
    std::vector<Note> out;

    if (length <= 0 || sigNum <= 0 || sigDen <= 0)
        return out;

    const int style { drummer.style };
    const bool brushes { drummer.brushes };
    const int64_t step { Ppq / 4 };                                   // A sixteenth
    const int steps { std::max(1, sigNum * 16 / sigDen) };            // Per bar
    const int64_t barTicks { int64_t(steps) * step };
    const int stepsPerBeat { sigDen == 8 ? 2 : 4 };
    const int beats { std::max(1, steps / stepsPerBeat) };
    startTick = ((startTick % barTicks) + barTicks) % barTicks;
    const int bars { int((startTick + length + barTicks - 1) / barTicks) };

    auto on = [&p](KitPiece k) { return p.pieceOn[int(k)]; };
    auto pat = [&p](KitPiece k) { return std::clamp(p.pattern[int(k)], 0, KitPiecePatterns(k) - 1); };

    const float loud { std::clamp(p.loudness, 0.f, 1.f) };
    const float cx { std::clamp(p.complexity, 0.f, 1.f) };
    const int base { int(40.f + loud * 78.f) };    // A normal hit's velocity
    const bool sideStick { (style == BalladStyle && loud < 0.5f) || style == BossaStyle };
    const bool jazz { style == JazzStyle };
    const bool half { p.halfTime };

    std::vector<Hit> hits;
    bool fillBefore { false };
    int crashSide { 0 };

    for (int bar = 0; bar < bars; bar++)
    {
        Random rnd { (uint64_t(p.seed) << 32) ^ salt ^ (uint64_t(bar) * 0x51ED27ull) ^ uint64_t(style) * 977u };
        const int64_t at { int64_t(bar) * barTicks };
        const bool lastBar { bar == bars - 1 };

        /* A fill at the end of a phrase (every 4 bars, or 8 with few fills) and of the region */
        const int phrase { p.fills < 0.3f ? 8 : 4 };
        const bool phraseEnd { (bar + 1) % phrase == 0 || lastBar };
        int fillSteps { 0 };

        if (p.fills > 0.02f && bars > 1 && (phraseEnd ? rnd.chance(0.35f + p.fills * 0.65f) : rnd.chance(std::max(0.f, p.fills - 0.65f) * 0.6f)))
        {
            const int fillBeats { std::clamp(1 + int(std::round(p.fills * 3.f * rnd.range(0.4f, 1.f))), 1, beats) };
            fillSteps = fillBeats * stepsPerBeat;
        }

        const int fillFrom { steps - fillSteps };

        /* The groove: kick and snare from the pattern (and the XY pad's complexity), varying a little */
        const auto &grooves { Grooves(style) };
        int level { std::clamp(pat(KitPiece::KickSnare) + int(std::round((cx - 0.5f) * 2.5f)), 0, 4) };

        if (rnd.chance(cx * 0.35f))
            level = std::clamp(level + (rnd.chance(0.5f) ? 1 : -1), 0, 4);

        const Groove &g { grooves[size_t(level)] };

        for (int s = 0; s < steps && s < fillFrom; s++)
        {
            const int s16 { s % 16 };
            const int64_t t { at + s * step };
            const bool downbeat { s % stepsPerBeat == 0 };

            if (on(KitPiece::KickSnare))
            {
                bool kick { g.kick[s16] == 'x' };
                bool snare { g.snare[s16] == 'x' };

                if (half && !jazz && style != BossaStyle)
                {
                    // Half time: the backbeat on 3, a lighter kick
                    snare = steps == 16 ? s == 8 : (s == steps / 2 && s % stepsPerBeat == 0);
                    kick = kick && (s < 8 ? true : s16 % 4 == 0 && rnd.chance(0.5f)) && s != 8;
                }

                if (steps != 16)
                {
                    // Other meters: kick on one (and the middle), snare on the beats between
                    kick = s == 0 || (beats >= 4 && s == (beats / 2) * stepsPerBeat) || (kick && downbeat && rnd.chance(cx * 0.5f));
                    snare = downbeat && s != 0 && !(beats >= 4 && s == (beats / 2) * stepsPerBeat) && (beats != 3 || s / stepsPerBeat == 2 || rnd.chance(cx * 0.5f));
                }

                if (kick)
                {
                    const int v { jazz ? int(20 + loud * 25) : base + (downbeat ? 4 : -6) };
                    hits.push_back({ t, Kick, v + int(rnd.range(-4.f, 4.f)) });
                }

                if (snare)
                {
                    if (brushes)
                        hits.push_back({ t, BrushSnare, base + int(rnd.range(-5.f, 5.f)) });
                    else if (sideStick)
                        hits.push_back({ t, SideStick, base + 10 + int(rnd.range(-5.f, 5.f)) });
                    else if (jazz)
                        hits.push_back({ t, Snare, int(base * 0.6f) + int(rnd.range(-8.f, 8.f)) });
                    else
                        hits.push_back({ t, Snare, base + 10 + int(rnd.range(-4.f, 4.f)) });
                }
                else if (!brushes && !sideStick && !jazz && (style == FunkStyle || style == SoulStyle || cx > 0.5f) && !downbeat &&
                         rnd.chance(p.ghostNotes * (0.15f + cx * 0.45f) * (style == FunkStyle || style == SoulStyle ? 1.4f : 0.6f)))
                {
                    // A ghost note: next to the backbeats mostly
                    hits.push_back({ t, Snare, int(14 + p.ghostNotes * 30.f + rnd.range(-4.f, 4.f)) });
                }
            }

            /* The hi-hat (or the ride): the time */
            const bool hat { on(KitPiece::HiHat) }, ride { on(KitPiece::Ride) };
            const bool rideKeeps { ride }; // The ride on: it keeps the time, the hi-hat goes to the foot

            if (brushes && s % (stepsPerBeat * 2) == 0 && on(KitPiece::KickSnare) && !rideKeeps)
            {
                // The swirl, a half bar long
                hits.push_back({ t, BrushSwirl, int(base * 0.55f), Ppq * 2 - Ppq / 8, false, true });
            }

            if (rideKeeps)
            {
                const int rp { pat(KitPiece::Ride) };
                bool play { false };
                uint8_t key { brushes ? uint8_t(BrushRide) : uint8_t(Ride) };
                int v { base - 6 };

                switch (rp)
                {
                case 0: play = downbeat; break;
                case 1: play = s % 2 == 0; v -= s % 4 == 2 ? 10 : 0; break;
                case 2: play = s % 2 == 0; if (downbeat && !brushes && rnd.chance(0.6f)) key = RideBell; break;
                default:
                    // Jazz: ding, ding-a ding, ding-a (the "a" swung to the triplet)
                    play = downbeat || (s % stepsPerBeat == 2 && (s / stepsPerBeat) % 2 == 1);
                    v = downbeat && (s / stepsPerBeat) % 2 == 1 ? base : base - 10;
                    break;
                }

                if (play)
                    hits.push_back({ t, key, v + int(rnd.range(-5.f, 5.f)), Ppq / 4, false, true });
            }

            if (hat && !rideKeeps)
            {
                int hp { pat(KitPiece::HiHat) };

                if (cx > 0.8f && hp == 2 && rnd.chance(0.4f))
                    hp = 4;

                bool play { false };

                switch (hp)
                {
                case 0: play = downbeat; break;                     // The pedal, on the beat
                case 1: play = downbeat; break;
                case 2: case 3: play = s % 2 == 0; break;
                default: play = true; break;
                }

                if (play)
                {
                    uint8_t key { brushes ? uint8_t(BrushHat) : hp == 0 ? uint8_t(HatPedal) : uint8_t(HatClosed) };
                    int v { downbeat ? base - 4 : s % 2 == 0 ? base - 18 : base - 28 };
                    int64_t len { Ppq / 8 };

                    // Open (or half open) on the upbeats, more so the more open they're asked to be
                    if (!brushes && hp >= 2 && s % 4 == 2)
                    {
                        const bool lastUp { s == steps - 2 };
                        if ((hp == 3 && lastUp && rnd.chance(0.4f + p.hiHatOpen * 0.6f)) || rnd.chance(std::max(0.f, p.hiHatOpen - 0.45f) * 1.2f))
                        {
                            key = p.hiHatOpen > 0.75f && !lastUp ? uint8_t(HatSemi) : uint8_t(HatOpen);
                            v += 8;
                            len = Ppq / 2;
                        }
                    }

                    hits.push_back({ t, key, v + int(rnd.range(-5.f, 5.f)), len, false, true });
                }
            }

            // The ride keeping time: the hi-hat's foot on 2 and 4 (jazz, brushes)
            if (rideKeeps && hat && downbeat && (s / stepsPerBeat) % 2 == 1)
                hits.push_back({ t, HatPedal, base - 10 + int(rnd.range(-4.f, 4.f)) });

            /* Toms in the groove */
            if (on(KitPiece::Toms) && !brushes)
            {
                const int tp { pat(KitPiece::Toms) };

                if (tp == 2 && s % 2 == 0)
                    hits.push_back({ t, Tom3, (downbeat ? base - 2 : base - 14) + int(rnd.range(-5.f, 5.f)) });
                else if (tp == 1 && s == steps - stepsPerBeat && rnd.chance(0.25f + cx * 0.4f))
                    hits.push_back({ t, Tom3, base - 4 + int(rnd.range(-5.f, 5.f)) });
            }

            // Jazz comping: snare and kick on the triplet upbeats, now and then
            if (jazz && on(KitPiece::KickSnare) && s % stepsPerBeat == 2 && rnd.chance(cx * 0.3f))
                hits.push_back({ t, rnd.chance(0.7f) ? uint8_t(Snare) : uint8_t(Kick), int(base * 0.5f + rnd.range(-6.f, 6.f)) });
        }

        /* A crash on one after a fill (and at the start, and on phrases with the busier patterns) */
        if (on(KitPiece::Cymbals))
        {
            const int cp { pat(KitPiece::Cymbals) };
            const bool crash { fillBefore || (bar == 0 && startTick == 0 && cp >= 1) || (cp >= 1 && bar % 4 == 0 && bar > 0 && rnd.chance(0.3f * cp)) ||
                               (cp >= 2 && bar % 2 == 0 && rnd.chance(0.3f)) };

            if (crash && fillFrom > 0)
            {
                const uint8_t key { brushes ? uint8_t(60) : (crashSide++ % 2 ? uint8_t(Crash2) : uint8_t(Crash1)) };
                hits.push_back({ at, key, std::min(127, base + 12), Ppq });

                if (on(KitPiece::KickSnare) && fillBefore)
                    hits.push_back({ at, Kick, base + 6 });
            }
        }

        /* The fill */
        fillBefore = fillSteps > 0;

        if (fillSteps > 0)
        {
            const bool sixteenths { cx > 0.35f && !(loud < 0.3f) };
            const int every { sixteenths ? 1 : 2 };
            const int notes { fillSteps / every };
            const int shape { rnd.below(4) };
            const bool toms { on(KitPiece::Toms) };
            const uint8_t snareKey { brushes ? uint8_t(BrushSnare) : uint8_t(Snare) };
            const uint8_t tomKeys[3] { brushes ? uint8_t(BrushTom1) : uint8_t(Tom1), brushes ? uint8_t(BrushTom2) : uint8_t(Tom2),
                                       brushes ? uint8_t(BrushTom3) : uint8_t(Tom3) };

            for (int n = 0; n < notes; n++)
            {
                const int s { fillFrom + n * every };
                const float progress { notes > 1 ? float(n) / float(notes - 1) : 1.f };
                uint8_t key { snareKey };

                if (toms)
                    switch (shape)
                    {
                    case 0: // Snare, then down the toms
                        if (progress >= 0.4f)
                            key = tomKeys[std::min(2, int((progress - 0.4f) / 0.6f * 3.f))];
                        break;
                    case 1: // Down the toms all the way
                        key = tomKeys[std::min(2, int(progress * 3.f))];
                        break;
                    case 2: // Snare and floor tom answering
                        key = n % 2 ? tomKeys[2] : snareKey;
                        break;
                    default: // Snare roll
                        break;
                    }

                const int v { int(base - 14 + progress * 24.f + rnd.range(-4.f, 4.f)) };
                hits.push_back({ at + s * step, key, v, Ppq / 8, true });

                // Kick under the fill's beats
                if (on(KitPiece::KickSnare) && s % stepsPerBeat == 0 && cx > 0.3f && rnd.chance(0.6f))
                    hits.push_back({ at + s * step, Kick, base - 2, Ppq / 8, true });
            }
        }
    }

    /* Swing, feel and a human touch */
    const float swing { std::clamp(p.swing, 0.f, 1.f) };

    for (Hit &h : hits)
    {
        Random rnd { h.tick * 31 + h.key + (uint64_t(p.seed) << 20) + salt };
        const int64_t inBeat { ((h.tick % Ppq) + Ppq) % Ppq };
        int64_t shift { 0 };

        // The 8ths' upbeat goes toward the triplet (+Ppq/6); with 16ths, every second 16th
        if (!p.swing16 && inBeat == Ppq / 2)
            shift += int64_t(std::lround(swing * Ppq / 6.0));
        else if (!p.swing16 && (inBeat == Ppq / 4 || inBeat == Ppq * 3 / 4))
            shift += int64_t(std::lround(swing * Ppq / 12.0));
        else if (p.swing16 && (inBeat == Ppq / 4 || inBeat == Ppq * 3 / 4))
            shift += int64_t(std::lround(swing * Ppq / 12.0));

        // Feel: ahead of (push) or behind (pull) the beat, the hands more than the kick
        const float feel { std::clamp(p.feel, -1.f, 1.f) };
        shift -= int64_t(std::lround(feel * (h.key == Kick ? 10.0 : 22.0)));

        // Not a machine: a few ticks either way, a little velocity
        shift += int64_t(rnd.range(-5.f, 5.f));
        h.tick = std::max<int64_t>(0, h.tick + shift);
        h.velocity = Clamp(h.velocity + int(rnd.range(-3.f, 3.f)));
    }

    // Into the region: from its content start, inside it
    for (const Hit &h : hits)
    {
        const int64_t start { h.tick - startTick };

        if (start < 0 || start >= length)
            continue;

        Note n;
        n.start = start;
        n.length = std::max<int64_t>(1, std::min(h.length, length - start));
        n.pitch = h.key;
        n.velocity = uint8_t(Clamp(h.velocity));
        n.fill = h.fill;
        out.push_back(n);
    }

    std::stable_sort(out.begin(), out.end(), [](const Note &a, const Note &b){ return a.start < b.start; });
    return out;
}

}
