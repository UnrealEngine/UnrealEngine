// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Diff/NiagaraDiffTests.h"
#include "UObject/SoftObjectPath.h"

// The commandlet runs the same cases, but only the editor has the transaction buffer that checks each take can be undone.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraDiffMergeTest, "Niagara.Editor.Diff.Merge", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNiagaraDiffMergeTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::Diff::Tests;

	int32 NumFailed = RunMergeTests(FSoftObjectPath(TEXT("/Niagara/DefaultAssets/Templates/Systems/SimpleExplosion.SimpleExplosion")));
	NumFailed += RunMergeTests(FSoftObjectPath(TEXT("/Niagara/DefaultAssets/Templates/Systems/FountainLightweight.FountainLightweight")));
	NumFailed += RunUnitTests();
	TestEqual(TEXT("Failed merge cases and unit checks, see the log for each"), NumFailed, 0);
	return true;
}

#endif
