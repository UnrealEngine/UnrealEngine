// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#include "Containers/Set.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformControls.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Interfaces/ITargetPlatformSettings.h"
#include "Interfaces/IShaderFormat.h"
#include "Misc/CoreMisc.h"
#include "Async/Async.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTargetPlatformSettingsAreReachable, "System.TargetPlatform.Manager.SettingsAreReachable", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A platform module can hand the manager one set of ITargetPlatformSettings while binding its
// ITargetPlatformControls to a different set, in which case GetTargetPlatformSettings() advertises
// objects nobody uses and hides the ones that are actually driving cooks.
bool FTargetPlatformSettingsAreReachable::RunTest(const FString& Parameters)
{
	ITargetPlatformManagerModule& TPM = GetTargetPlatformManagerRef();

	TSet<const ITargetPlatformSettings*> AdvertisedSettings;
	for (ITargetPlatformSettings* Settings : TPM.GetTargetPlatformSettings())
	{
		AdvertisedSettings.Add(Settings);
	}

	for (ITargetPlatformControls* Controls : TPM.GetTargetPlatformControls())
	{
		const ITargetPlatformSettings* BoundSettings = Controls->GetTargetPlatformSettings();
		if (!AdvertisedSettings.Contains(BoundSettings))
		{
			AddError(FString::Printf(
				TEXT("TargetPlatform '%s' uses an ITargetPlatformSettings that is missing from GetTargetPlatformSettings(). ")
				TEXT("The platform's settings module most likely constructed one instance for its own lookup map and a second for the manager."),
				*Controls->PlatformName()));
		}
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTargetPlatformFindByNameRoundTrips, "System.TargetPlatform.Manager.FindByNameRoundTrips", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// PlatformsByName is populated separately from Platforms, so a discovery pass that repopulates one
// but not the other leaves FindTargetPlatform returning stale or missing entries.
bool FTargetPlatformFindByNameRoundTrips::RunTest(const FString& Parameters)
{
	ITargetPlatformManagerModule& TPM = GetTargetPlatformManagerRef();

	for (ITargetPlatform* Platform : TPM.GetTargetPlatforms())
	{
		const FString PlatformName = Platform->PlatformName();
		const ITargetPlatform* Found = TPM.FindTargetPlatform(*PlatformName);
		if (Found != Platform)
		{
			AddError(FString::Printf(
				TEXT("FindTargetPlatform(\"%s\") returned %s, expected the instance from GetTargetPlatforms()."),
				*PlatformName,
				Found ? TEXT("a different instance") : TEXT("null")));
		}
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTargetPlatformWidensFormatSearch, "System.TargetPlatform.Manager.WidensFormatSearch", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Shader formats are gathered from the hints of the platforms being built for, so a format belonging
// to some other platform is not in the cache and has to be found by widening the search to every
// format module. Widening can only happen on the game thread, and it happens once per process, so an
// off-thread miss must refuse without spending it - otherwise a later game-thread miss cannot heal.
//
// Both halves live in one test because that one-shot is process wide: split across two tests, whichever
// ran first would decide the other's starting state.
bool FTargetPlatformWidensFormatSearch::RunTest(const FString& Parameters)
{
	ITargetPlatformManagerModule& TPM = GetTargetPlatformManagerRef();

	// What the hinted set provides today. Reading the published formats does not widen anything, which
	// matters because probing with FindShaderFormat would consume the very thing under test.
	TSet<FName> FormatsFromHints;
	for (const IShaderFormat* ShaderFormat : TPM.GetShaderFormats())
	{
		TArray<FName> Supported;
		ShaderFormat->GetSupportedFormats(Supported);
		FormatsFromHints.Append(Supported);
	}

	// A format some platform could want that the hinted set does not cover.
	FName UnhintedFormat = NAME_None;
	for (ITargetPlatformSettings* Settings : TPM.GetTargetPlatformSettings())
	{
		TArray<FName> PossibleFormats;
		Settings->GetAllPossibleShaderFormats(PossibleFormats);
		for (FName PossibleFormat : PossibleFormats)
		{
			if (!FormatsFromHints.Contains(PossibleFormat))
			{
				UnhintedFormat = PossibleFormat;
				break;
			}
		}

		if (!UnhintedFormat.IsNone())
		{
			break;
		}
	}

	if (UnhintedFormat.IsNone())
	{
		// Every format any platform could ask for is already hinted here, so there is no miss to widen
		// from. Not a failure - it means this configuration cannot exercise the path.
		AddInfo(TEXT("No unhinted shader format available in this configuration; skipping widen checks."));
		return true;
	}

	// Both branches below log deliberately, and an unexpected Error fails the test outright.
	AddExpectedErrorPlain(TEXT("was requested off the game thread"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("was not provided by the hinted modules"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

	// Off the game thread the search cannot widen, so the lookup must fail rather than half-scan. This
	// is one thread waited on, not an attempt to reproduce a race.
	//
	// EAsyncExecution::Thread rather than a task: waiting on a task lets the scheduler retract it and
	// run it inline on the waiting thread, which would quietly leave this half running on the game
	// thread and testing nothing. bRanOffGameThread below is what proves it did not.
	bool bRanOffGameThread = false;
	TFuture<const IShaderFormat*> OffGameThreadLookup = Async(EAsyncExecution::Thread,
		[&TPM, UnhintedFormat, &bRanOffGameThread]()
		{
			bRanOffGameThread = !IsInGameThread();
			return TPM.FindShaderFormat(UnhintedFormat);
		});
	const IShaderFormat* FoundOffGameThread = OffGameThreadLookup.Get();

	TestTrue(TEXT("Off-game-thread half of this test actually ran off the game thread"), bRanOffGameThread);
	TestNull(*FString::Printf(TEXT("Off-game-thread lookup of unhinted format '%s'"), *UnhintedFormat.ToString()), FoundOffGameThread);

	// The real assertion: the failed attempt above must not have consumed the one-shot widen, so the
	// game thread can still find it.
	const IShaderFormat* FoundOnGameThread = TPM.FindShaderFormat(UnhintedFormat);
	TestNotNull(*FString::Printf(TEXT("Game-thread lookup of unhinted format '%s' after widening"), *UnhintedFormat.ToString()), FoundOnGameThread);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
