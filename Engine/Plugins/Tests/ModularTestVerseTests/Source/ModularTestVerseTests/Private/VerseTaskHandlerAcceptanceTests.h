// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "E2E/MTFActorHandle.h"
#include "E2E/MTFBuiltInOps.h"
#include "E2E/MTFE2ETest.h"
#include "E2E/ModularTestE2ESuite.h"
#include "VerseTaskHandler.h"
#include "VerseTaskHandlerOps.h"

#include "ModularTestVerseTests.verse_task_handler_acceptance_scenarios.gen.h"
#include "ModularTestVerseTests.verse_task_handler_acceptance_unhandled_scenario.gen.h"

#include "VerseTaskHandlerAcceptanceTests.generated.h"

namespace verse
{
	class verse_task_handler_acceptance_scenarios : public verse::verse_task_handler
	{
		VERSE_TASK_HANDLER_ACCEPTANCE_SCENARIOS_DEF();
	};

	class verse_task_handler_acceptance_unhandled_scenario : public verse::verse_task_handler
	{
		VERSE_TASK_HANDLER_ACCEPTANCE_UNHANDLED_SCENARIO_DEF();
	};
}

USTRUCT(BlueprintType)
struct FVerseTaskHandlerAcceptanceResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "MTF|VerseTaskHandlerTests")
	bool bVerseSuccess = false;

	UPROPERTY(BlueprintReadOnly, Category = "MTF|VerseTaskHandlerTests")
	FName ObservedTaskName;
};

UCLASS()
class UVerseTaskHandlerTestOps : public UMTFVerseTaskHandlerOps
{
	GENERATED_BODY()

protected:
	virtual FMTFVerseTaskResult MarshalResult(const FVerseTask& Task, FName TaskName) override;
};

UCLASS()
class UVerseTaskHandlerAcceptanceSuite : public UE2EModularTestSuite
{
	GENERATED_BODY()

public:
	virtual void DeclareTopology(FMTFEnvBuilder& Builder) override;
};

UCLASS(Abstract)
class UVerseTaskHandlerAcceptanceTestBase : public UMTFE2ETest
{
	GENERATED_BODY()

public:
	virtual TSubclassOf<UModularTestSuite> GetTestSuite_Implementation() const override;
	virtual void Teardown_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;

protected:
	FActorHandle SpawnHandlerActor(UMTFServerRole* Server, const TSubclassOf<AActor>& HandlerClass = verse::verse_task_handler_acceptance_scenarios::StaticClass()) const;

	UPROPERTY()
	FActorHandle HandlerHandle;
};

UCLASS()
class UVerseTaskHandlerAcceptance_SuccessFlow : public UVerseTaskHandlerAcceptanceTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};

UCLASS()
class UVerseTaskHandlerAcceptance_FailureFlow : public UVerseTaskHandlerAcceptanceTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};

// Spawns a handler with no RunNamedTask override: an unmatched TaskName completes as a failure via
// RunNamedTask's own base-class contract, not a rejected start, and not this suite's own case statement.
UCLASS()
class UVerseTaskHandlerAcceptance_UnknownTaskName : public UVerseTaskHandlerAcceptanceTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};
