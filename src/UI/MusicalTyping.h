#ifndef LV_MUSICALTYPING_H
#define LV_MUSICALTYPING_H

#include <UI/PluginWindows.h>
#include <bitset>
#include <map>

namespace LV
{

/**
 * @brief What Musical Typing shows, like Logic's: the range of the keyboard it plays (on a whole
 *        piano, with arrows to move it), the keys of the computer's keyboard as piano keys, the
 *        sustain key, the octave and the velocity.
 *
 * [                 <  [|||||[=====]|||||||]  >                 ]
 * [ sustain   [W][E]   [T][Y][U]   [O][P]                       ]
 * [  tab    [A][S][D][F][G][H][J][K][L][;][']                   ]
 * [         Octave: C3  [Z][X]   [C][V]  Velocity: 98           ]
 *
 * The keys can be clicked too.
 */
class TypingView final : public Canvas
{
public:
    TypingView(Session &session, CZ::AKNode *parent) noexcept;

    /// A key of the computer's keyboard pressed or released: true if Musical Typing used it.
    bool key(uint32_t code, bool pressed) noexcept;

    /// Lets go of everything played (the window closed).
    void releaseAll() noexcept;

    int octave { 3 };       ///< The octave A plays the C of (Logic's numbering: C3 is MIDI 60)
    int velocity { 98 };

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;

private:
    int baseNote() const noexcept { return (octave + 2) * 12; }
    void noteOn(int note) noexcept;
    void noteOff(int note) noexcept;
    void setSustain(bool on) noexcept;

    struct KeyRect { SkRect rect; int offset; bool black; const char *label; };
    std::vector<KeyRect> keyRects(const SkSize &size) const;

    Session &m_session;
    std::map<uint32_t, int> m_held;    // Computer key → the note it plays
    std::bitset<128> m_sustained;      // Released while sustain was held: they stop when it's released
    bool m_sustain { false }, m_tabDown { false };
    int m_clicked { -1 };              // The note a click holds
};

/// The Musical Typing window (⌘K).
class MusicalTyping final : public ToolWindow
{
public:
    explicit MusicalTyping(Session &session) noexcept;

    /// The main window's keys go here first while it's shown. True if it used the key.
    bool key(uint32_t code, bool pressed) noexcept;

protected:
    void keyboardKeyEvent(const CZ::CZKeyboardKeyEvent &e) override;

private:
    TypingView m_view;
};

}

#endif
