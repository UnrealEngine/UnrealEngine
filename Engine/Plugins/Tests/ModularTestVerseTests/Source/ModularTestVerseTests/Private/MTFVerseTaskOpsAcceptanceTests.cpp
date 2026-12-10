// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MTFVerseTaskOpsAcceptanceTests.h"

#include "E2E/MTFBuiltInOps.h"
#include "E2E/MTFEnv.h"
#include "E2E/MTFObjectHandle.h"
#include "E2E/MTFRoles.h"

#include "ModularTestVerseTests.verse_test_task_base.gen.ipp"
#include "ModularTestVerseTests.verse_test_task_helper.gen.ipp"

#include "Engine/World.h"
#include "Modules/ModuleManager.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MTFVerseTaskOpsAcceptanceTests)

IMPLEMENT_MODULE(FDefaultModuleImpl, ModularTestVerseTests)

namespace verse
{
	VERSE_TEST_TASK_HELPER_IMPL();
}

namespace
{
	TStrongObjectPtr<UVerseTestTaskHelper> GServerVerseHelper;
	TWeakObjectPtr<UVerseTestTaskHelper> GDroppedServerVerseHelper;

	FMTFObjectHandle CreateServerVerseHelper(UMTFServerRole* Server)
	{
		return Server->RunInline(MTF_OP(TEXT("CreateServerVerseHelper")),
			[](UWorld* World) -> FMTFObjectHandle
			{
				verse::verse_test_task_helper* Instance = NewObject<verse::verse_test_task_helper>(World);
				GServerVerseHelper = TStrongObjectPtr<UVerseTestTaskHelper>(Instance);
				return FMTFObjectHandle::FromObject(Instance, EMTFRoleMask::Server);
			});
	}

	void ClearServerVerseHelper(UMTFServerRole* Server)
	{
		Server->RunInline(MTF_OP(TEXT("ClearServerVerseHelper")),
			[](UWorld* /*World*/)
			{
				GServerVerseHelper.Reset();
				GDroppedServerVerseHelper.Reset();
			});
	}
}

bool UTestVerseTaskOps::DispatchStart(UObject* Component, FName TaskName, FVerseTask& OutTask)
{
	verse::verse_test_task_helper* VerseHelper = Cast<verse::verse_test_task_helper>(Component);
	if (VerseHelper == nullptr)
	{
		return false;
	}

	const verse::FExecutionContext Context = verse::FExecutionContext::GetActiveContext();

	if (TaskName == FName(TEXT("RunSuccess")))
	{
		OutTask = VerseHelper->RunSimpleSuccessTask(Context);
		return true;
	}

	if (TaskName == FName(TEXT("RunFailure")))
	{
		OutTask = VerseHelper->RunSimpleFailureTask(Context);
		return true;
	}

	return false;
}

FMTFVerseTaskResult UTestVerseTaskOps::MarshalResult(const FVerseTask& Task, FName TaskName)
{
	FVerseTask MutableTask = Task;

	FMTFVerseTaskResult Result;
	Result.bSuccess = MutableTask.GetResult<bool>();
	Result.Message = Result.bSuccess ? TEXT("verse returned true") : TEXT("verse returned false");

	FMTFTestVerseTaskResult Typed;
	Typed.bVerseSuccess = Result.bSuccess;
	Typed.ObservedTaskName = TaskName;
	Result.TypedPayload = FInstancedStruct::Make<FMTFTestVerseTaskResult>(Typed);

	return Result;
}

void UMTFVerseTaskOpsAcceptanceSuite::DeclareTopology(FMTFEnvBuilder& Builder)
{
	Builder.RequireServer();
	Builder.RequireClient();
}

TSubclassOf<UModularTestSuite> UMTFVerseTaskOpsAcceptanceTestBase::GetTestSuite_Implementation() const
{
	return UMTFVerseTaskOpsAcceptanceSuite::StaticClass();
}

void UMTFVerseTaskOpsAcceptanceTestBase::Teardown_E2E_Implementation(UMTFEnv* /*Env*/, UMTFServerRole* Server, UMTFClientRole* /*Client*/)
{
	ClearServerVerseHelper(Server);
}

