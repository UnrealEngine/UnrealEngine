// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "Settings/AudioToolkitAxisGridWidgetSettings.h"
#include "Utils/AudioToolkitAxisGridUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

#define AUDIO_TOOLKIT_AXIS_GRID_TEST_FLAGS (EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

namespace UE::Audio::WidgetToolkit::AudioToolkitAxisGridTestsPrivate
{
	void TestRatios(FAutomationTestBase& InTest, const TCHAR* InCaseName, const TArray<float>& InActual, const TArray<float>& InExpected)
	{
		if (!InTest.TestEqual(FString::Printf(TEXT("%s: line count"), InCaseName), InActual.Num(), InExpected.Num()))
		{
			return;
		}

		for (int32 Index = 0; Index < InExpected.Num(); ++Index)
		{
			InTest.TestEqual(FString::Printf(TEXT("%s: line %d"), InCaseName, Index), InActual[Index], InExpected[Index], 1.0e-4f);
		}
	}
}

// Minor lines: evenly within each gap between the majors, carried on past the outer majors to the edges, never on a major;
// gaps too narrow for their minors get none, and the division count is clamped.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitAxisGridMinorRatiosTest, "AudioWidgetToolkit.AxisGrid.MinorRatios", AUDIO_TOOLKIT_AXIS_GRID_TEST_FLAGS)
bool FAudioToolkitAxisGridMinorRatiosTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace UE::Audio::WidgetToolkit::AudioToolkitAxisGridTestsPrivate;

	TArray<float> Minors;

	// Majors every quarter from 0, five segments each: minors every 0.05, including past the last major up to 1.
	AxisGridUtils::BuildMinorRatios({ 0.0f, 0.25f, 0.5f, 0.75f }, 5, 0.0f, Minors);

	TArray<float> Expected;

	for (int32 Step = 1; Step < 20; ++Step)
	{
		if (Step % 5 != 0)
		{
			Expected.Add(static_cast<float>(Step) * 0.05f);
		}
	}

	TestRatios(*this, TEXT("Quarters in fifths"), Minors, Expected);

	// Majors offset from the edge: the minors carry on before the first major too.
	AxisGridUtils::BuildMinorRatios({ 0.1f, 0.3f }, 2, 0.0f, Minors);
	TestRatios(*this, TEXT("Offset halves"), Minors, { 0.0f, 0.2f, 0.4f, 0.6f, 0.8f, 1.0f });

	// Uneven majors: each gap is halved on its own; the outer gaps' spacing carries on to the edges.
	AxisGridUtils::BuildMinorRatios({ 0.25f, 0.75f, 0.85f }, 2, 0.0f, Minors);
	TestRatios(*this, TEXT("Uneven halves"), Minors, { 0.0f, 0.5f, 0.8f, 0.9f, 1.0f });

	// Minor spacing 0.05 in the wide gap, 0.01 in the narrow one: a 0.02 minimum leaves the narrow gap and the edge beyond it bare.
	AxisGridUtils::BuildMinorRatios({ 0.0f, 0.25f, 0.3f }, 5, 0.02f, Minors);
	TestRatios(*this, TEXT("Narrow gap skipped"), Minors, { 0.05f, 0.1f, 0.15f, 0.2f });

	// A major repeated at an edge: the edge minors follow the gap to the next distinct major.
	AxisGridUtils::BuildMinorRatios({ 0.25f, 0.25f, 0.75f }, 2, 0.0f, Minors);
	TestRatios(*this, TEXT("Repeated first major"), Minors, { 0.0f, 0.5f, 1.0f });

	AxisGridUtils::BuildMinorRatios({ 0.25f, 0.75f, 0.75f }, 2, 0.0f, Minors);
	TestRatios(*this, TEXT("Repeated last major"), Minors, { 0.0f, 0.5f, 1.0f });

	AxisGridUtils::BuildMinorRatios({ 0.0f, 1.0f }, 1000, 0.0f, Minors);
	TestEqual(TEXT("Division count clamped"), Minors.Num(), AxisGridWidgetSettingsDefaults::MaxMinorDivisions - 1);

	AxisGridUtils::BuildMinorRatios({ 0.0f, 0.5f }, 1, 0.0f, Minors);
	TestEqual(TEXT("One division: no minors"), Minors.Num(), 0);

	AxisGridUtils::BuildMinorRatios({ 0.5f }, 5, 0.0f, Minors);
	TestEqual(TEXT("One major: no minors"), Minors.Num(), 0);

	AxisGridUtils::BuildMinorRatios({}, 5, 0.0f, Minors);
	TestEqual(TEXT("No majors: no minors"), Minors.Num(), 0);

	return true;
}

#undef AUDIO_TOOLKIT_AXIS_GRID_TEST_FLAGS

#endif // WITH_DEV_AUTOMATION_TESTS
