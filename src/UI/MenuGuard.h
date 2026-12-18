#ifndef LV_MENUGUARD_H
#define LV_MENUGUARD_H

#include <CZ/Core/CZObject.h>
#include <CZ/Core/CZTime.h>
#include <CZ/Marco/Roles/MMenu.h>
#include <CZ/skia/core/SkRect.h>

namespace LV
{

/**
 * @brief Pressing what opened a menu (a popup button, a slot) while the menu is shown closes it,
 *        instead of opening it again.
 *
 * The press reaches the button while the menu is still shown (the window closes its popups after
 * the press), or right after the compositor dismissed it: either way it's the same rect within a
 * moment, and it's not opened again.
 */
class MenuGuard final : public CZ::CZObject
{
public:
    explicit MenuGuard(CZ::MMenu &menu) noexcept : m_menu(menu)
    {
        menu.onClose.subscribe(this, [this](const CZ::CZCloseEvent&){ m_closedMs = CZ::CZTime::Ms(); });
    }

    /// Whether the menu should open below @p rect (the window's coordinates). False: the press only closes it.
    bool open(const SkIRect &rect) noexcept
    {
        const bool again { !rect.isEmpty() && rect == m_rect &&
                           (m_menu.mapped() || CZ::CZTime::Ms() - m_closedMs < 300) };

        if (again)
        {
            m_rect.setEmpty(); // A third press opens it
            m_menu.setMapped(false);
            return false;
        }

        m_rect = rect;
        return true;
    }

    /// The next one opens wherever it is (e.g. a menu opened from another one, where that one was).
    void forget() noexcept { m_rect.setEmpty(); }

private:
    CZ::MMenu &m_menu;
    SkIRect m_rect { SkIRect::MakeEmpty() };
    uint32_t m_closedMs { 0 };
};

}

#endif
