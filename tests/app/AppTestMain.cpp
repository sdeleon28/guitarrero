// Runs the app-level tests. Unlike the core tests these need JUCE's message
// loop, because the controller and sync service report back on the message thread.

#include <juce_events/juce_events.h>

#include "../TestFramework.h"

int main (int argc, char** argv)
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const char* filter = argc > 1 ? argv[1] : nullptr;
    int ran = 0, failedCases = 0;

    for (auto& c : test::registry())
    {
        if (filter != nullptr && c.name.find (filter) == std::string::npos)
            continue;

        const int before = test::failures();
        std::printf ("[ RUN ] %s\n", c.name.c_str());
        try
        {
            c.run();
        }
        catch (const test::AbortCase&) {}
        catch (const std::exception& e)
        {
            test::report (false, "unexpected exception", __FILE__, __LINE__, e.what());
        }

        ++ran;
        if (test::failures() != before)
        {
            ++failedCases;
            std::printf ("[ FAIL ] %s\n", c.name.c_str());
        }
    }

    std::printf ("\n%d test cases, %d failed\n", ran, failedCases);
    return failedCases == 0 ? 0 : 1;
}
