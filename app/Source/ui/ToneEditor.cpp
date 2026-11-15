#include "ToneEditor.h"

using divague::Module;
using divague::Param;

juce::String paramText (Param param, float value)
{
    const auto db = [] (float decibels)
    {
        return (decibels > 0.05f ? "+" : "") + juce::String (decibels, 1) + " dB";
    };

    switch (param)
    {
        case Param::inputTrim:      return db (-18.0f + 36.0f * value);
        case Param::gate:           return value <= 0.001f ? juce::String ("Off") : juce::String (juce::roundToInt (-80.0f + 50.0f * value)) + " dB";
        case Param::delayTime:      return juce::String (juce::roundToInt (40.0f + 960.0f * value)) + " ms";
        case Param::reverbDecay:    return juce::String (0.4f * std::pow (20.0f, value), 1) + " s";
        case Param::volume:         return value <= 0.001f ? juce::String ("Silent") : db (juce::Decibels::gainToDecibels (4.0f * value * value));
        case Param::delayMix:
        case Param::reverbMix:
        case Param::delayFeedback:  return juce::String (juce::roundToInt (value * 100.0f)) + "%";
        case Param::compLevel:      return db (-12.0f + 24.0f * value);
        case Param::eqMid:          return db (-12.0f + 24.0f * value);
        case Param::eqLowCut:       return juce::String (juce::roundToInt (20.0f * std::pow (20.0f, value))) + " Hz";
        case Param::eqMidFreq:      return juce::String (juce::roundToInt (200.0f * std::pow (20.0f, value))) + " Hz";
        case Param::eqHighCut:      return juce::String (2.0f * std::pow (10.0f, value), 1) + " kHz";
        case Param::stutterRate:
        {
            static const char* const names[] = { "1/4", "1/8", "1/8 triplet", "1/16", "1/16 triplet", "1/32" };
            return names[juce::jlimit (0, 5, juce::roundToInt (value * 5.0f))];
        }
        case Param::compAmount:
        case Param::stutterDepth:   return juce::String (juce::roundToInt (value * 100.0f)) + "%";
        case Param::boostOn:
        case Param::cabOn:
        case Param::delayOn:
        case Param::reverbOn:
        case Param::compOn:
        case Param::eqOn:
        case Param::stutterOn:      return value > 0.5f ? "On" : "Off";
        case Param::boostDrive:
        case Param::boostTone:
        case Param::boostLevel:
        case Param::gain:
        case Param::bass:
        case Param::mid:
        case Param::treble:
        case Param::presence:
        case Param::master:
        case Param::count:          break;
    }
    return juce::String (value * 10.0f, 1);     // amp controls read 0 to 10
}

ToneEditor::ToneEditor (Controller& controllerToUse) : controller (controllerToUse)
{
    // The input trim belongs to the device, not to a tone, so it has no chip here.
    for (int m = (int) Module::gate; m < (int) Module::count; ++m)
    {
        const auto mod = (Module) m;
        auto* chip = chips.add (new juce::TextButton (divague::moduleName (mod)));
        chip->onClick = [this, mod] { showModule (mod); };
        chipModules.push_back (mod);
        addAndMakeVisible (chip);
    }

    ampButton.onClick = [this] { chooseAmp(); };
    cabButton.onClick = [this] { chooseCab(); };
    addChildComponent (ampButton);
    addChildComponent (cabButton);

    buildControls();
    startTimerHz (15);
}

ToneEditor::~ToneEditor()
{
    stopTimer();
}

void ToneEditor::showSlot (int slotToShow)
{
    slot = slotToShow;
    toneId.clear();
    refresh();
}

void ToneEditor::showTone (const std::string& id)
{
    slot = -1;
    toneId = id;
    refresh();
}

const divague::Tone* ToneEditor::tone() const
{
    return slot >= 0 ? controller.slotTone (slot) : controller.library().findTone (toneId);
}

float ToneEditor::valueOf (Param param) const
{
    if (slot >= 0)
        return controller.controlValue (slot, param);
    const auto* t = tone();
    return t != nullptr ? t->values[(size_t) param] : 0.0f;
}

