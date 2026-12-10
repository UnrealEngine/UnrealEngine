// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_WORKER

#include "SlateCoreTestHelpers.h"

// Tests for FSlateApplicationBase (Application/).

/** GetSafeZoneRatio must not divide by a zero display size. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateCoreSafeZoneRatioZeroDisplayTest, "Slate.Core.Application.SafeZoneRatioZeroDisplay", UE::Slate::Test::CoreHelpers::TestFlags)
bool FSlateCoreSafeZoneRatioZeroDisplayTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::CoreHelpers;

	if (!FSlateApplicationBase::IsInitialized())
	{
		AddWarning(TEXT("Slate is not initialized."));
		return true;
	}

	FSlateApplicationBase& Application = FSlateApplicationBase::Get();
	if (Application.IsCustomSafeZoneSet())
	{
		AddInfo(TEXT("A custom safe zone is set, the display metrics are not used."));
		return true;
	}

	FDisplayMetrics& Metrics = FSlateApplicationBaseAccessor::AccessDisplayMetrics(Application);
	const FDisplayMetrics SavedMetrics = Metrics;

	Metrics.PrimaryDisplayWidth = 0;
	Metrics.PrimaryDisplayHeight = 0;
	Metrics.TitleSafePaddingSize = FVector4(0.0, 0.0, 0.0, 0.0);
	FMargin SafeZoneRatio;
	FSlateApplicationBaseAccessor::CallGetSafeZoneRatio(Application, SafeZoneRatio);

	Metrics.TitleSafePaddingSize = FVector4(10.0, 20.0, 30.0, 40.0);
	FMargin SafeZoneRatioWithPadding;
	FSlateApplicationBaseAccessor::CallGetSafeZoneRatio(Application, SafeZoneRatioWithPadding);

	Metrics = SavedMetrics;

	auto IsFiniteMargin = [](const FMargin& Margin)
		{
			return FMath::IsFinite(Margin.Left) && FMath::IsFinite(Margin.Top) && FMath::IsFinite(Margin.Right) && FMath::IsFinite(Margin.Bottom);
		};
	TestTrue(TEXT("The safe zone ratio is finite for a 0x0 display without padding"), IsFiniteMargin(SafeZoneRatio));
	TestTrue(TEXT("The safe zone ratio is finite for a 0x0 display with padding"), IsFiniteMargin(SafeZoneRatioWithPadding));

	// Valid display sizes still divide the padding by half the display size.
	Metrics.PrimaryDisplayWidth = 200;
	Metrics.PrimaryDisplayHeight = 100;
	Metrics.TitleSafePaddingSize = FVector4(10.0, 20.0, 30.0, 40.0);
	FMargin SafeZoneRatioValid;
	FSlateApplicationBaseAccessor::CallGetSafeZoneRatio(Application, SafeZoneRatioValid);
	Metrics = SavedMetrics;
	TestEqual(TEXT("Left ratio for a valid display"), SafeZoneRatioValid.Left, 0.1f);
	TestEqual(TEXT("Top ratio for a valid display"), SafeZoneRatioValid.Top, 0.4f);
	TestEqual(TEXT("Right ratio for a valid display"), SafeZoneRatioValid.Right, 0.3f);
	TestEqual(TEXT("Bottom ratio for a valid display"), SafeZoneRatioValid.Bottom, 0.8f);

	return true;
}

#endif // WITH_AUTOMATION_WORKER
