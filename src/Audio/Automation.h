#ifndef LV_AUTOMATION_H
#define LV_AUTOMATION_H

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace LV
{

/**
 * @file
 * Track automation, like Logic's: each channel keeps lanes of points, one per parameter it moves
 * (volume, pan, mute, a send's level, a plug-in's parameter). Between two points the value goes in
 * a line (bent into a curve if the segment is), before the first one it's the first one's and after
 * the last one the last one's. Mute and stepped plug-in parameters jump instead.
 *
 * Values are kept normalized (0 … 1) as the lanes draw them: volume and send levels as fader
 * travel (DbToFader()), pan from left to right, mute off or on, plug-in parameters from their
 * minimum to their maximum. A straight line on screen is what's heard.
 */

/// How a channel's automation plays and records (its mode, like Logic's).
enum class AutoMode : uint8_t
{
    Off,   ///< Ignored (kept): the controls are as they're set
    Read,  ///< Played: the controls follow it
    Touch, ///< Played; a control held while playing writes over it, and goes back to it when let go
    Latch, ///< Like Touch, but a control let go keeps writing its last value until the transport stops
    Write  ///< Played over: what's there is replaced as the playhead passes, by the controls' values
};

const char *AutoModeName(AutoMode mode) noexcept;

/// Whether a mode records what the controls do while playing.
inline bool AutoModeWrites(AutoMode mode) noexcept { return mode == AutoMode::Touch || mode == AutoMode::Latch || mode == AutoMode::Write; }

/// What a lane moves.
struct AutoTarget
{
    enum class Kind : uint8_t { Volume, Pan, Mute, Send, Plugin };
    Kind kind { Kind::Volume };
    uint64_t id { 0 };    ///< Send: the send's id. Plugin: the insert's slot id (0: the instrument)
    uint32_t param { 0 }; ///< Plugin: the CLAP parameter id

    bool operator==(const AutoTarget &) const = default;
};

/// A point of a lane.
struct AutoPoint
{
    int64_t frame { 0 };  ///< On the timeline
    float value { 0.f };  ///< Normalized (0 … 1)
    float curve { 0.f };  ///< How the segment to the next point bends (-1 … 1, 0: a line)
    bool selected { false };
    bool step { false };  ///< The segment to the next point holds this value, then jumps (the Automation Curve tool, Option-click)
};

/**
 * @brief What a lane shares with the audio thread while it plays (like ChannelParams).
 *
 * The main thread sets @p touched while the user holds the control the lane moves in a writing mode
 * (or it's latched): the audio thread then leaves the control as the user sets it. The audio thread
 * writes @p value: what the lane is playing now (the controls show it).
 */
struct AutoLive
{
    std::atomic<bool> touched { false };
    std::atomic<float> value { -1.f };  ///< Normalized; -1 until played

    // Rendering thread only
    float rtSent { -1.f }; ///< Plug-in parameters: the value sent last (sent again only if it changes)
};

/// A lane: the points of one parameter of a channel, sorted by frame.
struct AutoLane
{
    AutoTarget target;
    std::vector<AutoPoint> points;
    bool off { false }; ///< Turned off in the track header (its On/Off button): kept and drawn gray, not played
    std::shared_ptr<AutoLive> live { std::make_shared<AutoLive>() };
};

/// How a segment from @p a to @p b, @p t of the way (0 … 1), bends with @p curve.
float AutoBend(float t, float curve) noexcept;

/**
 * @brief The value of @p points at @p frame (normalized), or -1 if there are none.
 * @param stepped Holds each point's value until the next one (mute, stepped parameters).
 * @param hint    Where to start looking (the index found last time), updated: playing goes forward.
 */
float AutoValueAt(const std::vector<AutoPoint> &points, int64_t frame, bool stepped, size_t *hint = nullptr) noexcept;

}

#endif
