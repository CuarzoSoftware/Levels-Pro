#ifndef LV_SESSION_H
#define LV_SESSION_H

#include <Audio/Engine.h>
#include <Model/Project.h>
#include <CZ/Core/CZObject.h>
#include <CZ/Core/CZSignal.h>
#include <CZ/Core/CZTimer.h>
#include <CZ/skia/core/SkRect.h>
#include <functional>
#include <string>
#include <unordered_map>

namespace CZ { class CZInputEvent; }

namespace LV
{

/// What a meter shows for a channel: levels falling at a steady rate, peaks held for a moment.
struct Level
{
    float db[2] { -120.f, -120.f };
    float hold[2] { -120.f, -120.f };
    float holdAge[2] { 0.f, 0.f };
    float maxDb { -120.f }; ///< The highest peak since it was last cleared (the peak box of a strip)

    void feed(ChannelParams &params, float dt) noexcept;
};

/**
 * @brief What every view shares: the project, the engine playing it, the transport, the zoom and
 *        scroll of the Tracks area, and the meters' levels.
 *
 * Views change the project or the view state here and listen to the signals: none of them knows
 * about the others.
 */
class Session final : public CZ::CZObject
{
public:
    Session() noexcept;
    ~Session() noexcept;

    Project project;
    Engine engine;

    /* ---------------------------------------- Transport ---------------------------------------- */

    bool playing() const noexcept { return engine.playing(); }
    void play() noexcept;
    void stop() noexcept;
    void togglePlay() noexcept { playing() ? stop() : play(); }
    int64_t playhead() const noexcept { return engine.position(); }
    void locate(int64_t frame) noexcept;

    /// While a bounce renders, the engine plays nothing: a plug-in can only be rendered by one
    /// thread at a time. Turning it off gives the project back to the engine.
    void setBouncing(bool bouncing) noexcept;
    bool bouncing() const noexcept { return m_bouncing; }

    /// Stop: once stops, twice goes back to the start (or the cycle's start).
    void stopOrReturn() noexcept;

    /* ------------------------------------- Tracks area view ------------------------------------ */

    double pxPerSecond { 24.0 };
    double scrollX { 0.0 }, scrollY { 0.0 }; ///< In points
    bool snap { true };

    double frameToX(int64_t frame) const noexcept { return double(frame) / project.sampleRate() * pxPerSecond - scrollX; }
    int64_t xToFrame(double x) const noexcept { return int64_t(std::llround((x + scrollX) / pxPerSecond * project.sampleRate())); }

    /// Zooms keeping what's at @p anchorX (a point of the workspace) where it is.
    void setZoom(double pxPerSecond, double anchorX) noexcept;
    void setScroll(double x, double y) noexcept;

    /// Frames between the grid lines at the current zoom: sixteenths, beats, bars or groups of bars.
    double gridStep() const noexcept;

    /// @p frame moved to the closest grid line, if snapping is on (and Ctrl isn't held).
    int64_t snapFrame(int64_t frame) const noexcept;

    /* ------------------------------------------ Meters ----------------------------------------- */

    Level &level(const std::shared_ptr<ChannelParams> &params) noexcept { return m_levels[params.get()]; }

    /* ----------------------------------------- Signals ----------------------------------------- */

    CZ::CZSignal<> onViewChanged;       ///< Zoom, scroll or snap
    CZ::CZSignal<> onTransportChanged;  ///< Playing or stopped
    CZ::CZSignal<> onTick;              ///< Every frame of the interface: playhead and meters moved
    CZ::CZSignal<> onGrab;             ///< The timeline was pressed: what's gliding should stop
    CZ::CZSignal<> onEndEditing;        ///< Text fields being edited should finish (the user clicked elsewhere)

    /// Something a view can't do by itself (open a dialog, show a menu): the window does it.
    /// "import", "new-track", "track-menu", "region-menu", "workspace-menu", "toggle-mixer",
    /// and about the insert pluginTarget: "plugin-add", "plugin-open", "plugin-menu".
    std::function<void(const std::string &command, const CZ::CZInputEvent *event)> request;

    /// The insert a plug-in request is about: a channel (0: the output) and one of its slots (0: a new one).
    struct { uint64_t trackId { 0 }, slotId { 0 }; } pluginTarget;

    /// The slot an "io-menu" request is about: a channel's input or output.
    struct { uint64_t trackId { 0 }; bool input { false }; } ioTarget;

    /// The send a "send-menu" request is about (sendId 0: a new one, from the empty slot).
    struct { uint64_t trackId { 0 }, sendId { 0 }; } sendTarget;

    /// The send clicked on (toggled on): the Inspector shows the aux it feeds at the right of the
    /// track, instead of where the track's output goes. Only while its track is the selected one.
    bool shownSend(uint64_t trackId, uint64_t sendId) const noexcept
    {
        return sendId != 0 && m_shownSend.trackId == trackId && m_shownSend.sendId == sendId && project.selectedTrackId() == trackId;
    }

    /// The aux the shown send feeds, if any: 0 when none is shown (or its bus has no aux).
    uint64_t shownSendAux() noexcept;

    /// Shows the send in the Inspector, or stops showing it if it was (sendId 0: none).
    void toggleShownSend(uint64_t trackId, uint64_t sendId) noexcept;
    CZ::CZSignal<> onShownSendChanged;

    /// Where the next menu requested opens: below this rect (in the window's scene, global
    /// coordinates). Empty: at the pointer. Menus opened by a left press go below what was clicked,
    /// so the release doesn't land on an item.
    SkIRect menuBelow { SkIRect::MakeEmpty() };

    void ask(const std::string &command, const CZ::CZInputEvent *event = nullptr) { if (request) request(command, event); }

private:
    void tick() noexcept;
    void publish() noexcept;
    struct { uint64_t trackId { 0 }, sendId { 0 }; } m_shownSend;
    CZ::CZTimer m_timer;
    std::unordered_map<ChannelParams*, Level> m_levels;
    uint64_t m_lastTickUs { 0 };
    bool m_wasPlaying { false };
    bool m_bouncing { false };
};

}

#endif
