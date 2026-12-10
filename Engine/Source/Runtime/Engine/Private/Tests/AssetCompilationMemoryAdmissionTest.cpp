// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetCompilingManager.h"
#include "HAL/Event.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/UnrealMemory.h"
#include "Misc/AutomationTest.h"
#include "Misc/IQueuedWork.h"
#include "Misc/QueuedThreadPoolWrapper.h"
#include "Misc/Timespan.h"
#include "Templates/UniquePtr.h"

#include <atomic>

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

namespace UE::AssetCompilationMemoryAdmissionTest
{
	constexpr int64 GiB = 1024ll * 1024ll * 1024ll;

	/** Work that reports a memory estimate, allocates nothing, and holds its worker until released. */
	class FBlockingWork final : public IQueuedWork
	{
	public:
		FBlockingWork(int64 InRequiredMemory, const TCHAR* InDebugName, FEvent* InReleaseEvent, std::atomic<int32>& InNumStarted, std::atomic<int32>& InNumDone)
			: RequiredMemory(InRequiredMemory)
			, DebugName(InDebugName)
			, ReleaseEvent(InReleaseEvent)
			, NumStarted(InNumStarted)
			, NumDone(InNumDone)
		{
		}

		void DoThreadedWork() override
		{
			NumStarted.fetch_add(1);
			ReleaseEvent->Wait();
			NumDone.fetch_add(1);
		}

		void Abandon() override
		{
			NumDone.fetch_add(1);
		}

		int64 GetRequiredMemory() const override
		{
			return RequiredMemory;
		}

		const TCHAR* GetDebugName() const override
		{
			return DebugName;
		}

	private:
		int64 RequiredMemory;
		const TCHAR* DebugName;
		FEvent* ReleaseEvent;
		std::atomic<int32>& NumStarted;
		std::atomic<int32>& NumDone;
	};

	/** Work that allocates and touches the memory it reports, says so, and holds it until released. */
	class FSpendingWork final : public IQueuedWork
	{
	public:
		FSpendingWork(int64 InMemory, FEvent* InSpentEvent, FEvent* InReleaseEvent, std::atomic<int32>& InNumDone)
			: Memory(InMemory)
			, SpentEvent(InSpentEvent)
			, ReleaseEvent(InReleaseEvent)
			, NumDone(InNumDone)
		{
		}

		void DoThreadedWork() override
		{
			void* Block = FMemory::Malloc(Memory);
			FMemory::Memset(Block, 1, Memory); //-V597
			SpentEvent->Trigger();
			ReleaseEvent->Wait();
			FMemory::Free(Block);
			NumDone.fetch_add(1);
		}

		void Abandon() override
		{
			SpentEvent->Trigger();
			NumDone.fetch_add(1);
		}

		int64 GetRequiredMemory() const override
		{
			return Memory;
		}

		const TCHAR* GetDebugName() const override
		{
			return TEXT("MemoryAdmissionTest");
		}

	private:
		int64 Memory;
		FEvent* SpentEvent;
		FEvent* ReleaseEvent;
		std::atomic<int32>& NumDone;
	};

	struct FAdmissionResult
	{
		int32 NumQueued = 0;
		int32 NumAdmitted = 0;
		int32 NumStarted = 0;
		int64 EstimatedMemory = 0;
		int64 AvailableMemory = 0;
		bool bCompleted = false;
	};

	bool WaitUntil(TFunctionRef<bool()> Condition, double TimeoutSeconds)
	{
		const double EndTime = FPlatformTime::Seconds() + TimeoutSeconds;
		while (!Condition())
		{
			if (FPlatformTime::Seconds() > EndTime)
			{
				return false;
			}
			FPlatformProcess::Sleep(0.01f);
		}
		return true;
	}

	int64 GetAvailableMemory()
	{
		const FPlatformMemoryStats Stats = FPlatformMemory::GetStats();
		return (int64)FMath::Min3(Stats.AvailablePhysical, Stats.AvailableVirtual, (uint64)INT64_MAX);
	}

