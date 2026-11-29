#pragma once

#include "../Tones.h"
#include "ToneBuilder.h"

/// Edits the tone in a slot of the current song. The builder follows the song's
/// automation on playback, marks the controls it moves, and can open a control's
/// lane to be drawn.
class SlotToneHost final : public ToneHost
{
public:
    explicit SlotToneHost (Tones& tonesToUse) : tones (tonesToUse) {}

    void setSlot (int slotToEdit) noexcept { slot = slotToEdit; }
    int getSlot() const noexcept { return slot; }

    const guitarrero::Tone* tone() const override { return tones.slotTone (slot); }
    float value (const std::string& key) const override { return tones.controlValue (slot, key); }
    void setValue (const std::string& key, float v) override { tones.moveControl (slot, key, v); }

    void edit (const std::function<void (guitarrero::Tone&)>& change) override
    {
        if (const auto* t = tone())
            tones.editTone (t->id, change);
    }

    std::shared_ptr<guitarrero::Chain> chain() const override { return tones.slotChain (slot); }

    bool isAutomated (const std::string& key) const override { return tones.document().data().findLane (slot, key) != nullptr; }

    /// Opens the song's lane for a control of this slot, to draw it.
    std::function<void (int slot, const std::string& key)> onDrawInSong;
    bool canDrawInSong() const override { return onDrawInSong != nullptr && tones.document().hasSong(); }
    void drawInSong (const std::string& key) override { if (onDrawInSong) onDrawInSong (slot, key); }

    bool supportsMod() const override { return true; }
    void setMod (const guitarrero::ModControl& mod) override
    {
        if (const auto* t = tone())
            tones.editTone (t->id, [&mod] (guitarrero::Tone& edited) { edited.mod = mod; });
    }

private:
    Tones& tones;
    int slot = 0;
};

/// Edits a tone of the library directly, whether or not the current song uses it.
class LibraryToneHost final : public ToneHost
{
public:
    explicit LibraryToneHost (Tones& tonesToUse) : tones (tonesToUse) {}

    void setTone (const std::string& id) { toneId = id; }

    const guitarrero::Tone* tone() const override { return tones.library().findTone (toneId); }

    float value (const std::string& key) const override
    {
        const auto* t = tone();
        return t != nullptr ? t->get (key) : 0.0f;
    }

    void setValue (const std::string& key, float v) override
    {
        tones.editTone (toneId, [&key, v] (guitarrero::Tone& t) { t.set (key, v); });
    }

    void edit (const std::function<void (guitarrero::Tone&)>& change) override { tones.editTone (toneId, change); }

    /// Heard while it is being auditioned, or through a slot of the current song that has it.
    std::shared_ptr<guitarrero::Chain> chain() const override
    {
        if (tones.auditionedTone() == toneId)
            return tones.auditionChain();
        for (int slot = 0; slot < guitarrero::ToneRack::numSlots; ++slot)
            if (const auto* t = tones.slotTone (slot); t != nullptr && t->id == toneId)
                return tones.slotChain (slot);
        return nullptr;
    }

    bool supportsMod() const override { return true; }
    void setMod (const guitarrero::ModControl& mod) override
    {
        tones.editTone (toneId, [&mod] (guitarrero::Tone& edited) { edited.mod = mod; });
    }

private:
    Tones& tones;
    std::string toneId;
};
