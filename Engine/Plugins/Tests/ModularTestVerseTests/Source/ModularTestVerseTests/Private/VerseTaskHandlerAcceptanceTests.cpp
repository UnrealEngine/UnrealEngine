// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseTaskHandlerAcceptanceTests.h"

#include "E2E/MTFEnv.h"
#include "E2E/MTFRoles.h"

#include "StructUtils/InstancedStruct.h"

#include "ModularTestVerseTests.verse_task_handler_acceptance_scenarios.gen.ipp"
#include "ModularTestVerseTests.verse_task_handler_acceptance_unhandled_scenario.gen.ipp"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseTaskHandlerAcceptanceTests)

namespace verse
{
	VERSE_TASK_HANDLER_ACCEPTANCE_SCENARIOS_IMPL();
	VERSE_TASK_HANDLER_ACCEPTANCE_UNHANDLED_SCENARIO_IMPL();
}

FMTFVerseTaskResult UVerseTaskHandlerTestOps::MarshalResult(const FVerseTask& Task, FName TaskName)
{
	FVerseTask MutableTask = Task;

	FMTFVerseTaskResult Result;
	Result.bSuccess = MutableTask.GetResult<bool>();
	Result.Message = Result.bSuccess ? TEXT("verse returned true") : TEXT("verse returned false");

	FVerseTaskHandlerAcceptanceResult Typed;
	Typed.bVerseSuccess = Result.bSuccess;
	Typed.ObservedTaskName = TaskName;
	Result.TypedPayload = FInstancedStruct::Make<FVerseTaskHandlerAcceptanceResult>(Typed);

	return Result;
}

void UVerseTaskHandlerAcceptanceSuite::DeclareTopology(FMTFEnvBuilder& Builder)
{
	Builder.RequireServer();
	Builder.RequireClient();
}

TSubclassOf<UModularTestSuite> UVerseTaskHandlerAcceptanceTestBase::GetTestSuite_Implementation() const
{
	return UVerseTaskHandlerAcceptanceSuite::StaticClass();
}

FActorHandle UVerseTaskHandlerAcceptanceTestBase::SpawnHandlerActor(UMTFServerRole* Server, const TSubclassOf<AActor>& HandlerClass) const
{
	return Server->GetOps<UMTFBuiltInServerOps>()->SpawnActor(HandlerClass, FTransform::Identity);
}

void UVerseTaskHandlerAcceptanceTestBase::Teardown_E2E_Implementation(UMTFEnv* /*Env*/, UMTFServerRole* Server, UMTFClientRole* /*Client*/)
{
	if (HandlerHandle.IsValid())
	{
		Server->GetOps<UMTFBuiltInServerOps>()->DestroyActor(HandlerHandle);
	}
}

void UVerseTaskHandlerAcceptance_SuccessFlow::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* /*Client*/)
{
	HandlerHandle = SpawnHandlerActor(Server);
	TEST_REQUIRE_TRUE(TEXT("Verse task handler scenario actor spawned"), HandlerHandle.IsValid());

	UVerseTaskHandlerTestOps* VerseOps = Server->GetOps<UVerseTaskHandlerTestOps>();
	TEST_REQUIRE_TRUE(TEXT("StartVerseTaskOnActor RunSuccess"),
		VerseOps->StartVerseTaskOnActor(HandlerHandle, FName(TEXT("RunSuccess"))));

	const bool bDone = Env->TickUntil(TEXT("RunNamedTask(RunSuccess) completes"),
		[VerseOps]() -> bool
		{
			return VerseOps->IsVerseTaskComplete();
		});
	TEST_REQUIRE_TRUE(TEXT("TickUntil saw completion"), bDone);

	const FMTFVerseTaskResult Result = VerseOps->GetVerseTaskResult();
	TEST_ASSERT_TRUE(TEXT("bSuccess is true on RunSuccess"), Result.bSuccess);

	const FVerseTaskHandlerAcceptanceResult* Typed = Result.TypedPayload.GetPtr<FVerseTaskHandlerAcceptanceResult>();
	TEST_REQUIRE_TRUE(TEXT("Typed payload non-null"), Typed != nullptr);
	TEST_ASSERT_TRUE(TEXT("Typed bVerseSuccess matches"), Typed->bVerseSuccess);
	TEST_ASSERT_TRUE(TEXT("Typed ObservedTaskName == RunSuccess"),
		Typed->ObservedTaskName == FName(TEXT("RunSuccess")));
}

