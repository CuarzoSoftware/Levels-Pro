#include <UI/MixerWindow.h>
#include <CZ/AK/Nodes/AKCoreTextEditor.h>
#include <CZ/Core/Events/CZKeyboardKeyEvent.h>
#include <linux/input-event-codes.h>
#include <cmath>

using namespace CZ;
using namespace LV::Theme;

namespace LV
{

static const SkRegion NoInput;

MixerWindow::MixerWindow(Session &session) noexcept :
    ToolWindow("Mixer", 1100, 640),
    mixer(session, &body),
    m_session(session)
{
    setKeyboardFocusable(true);

    // The window's title bar names it: no pane bar, and it takes the whole window
    mixer.setStandalone();

    menuAnchor.layout().setPositionType(YGPositionTypeAbsolute);
    menuAnchor.layout().setWidth(1.f);
    menuAnchor.layout().setHeight(1.f);
    menuAnchor.setInputRegion(&NoInput);

    // Its meters aren't updated while it's closed
    mixer.setVisible(false);
    onMappedChanged.subscribe(this, [this]{ mixer.setVisible(mapped()); });

    // Never shorter than its strips (more insert or send rows make them taller)
    updateMinSize();
    m_session.project.onChanged.subscribe(this, [this](uint32_t changes){
        if (changes & (Project::Structure | Project::Plugins | Project::Routing))
            updateMinSize();
    });
}

void MixerWindow::updateMinSize() noexcept
{
    const float strips { std::ceil(ChannelStrip::ContentHeight(m_session.project)) };
    setMinSize(SkISize::Make(480, int(TitleBarHeight + 1.f + strips)));
}

void MixerWindow::open() noexcept
{
    setMapped(true);
    setKeyboardFocus(true);
}

void MixerWindow::keyboardKeyEvent(const CZKeyboardKeyEvent &e)
{
    ToolWindow::keyboardKeyEvent(e);

    // Renaming a strip: the keys are the field's
    if (dynamic_cast<AKCoreTextEditor*>(scene().keyboardFocus()))
        return;

    if (onOtherKey)
        onOtherKey(e);
}

}
