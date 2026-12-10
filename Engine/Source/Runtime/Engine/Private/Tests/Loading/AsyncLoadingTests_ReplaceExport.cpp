// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/Loading/AsyncLoadingTests_Shared.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::LoadingTests::ReplaceExport
{
	const TCHAR* const SubobjectName = TEXT("Subobject");
	const TCHAR* const LateObjectName = TEXT("LateObject");
}

/**
 * Loading a package that is already in memory adopts its loaded exports as they are. Adopted exports carry no async loading
 * phase flag, so the game thread can still find one and replace it in place with NewObject while the load is in flight.
 * If the load moves its exports to phase 2 while that replacement is being constructed, the export is still RF_NeedInitialization.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FLoadingTests_ReplaceExport_FoundInMemoryDuringConstruction,
	FLoadingTests_ZenLoaderOnly_Base,
	TEXT("System.Engine.Loading.ReplaceExport.FoundInMemoryDuringConstruction"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FLoadingTests_ReplaceExport_FoundInMemoryDuringConstruction::RunTest(const FString& Parameters)
{
	using namespace UE::LoadingTests::ReplaceExport;

	// The test stops the load between two loader steps by ticking it from the game thread with a time limit
	if (IsAsyncLoadingMultithreaded())
	{
		AddInfo(TEXT("Skipped: the async loading thread is enabled, this test needs the loader to be ticked by the game thread"));
		return true;
	}

	FLoadingTestsScope LoadingTestScope(this,
		[](FLoadingTestsScope& Scope)
		{
			Scope.Object1->HardReference = NewObject<UAsyncLoadingTests_Shared>(Scope.Object1, SubobjectName);
			// Only there so the second load has a postload to run right before moving the package to phase 2
			Scope.Object1->HardReference2 = NewObject<UAsyncLoadingTests_Shared>(Scope.Package1, LateObjectName, RF_Public);
		}
	);

	LoadPackage(nullptr, FLoadingTestsScope::PackagePath1, LOAD_None);

	UAsyncLoadingTests_Shared* Object1 = FindObject<UAsyncLoadingTests_Shared>(nullptr, FLoadingTestsScope::ObjectPath1);
	if (!TestNotNull(TEXT("The object should have been loaded"), Object1))
	{
		return false;
	}

	UAsyncLoadingTests_Shared* Subobject = Cast<UAsyncLoadingTests_Shared>(Object1->HardReference);
	if (!TestNotNull(TEXT("The subobject should have been loaded"), Subobject) ||
		!TestTrue(TEXT("The subobject should have been fully loaded"), Subobject->HasAnyFlags(RF_LoadCompleted)))
	{
		return false;
	}

	// Collect the late object so the second load has to create it again, while the object and the subobject stay in memory
	Object1->HardReference2 = nullptr;
	{
		TGuardValue<bool> GuardIsInitialLoad(GIsInitialLoad, false);
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	}
	if (!TestNull(TEXT("The late object should have been garbage collected"), FindObject<UAsyncLoadingTests_Shared>(Object1->GetPackage(), LateObjectName)))
	{
		return false;
	}

	UAsyncLoadingTests_Shared::OnIsPostLoadThreadSafe.BindLambda(
		[](const UAsyncLoadingTests_Shared* Object)
		{
			return Object->GetFName() == LateObjectName;
		}
	);

	bool bLateObjectPostLoaded = false;
	UAsyncLoadingTests_Shared::OnPostLoad.BindLambda(
		[&bLateObjectPostLoaded](UAsyncLoadingTests_Shared* Object)
		{
			if (Object->GetFName() == LateObjectName)
			{
				bLateObjectPostLoaded = true;
				// Outlast the tick's time limit so the loader gives control back right after this postload
				FPlatformProcess::Sleep(0.01f);
			}
		}
	);

	const int32 RequestId = LoadPackageAsync(FLoadingTestsScope::PackagePath1);

	const double StartTime = FPlatformTime::Seconds();
	while (!bLateObjectPostLoaded && FPlatformTime::Seconds() - StartTime < 10.0)
	{
		ProcessAsyncLoading(true, false, 0.001);
	}

	if (!TestTrue(TEXT("The late object should have been postloaded by the thread-safe postload phase"), bLateObjectPostLoaded) ||
		!TestTrue(TEXT("The package should still be loading"), IsAsyncLoading()) ||
		!TestTrue(TEXT("The subobject should have been adopted untouched"), Subobject->HasAnyFlags(RF_LoadCompleted)))
	{
		return false;
	}

	bool bFlushedDuringConstruction = false;
	UAsyncLoadingTests_Shared::OnConstruct.BindLambda(
		[this, Subobject, RequestId, &bFlushedDuringConstruction](UAsyncLoadingTests_Shared* Object)
		{
			if (Object == Subobject && !bFlushedDuringConstruction)
			{
				bFlushedDuringConstruction = true;
				TestTrue(TEXT("The subobject should be replaced in place"), Object->HasAnyFlags(RF_NeedInitialization));
				// Let the load run while the replacement is constructed, like the async loading thread does when the game thread replaces the object
				FlushAsyncLoading(RequestId);
			}
		}
	);

	UAsyncLoadingTests_Shared* Replacement = NewObject<UAsyncLoadingTests_Shared>(Object1, SubobjectName, RF_Transactional);

	TestTrue(TEXT("The load should have been flushed during the replacement's construction"), bFlushedDuringConstruction);
	TestTrue(TEXT("The replacement should reuse the subobject's address"), Replacement == Subobject);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