void UVerseTaskHandlerAcceptance_FailureFlow::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* /*Client*/)
{
	HandlerHandle = SpawnHandlerActor(Server);
	TEST_REQUIRE_TRUE(TEXT("Verse task handler scenario actor spawned"), HandlerHandle.IsValid());

	UVerseTaskHandlerTestOps* VerseOps = Server->GetOps<UVerseTaskHandlerTestOps>();
	TEST_REQUIRE_TRUE(TEXT("StartVerseTaskOnActor RunFailure"),
		VerseOps->StartVerseTaskOnActor(HandlerHandle, FName(TEXT("RunFailure"))));

	const bool bDone = Env->TickUntil(TEXT("RunNamedTask(RunFailure) completes"),
		[VerseOps]() -> bool
		{
			return VerseOps->IsVerseTaskComplete();
		});
	TEST_REQUIRE_TRUE(TEXT("TickUntil saw completion"), bDone);

	const FMTFVerseTaskResult Result = VerseOps->GetVerseTaskResult();
	TEST_ASSERT_FALSE(TEXT("bSuccess is false on RunFailure"), Result.bSuccess);

	const FVerseTaskHandlerAcceptanceResult* Typed = Result.TypedPayload.GetPtr<FVerseTaskHandlerAcceptanceResult>();
	TEST_REQUIRE_TRUE(TEXT("Typed payload non-null"), Typed != nullptr);
	TEST_ASSERT_TRUE(TEXT("Typed ObservedTaskName == RunFailure"),
		Typed->ObservedTaskName == FName(TEXT("RunFailure")));
}

void UVerseTaskHandlerAcceptance_UnknownTaskName::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* /*Client*/)
{
	HandlerHandle = SpawnHandlerActor(Server, verse::verse_task_handler_acceptance_unhandled_scenario::StaticClass());
	TEST_REQUIRE_TRUE(TEXT("Verse task handler scenario actor spawned"), HandlerHandle.IsValid());

	UVerseTaskHandlerTestOps* VerseOps = Server->GetOps<UVerseTaskHandlerTestOps>();
	TEST_REQUIRE_TRUE(TEXT("StartVerseTaskOnActor accepts an unrecognized name"),
		VerseOps->StartVerseTaskOnActor(HandlerHandle, FName(TEXT("BogusTaskNameThatDoesNotExist"))));

	const bool bDone = Env->TickUntil(TEXT("RunNamedTask(unknown) completes"),
		[VerseOps]() -> bool
		{
			return VerseOps->IsVerseTaskComplete();
		});
	TEST_REQUIRE_TRUE(TEXT("TickUntil saw completion"), bDone);

	const FMTFVerseTaskResult Result = VerseOps->GetVerseTaskResult();
	TEST_ASSERT_FALSE(TEXT("Unrecognized task name completes as failure, not success"), Result.bSuccess);

	const FVerseTaskHandlerAcceptanceResult* Typed = Result.TypedPayload.GetPtr<FVerseTaskHandlerAcceptanceResult>();
	TEST_REQUIRE_TRUE(TEXT("Typed payload non-null"), Typed != nullptr);
	TEST_ASSERT_TRUE(TEXT("Typed ObservedTaskName == BogusTaskNameThatDoesNotExist"),
		Typed->ObservedTaskName == FName(TEXT("BogusTaskNameThatDoesNotExist")));
}
