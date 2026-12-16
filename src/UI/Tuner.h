#ifndef LV_TUNER_H
#define LV_TUNER_H

#include <UI/PluginWindows.h>
#include <UI/Session.h>
#include <CZ/AK/Nodes/AKCanvas.h>
#include <vector>

namespace LV
{

/**
 * @brief The pitch of a short piece of audio (YIN): its frequency in Hz, 0 if it has none (silence,
 *        noise, chords). Meant for the Tuner: a single string or voice.
 *
 * @param samples  Mono audio, oldest first
 * @param rate     Its sample rate
 * @param level    Set to its RMS (linear)
 */
double DetectPitch(const float *samples, int frames, double rate, float *level = nullptr) noexcept;

/// A frequency as the nearest note of the equal tempered scale around @p reference (A4): its MIDI
/// number and how far from it, in cents (−50 … 50).
void NearestNote(double hz, double reference, int &midi, double &cents) noexcept;

/**
 * @brief Logic's Tuner: the Graphic Tuning display (an arc of cents, in tune at 12 o'clock,
 *        flat to the left and sharp to the right), the Keynote display (the nearest note, green
 *        when tuned and orange when not), the Tune Deviation display in cents, and under them
 *        Mute and Reference Tuning (A = 440 Hz, dragged from 410 to 470 in tenths).
 *
 *          ♭   -50  -40 … 0 … +40  +50   ♯
 *                  ╲ ╲ ╲ ┃ ╱ ╱ ╱
 *                        A 4
 *                     +3.2 cents
 * [ (Mute) ]    Audio 1 · Input 1     [ Reference Tuning: 440.0 Hz ]
 *
 * It listens to the selected audio track's input (see Session::setTunerShown()).
 */
class TunerView final : public CZ::AKCanvas
{
public:
    TunerView(Session &session, CZ::AKNode *parent) noexcept;

    /// Reads what the input brought since the last call and finds its pitch.
    void analyze() noexcept;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;
    void pointerScrollEvent(const CZ::CZPointerScrollEvent &e) override;

private:
    struct Rects { SkRect mute, reference; };
    Rects rects(const SkSize &size) const noexcept;
    void setReference(double hz) noexcept;

    Session &m_session;
    std::vector<float> m_buffer;
    uint64_t m_lastMs { 0 }, m_heardMs { 0 };
    bool m_signal { false };
    int m_note { -1 };          ///< MIDI, -1: none yet
    double m_cents { 0.0 };     ///< Smoothed
    double m_hz { 0.0 };
    float m_level { 0.f };
    bool m_dragging { false };
    float m_dragY { 0.f };
    double m_dragFrom { 440.0 };
};

/// The Tuner's window (the control bar's tuning fork; Logic's Tuner utility window).
class TunerWindow final : public ToolWindow
{
public:
    explicit TunerWindow(Session &session) noexcept;
    void open() noexcept;

protected:
    void keyboardKeyEvent(const CZ::CZKeyboardKeyEvent &e) override;

private:
    void updateTitle() noexcept;
    Session &m_session;
    TunerView m_view;
};

}

#endif
