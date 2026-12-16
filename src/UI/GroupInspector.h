#ifndef LV_GROUPINSPECTOR_H
#define LV_GROUPINSPECTOR_H

#include <UI/Session.h>
#include <CZ/AK/Nodes/AKCanvas.h>
#include <CZ/AK/Nodes/AKTextInput.h>
#include <string>
#include <vector>

namespace LV
{

/**
 * @brief Logic's Group Settings, in the Inspector below the Region inspector: shown while the
 *        selected track is in a Mixer group (or one was opened from a channel strip's Group slot).
 *
 * Its title shows the group's number and name; a click on it folds it. Its rows: Groups Active (for
 * all of them, ⇧G), the group's On and Name (a click edits it), then what it links: Editing
 * (Selection), Automation Mode, Volume, Mute, Pan, Solo, Record and Sends.
 */
class GroupInspector final : public CZ::AKCanvas
{
public:
    GroupInspector(Session &session, CZ::AKNode *parent) noexcept;

protected:
    void draw(SkCanvas &c, const SkSize &size) override;
    void pointerButtonEvent(const CZ::CZPointerButtonEvent &e) override;

private:
    struct Row
    {
        std::string label;
        bool Group::*setting { nullptr }; ///< Null: Groups Active, or the Name (a text)
        bool name { false };
        bool heading { false };            ///< "Settings": just a label
    };

    void rebuild() noexcept;
    const Group *shown() const noexcept;
    int rowAt(float y) const noexcept;
    void endRename(bool apply) noexcept;

    Session &m_session;
    std::vector<Row> m_rows;
    bool m_open { true };
    int m_renaming { 0 };
    CZ::AKTextInput m_name { "", this };
};

}

#endif