void UMTFVerseTaskOpsAcceptance_SuccessFlow::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* /*Client*/)
{
	const FMTFObjectHandle Handle = CreateServerVerseHelper(Server);

	UTestVerseTaskOps* VerseOps = Server->GetOps<UTestVerseTaskOps>();
	TEST_REQUIRE_TRUE(TEXT("StartVerseTask RunSuccess"),
		VerseOps->StartVerseTask(Handle, FName(TEXT("RunSuccess"))));

	const bool bDone = Env->TickUntil(TEXT("RunSimpleSuccessTask completes"),
		[VerseOps]() -> bool
		{
			return VerseOps->IsVerseTaskComplete();
		});
	TEST_REQUIRE_TRUE(TEXT("TickUntil saw completion"), bDone);

	const FMTFVerseTaskResult Result = VerseOps->GetVerseTaskResult();
	TEST_ASSERT_TRUE(TEXT("bSuccess is true on RunSuccess"), Result.bSuccess);

	const FMTFTestVerseTaskResult* Typed = Result.TypedPayload.GetPtr<FMTFTestVerseTaskResult>();
	TEST_REQUIRE_TRUE(TEXT("Typed payload non-null"), Typed != nullptr);
	TEST_ASSERT_TRUE(TEXT("Typed bVerseSuccess matches"), Typed->bVerseSuccess);
	TEST_ASSERT_TRUE(TEXT("Typed ObservedTaskName == RunSuccess"),
		Typed->ObservedTaskName == FName(TEXT("RunSuccess")));
}

void UMTFVerseTaskOpsAcceptance_FailureFlow::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* /*Client*/)
{
	const FMTFObjectHandle Handle = CreateServerVerseHelper(Server);

	UTestVerseTaskOps* VerseOps = Server->GetOps<UTestVerseTaskOps>();
	TEST_REQUIRE_TRUE(TEXT("StartVerseTask RunFailure"),
		VerseOps->StartVerseTask(Handle, FName(TEXT("RunFailure"))));

	const bool bDone = Env->TickUntil(TEXT("RunSimpleFailureTask completes"),
		[VerseOps]() -> bool
		{
			return VerseOps->IsVerseTaskComplete();
		});
	TEST_REQUIRE_TRUE(TEXT("TickUntil saw completion"), bDone);

	const FMTFVerseTaskResult Result = VerseOps->GetVerseTaskResult();
	TEST_ASSERT_FALSE(TEXT("bSuccess is false on RunFailure"), Result.bSuccess);
}

void UMTFVerseTaskOpsAcceptance_UnknownTaskRejected::RunTest_E2E_Implementation(UMTFEnv* /*Env*/, UMTFServerRole* Server, UMTFClientRole* /*Client*/)
{
	const FMTFObjectHandle Handle = CreateServerVerseHelper(Server);

	UTestVerseTaskOps* VerseOps = Server->GetOps<UTestVerseTaskOps>();
	const bool bStarted = VerseOps->StartVerseTask(Handle, FName(TEXT("BogusTaskNameThatDoesNotExist")));
	TEST_ASSERT_FALSE(TEXT("StartVerseTask returns false on unknown task name"), bStarted);
}

void UMTFVerseTaskOpsAcceptance_FinishedTaskReleasesComponent::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* /*Client*/)
{
	const FMTFObjectHandle Handle = CreateServerVerseHelper(Server);

	UTestVerseTaskOps* VerseOps = Server->GetOps<UTestVerseTaskOps>();
	TEST_REQUIRE_TRUE(TEXT("StartVerseTask RunSuccess"),
		VerseOps->StartVerseTask(Handle, FName(TEXT("RunSuccess"))));

	const bool bDone = Env->TickUntil(TEXT("RunSimpleSuccessTask completes"),
		[VerseOps]() -> bool
		{
			return VerseOps->IsVerseTaskComplete();
		});
	TEST_REQUIRE_TRUE(TEXT("TickUntil saw completion"), bDone);

	// After the test drops its own reference, only the handler could still keep the helper alive.
	Server->RunInline(MTF_OP(TEXT("DropServerVerseHelper")),
		[](UWorld* /*World*/)
		{
			GDroppedServerVerseHelper = GServerVerseHelper.Get();
			GServerVerseHelper.Reset();
		});

	Server->GetOps<UMTFBuiltInServerOps>()->CollectGarbageNow();

	const bool bHelperAlive = Server->RunInline(MTF_OP(TEXT("IsDroppedServerVerseHelperAlive")),
		[](UWorld* /*World*/) -> bool
		{
			return GDroppedServerVerseHelper.IsValid();
		});
	TEST_ASSERT_FALSE(TEXT("Helper is collected once its finished task is complete"), bHelperAlive);

	const FMTFVerseTaskResult Result = VerseOps->GetVerseTaskResult();
	TEST_ASSERT_TRUE(TEXT("Result stays readable after the task is released"), Result.bSuccess);
}
