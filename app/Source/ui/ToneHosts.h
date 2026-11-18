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

    const guitarrero::Tone* tone() const override { return controller.slotTone (slot); }
    float value (const std::string& key) const override { return controller.controlValue (slot, key); }
    void setValue (const std::string& key, float v) override { controller.moveControl (slot, key, v); }

    void edit (const std::function<void (guitarrero::Tone&)>& change) override
    {
        if (const auto* t = tone())
            controller.editTone (t->id, change);
    }

    std::shared_ptr<guitarrero::Chain> chain() const override { return controller.slotChain (slot); }

    bool isAutomated (const std::string& key) const override { return controller.songData().findLane (slot, key) != nullptr; }

    bool supportsMod() const override { return true; }
    void setMod (const guitarrero::ModControl& mod) override
    {
        if (const auto* t = tone())
            controller.editTone (t->id, [&mod] (guitarrero::Tone& edited) { edited.mod = mod; });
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

    const guitarrero::Tone* tone() const override { return controller.library().findTone (toneId); }

    float value (const std::string& key) const override
    {
        const auto* t = tone();
        return t != nullptr ? t->get (key) : 0.0f;
    }

    void setValue (const std::string& key, float v) override
    {
        controller.editTone (toneId, [&key, v] (guitarrero::Tone& t) { t.set (key, v); });
    }

    void edit (const std::function<void (guitarrero::Tone&)>& change) override { controller.editTone (toneId, change); }

    /// Heard while it is being auditioned, or through a slot of the current song that has it.
    std::shared_ptr<guitarrero::Chain> chain() const override
    {
        if (controller.auditionedTone() == toneId)
            return controller.auditionChain();
        for (int slot = 0; slot < guitarrero::ToneRack::numSlots; ++slot)
            if (const auto* t = controller.slotTone (slot); t != nullptr && t->id == toneId)
                return controller.slotChain (slot);
        return nullptr;
    }

    bool supportsMod() const override { return true; }
    void setMod (const guitarrero::ModControl& mod) override
    {
        controller.editTone (toneId, [&mod] (guitarrero::Tone& edited) { edited.mod = mod; });
    }

private:
    Controller& controller;
    std::string toneId;
};
