#pragma once

#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "Block.h"
#include "Catalogue.h"

namespace guitarrero
{

/// One block of a tone as saved: which kind, which variant, and where its controls stand.
struct BlockState
{
    std::string id;                         // unique within the tone; automation refers to the block by it
    std::string type;                       // a BlockType id
    std::string choice;                     // the variant, for kinds that have variants (which amp, which cabinet)
    bool on = true;
    std::map<std::string, float> params;    // by control id, 0..1; a control not listed takes its default

    /// For a block that moves other controls (an LFO): the key of the control each of its
    /// routes moves, empty for a route not in use.
    std::vector<std::string> targets;
    std::string extra;                      // unknown keys of the saved block, kept for writing back
};

/// The one control of a tone that the mod strip and an expression pedal move,
/// and how far. The strip's bottom gives `from` and its top gives `to`; `from`
/// may be the larger, for a control that should fall as the pedal goes down.
struct ModControl
{
    std::string control;        // a key, "blockId.paramId"; empty for a tone without one
    float from = 0.0f, to = 1.0f;

    bool isSet() const noexcept { return ! control.empty(); }

    /// The control's value for a strip position 0..1, and the other way round.
    float valueAt (float position) const noexcept;
    float positionOf (float value) const noexcept;
};

/// What a tone is voiced for. The app shows the tones of the instrument in hand.
enum class Instrument { guitar = 0, bass };

const char* instrumentId (Instrument instrument) noexcept;
Instrument instrumentFromId (std::string_view id) noexcept;

/// A saved sound: a chain of blocks, played from first to last.
///
/// Controls are addressed by key: "blockId.paramId" for a control and
/// "blockId.on" for the block's on/off switch. Automation uses the same keys.
struct Tone
{
    std::string id, name;
    std::string style;                      // what it is for, as a label to browse by: "Metalcore", "Clean"...
    Instrument instrument = Instrument::guitar;
    std::vector<BlockState> chain;
    ModControl mod;
    std::string extra;                      // unknown keys of the document, kept for writing back

    BlockState* findBlock (std::string_view blockId) noexcept;
    const BlockState* findBlock (std::string_view blockId) const noexcept;

    /// The first block of a kind, or nullptr.
    const BlockState* firstOfType (std::string_view type) const noexcept;

    /// A control's position (1 or 0 for an on/off key). A control that was never
    /// set gives its default; a key that matches nothing gives fallback.
    float get (std::string_view key, float fallback = 0.0f) const noexcept;

    /// Sets a control or an on/off switch. Returns false when the key matches nothing.
    bool set (std::string_view key, float value);
};

std::string makeKey (std::string_view blockId, std::string_view paramId);

/// Splits "blockId.paramId". Returns false when the key has no dot.
bool splitKey (std::string_view key, std::string& blockId, std::string& paramId);

/// Whether a key addresses a block's on/off switch.
bool isSwitchKey (std::string_view key) noexcept;

/// A block of a kind with its factory settings, with an id not yet used in the tone.
BlockState makeBlock (const BlockType& type, const Tone& tone);

/// Takes a block out of the tone, and the routes that moved its controls with it.
void removeBlock (Tone& tone, std::string_view blockId);

/// One route of a block that moves controls: which block, which of its routes.
struct RouteRef
{
    std::string block;
    int route = -1;

    bool isSet() const noexcept { return route >= 0; }
};

/// Whether a route of a moving block moves a control that the tone has, other than a
/// switch or one of the moving block's own.
bool isRouteInUse (const Tone& tone, const BlockState& mover, int route);

/// The routes that move a control.
std::vector<RouteRef> routesTo (const Tone& tone, std::string_view key);

/// Has one moving block move a control, on its first free route, pushing it by amount
/// (-1..1). Returns the route; none set when the block has no route free or the control
/// cannot be moved by it.
RouteRef addRoute (Tone& tone, std::string_view moverId, const std::string& key, float amount = 0.5f);

/// Has an LFO move a control, pushing it by amount (-1..1): the first LFO with a route to
/// spare, or a new one at the start of the chain. Returns the route; one not set for a
/// key that cannot be moved (a switch, or not in the tone).
RouteRef moveWithLfo (Tone& tone, const std::string& key, float amount = 0.5f);

/// Sets the range a route moves its control over, each end an offset (-1..1) from where
/// the control is set: from, at the bottom of the wave, to, at the top.
void setRouteRange (Tone& tone, const RouteRef& route, float from, float to);

/// Frees a route, its range back at nothing.
void clearRoute (Tone& tone, const RouteRef& route);

/// Frees every route that moves a control.
void stopMoving (Tone& tone, std::string_view key);

/// The factory sound of an amp: a short chain around it. An unknown amp gives the first amp's.
Tone defaultTone (std::string_view ampId);

/// The order to list a library's tones in, as indices into it: a song's tones first,
/// in the order of its slots (A to D), each once, then the rest as the library has them.
/// songTones holds the tone id of each slot, empty for an unused one.
std::vector<int> songTonesFirst (const std::vector<Tone>& library, const std::vector<std::string>& songTones);

/// Reads a tones/<id>.json. Tones saved before chains existed are converted:
/// they become the chain the fixed signal path used to be, with the same block
/// ids that legacyKey() maps old automation to.
bool parseTone (const std::string& json, Tone& tone, std::string* errorMessage = nullptr);

std::string toJson (const Tone& tone);

/// The key of a control from before chains existed ("delayMix" gives
/// "delay.mix"), or an empty string for an id that was never one.
std::string legacyKey (std::string_view oldParamId);

} // namespace guitarrero
