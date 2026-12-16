#ifndef LV_CONTROLBAR_H
#define LV_CONTROLBAR_H

#include <UI/Session.h>
#include <UI/Widgets/Controls.h>
#include <CZ/AK/Nodes/AKContainer.h>
#include <CZ/AK/Nodes/AKRoundSolidColor.h>
#include <CZ/AK/Nodes/AKSolidColor.h>

#include <UI/QuickHelp.h>

namespace LV
{

/**
 * @brief The display at the center of the control bar: the playhead's position in bars, beats,
 *        divisions and ticks, the tempo and the time signature.
 *
 * [ 001  1  1  001 | 120.0 | 4/4 ]
 * [ BAR BEAT DIV TICK | TEMPO | TIME ]
 *
 * The tempo is dragged up and down (or scrolled; Shift: tenths), a double click sets it back to
 * 120. A click on the time signature goes through the common ones.
 */
class LCD final : public CZ::AKCanvas
{
public:
    LCD(Session &session, CZ::AKNode *parent) noexcept;

    /// Reads the playhead and the tempo again; redraws only if what's shown changed.
    void update() noexcept;

    /// What Quick Help says about the field under the pointer.
    HelpText help() const noexcept;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;
    void pointerScrollEvent(const CZ::CZPointerScrollEvent &e) override;

private:
    enum class Field { None, Position, Tempo, TempoMode, Signature };
    Field fieldAt(float x) const noexcept;

    /// The position's digits, over the LCD: the part redrawn while playing (the rest only when
    /// the tempo or the time signature change)
    class Digits final : public CZ::AKCanvas
    {
    public:
        explicit Digits(LCD &lcd) noexcept;
    protected:
        void draw(SkCanvas &c, const SkSize &size) override;
    private:
        LCD &m_lcd;
    };

    /// The position's numbers as shown ("001", "1", "1", "001")
    void texts(std::string out[4]) const;

    Session &m_session;
    int m_bar { 1 }, m_beat { 1 }, m_div { 1 }, m_tick { 1 };
    size_t m_barDigits { 3 }; // The captions sit under the numbers: they move when it gets wider
    double m_tempo { 120.0 }, m_dragTempo { 120.0 };
    int m_sigNum { 4 }, m_sigDen { 4 };
    int m_keyRoot { 0 };
    bool m_keyMinor { false };
    TempoMode m_tempoMode { TempoMode::Auto };
    float m_dragY { 0.f };
    bool m_draggingTempo { false };
    Digits m_digits { *this };
};

/**
 * @brief The control bar: the Mixer's button, the transport, the LCD and the master volume.
 *
 * [ (library)(inspector)(?)(toolbar) (mixer)    (<<)(>>)(stop)(play)(rec)(cycle)  [ LCD ] (tuner)(1234⌄)(metronome⌄)   (==master volume==o) (note pad) ]
 */
/**
 * @brief Logic's Varispeed, at the right of the LCD: the whole project played faster or slower
 *        (−50 % … +100 %), its value orange while it's on.
 *
 * [ VARISPEED ]
 * [  +5.0 %   ]
 *
 * A click turns it on or off; dragged up or down it changes the speed (Shift: finer) and turns it
 * on; a double click sets it back to 0. Its menu (right-click, or the label): Speed Only (the
 * pitch stays), Varispeed (Speed and Pitch, like a tape), Varispeed and MIDI.
 */
class VarispeedControl final : public CZ::AKCanvas
{
public:
    VarispeedControl(Session &session, CZ::AKNode *parent) noexcept;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;
    void pointerMoveEvent(const CZ::CZPointerMoveEvent &e) override;

private:
    void showMenu(const CZ::CZInputEvent *event);
    Session &m_session;
    bool m_pressed { false }, m_dragged { false };
    float m_pressY { 0.f }, m_from { 0.f };
};

class ControlBar final : public CZ::AKSolidColor
{
public:
    ControlBar(Session &session, CZ::AKNode *parent) noexcept;

    /// Lights the Mixer's button while the Mixer is shown.
    void setMixerShown(bool shown) noexcept { m_mixer.setOn(shown); }

    /// Lights the Editors' button while an editor (the Piano Roll) is shown.
    void setEditorShown(bool shown) noexcept { m_editors.setOn(shown); }

    /// Lights the buttons of the panels shown.
    void setPanelsShown(bool library, bool inspector, bool quickHelp, bool toolbar) noexcept;

    /// Lights the Note Pad's button while it's shown.
    void setNotePadShown(bool shown) noexcept { m_notePad.setOn(shown); }

private:
    void sync() noexcept;
    void syncRecord() noexcept;
    void showCountInMenu(const CZ::CZPointerButtonEvent &e) noexcept;
    void showMetronomeMenu(const CZ::CZPointerButtonEvent &e) noexcept;
    Session &m_session;

    CZ::AKContainer m_leftBox { YGFlexDirectionRow, false, this };
    CZ::AKRoundSolidColor m_panelsPlate;
    Button m_library { Button::Icon::Library, &m_panelsPlate };
    Button m_inspector { Button::Icon::Inspector, &m_panelsPlate };
    Button m_quickHelp { Button::Icon::QuickHelp, &m_panelsPlate };
    Button m_toolbar { Button::Icon::Toolbar, &m_panelsPlate };
    CZ::AKRoundSolidColor m_viewPlate;
    Button m_mixer { Button::Icon::Mixer, &m_viewPlate };
    Button m_editors { Button::Icon::Editors, &m_viewPlate };

    CZ::AKContainer m_center { YGFlexDirectionRow, false, this };
    CZ::AKRoundSolidColor m_transportPlate;
    Button m_rewind { Button::Icon::Rewind, &m_transportPlate };
    Button m_forward { Button::Icon::Forward, &m_transportPlate };
    Button m_stop { Button::Icon::Stop, &m_transportPlate };
    Button m_play { Button::Icon::Play, &m_transportPlate };
    Button m_record { Button::Icon::Record, &m_transportPlate };
    Button m_cycle { Button::Icon::Cycle, &m_transportPlate };
    LCD m_lcd { m_session, &m_center };
    CZ::AKRoundSolidColor m_modesPlate;
    Button m_tuner { Button::Icon::Tuner, &m_modesPlate };
    Button m_countIn { Button::Icon::CountIn, &m_modesPlate };
    Button m_metronome { Button::Icon::Metronome, &m_modesPlate };
    VarispeedControl m_varispeed { m_session, &m_center };

    CZ::AKContainer m_rightBox { YGFlexDirectionRow, false, this };
    VolumeSlider m_master { &m_rightBox };
    CZ::AKRoundSolidColor m_rightPlate; // Logic's buttons at the right end: the Note Pad's
    Button m_notePad { Button::Icon::NotePad, &m_rightPlate };
    CZ::AKSolidColor m_line { Theme::ControlBarLine, this };
};

}

#endif
