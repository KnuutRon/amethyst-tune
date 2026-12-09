#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>
#include <cstdio>

// Runs every juce::UnitTest in the binary. Exit code = number of failures.
int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    juce::UnitTestRunner runner;
    runner.setAssertOnFailure (false);
    runner.setPassesAreLogged (false);

    if (argc > 1)
        runner.runTestsInCategory (argv[1]);
    else
        runner.runAllTests();

    int failures = 0;
    for (int i = 0; i < runner.getNumResults(); ++i)
        if (auto* r = runner.getResult (i))
        {
            failures += r->failures;
            std::printf ("%s  %s / %s  (%d passed, %d failed)\n", r->failures == 0 ? "ok  " : "FAIL",
                         r->unitTestName.toRawUTF8(), r->subcategoryName.toRawUTF8(), r->passes, r->failures);
            for (const auto& m : r->messages)
                std::printf ("        %s\n", m.toRawUTF8());
        }

    std::printf ("\n%s: %d failure(s)\n", failures == 0 ? "ALL TESTS PASSED" : "TESTS FAILED", failures);
    return failures;
}
