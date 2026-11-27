// Copyright Epic Games, Inc. All Rights Reserved.

// These tests fail a check() on purpose, which ends the process, so they are
// hidden and a normal run skips them. Dev.py runs each one on its own and checks
// that the crash handler installed by AutoRTFM::Testing::PrintCallstackOnCrash
// reports the assertion's message (see AutoRTFMCrashReportTask in
// Sandbox/SolarisTestbed/Build/BatchFiles/lib/autortfm.py). Each message is
// unique, so that the check cannot match text printed by anything else. UE's log
// can also print the message to stdout, but that line has been missing from the
// output of a crash in CI, so the check looks for the message in the crash
// handler's report on stderr. A crash made on purpose has nothing to debug, so
// each test first stops the process from leaving a core dump.

#include "AutoRTFM.h"
#include "Catch2Includes.h"
#include "Misc/AssertionMacros.h"

#if PLATFORM_LINUX
#include <sys/resource.h>
#endif

namespace
{

void DisableCoreDump()
{
#if PLATFORM_LINUX
	const struct rlimit NoCore = {};
	setrlimit(RLIMIT_CORE, &NoCore);
#endif
}

}  // anonymous namespace

TEST_CASE("CrashReport.CheckFailsInTheOpen", "[.crash-report]")
{
	DisableCoreDump();
	checkf(false, TEXT("CrashReport test assertion in the open"));
}

TEST_CASE("CrashReport.CheckFailsInATransaction", "[.crash-report]")
{
	DisableCoreDump();
	AutoRTFM::Transact([]
	{
		checkf(false, TEXT("CrashReport test assertion in a transaction"));
	});
}