void ToneEditor::setValue (Param param, float value)
{
    if (slot >= 0)
        controller.moveControl (slot, param, value);
    else
        controller.editTone (toneId, [param, value] (divague::Tone& t) { t.values[(size_t) param] = value; });
}

Param ToneEditor::switchOf (Module mod)
{
    switch (mod)
    {
        case Module::comp:    return Param::compOn;
        case Module::boost:   return Param::boostOn;
        case Module::cab:     return Param::cabOn;
        case Module::eq:      return Param::eqOn;
        case Module::stutter: return Param::stutterOn;
        case Module::delay:   return Param::delayOn;
        case Module::reverb:  return Param::reverbOn;
        case Module::input:
        case Module::gate:
        case Module::amp:
        case Module::volume:
        case Module::count:   break;
    }
    return Param::count;
}

bool ToneEditor::moduleIsOn (Module mod) const
{
    if (mod == Module::gate)
        return valueOf (Param::gate) > 0.001f;
    const Param p = switchOf (mod);
    return p == Param::count || valueOf (p) > 0.5f;
}

void ToneEditor::showModule (Module mod)
{
    module = mod;
    buildControls();
    resized();
    repaint();
}

void ToneEditor::buildControls()
{
    controls.clear();

    for (int i = 0; i < divague::numParams; ++i)
    {
        const auto param = (Param) i;
        const auto& info = divague::paramInfo (param);
        if (info.module != module || ! info.perTone)
            continue;

        Control control;
        control.param = param;

        if (info.isSwitch)
        {
            control.toggle = std::make_unique<juce::TextButton> (juce::String (info.name) + " on");
            control.toggle->onClick = [this, param]
            {
                setValue (param, valueOf (param) > 0.5f ? 0.0f : 1.0f);
                refresh();
            };
            addAndMakeVisible (*control.toggle);
        }
        else
        {
            control.bar = std::make_unique<ValueBar> (info.name);
            control.bar->format = [param] (float v) { return paramText (param, v); };
            control.bar->onChange = [this, param] (float v) { setValue (param, v); };
            if (const auto* t = tone())
                control.bar->setDefaultValue (divague::defaultTone (t->amp).values[(size_t) param]);
            addAndMakeVisible (*control.bar);
        }
        controls.push_back (std::move (control));
    }

    ampButton.setVisible (module == Module::amp);
    cabButton.setVisible (module == Module::cab);
    refresh();
}

void ToneEditor::refresh()
{
    const auto* t = tone();
    setEnabled (t != nullptr);

    for (int i = 0; i < chips.size(); ++i)
    {
        const Module mod = chipModules[(size_t) i];
        chips[i]->setToggleState (mod == module, juce::dontSendNotification);
        // A module that is switched off has a dimmed chip.
        const bool on = t != nullptr && moduleIsOn (mod);
        if ((bool) chips[i]->getProperties().getWithDefault (buttonStyle::dimmed, false) == on)
        {
            chips[i]->getProperties().set (buttonStyle::dimmed, ! on);
            chips[i]->repaint();
        }
    }

    if (t != nullptr)
    {
        const int amp = divague::findAmp (t->amp);
        const int cab = divague::findCab (t->cab);
        ampButton.setButtonText (amp >= 0 ? divague::ampCatalogue()[(size_t) amp].name : "Unknown amp");
        cabButton.setButtonText (cab >= 0 ? divague::cabCatalogue()[(size_t) cab].name : "Unknown cabinet");
    }

    const bool on = t != nullptr && moduleIsOn (module);
    for (auto& control : controls)
    {
        const float value = valueOf (control.param);
        if (control.toggle != nullptr)
        {
            control.toggle->setToggleState (value > 0.5f, juce::dontSendNotification);
            control.toggle->setButtonText (value > 0.5f ? "On" : "Off");
        }
        if (control.bar != nullptr)
        {
            if (! control.bar->isBeingDragged())
                control.bar->setValue (value);
            control.bar->setDimmed (! on && control.param != Param::gate);
            control.bar->setMarked (slot >= 0 && controller.songData().findLane (slot, divague::paramId (control.param)) != nullptr);
        }
    }
    cabButton.setEnabled (on);
}

void ToneEditor::timerCallback()
{
    // Automation and edits made elsewhere move the bars while the editor is open.
    if (isShowing())
        refresh();
}

