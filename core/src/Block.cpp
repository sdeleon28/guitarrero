#include "guitarrero/Block.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "blocks/Blocks.h"

namespace guitarrero
{

// --- Resources ----------------------------------------------------------------

void Resources::addCapture (const std::string& ampId, std::string namFileContents)
{
    captures[ampId] = std::move (namFileContents);
}

void Resources::addCabinet (const std::string& cabId, std::vector<float> impulse, double sampleRate)
{
    cabinets[cabId] = { std::move (impulse), sampleRate };
}

const std::string* Resources::capture (const std::string& ampId) const
{
    const auto it = captures.find (ampId);
    return it != captures.end() ? &it->second : nullptr;
}

const Resources::Cabinet* Resources::cabinet (const std::string& cabId) const
{
    const auto it = cabinets.find (cabId);
    return it != cabinets.end() ? &it->second : nullptr;
}

bool Resources::findCalibration (const std::string& ampId, double sampleRate, Calibration& out) const
{
    const std::lock_guard<std::mutex> lock (calibrationLock);
    const auto it = calibrations.find ({ ampId, (int) std::lround (sampleRate) });
    if (it == calibrations.end())
        return false;
    out = it->second;
    return true;
}

void Resources::storeCalibration (const std::string& ampId, double sampleRate, Calibration calibration) const
{
    const std::lock_guard<std::mutex> lock (calibrationLock);
    calibrations[{ ampId, (int) std::lround (sampleRate) }] = calibration;
}

// --- Block -------------------------------------------------------------------

Block::Block()
{
    for (auto& v : values)
        v.store (0.0f);
    for (auto& o : offsets)
        o.store (0.0f);
    for (auto& r : readouts)
        r.store (0.0f);
}

float Block::readout (int index) const noexcept
{
    return index >= 0 && index < maxBlockReadouts ? readouts[(size_t) index].load (std::memory_order_relaxed) : 0.0f;
}

void Block::publish (int index, float reading) noexcept
{
    if (index >= 0 && index < maxBlockReadouts)
        readouts[(size_t) index].store (reading, std::memory_order_relaxed);
}

void Block::setParam (int index, float newValue) noexcept
{
    if (index >= 0 && index < maxBlockParams)
        values[(size_t) index].store (newValue, std::memory_order_relaxed);
}

float Block::getParam (int index) const noexcept
{
    return index >= 0 && index < maxBlockParams ? values[(size_t) index].load (std::memory_order_relaxed) : 0.0f;
}

float Block::value (int index) const noexcept
{
    return std::clamp (values[(size_t) index].load (std::memory_order_relaxed)
                       + offsets[(size_t) index].load (std::memory_order_relaxed), 0.0f, 1.0f);
}

void Block::setOffset (int index, float offset) noexcept
{
    if (index >= 0 && index < maxBlockParams)
        offsets[(size_t) index].store (offset, std::memory_order_relaxed);
}

float Block::offset (int index) const noexcept
{
    return index >= 0 && index < maxBlockParams ? offsets[(size_t) index].load (std::memory_order_relaxed) : 0.0f;
}

void Block::clearOffsets() noexcept
{
    for (auto& o : offsets)
        o.store (0.0f, std::memory_order_relaxed);
}

std::string routeAmountId (int route)
{
    return "amount" + std::to_string (route + 1);
}

std::string routeStartId (int route)
{
    return "start" + std::to_string (route + 1);
}

// --- stepped controls ---------------------------------------------------------------

int stepOf (float value, int steps) noexcept
{
    if (steps < 2)
        return 0;
    return std::clamp ((int) std::lround (std::clamp (value, 0.0f, 1.0f) * (float) (steps - 1)), 0, steps - 1);
}

float stepValue (int step, int steps) noexcept
{
    return steps < 2 ? 0.0f : (float) std::clamp (step, 0, steps - 1) / (float) (steps - 1);
}

// --- BlockType and catalogue -----------------------------------------------------

int BlockType::findParam (std::string_view paramId) const noexcept
{
    for (int i = 0; i < (int) params.size(); ++i)
        if (paramId == params[(size_t) i].id)
            return i;
    return -1;
}

const ChoiceOption* BlockType::findChoice (std::string_view choiceId) const noexcept
{
    for (const auto& option : choices)
        if (choiceId == option.id)
            return &option;
    return nullptr;
}

const std::vector<const BlockType*>& blockCatalogue()
{
    // The palette shows blocks in this order. To add an effect, write its file
    // under blocks/, declare its type in blocks/Blocks.h and list it here.
    static const std::vector<const BlockType*> types = {
        &blocks::gate(),
        &blocks::transpose(),
        &blocks::compressor(),
        &blocks::soften(),
        &blocks::wah(),
        &blocks::filter(),
        &blocks::boost(),
        &blocks::amp(),
        &blocks::cabinet(),
        &blocks::graphicEqualiser(),
        &blocks::chorus(),
        &blocks::phaser(),
        &blocks::stutter(),
        &blocks::lfo(),
        &blocks::delay(),
        &blocks::reverb(),
        &blocks::volume(),
        &blocks::pan(),
        &blocks::equaliser(),
        &blocks::downtuner(),
        &blocks::uptuner(),
    };
    return types;
}

const BlockType* findBlockType (std::string_view id) noexcept
{
    for (const auto* type : blockCatalogue())
        if (id == type->id)
            return type;
    return nullptr;
}

// --- readings -----------------------------------------------------------------------

std::string readings::zeroToTen (float v)
{
    char text[16];
    std::snprintf (text, sizeof (text), "%.1f", (double) v * 10.0);
    return text;
}

std::string readings::percent (float v)
{
    return std::to_string ((int) std::lround (v * 100.0f)) + "%";
}

std::string readings::decibels (float db)
{
    char text[24];
    std::snprintf (text, sizeof (text), "%s%.1f dB", db > 0.05f ? "+" : "", (double) db);
    return text;
}

} // namespace guitarrero
