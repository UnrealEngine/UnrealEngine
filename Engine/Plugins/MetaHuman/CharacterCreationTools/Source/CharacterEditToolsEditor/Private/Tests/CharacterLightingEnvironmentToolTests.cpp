// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CoreGlobals.h"
#include "Engine/World.h"
#include "LightingEnvironments/CharacterLightingEnvironmentState.h"
#include "LightingEnvironments/CharacterLightingEnvironmentTool.h"
#include "ScopedTransaction.h"
#include "Tools/CharacterEditAssetLock.h"
#include "Tools/LightingEnvironments/CharacterLightingEnvironmentConfig.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterLightingEnvironmentToolScriptFallbackTest,
	"CharacterCreationTools.LightingEnvironment.ScriptFallback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterLightingEnvironmentToolScriptFallbackTest::RunTest(const FString& Parameters)
{
	if (GUndo)
	{
		AddWarning(TEXT("Skipped: a transaction is already active, and canceling this test's transaction would cancel it too."));
		return true;
	}

	FScopedTransaction TestTransaction(FText::FromString(TEXT("Lighting environment tool script fallback test")));

	// No preview world is attached, so the levels are named but never streamed.
	const TStrongObjectPtr<UCharacterLightingEnvironmentConfig> Config(NewObject<UCharacterLightingEnvironmentConfig>());
	for (const FName ScenarioName : { FName(TEXT("Studio")), FName(TEXT("Split")) })
	{
		FCharacterLightingScenario& Scenario = Config->Scenarios.AddDefaulted_GetRef();
		Scenario.Name = ScenarioName;
		Scenario.Level = TSoftObjectPtr<UWorld>(FSoftObjectPath(FString::Printf(TEXT("/Game/Lighting/L_%s.L_%s"), *ScenarioName.ToString(), *ScenarioName.ToString())));
	}
	Config->DefaultScenario = TEXT("Studio");

	const TStrongObjectPtr<UCharacterLightingEnvironmentTool> Tool(NewObject<UCharacterLightingEnvironmentTool>());
	UCharacterLightingEnvironmentTool::FInitParams InitParams;
	InitParams.Config = Config.Get();
	InitParams.InitialState.ActiveEnvironmentName = TEXT("Split");
	Tool->Initialize(InitParams);
	const TSharedRef<FCharacterEditAssetLock> AssetLock = MakeShared<FCharacterEditAssetLock>(Config.Get());
	Tool->SetAssetLock(AssetLock);

	int32 Commits = 0;
	Tool->OnCommitted.AddLambda([&Commits](FConstStructView)
		{
			++Commits;
		});

	// The host re-seeds the tool with a scenario its config no longer has.
	FCharacterLightingEnvironmentState RemovedState;
	RemovedState.ActiveEnvironmentName = TEXT("Removed");
	Tool->SetState(RemovedState);
	TestEqual(TEXT("An unknown scenario falls back to the default"), Tool->GetActiveScenario(), FName(TEXT("Studio")));
	TestEqual(TEXT("Falling back commits nothing"), Commits, 0);

	Tool->ScriptSetActiveScenario(TEXT("Studio"));
	TestEqual(TEXT("Selecting the scenario fallen back to commits it"), Commits, 1);

	Tool->ScriptSetActiveScenario(TEXT("Studio"));
	TestEqual(TEXT("Selecting the committed scenario again commits nothing"), Commits, 1);

	Tool->ScriptSetActiveScenario(TEXT("Split"));
	TestEqual(TEXT("Selecting another scenario commits it"), Commits, 2);
	TestEqual(TEXT("The selected scenario is active"), Tool->GetActiveScenario(), FName(TEXT("Split")));

	Tool->SetAssetLock(nullptr);
	Tool->OnCommitted.Clear();
	Tool->Shutdown();
	TestTransaction.Cancel();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
