// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "VerseInteropTypes.h"
#include "VerseVM/VVMCoroutine.h"

#include "ModularTestVerseTests.verse_test_task_base.gen.h"
#include "ModularTestVerseTests.verse_test_task_helper.gen.h"

#include "E2E/MTFE2ETest.h"
#include "E2E/ModularTestE2ESuite.h"
#include "MTFVerseTaskOps.h"

#include "MTFVerseTaskOpsAcceptanceTests.generated.h"

UCLASS(MinimalAPI)
class UVerseTestTaskHelper : public UObject
{
	GENERATED_BODY()
};

namespace verse
{
	class verse_test_task_helper : public UVerseTestTaskHelper
	{
		VERSE_TEST_TASK_HELPER_DEF();
	};
}

USTRUCT(BlueprintType)
struct FMTFTestVerseTaskResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "MTF|VerseTaskTests")
	bool bVerseSuccess = false;

	UPROPERTY(BlueprintReadOnly, Category = "MTF|VerseTaskTests")
	FName ObservedTaskName;
};

UCLASS()
class UTestVerseTaskOps : public UMTFVerseTaskOps
{
	GENERATED_BODY()

protected:
	virtual bool DispatchStart(UObject* Component, FName TaskName, FVerseTask& OutTask) override;
	virtual FMTFVerseTaskResult MarshalResult(const FVerseTask& Task, FName TaskName) override;
};

UCLASS()
class UMTFVerseTaskOpsAcceptanceSuite : public UE2EModularTestSuite
{
	GENERATED_BODY()

public:
	virtual void DeclareTopology(FMTFEnvBuilder& Builder) override;
};

UCLASS(Abstract)
class UMTFVerseTaskOpsAcceptanceTestBase : public UMTFE2ETest
{
	GENERATED_BODY()

public:
	virtual TSubclassOf<UModularTestSuite> GetTestSuite_Implementation() const override;
	virtual void Teardown_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};

UCLASS()
class UMTFVerseTaskOpsAcceptance_SuccessFlow : public UMTFVerseTaskOpsAcceptanceTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};

UCLASS()
class UMTFVerseTaskOpsAcceptance_FailureFlow : public UMTFVerseTaskOpsAcceptanceTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};

UCLASS()
class UMTFVerseTaskOpsAcceptance_UnknownTaskRejected : public UMTFVerseTaskOpsAcceptanceTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};

// The handler outlives each test, so once a task finishes it must not keep the object the task ran against reachable.
// A retained task frame keeps that object's world or plugin content alive, which fails world teardown.
UCLASS()
class UMTFVerseTaskOpsAcceptance_FinishedTaskReleasesComponent : public UMTFVerseTaskOpsAcceptanceTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};
