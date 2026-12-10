// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/Loading/AsyncLoadingTests_Shared.h"
#include "Async/ManualResetEvent.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTLS.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "UObject/LinkerLoad.h"
#include "UObject/UObjectGlobals.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 * Tests for a race between parallel export preloading and an object still being serialized by another package's load.
 *
 * The linker that owns an object clears RF_NeedLoad under its own mutex *before* serializing the object, so a cleared
 * RF_NeedLoad doesn't mean the object is ready. FLinkerLoad::Preload(Object) called on another package's linker has to
 * wait on the mutex of the owning linker; if it only tests RF_NeedLoad under the calling linker's mutex, it returns
 * while the object is still being serialized on another thread.
 *
 * Real-world consequence (UEFN Verse Device Validation): FInstancedStruct::Serialize, running on a parallel preload worker,
 * calls Ar.Preload(UserDefinedStruct) and then allocates GetStructureSize() bytes. The struct was still being serialized
 * by its own package (size not linked yet -> 0), so a 1-byte buffer was allocated and the full 96-byte struct was then
 * serialized into it, corrupting the heap.
 *
 * Each test holds Object1 (Package1) in the middle of its Serialize (RF_NeedLoad already cleared) and, from Object2's
 * Serialize (Package2), calls Ar.Preload(Object1) and checks that Object1 finished serializing. Timeouts keep the test
 * from deadlocking if the loader happens to serialize the two packages on the same thread or in dependency order; in that
 * case the race was not exercised and the test reports it instead of passing silently.
 */
class FLoadingTests_ParallelPreload_Base : public FLoadingTests_ZenLoaderOnly_Base
{
public:
	using FLoadingTests_ZenLoaderOnly_Base::FLoadingTests_ZenLoaderOnly_Base;
protected:
	bool CanRunInEnvironment(const FString& TestParams, FString* OutReason, bool* OutWarn) const override
	{
		if (!FLoadingTests_ZenLoaderOnly_Base::CanRunInEnvironment(TestParams, OutReason, OutWarn))
		{
			return false;
		}

		// Without multithreaded loading the two objects are serialized one after the other on the same thread.
		const IConsoleVariable* AllowMultithreadedLoading = IConsoleManager::Get().FindConsoleVariable(TEXT("s.AllowMultithreadedLoading"));
		if (AllowMultithreadedLoading == nullptr || !AllowMultithreadedLoading->GetBool())
		{
			if (OutReason)
			{
				*OutReason = FString::Printf(TEXT("Test %s requires s.AllowMultithreadedLoading=1"), *GetTestName());
			}
			return false;
		}

		return true;
	}
};

namespace UE::LoadingTests::ParallelPreload
{
	struct FRaceState
	{
		UE::FManualResetEvent Object1SerializeStarted;
		UE::FManualResetEvent Object2DoneChecking;
		std::atomic<bool> bObject1SerializeFinished = false;
		std::atomic<bool> bChecked = false;
		std::atomic<bool> bPreloadReturnedEarly = false;
		std::atomic<uint32> Object1ThreadId = 0;
		std::atomic<uint32> Object2ThreadId = 0;
		std::atomic<bool> bObject2OnParallelWorker = false;
	};

	static constexpr double WaitSeconds = 5.0;

	// Binds OnSerialize so that Object1 blocks mid-serialization and Object2 preloads it. GetObject1 returns the object
	// Object2 should preload (through its import, or by finding it in memory).
	static void BindSerializeHooks(FRaceState& State, TFunction<UObject*(UAsyncLoadingTests_Shared*)> GetObject1)
	{
		UAsyncLoadingTests_Shared::OnSerialize.BindLambda(
			[&State, GetObject1 = MoveTemp(GetObject1)](FArchive& Ar, UAsyncLoadingTests_Shared* Object)
			{
				if (!Ar.IsLoading())
				{
					return;
				}

				const FString Path = Object->GetPathName();
				if (Path == FLoadingTestsScope::ObjectPath1)
				{
					// RF_NeedLoad was cleared before Serialize was called; stay "mid-serialization" until Object2 checked.
					State.Object1ThreadId = FPlatformTLS::GetCurrentThreadId();
					State.Object1SerializeStarted.Notify();
					State.Object2DoneChecking.WaitFor(UE::FMonotonicTimeSpan::FromSeconds(WaitSeconds));
					State.bObject1SerializeFinished = true;
				}
				else if (Path == FLoadingTestsScope::ObjectPath2)
				{
					State.Object2ThreadId = FPlatformTLS::GetCurrentThreadId();
					State.bObject2OnParallelWorker = IsInParallelLoadingThread();

					if (State.Object1SerializeStarted.WaitFor(UE::FMonotonicTimeSpan::FromSeconds(WaitSeconds)) && !State.bObject1SerializeFinished)
					{
						if (UObject* Object1 = GetObject1(Object))
						{
							// This is what FInstancedStruct::Serialize does for its UScriptStruct before sizing its allocation.
							Ar.Preload(Object1);
							State.bPreloadReturnedEarly = !State.bObject1SerializeFinished;
							State.bChecked = true;
						}
					}
					State.Object2DoneChecking.Notify();
				}
			}
		);
	}

