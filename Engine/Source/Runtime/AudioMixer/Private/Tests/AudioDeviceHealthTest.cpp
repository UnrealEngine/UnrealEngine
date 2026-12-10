// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AudioOutputWatchdog.h"

#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"

// Also gated on UE_AUDIO_ENABLE_ANALYTICS: DebugEmitReport() only exists when the watchdog is compiled in.
#if WITH_DEV_AUTOMATION_TESTS && UE_AUDIO_ENABLE_ANALYTICS

namespace
{
	// Number of rows containing Needle in a CSV (0 if absent/unreadable). The sink keeps its write handle open for the whole process, so the read must allow write-sharing or Windows fails with ERROR_SHARING_VIOLATION.
	static int32 CountCsvRowsContaining(const FString& Path, const FString& Needle)
	{
		FString Contents;
		if (Path.IsEmpty() || !FFileHelper::LoadFileToString(Contents, *Path, FFileHelper::EHashOptions::None, FILEREAD_AllowWrite))
		{
			return 0;
		}
		int32 Count = 0;
		for (int32 Pos = Contents.Find(Needle, ESearchCase::CaseSensitive); Pos != INDEX_NONE;
			Pos = Contents.Find(Needle, ESearchCase::CaseSensitive, ESearchDir::FromStart, Pos + Needle.Len()))
		{
			++Count;
		}
		return Count;
	}

	// Forces au.Telemetry.CsvSink on at console priority (so a device-profile/ini default can't suppress it) and returns true only if it took. Callers restore the prior value via ON_SCOPE_EXIT so an early-out can't leak the override into later tests.
	static bool EnableCsvSink(FAutomationTestBase& Test, IConsoleVariable* CsvCVar)
	{
		CsvCVar->Set(1, ECVF_SetByConsole);
		return Test.TestEqual(TEXT("au.Telemetry.CsvSink enabled at console priority"), CsvCVar->GetInt(), 1);
	}
}

// Verifies the device-health reporting path end to end without a live device (DebugEmitReport -> OnHealthEvent() broadcast -> CSV sink row); the automated form of au.Telemetry.Simulate.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAudioDeviceHealthSimulateTest,
	"Audio.DeviceHealth.Simulate",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FAudioDeviceHealthSimulateTest::RunTest(const FString& Parameters)
{
	using namespace Audio;

	IConsoleVariable* CsvCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("au.Telemetry.CsvSink"));
	if (!TestNotNull(TEXT("au.Telemetry.CsvSink CVar exists"), CsvCVar))
	{
		return false;
	}
	const int32 PrevCsv = CsvCVar->GetInt();
	ON_SCOPE_EXIT { CsvCVar->Set(PrevCsv, ECVF_SetByConsole); };
	if (!EnableCsvSink(*this, CsvCVar))
	{
		return false;
	}

	// The public delegate is the same hook the FortAnalytics bridge and the CSV sink use.
	bool bDelegateFired = false;
	EAudioDeviceHealthReason ObservedReason = EAudioDeviceHealthReason::Recovered;
	bool bObservedSynthetic = false;

	FDelegateHandle Handle = FAudioOutputWatchdog::OnHealthEvent().AddLambda(
		[&bDelegateFired, &ObservedReason, &bObservedSynthetic](const FAudioDeviceHealthReport& R)
		{
			bDelegateFired = true;
			ObservedReason = R.Reason;
			bObservedSynthetic = R.bIsSynthetic;
		});

	// Snapshot the Stall-row count before emitting so the CSV assertion proves THIS run wrote a row (a leftover row from an earlier event would satisfy a bare Contains).
	const FString CsvPathBefore = FAudioOutputWatchdog::GetCsvSinkFilePathForTest();
	const int32 StallRowsBefore = CountCsvRowsContaining(CsvPathBefore, TEXT(",Stall,"));

	// EmitHealthReport logs every event at Warning, which the automation framework treats as a failure when bTreatLogWarningsAsTestErrors is set (engine default); declare the expected line here since engine-only/licensee contexts don't mask it via ini.
	AddExpectedMessagePlain(TEXT("Audio.DeviceHealth."), ELogVerbosity::Warning);
	FAudioOutputWatchdog::DebugEmitReport(EAudioDeviceHealthReason::Stall, /*bIsSynthetic*/ true);

	TestTrue(TEXT("OnHealthEvent fired"), bDelegateFired);
	TestTrue(TEXT("Reason is Stall"), ObservedReason == EAudioDeviceHealthReason::Stall);
	TestTrue(TEXT("Marked as synthetic"), bObservedSynthetic);

	FAudioOutputWatchdog::OnHealthEvent().Remove(Handle);

	// Exactly one NEW Stall row from this emit. If the sink just opened a fresh process file, that file holds only our row (==1); otherwise the shared file's Stall count rose by exactly one.
	// The CSV sink is a dev-only (ECVF_Cheat) observer that holds its file open for the whole process, so the on-disk read-back is best-effort: Switch and PS5 can't open an already-open-for-write file (PS5's CreateFileWriter fails outright, Switch can't read the open handle), so skip the row check there. The OnHealthEvent payload assertions above are the real cross-platform contract.
	const FString CsvPathAfter = FAudioOutputWatchdog::GetCsvSinkFilePathForTest();
	FString Contents;
	if (!CsvPathAfter.IsEmpty() && FFileHelper::LoadFileToString(Contents, *CsvPathAfter, FFileHelper::EHashOptions::None, FILEREAD_AllowWrite))
	{
		TestTrue(TEXT("CSV has header"), Contents.Contains(TEXT("TimestampUtc,Reason,DurationMs")));
		const int32 ExpectedStallRows = (CsvPathAfter == CsvPathBefore) ? StallRowsBefore + 1 : 1;
		TestEqual(TEXT("Exactly one new Stall row written by this run"), CountCsvRowsContaining(CsvPathAfter, TEXT(",Stall,")), ExpectedStallRows);
	}
	else
	{
		AddInfo(TEXT("DeviceHealth CSV sink not readable on this platform; skipping on-disk row check (OnHealthEvent payload already verified)."));
	}

	return true;
}

