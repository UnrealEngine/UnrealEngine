// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// These tests fail a check() on purpose, which ends the process, so they are
// hidden and a normal run skips them. Dev.py runs each one on its own and checks
// that the crash handler installed by AutoRTFM::Testing::PrintCallstackOnCrash
// reports the assertion's message (see AutoRTFMCrashReportTask in
// Sandbox/SolarisTestbed/Build/BatchFiles/lib/autortfm.py). Each message is
// unique, so that the check cannot match text printed by anything else. UE's log
// can also print the message to stdout, but that line has been missing from the
// output of a crash in CI, so the check looks for the message in the crash
// handler's report on stderr.

#include "AutoRTFM.h"
#include "Catch2Includes.h"
#include "Misc/AssertionMacros.h"

TEST_CASE("CrashReport.CheckFailsInTheOpen", "[.crash-report]")
{
	checkf(false, TEXT("CrashReport test assertion in the open"));
}

TEST_CASE("CrashReport.CheckFailsInATransaction", "[.crash-report]")
{
	AutoRTFM::Transact([]
	{
		checkf(false, TEXT("CrashReport test assertion in a transaction"));
	});
}
