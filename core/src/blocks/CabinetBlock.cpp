#include "Blocks.h"

#include "guitarrero/CabConvolver.h"
#include "guitarrero/Catalogue.h"

namespace guitarrero
{

const std::vector<CabInfo>& cabCatalogue()
{
    static const std::vector<CabInfo> cabs = {
        { "mesa-os-4x12",   "Mesa OS 4x12",   "mesa_os_57_m160" },
        { "v30-studio-mix", "V30 Studio Mix", "ml_best" },
        { "bogren-rhythm",  "Bogren Rhythm",  "bogren_gates" },
        { "bogren-clean",   "Bogren Clean",   "bogren_clean" },
    };
    return cabs;
}

int findCab (std::string_view id) noexcept
{
    const auto& cabs = cabCatalogue();
    for (int i = 0; i < (int) cabs.size(); ++i)
        if (id == cabs[(size_t) i].id)
            return i;
    return -1;
}

namespace blocks
{

namespace
{
    /// A speaker cabinet and microphone, as an impulse response.
    class Cab final : public Block
    {
    public:
        Cab (const Resources& resources, const std::string& cabId)
        {
            if (const auto* cab = resources.cabinet (cabId))
            {
                convolver.setImpulseResponse (cab->impulse.data(), (int) cab->impulse.size(), cab->sampleRate);
                loaded = true;
            }
        }

        void prepare (double sampleRate) override
        {
            if (loaded)
                convolver.prepare (sampleRate, maxProcessSize);
        }

        void reset() noexcept override
        {
            if (loaded)
                convolver.reset();
        }

        void process (float* left, float*, int n, const ProcessContext&) noexcept override
        {
            if (loaded)
                convolver.process (left, n);
        }

    private:
        CabConvolver convolver;
        bool loaded = false;
    };

    std::vector<ChoiceOption> cabChoices()
    {
        std::vector<ChoiceOption> options;
        for (const auto& info : cabCatalogue())
            options.push_back ({ info.id, info.name, {}, {} });
        return options;
    }
}

const BlockType& cabinet()
{
    static const BlockType type = []
    {
        BlockType made = {
        "cab", "Cab", "Cab",
        {},
        "Cabinet", cabChoices(),
        [] (const Resources& resources, const std::string& choice) -> std::unique_ptr<Block>
        {
            return std::make_unique<Cab> (resources, findCab (choice) >= 0 ? choice : std::string (cabCatalogue().front().id));
        },
        };
        made.scope.spectrum = true;
        return made;
    }();
    return type;
}

} // namespace blocks
} // namespace guitarrero