// Verifies the NullRenderFallback reporting path end to end without a live device or null-render episode. The organic detector needs a real mixer stuck on the null device, which automation can't stand up, so this covers what it can: the reason lexes, carries through the shared emission path, and lands a CSV row.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAudioDeviceHealthNullRenderFallbackTest,
	"Audio.DeviceHealth.NullRenderFallback",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FAudioDeviceHealthNullRenderFallbackTest::RunTest(const FString& Parameters)
{
	using namespace Audio;

	// The reason must have a stable string form: it becomes the CSV Reason column and the analytics attribute downstream queries filter on.
	TestTrue(TEXT("LexToString(NullRenderFallback) is stable"),
		FString(LexToString(EAudioDeviceHealthReason::NullRenderFallback)) == TEXT("NullRenderFallback"));

	IConsoleVariable* CsvCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("au.Telemetry.CsvSink"));
	if (!TestNotNull(TEXT("au.Telemetry.CsvSink CVar exists"), CsvCVar))
	{
		return false;
	}
	const int32 PrevCsv = CsvCVar->GetInt();
	ON_SCOPE_EXIT { CsvCVar->Set(PrevCsv, ECVF_SetByConsole); };
	if (!EnableCsvSink(*this, CsvCVar))
	{
		return false;
	}

	bool bDelegateFired = false;
	EAudioDeviceHealthReason ObservedReason = EAudioDeviceHealthReason::Recovered;
	bool bObservedSynthetic = false;

	FDelegateHandle Handle = FAudioOutputWatchdog::OnHealthEvent().AddLambda(
		[&bDelegateFired, &ObservedReason, &bObservedSynthetic](const FAudioDeviceHealthReport& R)
		{
			bDelegateFired = true;
			ObservedReason = R.Reason;
			bObservedSynthetic = R.bIsSynthetic;
		});

	// Snapshot the NullRenderFallback-row count before emitting so the CSV assertion proves THIS run wrote a row (see the Simulate test for the rationale).
	const FString CsvPathBefore = FAudioOutputWatchdog::GetCsvSinkFilePathForTest();
	const int32 NullRowsBefore = CountCsvRowsContaining(CsvPathBefore, TEXT(",NullRenderFallback,"));

	// Marked synthetic to exercise the tag: the delegate-payload assertion below verifies it rode through. The engine analytics send is skipped under GIsAutomationTesting, so no real event is posted here. EmitHealthReport logs at Warning; declare it expected (see the Simulate test for the full rationale).
	AddExpectedMessagePlain(TEXT("Audio.DeviceHealth."), ELogVerbosity::Warning);
	FAudioOutputWatchdog::DebugEmitReport(EAudioDeviceHealthReason::NullRenderFallback, /*bIsSynthetic*/ true);

	TestTrue(TEXT("OnHealthEvent fired"), bDelegateFired);
	TestTrue(TEXT("Reason is NullRenderFallback"), ObservedReason == EAudioDeviceHealthReason::NullRenderFallback);
	TestTrue(TEXT("Marked as synthetic"), bObservedSynthetic);

	FAudioOutputWatchdog::OnHealthEvent().Remove(Handle);

	// Exactly one NEW NullRenderFallback row from this emit (see the Simulate test for the fresh-file vs shared-file reasoning, and for why the on-disk read-back is best-effort on consoles).
	const FString CsvPathAfter = FAudioOutputWatchdog::GetCsvSinkFilePathForTest();
	FString Contents;
	if (!CsvPathAfter.IsEmpty() && FFileHelper::LoadFileToString(Contents, *CsvPathAfter, FFileHelper::EHashOptions::None, FILEREAD_AllowWrite))
	{
		const int32 ExpectedNullRows = (CsvPathAfter == CsvPathBefore) ? NullRowsBefore + 1 : 1;
		TestEqual(TEXT("Exactly one new NullRenderFallback row written by this run"), CountCsvRowsContaining(CsvPathAfter, TEXT(",NullRenderFallback,")), ExpectedNullRows);
	}
	else
	{
		AddInfo(TEXT("DeviceHealth CSV sink not readable on this platform; skipping on-disk row check (OnHealthEvent payload already verified)."));
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && UE_AUDIO_ENABLE_ANALYTICS
