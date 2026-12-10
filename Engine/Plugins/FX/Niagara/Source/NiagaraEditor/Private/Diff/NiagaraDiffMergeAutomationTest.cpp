// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Diff/NiagaraDiffTests.h"
#include "NiagaraSystem.h"
#include "UObject/ObjectKey.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectIterator.h"

// The commandlet runs the same cases, but only the editor has the transaction buffer that checks each take can be undone.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraDiffMergeTest, "Niagara.Editor.Diff.Merge", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNiagaraDiffMergeTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::Diff::Tests;

	TSet<FObjectKey> SystemsBefore;
	for (TObjectIterator<UNiagaraSystem> It; It; ++It)
	{
		SystemsBefore.Add(*It);
	}

	int32 NumFailed = RunMergeTests(FSoftObjectPath(TEXT("/Niagara/DefaultAssets/Templates/Systems/SimpleExplosion.SimpleExplosion")));
	NumFailed += RunMergeTests(FSoftObjectPath(TEXT("/Niagara/DefaultAssets/Templates/Systems/FountainLightweight.FountainLightweight")));
	NumFailed += RunUnitTests();
	TestEqual(TEXT("Failed merge cases and unit checks, see the log for each"), NumFailed, 0);

	// Every system copy the cases load requests a compile, which would otherwise finish, or be collected, during the tests that follow.
	for (TObjectIterator<UNiagaraSystem> It; It; ++It)
	{
		if (!SystemsBefore.Contains(*It))
		{
			It->KillAllActiveCompilations();
		}
	}
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	return true;
}

#endif