	static void ReportResult(FAutomationTestBase& Test, const FRaceState& State)
	{
		if (!State.bChecked)
		{
			Test.AddWarning(FString::Printf(TEXT("Race not exercised: Object1 and Object2 were not serialized concurrently (Object1 thread %u, Object2 thread %u, Object2 on parallel worker: %s)."),
				State.Object1ThreadId.load(), State.Object2ThreadId.load(), State.bObject2OnParallelWorker ? TEXT("yes") : TEXT("no")));
			return;
		}

		Test.AddInfo(FString::Printf(TEXT("Object1 serialized on thread %u, Object2 on thread %u (parallel worker: %s)"),
			State.Object1ThreadId.load(), State.Object2ThreadId.load(), State.bObject2OnParallelWorker ? TEXT("yes") : TEXT("no")));
		Test.TestFalse(TEXT("FLinkerLoad::Preload of an object owned by another linker must not return before that object has finished serializing"), State.bPreloadReturnedEarly.load());
	}
}

/**
 * Object2 references Object1 through an import (hard reference), like an asset holding an FInstancedStruct whose
 * UScriptStruct lives in another package.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FLoadingTests_ParallelPreload_PreloadImportMidSerialize,
	FLoadingTests_ParallelPreload_Base,
	TEXT("System.Engine.Loading.ParallelPreload.PreloadOfImportWaitsForSerialize"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FLoadingTests_ParallelPreload_PreloadImportMidSerialize::RunTest(const FString& Parameters)
{
	using namespace UE::LoadingTests::ParallelPreload;

	// The editor may restrict saving to /Engine (e.g. UEFN); the test packages are temporary, so allow saving them.
	TGuardValue<FCoreUObjectDelegates::FIsPackageOKToSaveDelegate> AllowTestPackageSave(FCoreUObjectDelegates::IsPackageOKToSaveDelegate, FCoreUObjectDelegates::FIsPackageOKToSaveDelegate());

	FLoadingTestsScope LoadingTestScope(this, [](FLoadingTestsScope& Scope)
	{
		Scope.Object2->HardReference = Scope.Object1;
	});

	FRaceState State;
	BindSerializeHooks(State, [](UAsyncLoadingTests_Shared* Object2) { return Object2->HardReference.Get(); });

	// Request both packages at once so they can be processed concurrently.
	LoadPackageAsync(FLoadingTestsScope::PackagePath1);
	LoadPackageAsync(FLoadingTestsScope::PackagePath2);
	FlushAsyncLoading();

	UAsyncLoadingTests_Shared::OnSerialize.Unbind();
	ReportResult(*this, State);
	return true;
}

/**
 * Object2 finds Object1 in memory (no import dependency between the packages), so the loader has no ordering constraint
 * and the two serializations can overlap. Isolates the FLinkerLoad::Preload contract from package dependency ordering.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FLoadingTests_ParallelPreload_PreloadForeignObjectMidSerialize,
	FLoadingTests_ParallelPreload_Base,
	TEXT("System.Engine.Loading.ParallelPreload.PreloadOfForeignObjectWaitsForSerialize"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FLoadingTests_ParallelPreload_PreloadForeignObjectMidSerialize::RunTest(const FString& Parameters)
{
	using namespace UE::LoadingTests::ParallelPreload;

	// The editor may restrict saving to /Engine (e.g. UEFN); the test packages are temporary, so allow saving them.
	TGuardValue<FCoreUObjectDelegates::FIsPackageOKToSaveDelegate> AllowTestPackageSave(FCoreUObjectDelegates::IsPackageOKToSaveDelegate, FCoreUObjectDelegates::FIsPackageOKToSaveDelegate());

	FLoadingTestsScope LoadingTestScope(this, [](FLoadingTestsScope& Scope)
	{
		// Soft reference only: no import, so no dependency between Package2 and Package1.
		Scope.Object2->SoftReference = Scope.Object1;
	});

	FRaceState State;
	BindSerializeHooks(State, [](UAsyncLoadingTests_Shared*) -> UObject* { return FindObject<UAsyncLoadingTests_Shared>(nullptr, FLoadingTestsScope::ObjectPath1); });

	LoadPackageAsync(FLoadingTestsScope::PackagePath1);
	LoadPackageAsync(FLoadingTestsScope::PackagePath2);
	FlushAsyncLoading();

	UAsyncLoadingTests_Shared::OnSerialize.Unbind();
	ReportResult(*this, State);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
