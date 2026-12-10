// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/UnrealString.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HeadMeshFromSkeletalMesh.h"
#include "Misc/PackageName.h"
#include "Tasks/Task.h"
#include "Templates/Function.h"
#include "TextureSynthesisTypes.h"
#include "UObject/UObjectGlobals.h"

#include <atomic>

/** Helpers of the texture synthesis automation tests. */
namespace UE::TextureSynthesis::Tests
{
	/**
	 * The FNv1 test head of the plugin's verification (DESIGN.md section 19). It is content of another plugin,
	 * which TextureSynthesis does not depend on, so the tests that need it skip without it.
	 */
	inline const TCHAR* const TestFaceMeshPackage = TEXT("/MetaHumanFortClass/SkeletalMeshEditToolPack/Face/SKM_Fort_FaceArchetype");
	inline const TCHAR* const TestFaceMeshPath = TEXT("/MetaHumanFortClass/SkeletalMeshEditToolPack/Face/SKM_Fort_FaceArchetype.SKM_Fort_FaceArchetype");
	/** The mount point of the content that holds the test head. */
	inline const TCHAR* const TestFaceMeshMountPoint = TEXT("/MetaHumanFortClass/");

	/**
	 * TestTrue with the reason of a failure. The message is formatted here, after bSucceeded was evaluated, so it holds
	 * the Error that the call under test wrote (the order in which function arguments are evaluated is unspecified).
	 */
	inline bool TestTrueWithError(FAutomationTestBase& Test, const FString& What, bool bSucceeded, const FString& Error)
	{
		return Test.TestTrue(FString::Printf(TEXT("%s: %s"), *What, *Error), bSucceeded);
	}

	/**
	 * Runs Work(Index) for Index 0 to Count - 1 on Count tasks that run at the same time on worker threads, and waits for
	 * them. Each task waits at a start barrier until every task runs, so that the calls overlap, and only then is the wait
	 * for their end made: a wait of the game thread retracts and runs a task that has not started (UE::Tasks::FTask::Wait),
	 * which would run it here and serialize the calls. Fails the test when a task ran on the game thread, when the tasks
	 * do not all start within TimeoutSeconds (they then skip Work), or when they do not end within it; Work reads the
	 * caller's data, so the call then still waits for the tasks to end. Count must not exceed the worker threads.
	 * GameThreadWork, when set, runs here on the game thread while the tasks run, after they all started.
	 */
	inline bool RunOnWorkers(FAutomationTestBase& Test, const FString& What, int32 Count, TFunction<void(int32 Index)> Work, double TimeoutSeconds = 60.0,
		TFunction<void()> GameThreadWork = TFunction<void()>())
	{
		struct FBarrier
		{
			std::atomic<int32> NumStarted{0};
			std::atomic<int32> NumOnGameThread{0};
			std::atomic<bool> bRelease{false};
			std::atomic<bool> bAbort{false};
		};
		const TSharedRef<FBarrier> Barrier = MakeShared<FBarrier>();
		TArray<UE::Tasks::FTask> Tasks;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			Tasks.Add(UE::Tasks::Launch(UE_SOURCE_LOCATION, [Barrier, &Work, Index]()
			{
				Barrier->NumOnGameThread += IsInGameThread() ? 1 : 0;
				++Barrier->NumStarted;
				while (!Barrier->bRelease.load() && !Barrier->bAbort.load())
				{
					FPlatformProcess::YieldThread();
				}
				if (!Barrier->bAbort.load())
				{
					Work(Index);
				}
			}));
		}
		const double Deadline = FPlatformTime::Seconds() + TimeoutSeconds;
		while (Barrier->NumStarted.load() < Count && FPlatformTime::Seconds() < Deadline)
		{
			FPlatformProcess::SleepNoStats(0.0005f);
		}
		const bool bAllStarted = Barrier->NumStarted.load() == Count;
		Barrier->bAbort = !bAllStarted;
		Barrier->bRelease = true;
		if (bAllStarted && GameThreadWork)
		{
			GameThreadWork();
		}
		const double Remaining = FMath::Max(Deadline - FPlatformTime::Seconds(), 0.0);
		const bool bEnded = bAllStarted && UE::Tasks::Wait(Tasks, FTimespan::FromSeconds(Remaining));
		if (!bEnded)
		{
			UE::Tasks::Wait(Tasks);
		}
		Test.TestTrue(FString::Printf(TEXT("%s: the %d tasks start together on worker threads within %.0f s"), *What, Count, TimeoutSeconds), bAllStarted);
		Test.TestEqual(FString::Printf(TEXT("%s: no task runs on the game thread"), *What), Barrier->NumOnGameThread.load(), 0);
		Test.TestTrue(FString::Printf(TEXT("%s: the tasks end within %.0f s"), *What, TimeoutSeconds), !bAllStarted || bEnded);
		return bAllStarted && bEnded && Barrier->NumOnGameThread.load() == 0;
	}

	/**
	 * Sets the string console variable Name for the scope and restores its previous value. TGuardConsoleVariable takes
	 * numbers and bools only: IConsoleVariable has no string Set with a set context.
	 */
	struct FScopedStringConsoleVariable
	{
		IConsoleVariable* Variable = nullptr;
		FString Previous;

		FScopedStringConsoleVariable(const TCHAR* Name, const FString& Value)
			: Variable(IConsoleManager::Get().FindConsoleVariable(Name))
		{
			if (Variable)
			{
				Previous = Variable->GetString();
				Variable->Set(*Value, ECVF_SetByCode);
			}
		}

		~FScopedStringConsoleVariable()
		{
			if (Variable)
			{
				Variable->Set(*Previous, ECVF_SetByCode);
			}
		}

		UE_NONCOPYABLE(FScopedStringConsoleVariable);
	};

	/** The result of LoadTestHead. */
	enum class ETestHeadResult : uint8
	{
		Loaded,
		/** The content that holds the test head is not available; the caller skips, with the message already added. */
		Missing,
		/** The head did not load; the test failure is already reported. */
		Failed,
	};

	/** Loads the FNv1 test head into OutHead; see ETestHeadResult. */
	inline ETestHeadResult LoadTestHead(FAutomationTestBase& Test, FHeadMesh& OutHead)
	{
		// The mount point first: DoesPackageExist logs a warning for a path whose mount point does not exist.
		if (!FPackageName::MountPointExists(TestFaceMeshMountPoint) || !FPackageName::DoesPackageExist(TestFaceMeshPackage))
		{
			Test.AddInfo(FString::Printf(TEXT("The FNv1 test head %s is not available (the plugin that holds it is not enabled); skipping the part that needs it."),
				TestFaceMeshPackage));
			return ETestHeadResult::Missing;
		}
		const USkeletalMesh* FaceMesh = LoadObject<USkeletalMesh>(nullptr, TestFaceMeshPath);
		if (!Test.TestNotNull(TEXT("Archetype face mesh loads"), FaceMesh))
		{
			return ETestHeadResult::Failed;
		}
		FString Error;
		const bool bMade = MakeHeadMeshFromSkeletalMesh(FaceMesh, NAME_None, OutHead, Error);
		return TestTrueWithError(Test, TEXT("Head mesh from skeletal mesh"), bMade, Error) ? ETestHeadResult::Loaded : ETestHeadResult::Failed;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