void ToneEditor::chooseAmp()
{
    const auto* t = tone();
    if (t == nullptr)
        return;

    juce::PopupMenu menu;
    juce::String family;
    const auto& amps = divague::ampCatalogue();
    for (int i = 0; i < (int) amps.size(); ++i)
    {
        if (family != amps[(size_t) i].family)
        {
            family = amps[(size_t) i].family;
            menu.addSectionHeader (family);
        }
        menu.addItem (i + 1, juce::String (amps[(size_t) i].name) + "   " + amps[(size_t) i].description, true, t->amp == amps[(size_t) i].id);
    }

    juce::Component::SafePointer<ToneEditor> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (ampButton), [safe] (int result)
    {
        if (safe == nullptr || result <= 0)
            return;
        const std::string id = divague::ampCatalogue()[(size_t) result - 1].id;
        if (safe->slot >= 0)
            safe->controller.setSlotAmp (safe->slot, id);
        else
            safe->controller.editTone (safe->toneId, [&id] (divague::Tone& tone) { tone.amp = id; });
        safe->refresh();
    });
}

void ToneEditor::chooseCab()
{
    const auto* t = tone();
    if (t == nullptr)
        return;

    juce::PopupMenu menu;
    const auto& cabs = divague::cabCatalogue();
    for (int i = 0; i < (int) cabs.size(); ++i)
        menu.addItem (i + 1, cabs[(size_t) i].name, true, t->cab == cabs[(size_t) i].id);

    juce::Component::SafePointer<ToneEditor> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (cabButton), [safe] (int result)
    {
        if (safe == nullptr || result <= 0)
            return;
        const std::string id = divague::cabCatalogue()[(size_t) result - 1].id;
        if (safe->slot >= 0)
            safe->controller.setSlotCab (safe->slot, id);
        else
            safe->controller.editTone (safe->toneId, [&id] (divague::Tone& tone) { tone.cab = id; });
        safe->refresh();
    });
}

void ToneEditor::paint (juce::Graphics& g)
{
    if (tone() == nullptr)
    {
        g.setFont (theme::font (15.0f));
        g.setColour (theme::dim);
        g.drawText ("No tone here yet. Choose one for this slot in Mix.", getLocalBounds(), juce::Justification::centred);
    }
}

void ToneEditor::resized()
{
    auto area = getLocalBounds();

    // Chips across the top.
    auto chipRow = area.removeFromTop (36);
    const int chipGap = chipRow.getWidth() < 640 ? 4 : theme::gap;
    const int chipWidth = (chipRow.getWidth() - chipGap * (chips.size() - 1)) / juce::jmax (1, chips.size());
    for (auto* chip : chips)
    {
        chip->setBounds (chipRow.removeFromLeft (chipWidth));
        chipRow.removeFromLeft (chipGap);
    }
    area.removeFromTop (theme::gap + 4);

    // The module's controls in two columns, switches and choosers first.
    std::vector<juce::Component*> items;
    for (auto& control : controls)
        if (control.toggle != nullptr)
            items.push_back (control.toggle.get());
    if (ampButton.isVisible()) items.push_back (&ampButton);
    if (cabButton.isVisible()) items.push_back (&cabButton);
    for (auto& control : controls)
        if (control.bar != nullptr)
            items.push_back (control.bar.get());

    const int columns = items.size() > 3 ? 2 : 1;
    const int rows = ((int) items.size() + columns - 1) / columns;
    const int rowHeight = juce::jlimit (34, 50, (area.getHeight() - theme::gap * juce::jmax (0, rows - 1)) / juce::jmax (1, rows));
    const int columnWidth = (area.getWidth() - theme::gap * (columns - 1)) / columns;

    for (int i = 0; i < (int) items.size(); ++i)
    {
        const int column = i % columns, row = i / columns;
        auto cell = juce::Rectangle<int> (area.getX() + column * (columnWidth + theme::gap),
                                          area.getY() + row * (rowHeight + theme::gap), columnWidth, rowHeight);
        if (columns == 1)
            cell = cell.withSizeKeepingCentre (juce::jmin (columnWidth, 520), rowHeight);
        items[(size_t) i]->setBounds (cell);
    }
}
