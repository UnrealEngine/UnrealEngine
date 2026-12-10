// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#include "Containers/Set.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformControls.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Interfaces/ITargetPlatformSettings.h"
#include "Misc/CoreMisc.h"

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

#endif // WITH_DEV_AUTOMATION_TESTS
