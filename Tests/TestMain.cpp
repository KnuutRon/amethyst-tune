#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>
#include <cstdio>

#if defined (_MSC_VER) && defined (_DEBUG)
 #include <crtdbg.h>
 // Debug CRT assertions (e.g. vector out of range): print the message and a
 // stack trace to the console and exit, instead of popping up a dialog.
 static int crtReportHook (int type, char* message, int* returnValue)
 {
     if (type == _CRT_WARN) return 0;
     std::fprintf (stderr, "\nCRT %s: %s\n%s\n", type == _CRT_ASSERT ? "ASSERT" : "ERROR", message,
                   juce::SystemStats::getStackBacktrace().toRawUTF8());
     std::fflush (stderr);
     *returnValue = 0;
     std::_Exit (3);
 }
#endif

// Runs every juce::UnitTest in the binary. Exit code = number of failures.
int main (int argc, char** argv)
{
   #if defined (_MSC_VER) && defined (_DEBUG)
    _CrtSetReportHook (crtReportHook);
   #endif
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

            // On GitHub Actions: also as an annotation, so a failure is visible on the
            // run's page without opening the (sign-in only) log
            if (r->failures > 0 && juce::SystemStats::getEnvironmentVariable ("GITHUB_ACTIONS", {}) == "true")
            {
                auto esc = [] (const juce::String& s)
                {
                    return s.replace ("%", "%25").replace ("\r", "%0D").replace ("\n", "%0A");
                };
                const auto title = esc (r->unitTestName + " / " + r->subcategoryName).replace (":", "%3A").replace (",", "%2C");
                for (const auto& m : r->messages)
                    std::printf ("::error title=%s::%s\n", title.toRawUTF8(), esc (m.trim()).toRawUTF8());
            }
        }

    std::printf ("\n%s: %d failure(s)\n", failures == 0 ? "ALL TESTS PASSED" : "TESTS FAILED", failures);
    return failures;
}