	/**
	 * Queues the given estimates in order on the asset compilation thread pool, with every work blocked,
	 * and reports how many the pool let run at the same time.
	 */
	FAdmissionResult RunAdmission(FQueuedThreadPoolWrapper& Pool, TConstArrayView<int64> Estimates)
	{
		FAdmissionResult Result;
		Result.NumQueued = Estimates.Num();

		FEventRef ReleaseEvent(EEventMode::ManualReset);
		std::atomic<int32> NumStarted{ 0 };
		std::atomic<int32> NumDone{ 0 };

		TArray<TUniquePtr<FBlockingWork>> Works;
		Works.Reserve(Estimates.Num());
		for (int64 Estimate : Estimates)
		{
			Works.Emplace(MakeUnique<FBlockingWork>(Estimate, TEXT("MemoryAdmissionTest"), ReleaseEvent.Get(), NumStarted, NumDone));
		}

		// The pool decides what to schedule inside AddQueuedWork, so the admitted count is final when the loop ends.
		for (const TUniquePtr<FBlockingWork>& Work : Works)
		{
			Pool.AddQueuedWork(Work.Get(), EQueuedWorkPriority::Normal);
		}

		Result.NumAdmitted = Pool.GetCurrentConcurrency();
		Result.EstimatedMemory = Pool.GetEstimatedMemory();
		Result.AvailableMemory = GetAvailableMemory();

		// Show that the admitted work really runs at the same time, not only that it was counted.
		WaitUntil([&]() { return NumStarted.load() >= Result.NumAdmitted; }, 30.0);
		Result.NumStarted = NumStarted.load();

		ReleaseEvent->Trigger();
		Result.bCompleted = WaitUntil([&]() { return NumDone.load() == Works.Num(); }, 60.0)
			&& WaitUntil([&]() { return Pool.GetCurrentConcurrency() == 0; }, 60.0);

		if (!Result.bCompleted)
		{
			// The pool may still reference the works: leak them rather than free memory it could touch.
			for (TUniquePtr<FBlockingWork>& Work : Works)
			{
				(void)Work.Release();
			}
		}

		return Result;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAssetCompilationMemoryAdmissionTest, "System.Engine.AssetCompilation.MemoryAdmission",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAssetCompilationMemoryAdmissionTest::RunTest(const FString& Parameters)
{
	using namespace UE::AssetCompilationMemoryAdmissionTest;

	FQueuedThreadPoolWrapper* Pool = static_cast<FQueuedThreadPoolWrapper*>(FAssetCompilingManager::Get().GetThreadPool());
	if (!TestNotNull(TEXT("Asset compilation thread pool"), Pool))
	{
		return false;
	}

	if (!WaitUntil([Pool]() { return Pool->GetCurrentConcurrency() == 0; }, 120.0))
	{
		AddError(TEXT("The asset compilation thread pool never became idle, so admission could not be measured."));
		return false;
	}

	if (const IConsoleVariable* HardLimit = IConsoleManager::Get().FindConsoleVariable(TEXT("Editor.AsyncAssetCompilationMaxMemoryUsage")))
	{
		AddInfo(FString::Printf(TEXT("Editor.AsyncAssetCompilationMaxMemoryUsage = %d GB (0 means no hard limit)"), HardLimit->GetInt()));
	}

	const int64 Available = GetAvailableMemory();
	const int64 OversizedEstimate = Available + GiB; // can never fit
	const int64 SmallEstimate = Available / 4;       // fits alone, five of them do not
	const int32 NumSmall = 16;

	auto Report = [this](const TCHAR* Name, const FAdmissionResult& Result)
	{
		AddInfo(FString::Printf(TEXT("%s: queued %d, admitted %d, running at once %d, estimates admitted %.1f GiB, memory available %.1f GiB (%.2fx)"),
			Name, Result.NumQueued, Result.NumAdmitted, Result.NumStarted,
			(double)Result.EstimatedMemory / GiB, (double)Result.AvailableMemory / GiB,
			Result.AvailableMemory > 0 ? (double)Result.EstimatedMemory / (double)Result.AvailableMemory : 0.0));
	};

	// Control: a second oversized work behind the first one is held back, so the gate itself works.
	{
		const int64 Estimates[] = { OversizedEstimate, OversizedEstimate };
		const FAdmissionResult Result = RunAdmission(*Pool, Estimates);
		Report(TEXT("Oversized then oversized"), Result);
		TestTrue(TEXT("Control run completed"), Result.bCompleted);
		TestEqual(TEXT("Work admitted when a second oversized work follows an oversized one"), Result.NumAdmitted, 1);
	}

	// Claim: once an oversized work is running, smaller work behind it must wait.
	{
		TArray<int64> Estimates;
		Estimates.Add(OversizedEstimate);
		for (int32 Index = 0; Index < NumSmall; ++Index)
		{
			Estimates.Add(SmallEstimate);
		}

		const FAdmissionResult Result = RunAdmission(*Pool, Estimates);
		Report(TEXT("Oversized then small"), Result);
		TestTrue(TEXT("Claim run completed"), Result.bCompleted);
		TestEqual(TEXT("Work admitted when small work follows an oversized one"), Result.NumAdmitted, 1);
		TestTrue(TEXT("Admitted estimates fit in available memory, or only one work runs"),
			Result.NumAdmitted <= 1 || Result.EstimatedMemory <= Result.AvailableMemory);
	}

	// With the running work ignored, small work behind an oversized one is let in: the console variable is honored.
	if (IConsoleVariable* IgnoreRunningWork = IConsoleManager::Get().FindConsoleVariable(TEXT("Editor.AsyncAssetCompilationIgnoreRunningWorkMemory")))
	{
		const bool bPreviousValue = IgnoreRunningWork->GetBool();
		TestFalse(TEXT("Running work is counted by default"), bPreviousValue);
		IgnoreRunningWork->Set(true, ECVF_SetByCode);

		const int64 Estimates[] = { OversizedEstimate, SmallEstimate, SmallEstimate };
		const FAdmissionResult Result = RunAdmission(*Pool, Estimates);
		IgnoreRunningWork->Set(bPreviousValue, ECVF_SetByCode);

		Report(TEXT("Oversized then small, running work ignored"), Result);
		TestTrue(TEXT("Ignored run completed"), Result.bCompleted);
		TestEqual(TEXT("Work admitted when small work follows an oversized one and running work is ignored"), Result.NumAdmitted, 3);
	}
	else
	{
		AddError(TEXT("Editor.AsyncAssetCompilationIgnoreRunningWorkMemory was not found."));
	}

	// Work that fits together runs together: the gate must not hold back what the estimates allow.
	// Needs a thread pool that allows two works at once.
	{
		const int64 Estimates[] = { Available / 8, Available / 8 };
		const FAdmissionResult Result = RunAdmission(*Pool, Estimates);
		Report(TEXT("Small then small"), Result);
		TestTrue(TEXT("Fitting run completed"), Result.bCompleted);
		TestEqual(TEXT("Work admitted when two small works fit together"), Result.NumAdmitted, 2);
	}

	// Running work counts for its whole estimate until it ends, even once it has allocated all of it.
	// This is the conservative side of the gate: the used memory is counted twice.
	{
		const int64 SpentMemory = 2 * GiB;
		const int64 Margin = GiB;

		FEventRef SpentEvent(EEventMode::ManualReset);
		FEventRef ReleaseEvent(EEventMode::ManualReset);
		std::atomic<int32> NumStarted{ 0 };
		std::atomic<int32> NumDone{ 0 };

		TUniquePtr<FSpendingWork> SpendingWork = MakeUnique<FSpendingWork>(SpentMemory, SpentEvent.Get(), ReleaseEvent.Get(), NumDone);
		Pool->AddQueuedWork(SpendingWork.Get(), EQueuedWorkPriority::Normal);
		const bool bSpent = SpentEvent->Wait(FTimespan::FromSeconds(60.0));
		TestTrue(TEXT("Work that uses its estimate ran"), bSpent);

		// Fits in what is left by a margin, but not once the estimate of the running work is added to it.
		const int64 AvailableAfterSpending = GetAvailableMemory();
		const int64 NextEstimate = AvailableAfterSpending - Margin;
		TUniquePtr<FBlockingWork> NextWork = MakeUnique<FBlockingWork>(NextEstimate, TEXT("MemoryAdmissionTest"), ReleaseEvent.Get(), NumStarted, NumDone);

		int32 NumAdmitted = 0;
		if (TestTrue(TEXT("Enough memory is available to measure admission after spending"), bSpent && NextEstimate > SpentMemory))
		{
			Pool->AddQueuedWork(NextWork.Get(), EQueuedWorkPriority::Normal);
			NumAdmitted = Pool->GetCurrentConcurrency();
		}

		AddInfo(FString::Printf(TEXT("Spent then next: first work used %.1f GiB of a %.1f GiB estimate, next estimate %.1f GiB, memory available %.1f GiB, admitted %d"),
			(double)SpentMemory / GiB, (double)SpentMemory / GiB, (double)NextEstimate / GiB, (double)AvailableAfterSpending / GiB, NumAdmitted));

		const int32 NumQueued = NumAdmitted > 0 ? 2 : 1;
		ReleaseEvent->Trigger();
		const bool bCompleted = WaitUntil([&]() { return NumDone.load() == NumQueued; }, 60.0)
			&& WaitUntil([Pool]() { return Pool->GetCurrentConcurrency() == 0; }, 60.0);
		if (!TestTrue(TEXT("Spending run completed"), bCompleted))
		{
			// The pool may still reference the works: leak them rather than free memory it could touch.
			(void)SpendingWork.Release();
			(void)NextWork.Release();
		}

		TestEqual(TEXT("Work admitted when the next work only fits without the running work's estimate"), NumAdmitted, 1);
	}

	return true;
}

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
