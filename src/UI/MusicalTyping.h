#ifndef LV_MUSICALTYPING_H
#define LV_MUSICALTYPING_H

#include <UI/PluginWindows.h>
#include <bitset>
#include <map>

namespace LV
{

/**
 * @brief Logic's Musical Typing window: the computer's keyboard as a piano (Musical Typing) or an
 *        on screen piano keyboard to click (Keyboard), switched with the two buttons at its top
 *        left. Over both, the range played on a whole piano.
 *
 * Musical Typing:
 * [ [kbd|abc]          <  [|||||[=====]|||||||]  >                  ]
 * [ pitch bend [1][2]   modulation [3][4][5][6][7][8]               ]
 * [ sustain   [W][E]   [T][Y][U]   [O][P]                           ]
 * [  tab    [A][S][D][F][G][H][J][K][L][;][']                       ]
 * [         Octave: C3  [Z][X]   [C][V]  Velocity: 98               ]
 *
 * Keyboard:
 * [ [kbd|abc]             [|||||[=========]|||||]                   ]
 * [ ◀ |█|█| |█|█|█| |█|█| |█|█|█| |█|█| |█|█|█| ▶                   ]
 *
 * What's played goes through the engine like a MIDI keyboard's (Session::sendMidi()): it plays
 * the selected instrument track (and those with I on) and is recorded while recording. The
 * computer's keys play in both modes; clicks lower on a key play it louder, as in Logic.
 */
class TypingView final : public CZ::AKCanvas
{
public:
    enum class Mode { Keyboard, Typing };

    TypingView(Session &session, CZ::AKNode *parent) noexcept;

    /// A key of the computer's keyboard pressed or released: true if Musical Typing used it.
    bool key(uint32_t code, bool pressed) noexcept;

    /// Lets go of everything played: notes, sustain, the wheels (the window closed).
    void releaseAll() noexcept;

    void setMode(Mode mode) noexcept;
    Mode mode() const noexcept { return m_mode; }

    int octave { 3 };       ///< Musical Typing: the octave A plays the C of (Logic's numbering: C3 is MIDI 60)
    int velocity { 98 };    ///< Musical Typing's

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;

private:
    struct KeyRect { SkRect rect; int note; bool black; const char *label; };

    int baseNote() const noexcept { return (octave + 2) * 12; }

    /// The notes shown, lowest and highest, of the mode shown.
    int rangeLow() const noexcept;
    int rangeHigh() const noexcept;

    /// Moves the range so it starts at (the C of) @p note's octave.
    void setRangeLow(int note) noexcept;

    /// Octaves the Keyboard shows (as many as fit).
    int keyboardOctaves() const noexcept;

    SkRect strip() const noexcept;   // The overview
    SkRect modeButton(Mode mode) const noexcept;
    SkRect wheelKey(int index) const noexcept; // Musical Typing: 1 … 8
    std::vector<KeyRect> keyRects() const;     // Of the mode shown
    const KeyRect *keyAt(SkPoint p, const std::vector<KeyRect> &keys) const noexcept;

    void noteOn(int note, int velocity) noexcept;
    void noteOff(int note) noexcept;
    void setSustain(bool on) noexcept;
    void setBend(int bend) noexcept;        // -1, 0, 1
    void setModulation(int value) noexcept; // 0 … 127
    void playClicked(int note, float y, const SkRect &key) noexcept;

    void drawTyping(SkCanvas &c, const SkSize &s);
    void drawKeyboard(SkCanvas &c, const SkSize &s);

    Session &m_session;
    Mode m_mode { Mode::Typing };
    int m_keyboardLow { 48 };          // Keyboard: its lowest key (a C)
    std::map<uint32_t, int> m_held;    // Computer key → the note it plays
    std::bitset<128> m_down;           // Notes this window holds
    bool m_sustain { false };
    int m_bend { 0 }, m_modulation { 0 };
    int m_clicked { -1 };              // The note a click holds (glissando: the one under the pointer)
    bool m_draggingRange { false };
    float m_rangeGrab { 0.f };         // Where the range was grabbed, in white keys from its start
};

/// The Musical Typing window (⌃K).
class MusicalTyping final : public ToolWindow
{
public:
    explicit MusicalTyping(Session &session) noexcept;

    /// The main window's keys go here first while it's shown. True if it used the key.
    bool key(uint32_t code, bool pressed) noexcept;

    /// Lets go of everything it plays (a window lost the keyboard: the releases won't come).
    void releaseAll() noexcept { m_view.releaseAll(); }

    /// The keys it doesn't play while it has the keyboard (Space, R, ⌃ shortcuts…): the app's commands.
    std::function<void(const CZ::CZKeyboardKeyEvent&)> onOtherKey;

protected:
    void keyboardKeyEvent(const CZ::CZKeyboardKeyEvent &e) override;

private:
    TypingView m_view;
};

}

#endif
