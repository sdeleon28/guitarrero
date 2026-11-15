#pragma once

#include "../Controller.h"
#include "ToneBuilder.h"

/// Edits the tone in a slot of the current song. While a pass is being
/// recorded, moves are captured as automation of the song instead of changing
/// the tone, and the builder follows automation on playback.
class SlotToneHost final : public ToneHost
{
public:
    explicit SlotToneHost (Controller& controllerToUse) : controller (controllerToUse) {}

    void setSlot (int slotToEdit) noexcept { slot = slotToEdit; }
    int getSlot() const noexcept { return slot; }

    const divague::Tone* tone() const override { return controller.slotTone (slot); }
    float value (const std::string& key) const override { return controller.controlValue (slot, key); }
    void setValue (const std::string& key, float v) override { controller.moveControl (slot, key, v); }

    void edit (const std::function<void (divague::Tone&)>& change) override
    {
        if (const auto* t = tone())
            controller.editTone (t->id, change);
    }

    bool isAutomated (const std::string& key) const override { return controller.songData().findLane (slot, key) != nullptr; }

    bool supportsMod() const override { return true; }
    void setMod (const divague::ModControl& mod) override
    {
        if (const auto* t = tone())
            controller.editTone (t->id, [&mod] (divague::Tone& edited) { edited.mod = mod; });
    }

private:
    Controller& controller;
    int slot = 0;
};

/// Edits a tone of the library directly, whether or not the current song uses it.
class LibraryToneHost final : public ToneHost
{
public:
    explicit LibraryToneHost (Controller& controllerToUse) : controller (controllerToUse) {}

    void setTone (const std::string& id) { toneId = id; }

    const divague::Tone* tone() const override { return controller.library().findTone (toneId); }

    float value (const std::string& key) const override
    {
        const auto* t = tone();
        return t != nullptr ? t->get (key) : 0.0f;
    }

    void setValue (const std::string& key, float v) override
    {
        controller.editTone (toneId, [&key, v] (divague::Tone& t) { t.set (key, v); });
    }

    void edit (const std::function<void (divague::Tone&)>& change) override { controller.editTone (toneId, change); }

    bool supportsMod() const override { return true; }
    void setMod (const divague::ModControl& mod) override
    {
        controller.editTone (toneId, [&mod] (divague::Tone& edited) { edited.mod = mod; });
    }

private:
    Controller& controller;
    std::string toneId;
};
