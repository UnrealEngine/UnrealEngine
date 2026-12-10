// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/TestHarnessAdapter.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AutoRTFM/Testing.h"
#include "MuCO/CustomizableObjectInstance.h"
#include "MuCO/CustomizableObjectSystem.h"
#include "Modules/ModuleManager.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace
{
	UCustomizableObjectInstance* CreateInstanceWithoutObject()
	{
		// Create the system up front, because it is a one-off initialization that is not expected to happen inside a transaction.
		UCustomizableObjectSystem::GetInstance();

#if WITH_EDITOR
		// The editor loads this module at startup, and the update looks it up from inside the transaction.
		// Looking up a loaded module is transactionally safe, but loading one is not, so load it up front.
		// Without it there is no instance to test, so the caller's validity check fails the test.
		if (!FModuleManager::Get().LoadModule(TEXT("CustomizableObjectEditor")))
		{
			return nullptr;
		}
#endif
		return NewObject<UCustomizableObjectInstance>(GetTransientPackage());
	}
}

// UCustomizableObjectInstance::UpdateSkeletalMeshAsyncResult() is called from closed code in production (e.g. from Verse
// device functions). It creates an FUpdateContextPrivate, whose construction raised an AutoRTFM hazard when that type
// held a non-transactionally-safe critical section. The instance has no Customizable Object, so the update is rejected
// immediately and the callback is invoked synchronously with an error.
TEST_CASE_NAMED(FAutoRTFMMutableUpdateSkeletalMeshAsyncResultCommitTests, "AutoRTFM.Mutable.UpdateSkeletalMeshAsyncResult.Commit", "[EngineFilter][ClientContext][ServerContext][CommandletContext][ProgramContext]")
{
	TStrongObjectPtr<UCustomizableObjectInstance> Instance(CreateInstanceWithoutObject());
	REQUIRE(Instance.IsValid());

	int32 CallbackCount = 0;
	EUpdateResult Result = EUpdateResult::Success;

	AutoRTFM::Testing::Commit([&]
	{
		FInstanceUpdateNativeDelegate Callback;
		Callback.AddLambda([&](const FUpdateContext& Context)
		{
			++CallbackCount;
			Result = Context.UpdateResult;
		});

		Instance->UpdateSkeletalMeshAsyncResult(Callback);
	});

	CHECK(CallbackCount == 1);
	CHECK(Result == EUpdateResult::Error);
}

TEST_CASE_NAMED(FAutoRTFMMutableUpdateSkeletalMeshAsyncResultAbortTests, "AutoRTFM.Mutable.UpdateSkeletalMeshAsyncResult.Abort", "[EngineFilter][ClientContext][ServerContext][CommandletContext][ProgramContext]")
{
	TStrongObjectPtr<UCustomizableObjectInstance> Instance(CreateInstanceWithoutObject());
	REQUIRE(Instance.IsValid());

	int32 CallbackCount = 0;

	AutoRTFM::Testing::Abort([&]
	{
		FInstanceUpdateNativeDelegate Callback;
		Callback.AddLambda([&](const FUpdateContext&)
		{
			++CallbackCount;
		});

		Instance->UpdateSkeletalMeshAsyncResult(Callback);
		AutoRTFM::AbortTransaction();
	});

	CHECK(CallbackCount == 0);
}

#endif // WITH_DEV_AUTOMATION_TESTS
