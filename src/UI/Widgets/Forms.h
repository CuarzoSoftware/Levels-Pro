#ifndef LV_FORMS_H
#define LV_FORMS_H

#include <UI/Theme.h>
#include <CZ/AK/Nodes/AKButton.h>
#include <CZ/AK/Nodes/AKCanvas.h>
#include <CZ/AK/Nodes/AKCheckBox.h>
#include <CZ/AK/Nodes/AKContainer.h>
#include <CZ/AK/Nodes/AKNumberField.h>
#include <CZ/AK/Nodes/AKPressable.h>
#include <CZ/AK/Nodes/AKSolidColor.h>
#include <CZ/AK/Nodes/AKText.h>
#include <CZ/Marco/Nodes/MPopUpButton.h>
#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <vector>

/**
 * @brief What the app's dialogs (Settings, Project Settings, Create New Track) are made of: Kay's
 *        controls, at Logic's sizes, in rows of a label and its controls.
 */
namespace LV::Forms
{

/// A text of a form: 12 points, or 11 and dimmer (a note).
class Label final : public CZ::AKText
{
public:
    enum class Kind { Normal, Note, Title, Value };
    Label(const std::string &text, Kind kind, CZ::AKNode *parent) noexcept;
};

/// [      Label:][control][control]…, the labels of a pane ending at the same place.
class Row final : public CZ::AKContainer
{
public:
    Row(const std::string &label, float labelWidth, CZ::AKNode *parent) noexcept;

private:
    CZ::AKContainer m_labelBox { YGFlexDirectionRow, false, this };
    Label m_label;

public:
    CZ::AKContainer controls { YGFlexDirectionRow, false, this };
};

/// What a pane of the toolbar shows: a column of rows, titles and notes.
class Pane final : public CZ::AKContainer
{
public:
    explicit Pane(CZ::AKNode *parent) noexcept;
};

class CheckBox final : public CZ::AKCheckBox
{
public:
    CheckBox(const std::string &label, CZ::AKNode *parent) noexcept;
};

class Button final : public CZ::AKButton
{
public:
    Button(const std::string &text, bool isDefault, CZ::AKNode *parent) noexcept;
};

/// Something to choose in a pop-up button: its value, not its index.
template<class T>
struct Choice
{
    std::string title;
    T value {};
    bool enabled { true };
    bool group { false };     ///< Apart from the ones before it
    std::string groupTitle {};
};

/// A pop-up button whose items stand for values.
template<class V>
class PopUp final : public CZ::MPopUpButton
{
public:
    PopUp(float width, CZ::AKNode *parent) noexcept : MPopUpButton({}, parent)
    {
        setBordered(true);
        label.setFontSize(12.f);
        layout().setWidth(width);
        layout().setHeight(24.f);
        onSelected.subscribe(this, [this](size_t index){
            // A copy: choosing it may change the choices
            if (const V value { m_values[index] }; onChoice)
                onChoice(value);
        });
    }

    void setChoices(const std::vector<Choice<V>> &choices, const V &current) noexcept
    {
        std::vector<std::string> titles;
        m_values.clear();

        for (const Choice<V> &choice : choices)
        {
            titles.push_back(choice.title);
            m_values.push_back(choice.value);
        }

        setItems(titles, None);

        for (size_t i = 0; i < choices.size(); i++)
        {
            setItemEnabled(i, choices[i].enabled);

            if (choices[i].group)
                startGroup(i, choices[i].groupTitle);
        }

        setCurrent(current);
    }

    void setCurrent(const V &value) noexcept
    {
        const auto it { std::find(m_values.begin(), m_values.end(), value) };
        setSelectedIndex(it == m_values.end() ? None : size_t(it - m_values.begin()));
    }

    std::function<void(const V &value)> onChoice;

private:
    std::vector<V> m_values;
};

/// The glyphs of the panes.
enum class Glyph { Switch, Speaker, Record, MidiPlug, Automation, Metronome };

/// A window's toolbar of panes, the one shown highlighted: (icon) over its name.
class PaneBar final : public CZ::AKSolidColor
{
public:
    struct Item { std::string title; Glyph glyph; };

    PaneBar(const std::vector<Item> &items, CZ::AKNode *parent) noexcept;
    void select(size_t index) noexcept;
    std::function<void(size_t index)> onSelect;

private:
    class Tab final : public CZ::AKPressable
    {
    public:
        Tab(const Item &item, CZ::AKNode *parent) noexcept;
        void setSelected(bool selected) noexcept;

    protected:
        void updateState() noexcept override;

    private:
        class Icon final : public CZ::AKCanvas
        {
        public:
            Icon(Glyph glyph, CZ::AKNode *parent) noexcept;
            SkColor color { Theme::Glyph };

        protected:
            void draw(SkCanvas &c, const SkSize &size) override;

        private:
            Glyph m_glyph;
        };

        Icon m_icon;
        Label m_title;
        bool m_selected { false };
    };

    std::vector<std::unique_ptr<Tab>> m_tabs;
};

}

#endif
