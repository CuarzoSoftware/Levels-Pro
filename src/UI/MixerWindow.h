#ifndef LV_MIXERWINDOW_H
#define LV_MIXERWINDOW_H

#include <UI/MixerView.h>
#include <UI/PluginWindows.h>
#include <functional>

namespace LV
{

/**
 * @brief The Mixer in a window of its own (Window › Mixer, ⌃2), like Logic's: the same strips as
 *        the one below the Tracks area, which can be shown at the same time (both stay in sync).
 *
 * The strips' menus open in this window (see menuAnchor), and the keys it doesn't use (Space, ⌃Z…)
 * run the main window's shortcuts.
 */
class MixerWindow final : public ToolWindow
{
public:
    explicit MixerWindow(Session &session) noexcept;

    /// Shows it (or brings it to the front) with the keyboard.
    void open() noexcept;

    /// Keys the window doesn't use itself: the main window's shortcuts.
    std::function<void(const CZ::CZKeyboardKeyEvent &e)> onOtherKey;

    MixerView mixer;

    /// Where the main window opens the menus the strips of this window ask for (see MainWindow::showItems())
    CZ::AKContainer menuAnchor { YGFlexDirectionRow, false, this };

protected:
    void keyboardKeyEvent(const CZ::CZKeyboardKeyEvent &e) override;

private:
    void updateMinSize() noexcept;
    Session &m_session;
};

}

#endif
