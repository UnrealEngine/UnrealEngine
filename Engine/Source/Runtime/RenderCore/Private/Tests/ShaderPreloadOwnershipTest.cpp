// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Async/Async.h"
#include "Async/Future.h"
#include "Async/TaskGraphInterfaces.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/CriticalSection.h"
#include "HAL/Event.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Hash/ShaderHash.h"
#include "IO/IoChunkId.h"
#include "IO/IoDispatcher.h"
#include "Misc/AutomationTest.h"
#include "Misc/CoreDelegates.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "RenderingThread.h"
#include "RHI.h"
#include "RHIResources.h"
#include "RHIShaderLibrary.h"
#include "ShaderCodeLibrary.h"
#include "ShaderCore.h"
#include "ShaderLibrary/ShaderLibraryInstance.h"
#include "ShaderLibrary/ShaderMapResourceSharedCode.h"
#include "Stats/Stats.h"
#include "Templates/RefCounting.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"

namespace UE::ShaderLibrary::Tests
{
	class FPreloadTestLibrary final : public FRHIShaderLibrary
	{
	public:
		explicit FPreloadTestLibrary(int32 NumShaders)
			: FRHIShaderLibrary(GMaxRHIShaderPlatform, TEXT("PreloadOwnershipTest"))
		{
			PreloadReferences.Init(0, NumShaders);
			PreloadCalls.Init(0, NumShaders);
			PreloadStatusCalls.Init(0, NumShaders);
			ReadCanComplete->Trigger();
		}

		virtual bool IsNativeLibrary() const override
		{
			return false;
		}

		virtual int32 GetNumShaderMaps() const override
		{
			return 1;
		}

		virtual int32 GetNumShaders() const override
		{
			return PreloadReferences.Num();
		}

		virtual int32 GetNumShadersForShaderMap(int32) const override
		{
			return GetNumShaders();
		}

		virtual int32 GetShaderIndex(int32, int32 ShaderIndex) const override
		{
			return ShaderIndex;
		}

		virtual uint32 GetSizeBytes() const override
		{
			return sizeof(*this) + PreloadReferences.GetAllocatedSize() + PreloadCalls.GetAllocatedSize() + PreloadStatusCalls.GetAllocatedSize();
		}

		virtual FShaderHash GetShaderHash(int32, int32) override
		{
			return FShaderHash();
		}

		virtual FShaderHash GetShaderMapHash(int32) const override
		{
			return FShaderHash();
		}

		virtual int32 FindShaderMapIndex(const FShaderHash&) override
		{
			return INDEX_NONE;
		}

		virtual int32 FindShaderIndex(const FShaderHash&) override
		{
			return INDEX_NONE;
		}

		virtual bool PreloadShader(int32 ShaderIndex, FGraphEventArray& OutCompletionEvents) override
		{
			FEvent* GateAcquired = nullptr;
			FEvent* GateContinue = nullptr;
			{
				FScopeLock ScopeLock(&Lock);
				++PreloadCalls[ShaderIndex];
				const FGraphEventRef ReadEvent = AcquireShaderCodeLocked(ShaderIndex);
				if (!ReadEvent->IsComplete())
				{
					OutCompletionEvents.Add(ReadEvent);
				}
				for (const FShaderPreloadGate& Gate : ShaderPreloadGates)
				{
					if (Gate.ShaderIndex == ShaderIndex && Gate.CallOrdinal == PreloadCalls[ShaderIndex])
					{
						GateAcquired = Gate.Acquired;
						GateContinue = Gate.Continue;
						break;
					}
				}
			}
			if (GateAcquired)
			{
				GateAcquired->Trigger();
				GateContinue->Wait();
			}
			if (ShaderIndex == PausedShaderIndex)
			{
				ShaderAcquired->Trigger();
				ContinueShader->Wait();
			}
			return true;
		}

		virtual bool IsPreloading(int32 ShaderIndex, FGraphEventArray& OutCompletionEvents) override
		{
			FScopeLock ScopeLock(&Lock);
			++PreloadStatusCalls[ShaderIndex];
			if (ShaderIndex == SkippedShaderMapPreloadShaderIndex)
			{
				return false;
			}
			if (ShaderGroupRead && !ShaderGroupRead->IsComplete())
			{
				OutCompletionEvents.Add(ShaderGroupRead);
				return true;
			}
			return false;
		}

		virtual bool PreloadShaderMap(int32, FGraphEventArray& OutCompletionEvents) override
		{
			if (!bSupportsShaderMapPreload)
			{
				return false;
			}
			for (int32 ShaderIndex = 0; ShaderIndex < GetNumShaders(); ++ShaderIndex)
			{
				if (ShaderIndex != SkippedShaderMapPreloadShaderIndex)
				{
					PreloadShader(ShaderIndex, OutCompletionEvents);
				}
			}
			if (ShaderMapAcquired)
			{
				ShaderMapAcquired->Trigger();
				ContinueShaderMap->Wait();
			}
			return true;
		}

		virtual bool PreloadShaderMap(int32 ShaderMapIndex, FCoreDelegates::FAttachShaderReadRequestFunc AttachShaderReadRequestFunc) override
		{
			FGraphEventArray CompletionEvents;
			const bool bPreloaded = PreloadShaderMap(ShaderMapIndex, CompletionEvents);
			for (const FGraphEventRef& CompletionEvent : CompletionEvents)
			{
				AttachShaderReadRequestFunc(FIoChunkId(), CompletionEvent);
			}
			return bPreloaded;
		}

		virtual void ReleasePreloadedShader(int32 ShaderIndex) override
		{
			FScopeLock ScopeLock(&Lock);
			if (ShaderIndex == SkippedShaderMapPreloadShaderIndex)
			{
				return;
			}
			if (PreloadReferences[ShaderIndex] == 0)
			{
				bReleasedWithoutReference = true;
				return;
			}
			--PreloadReferences[ShaderIndex];
			if (!PreloadReferences.ContainsByPredicate([](int32 Count)
			{
				return Count != 0;
			}))
			{
				ShaderGroupRead.SafeRelease();
			}
		}

		virtual TRefCountPtr<FRHIShader> CreateShader(int32 ShaderIndex, bool bRequired) override
		{
			FGraphEventRef ReadEvent;
			{
				FScopeLock ScopeLock(&Lock);
				ReadEvent = AcquireShaderCodeLocked(ShaderIndex);
			}
			if (!ReadEvent->IsComplete())
			{
				if (!bRequired)
				{
					ReleasePreloadedShader(ShaderIndex);
					return nullptr;
				}
				ReadWaitStarted->Trigger();
				if (!FPlatformProcess::SupportsMultithreading())
				{
					FinishInlineRead(ReadEvent);
				}
				FTaskGraphInterface::Get().WaitUntilTaskCompletes(ReadEvent);
			}
			INC_DWORD_STAT(STAT_Shaders_NumShadersCreated);
#if CSV_PROFILER_STATS && !UE_BUILD_SHIPPING
			FCsvProfiler::Get()->GetOrCreatePersistentCustomStatInt(TEXT("NumShadersCreated"), CSV_CATEGORY_INDEX(Shaders))->Add(1);
#endif
			TRefCountPtr<FRHIShader> Shader(new FRHIComputeShader());
			ReleasePreloadedShader(ShaderIndex);
			return Shader;
		}

		virtual void Teardown() override
		{
			AllowReadCompletion();
			WaitForReads();
		}

		void HoldReadCompletion()
		{
			FScopeLock ScopeLock(&Lock);
			check(!ShaderGroupRead && ReadRequests.IsEmpty());
			ReadCanComplete->Reset();
			ReadWaitStarted->Reset();
		}

		void AllowReadCompletion()
		{
			ReadCanComplete->Trigger();
		}

		void WaitForReads()
		{
			TArray<FReadRequest> Requests;
			{
				FScopeLock ScopeLock(&Lock);
				Requests = MoveTemp(ReadRequests);
			}
			for (FReadRequest& Request : Requests)
			{
				if (Request.Worker.IsValid())
				{
					Request.Worker.Get();
				}
				else
				{
					FinishInlineRead(Request.CompletionEvent);
				}
			}
		}

		int32 GetNumReadRequests() const
		{
			FScopeLock ScopeLock(&Lock);
			return ReadRequests.Num();
		}

		int32 GetPreloadReferences(int32 ShaderIndex) const
		{
			FScopeLock ScopeLock(&Lock);
			return PreloadReferences[ShaderIndex];
		}

		int32 GetPreloadCalls(int32 ShaderIndex) const
		{
			FScopeLock ScopeLock(&Lock);
			return PreloadCalls[ShaderIndex];
		}

		int32 GetPreloadStatusCalls(int32 ShaderIndex) const
		{
			FScopeLock ScopeLock(&Lock);
			return PreloadStatusCalls[ShaderIndex];
		}

		int32 GetTotalPreloadReferences() const
		{
			FScopeLock ScopeLock(&Lock);
			int32 Total = 0;
			for (int32 Count : PreloadReferences)
			{
				Total += Count;
			}
			return Total;
		}

		/** Pauses one PreloadShader call, identified by that shader's call ordinal, so concurrent callers can be ordered without sleeps. */
		struct FShaderPreloadGate
		{
			int32 ShaderIndex = INDEX_NONE;
			int32 CallOrdinal = INDEX_NONE;
			FEvent* Acquired = nullptr;
			FEvent* Continue = nullptr;
		};

		/** Populated before the workers start and left immutable until every worker is joined. */
		TArray<FShaderPreloadGate> ShaderPreloadGates;
		FEvent* ShaderMapAcquired = nullptr;
		FEvent* ContinueShaderMap = nullptr;
		int32 PausedShaderIndex = INDEX_NONE;
		int32 SkippedShaderMapPreloadShaderIndex = INDEX_NONE;
		FEvent* ShaderAcquired = nullptr;
		FEvent* ContinueShader = nullptr;
		bool bSupportsShaderMapPreload = true;
		bool bReleasedWithoutReference = false;
		FEventRef ReadWaitStarted{EEventMode::ManualReset};

	private:
		struct FReadRequest
		{
			FGraphEventRef CompletionEvent;
			TFuture<void> Worker;
		};

		FGraphEventRef AcquireShaderCodeLocked(int32 ShaderIndex)
		{
			++PreloadReferences[ShaderIndex];
			if (!ShaderGroupRead)
			{
				// All shaders share one fake shader group. Its first preload reference starts I/O.
				FReadRequest& Request = ReadRequests.AddDefaulted_GetRef();
				Request.CompletionEvent = FGraphEvent::CreateGraphEvent();
				ShaderGroupRead = Request.CompletionEvent;
				if (FPlatformProcess::SupportsMultithreading())
				{
					Request.Worker = Async(EAsyncExecution::Thread, [ReadEvent = Request.CompletionEvent, CompletionGate = ReadCanComplete.Get()]()
					{
						FPlatformProcess::SleepNoStats(SimulatedReadLatencySeconds);
						CompletionGate->Wait();
						ReadEvent->DispatchSubsequents();
					});
				}
			}
			return ShaderGroupRead;
		}

		void FinishInlineRead(const FGraphEventRef& ReadEvent)
		{
			if (!ReadEvent->IsComplete())
			{
				FPlatformProcess::SleepNoStats(SimulatedReadLatencySeconds);
				ReadCanComplete->Wait();
				ReadEvent->DispatchSubsequents();
			}
		}

		static constexpr float SimulatedReadLatencySeconds = 0.1f;
		mutable FCriticalSection Lock;
		TArray<int32> PreloadReferences;
		TArray<int32> PreloadCalls;
		TArray<int32> PreloadStatusCalls;
		FGraphEventRef ShaderGroupRead;
		FEventRef ReadCanComplete{EEventMode::ManualReset};
		TArray<FReadRequest> ReadRequests;
	};

	class FScopedPreloadTestContext
	{
	public:
		FScopedPreloadTestContext(FAutomationTestBase& InTest, const TCHAR* Context, const TCHAR* Description)
			: Test(InTest)
		{
			Test.PushContext(Context);
			Test.AddInfo(Description);
		}

		~FScopedPreloadTestContext()
		{
			Test.PopContext();
		}

		FScopedPreloadTestContext(const FScopedPreloadTestContext&) = delete;
		FScopedPreloadTestContext& operator=(const FScopedPreloadTestContext&) = delete;

	private:
		FAutomationTestBase& Test;
	};
}

using UE::ShaderLibrary::Tests::FScopedPreloadTestContext;

/** Owns one backend and shader library instance for a single scenario. Named to match the friend declaration in ShaderLibraryInstance.h. */
class FShaderPreloadOwnershipTest
{
public:
	explicit FShaderPreloadOwnershipTest(FAutomationTestBase& InTest)
		: Test(InTest)
		, Backend(new UE::ShaderLibrary::Tests::FPreloadTestLibrary(NumShaders))
		, Instance(new FShaderLibraryInstance())
	{
		Instance->Library = Backend;
	}

	~FShaderPreloadOwnershipTest()
	{
		Backend->AllowReadCompletion();
		Backend->WaitForReads();
		Test.TestEqual(TEXT("The scenario leaves no preload references"), Backend->GetTotalPreloadReferences(), 0);
		Test.TestFalse(TEXT("No preload reference was released without ownership"), Backend->bReleasedWithoutReference);
		// The fixture bypasses Create(), so balance the instance destructor's memory accounting.
		INC_DWORD_STAT_BY(STAT_Shaders_ShaderResourceMemory, Instance->GetSizeBytes());
		Instance.Reset();
		Backend.SafeRelease();
	}

	FShaderPreloadOwnershipTest(const FShaderPreloadOwnershipTest&) = delete;
	FShaderPreloadOwnershipTest& operator=(const FShaderPreloadOwnershipTest&) = delete;

	void RunSingleShaderTests();
	void RunShaderMapTests();
	void RunPackageTests();
	void RunLateShaderReferenceTest();
	void RunLateShaderMapReferencesTest();
	void RunConcurrentShaderPreloadsTest();
	void RunConcurrentShaderPreloadsWithCreationTest();
	void RunShaderWorkAdmissionGateTest();

private:
	static constexpr int32 NumShaders = 65;

	FAutomationTestBase& Test;
	const uint32 WaitTimeoutMilliseconds = FPlatformMisc::IsDebuggerPresent() ? MAX_uint32 : 5000;
	TRefCountPtr<UE::ShaderLibrary::Tests::FPreloadTestLibrary> Backend;
	TUniquePtr<FShaderLibraryInstance> Instance;
};

void FShaderPreloadOwnershipTest::RunSingleShaderTests()
{
	FShaderMapResource_SharedCode ShaderMap(Instance.Get(), 0, {});
	Backend->HoldReadCompletion();

	{
		FScopedPreloadTestContext _(Test, TEXT("UnsupportedShaderMapPreload"), TEXT("If the backend cannot preload a shadermap, the request must acquire no preload references and return no I/O events."));
		Backend->bSupportsShaderMapPreload = false;
		FGraphEventArray UnsupportedEvents;
		ShaderMap.PreloadShaderMapFromLibrary(UnsupportedEvents);
		Test.TestEqual(TEXT("An unsupported shadermap preload acquires no preload references"), Backend->GetTotalPreloadReferences(), 0);
		Test.TestTrue(TEXT("An unsupported shadermap preload returns no pending events"), UnsupportedEvents.IsEmpty());
		Test.TestEqual(TEXT("An unsupported shadermap preload starts no I/O"), Backend->GetNumReadRequests(), 0);
		Backend->bSupportsShaderMapPreload = true;
	}

	{
		FScopedPreloadTestContext _(Test, TEXT("DuplicateShaderPreload"), TEXT("Preloading shader 32 twice must keep one preload reference for this shadermap, and both requests must receive the pending I/O event."));
		FGraphEventArray FirstEvents;
		ShaderMap.PreloadShader(32, FirstEvents);
		const FGraphEventRef PendingRead = FirstEvents.IsEmpty() ? FGraphEventRef() : FirstEvents[0];
		FGraphEventArray DuplicateEvents;
		ShaderMap.PreloadShader(32, DuplicateEvents);
		Test.TestEqual(TEXT("Duplicate requests retain one shadermap-owned preload reference"), Backend->GetPreloadReferences(32), 1);
		Test.TestEqual(TEXT("Preloading creates no RHI shader in the shader library instance"), Instance->RHIShaders[32 % FShaderLibraryInstance::NumShaderLocks].Num(), 0);
		Test.TestTrue(TEXT("First request starts I/O and returns its pending event"), PendingRead && !PendingRead->IsComplete());
		Test.TestTrue(TEXT("Duplicate request also exposes pending I/O"), DuplicateEvents.Contains(PendingRead));
		Test.TestEqual(TEXT("Duplicate preloads share one I/O request"), Backend->GetNumReadRequests(), 1);
	}

	{
		FScopedPreloadTestContext _(Test, TEXT("SeparateShaderMapOwnership"), TEXT("A second shadermap must own its own preload reference to shader 32; releasing it must leave the first shadermap's preload reference intact."));
		FShaderMapResource_SharedCode SecondShaderMap(Instance.Get(), 0, {});
		FGraphEventArray OtherEvents;
		SecondShaderMap.PreloadShader(32, OtherEvents);
		Test.TestEqual(TEXT("Separate shadermaps own separate preload references"), Backend->GetPreloadReferences(32), 2);
		SecondShaderMap.ReleaseRHI();
		Test.TestEqual(TEXT("The second shadermap releases only its own preload reference"), Backend->GetPreloadReferences(32), 1);
	}

	{
		FScopedPreloadTestContext _(Test, TEXT("RecordedReferenceRelease"), TEXT("After I/O completes, creating shader 32 must release this shadermap's preload reference."));
		Backend->AllowReadCompletion();
		Backend->WaitForReads();
		Test.TestNotNull(TEXT("RHI shader creation succeeds after the preload reference is recorded"), ShaderMap.GetShader(32));
		Test.TestEqual(TEXT("Creating the RHI shader releases the recorded preload reference"), Backend->GetPreloadReferences(32), 0);
	}

	{
		FScopedPreloadTestContext _(Test, TEXT("CreatedShaderSkipsPreload"), TEXT("Preloading shader 32 after this shadermap created its RHI shader must not call the backend again."));
		const int32 CallsBefore = Backend->GetPreloadCalls(32);
		FGraphEventArray CreatedEvents;
		ShaderMap.PreloadShader(32, CreatedEvents);
		Test.TestEqual(TEXT("A shader this shadermap already created avoids the backend preload"), Backend->GetPreloadCalls(32), CallsBefore);
	}

	{
		FScopedPreloadTestContext _(Test, TEXT("TakeShaderCreatedByOtherShaderMap"), TEXT("A second shadermap must take the shader library instance's RHI shader for shader 10 instead of preloading its code, and must keep that RHI shader alive after the shadermap that created it goes away."));
		FShaderMapResource_SharedCode CreatingShaderMap(Instance.Get(), 0, {});
		Test.TestNotNull(TEXT("The first shadermap creates the shared RHI shader"), CreatingShaderMap.GetShader(10));

		const int32 CallsBefore = Backend->GetPreloadCalls(10);
		const int32 ReadsBefore = Backend->GetNumReadRequests();
		FShaderMapResource_SharedCode TakingShaderMap(Instance.Get(), 0, {});
		FGraphEventArray TakeEvents;
		TakingShaderMap.PreloadShader(10, TakeEvents);
		Test.TestEqual(TEXT("An RHI shader held by the shader library instance avoids the backend preload"), Backend->GetPreloadCalls(10), CallsBefore);
		Test.TestEqual(TEXT("Taking an existing RHI shader starts no read"), Backend->GetNumReadRequests(), ReadsBefore);
		Test.TestTrue(TEXT("Taking an existing RHI shader returns no pending events"), TakeEvents.IsEmpty());
		Test.TestTrue(TEXT("The second shadermap ends up holding the RHI shader"), TakingShaderMap.HasShader(10));
		Test.TestEqual(TEXT("Taking an existing RHI shader acquires no preload reference"), Backend->GetPreloadReferences(10), 0);

		// The reference taken above must outlive the creating shadermap, so use can never fall back to a read.
		CreatingShaderMap.ReleaseRHI();
		Test.TestTrue(TEXT("The taken RHI shader survives the release of the shadermap that created it"), TakingShaderMap.HasShader(10));
		Test.TestEqual(TEXT("Keeping the taken RHI shader after that release starts no read"), Backend->GetNumReadRequests(), ReadsBefore);
		TakingShaderMap.ReleaseRHI();
	}

	{
		FScopedPreloadTestContext _(Test, TEXT("CreateWithoutPreload"), TEXT("Creating shader 5 without preloading it must start I/O and release the backend's temporary preload reference after creation."));
		const int32 ReadsBefore = Backend->GetNumReadRequests();
		Test.TestNotNull(TEXT("Creation without a prior preload succeeds"), ShaderMap.GetShader(5));
		Test.TestEqual(TEXT("Creation without a preload starts its own read"), Backend->GetNumReadRequests(), ReadsBefore + 1);
		Test.TestEqual(TEXT("Creation releases the backend temporary preload reference"), Backend->GetPreloadReferences(5), 0);
	}

	{
		FScopedPreloadTestContext _(Test, TEXT("SingleShaderCleanup"), TEXT("Releasing the shadermap must leave no outstanding preload references."));
		ShaderMap.ReleaseRHI();
		Backend->WaitForReads();
		Test.TestEqual(TEXT("Single-shader scenarios leave no preload references"), Backend->GetTotalPreloadReferences(), 0);
	}
}

void FShaderPreloadOwnershipTest::RunShaderMapTests()
{
	{
		FScopedPreloadTestContext _(Test, TEXT("WholeMapPreloadSuppressesSkippedSlot"), TEXT("A successful whole-map preload must not reacquire a skipped shader or report its pending I/O."));
		constexpr int32 SkippedShaderIndex = 17;
		FShaderMapResource_SharedCode WholeMapShaderMap(Instance.Get(), 0, {});
		Backend->HoldReadCompletion();
		Backend->SkippedShaderMapPreloadShaderIndex = SkippedShaderIndex;

		FGraphEventArray WholeMapEvents;
		WholeMapShaderMap.PreloadShaderMapFromLibrary(WholeMapEvents);
		const int32 PreloadCallsBefore = Backend->GetPreloadCalls(SkippedShaderIndex);
		const int32 PreloadStatusCallsBefore = Backend->GetPreloadStatusCalls(SkippedShaderIndex);
		FGraphEventArray SlotEvents;
		WholeMapShaderMap.PreloadShader(SkippedShaderIndex, SlotEvents);
		Test.TestEqual(TEXT("The whole-map preload acquires no reference for the skipped shader"), Backend->GetPreloadReferences(SkippedShaderIndex), 0);
		Test.TestEqual(TEXT("A per-slot request after whole-map preload does not reacquire the skipped shader"), Backend->GetPreloadCalls(SkippedShaderIndex), PreloadCallsBefore);
		Test.TestEqual(TEXT("A per-slot request after whole-map preload queries the skipped shader status"), Backend->GetPreloadStatusCalls(SkippedShaderIndex), PreloadStatusCallsBefore + 1);
		Test.TestTrue(TEXT("A per-slot request after whole-map preload reports no pending I/O for the skipped shader"), SlotEvents.IsEmpty());
		WholeMapShaderMap.ReleaseRHI();
		Backend->AllowReadCompletion();
		Backend->WaitForReads();
		Backend->SkippedShaderMapPreloadShaderIndex = INDEX_NONE;
		Test.TestEqual(TEXT("Releasing a whole-map preload with a skipped shader leaves no preload references"), Backend->GetTotalPreloadReferences(), 0);
	}

	FShaderMapResource_SharedCode ShaderMap(Instance.Get(), 0, {});
	Backend->HoldReadCompletion();
	FGraphEventRef PendingRead;

	{
		FScopedPreloadTestContext _(Test, TEXT("ShaderMapPreload"), TEXT("Preloading the shadermap must acquire one preload reference for each of its shaders."));
		FGraphEventArray InitialEvents;
		ShaderMap.PreloadShaderMapFromLibrary(InitialEvents);
		PendingRead = InitialEvents.IsEmpty() ? FGraphEventRef() : InitialEvents[0];
		Test.TestTrue(TEXT("The shadermap preload starts I/O and returns its pending event"), PendingRead && !PendingRead->IsComplete());
		Test.TestEqual(TEXT("The shadermap preload owns one preload reference per shader"), Backend->GetTotalPreloadReferences(), NumShaders);
		Test.TestEqual(TEXT("Shaders in the same shader group share one I/O request"), Backend->GetNumReadRequests(), 1);
	}

	{
		FScopedPreloadTestContext _(Test, TEXT("DuplicateShaderMapPreload"), TEXT("Requesting the same shadermap again must return pending I/O events without retaining extra preload references."));
		FGraphEventArray DuplicateEvents;
		ShaderMap.PreloadShaderMap(DuplicateEvents);
		Test.TestEqual(TEXT("A duplicate shadermap request gathers a pending event for every shader"), DuplicateEvents.Num(), NumShaders);
		Test.TestTrue(TEXT("A duplicate shadermap request preserves pending I/O"), DuplicateEvents.Contains(PendingRead));
		Test.TestEqual(TEXT("A duplicate shadermap request retains no extra preload references"), Backend->GetTotalPreloadReferences(), NumShaders);
	}

	{
		FScopedPreloadTestContext _(Test, TEXT("SingleShaderAfterShaderMapPreload"), TEXT("Requesting one shader after a shadermap preload must still return its pending I/O event."));
		FGraphEventArray SingleEvents;
		ShaderMap.PreloadShader(31, SingleEvents);
		Test.TestTrue(TEXT("A single-shader request after a shadermap preload exposes pending I/O"), SingleEvents.Contains(PendingRead));
	}

	{
		FScopedPreloadTestContext _(Test, TEXT("RepeatedShaderMapPreload"), TEXT("Repeating the backend shadermap preload must release the duplicate preload references it acquires."));
		FGraphEventArray RepeatedShaderMapEvents;
		ShaderMap.PreloadShaderMapFromLibrary(RepeatedShaderMapEvents);
		Test.TestEqual(TEXT("Repeated backend shadermap preload references are balanced"), Backend->GetTotalPreloadReferences(), NumShaders);
	}

	{
		FScopedPreloadTestContext _(Test, TEXT("OwnershipWordBoundaries"), TEXT("Creating shaders 0, 31, 32 and 64 must clear their preload references correctly across the ownership mask's 32-bit words."));
		Backend->AllowReadCompletion();
		Backend->WaitForReads();
		const int32 CreatedShaderIndices[] = { 0, 31, 32, 64 };
		for (int32 ShaderIndex : CreatedShaderIndices)
		{
			Test.TestNotNull(TEXT("Creation succeeds across ownership-mask word boundaries"), ShaderMap.GetShader(ShaderIndex));
			Test.TestEqual(TEXT("A created shader retires its preload reference"), Backend->GetPreloadReferences(ShaderIndex), 0);
		}
	}

	{
		FScopedPreloadTestContext _(Test, TEXT("ShaderMapRequestAfterPartialCreate"), TEXT("Requesting the shadermap after four RHI shaders are created must skip those shaders and retain preload references only for the others."));
		const int32 CallsBefore = Backend->GetPreloadCalls(32);
		FGraphEventArray CreatedEvents;
		ShaderMap.PreloadShaderMap(CreatedEvents);
		Test.TestEqual(TEXT("A shadermap request skips shaders that already have an RHI shader"), Backend->GetPreloadCalls(32), CallsBefore);
		Test.TestEqual(TEXT("Only shaders without an RHI shader retain preload references"), Backend->GetTotalPreloadReferences(), NumShaders - 4);
	}

	{
		FScopedPreloadTestContext _(Test, TEXT("ShaderMapPreloadAfterPartialCreate"), TEXT("The backend shadermap preload must return every preload reference this shadermap cannot own in one pass, whether the shader already has an RHI shader or an earlier preload reference."));
		const int32 CreatedShaderIndices[] = { 0, 31, 32, 64 };
		const int32 PreloadedShaderIndices[] = { 1, 30, 33, 63 };
		const int32 CallsBefore = Backend->GetPreloadCalls(0);
		const int32 ReadsBefore = Backend->GetNumReadRequests();

		FGraphEventArray ShaderMapPreloadEvents;
		ShaderMap.PreloadShaderMapFromLibrary(ShaderMapPreloadEvents);

		// Unlike the single-shader request, the shadermap preload cannot tell the backend which shaders to leave
		// alone, so it asks for all of them and hands back the preload references it cannot own.
		Test.TestEqual(TEXT("The shadermap preload asks the backend for created shaders too"), Backend->GetPreloadCalls(0), CallsBefore + 1);
		Test.TestEqual(TEXT("The shadermap preload keeps one preload reference per shader without an RHI shader"), Backend->GetTotalPreloadReferences(), NumShaders - 4);
		Test.TestEqual(TEXT("The shadermap preload starts no further read"), Backend->GetNumReadRequests(), ReadsBefore);
		for (int32 ShaderIndex : CreatedShaderIndices)
		{
			Test.TestEqual(TEXT("A shader refused because it has an RHI shader keeps no preload reference"), Backend->GetPreloadReferences(ShaderIndex), 0);
		}
		for (int32 ShaderIndex : PreloadedShaderIndices)
		{
			Test.TestEqual(TEXT("A shader refused because it has an earlier preload reference keeps exactly one"), Backend->GetPreloadReferences(ShaderIndex), 1);
		}
		Test.TestFalse(TEXT("The shadermap preload releases no preload reference it does not hold"), Backend->bReleasedWithoutReference);
	}

	{
		FScopedPreloadTestContext _(Test, TEXT("ShaderMapRelease"), TEXT("Releasing the shadermap must release every remaining preload reference."));
		ShaderMap.ReleaseRHI();
		Backend->WaitForReads();
		Test.TestEqual(TEXT("Releasing the shadermap retires all remaining preload references"), Backend->GetTotalPreloadReferences(), 0);
	}
}

void FShaderPreloadOwnershipTest::RunPackageTests()
{
	FShaderMapResource_SharedCode ShaderMap(Instance.Get(), 0, {});
	Backend->HoldReadCompletion();
	FGraphEventArray AttachedEvents;
	auto AttachRead = [&AttachedEvents](const FIoChunkId&, FGraphEventRef CompletionEvent)
	{
		AttachedEvents.Add(CompletionEvent);
		return FCoreDelegates::FShaderReadRequestResult{};
	};
	{
		FScopedPreloadTestContext _(Test, TEXT("UnsupportedPackagePreload"), TEXT("An unsupported package shadermap preload must not call the read callback or acquire preload references."));
		Backend->bSupportsShaderMapPreload = false;
		ShaderMap.PreloadShaderMapFromLibrary(AttachRead);
		Test.TestTrue(TEXT("An unsupported package shadermap preload attaches no reads"), AttachedEvents.IsEmpty());
		Test.TestEqual(TEXT("An unsupported package shadermap preload acquires no preload references"), Backend->GetTotalPreloadReferences(), 0);
		Test.TestEqual(TEXT("An unsupported package shadermap preload starts no I/O"), Backend->GetNumReadRequests(), 0);
	}

	{
		FScopedPreloadTestContext _(Test, TEXT("SupportedPackagePreload"), TEXT("A supported package shadermap preload must pass its pending event to the callback and own one preload reference per shader."));
		Backend->bSupportsShaderMapPreload = true;
		ShaderMap.PreloadShaderMapFromLibrary(AttachRead);
		Test.TestTrue(TEXT("The package callback receives pending I/O before returning"), !AttachedEvents.IsEmpty() && AttachedEvents[0] && !AttachedEvents[0]->IsComplete());
		Test.TestEqual(TEXT("The package shadermap preload owns one preload reference per shader"), Backend->GetTotalPreloadReferences(), NumShaders);
		Test.TestEqual(TEXT("The package shadermap preload starts one shared I/O request"), Backend->GetNumReadRequests(), 1);
	}

	{
		FScopedPreloadTestContext _(Test, TEXT("PackageShaderMapRelease"), TEXT("Releasing the package's shadermap must release all its preload references."));
		Backend->AllowReadCompletion();
		Backend->WaitForReads();
		ShaderMap.ReleaseRHI();
		Test.TestEqual(TEXT("Releasing the package shadermap releases all preload references"), Backend->GetTotalPreloadReferences(), 0);
	}
}

void FShaderPreloadOwnershipTest::RunLateShaderReferenceTest()
{
	FScopedPreloadTestContext _(Test, TEXT("LateShaderReference"), TEXT("Pause after acquiring a preload reference, store the RHI shader in the shadermap, then resume: the late preload reference must be released."));
	FShaderMapResource_SharedCode ShaderMap(Instance.Get(), 0, {});
	Backend->HoldReadCompletion();
	FEventRef Acquired(EEventMode::ManualReset);
	FEventRef Continue(EEventMode::ManualReset);
	FEventRef Created(EEventMode::ManualReset);
	Backend->PausedShaderIndex = 33;
	Backend->ShaderAcquired = Acquired.Get();
	Backend->ContinueShader = Continue.Get();
	FGraphEventArray CompletionEvents;
	TFuture<void> PreloadTask = Async(EAsyncExecution::Thread, [&ShaderMap, &CompletionEvents]()
	{
		ShaderMap.PreloadShader(33, CompletionEvents);
	});

	const bool bAcquired = Acquired->Wait(WaitTimeoutMilliseconds);
	Test.TestTrue(TEXT("The single-shader preload pauses after acquiring a preload reference but before recording it"), bAcquired);

	TFuture<FRHIShader*> CreationTask;
	if (bAcquired)
	{
		CreationTask = Async(EAsyncExecution::Thread, [&ShaderMap, &Created]()
		{
			FRHIShader* Shader = ShaderMap.GetShader(33);
			Created->Trigger();
			return Shader;
		});
		const bool bReadWaitStarted = Backend->ReadWaitStarted->Wait(WaitTimeoutMilliseconds);
		Test.TestTrue(TEXT("Creation reaches the pending I/O wait"), bReadWaitStarted);
		if (bReadWaitStarted)
		{
			Test.TestFalse(TEXT("The shadermap has no RHI shader while I/O is held"), ShaderMap.HasShader(33));
		}
		Backend->AllowReadCompletion();
		Test.TestTrue(TEXT("The RHI shader is stored in the shadermap while preload recording is paused"), Created->Wait(WaitTimeoutMilliseconds));
	}

	// Open every gate the workers can block on before joining them, so a failed wait cannot hang the join.
	Backend->AllowReadCompletion();
	Continue->Trigger();
	PreloadTask.Get();
	if (CreationTask.IsValid())
	{
		Test.TestNotNull(TEXT("Concurrent creation succeeds"), CreationTask.Get());
	}
	Test.TestTrue(TEXT("Creation finishes only after I/O completes"), !CompletionEvents.IsEmpty() && CompletionEvents[0] && CompletionEvents[0]->IsComplete());
	Backend->WaitForReads();
	Backend->PausedShaderIndex = INDEX_NONE;
	Backend->ShaderAcquired = nullptr;
	Backend->ContinueShader = nullptr;
	Test.TestEqual(TEXT("The late single-shader preload reference is released"), Backend->GetPreloadReferences(33), 0);
	ShaderMap.ReleaseRHI();
	Test.TestEqual(TEXT("Single-shader interleaving leaves no preload references"), Backend->GetTotalPreloadReferences(), 0);
}

void FShaderPreloadOwnershipTest::RunLateShaderMapReferencesTest()
{
	FScopedPreloadTestContext _(Test, TEXT("LateShaderMapReferences"), TEXT("Pause after the shadermap preload acquires its preload references, store two RHI shaders in the shadermap, then resume: only shaders without an RHI shader keep preload references."));
	FShaderMapResource_SharedCode ShaderMap(Instance.Get(), 0, {});
	Backend->HoldReadCompletion();
	FEventRef Acquired(EEventMode::ManualReset);
	FEventRef Continue(EEventMode::ManualReset);
	Backend->ShaderMapAcquired = Acquired.Get();
	Backend->ContinueShaderMap = Continue.Get();
	FGraphEventArray CompletionEvents;

	// The backend gate exposes AddResource's gap between acquiring preload references and recording shadermap ownership.
	TFuture<void> PreloadTask = Async(EAsyncExecution::Thread, [&ShaderMap, &CompletionEvents]()
	{
		ShaderMap.PreloadShaderMapFromLibrary(CompletionEvents);
	});

	const bool bAcquired = Acquired->Wait(WaitTimeoutMilliseconds);
	Test.TestTrue(TEXT("The shadermap preload pauses after acquiring preload references but before recording them"), bAcquired);
	if (bAcquired)
	{
		Backend->AllowReadCompletion();
		Test.TestNotNull(TEXT("The first RHI shader is stored before preload references are recorded"), ShaderMap.GetShader(0));
		Test.TestNotNull(TEXT("The last RHI shader is stored before preload references are recorded"), ShaderMap.GetShader(64));
	}

	// Open every gate the worker can block on before joining it, so a failed wait cannot hang the join.
	Backend->AllowReadCompletion();
	Continue->Trigger();
	PreloadTask.Get();
	Backend->ShaderMapAcquired = nullptr;
	Backend->ContinueShaderMap = nullptr;
	Backend->WaitForReads();

	if (bAcquired)
	{
		Test.TestEqual(TEXT("The late preload reference for the first shader is released"), Backend->GetPreloadReferences(0), 0);
		Test.TestEqual(TEXT("The late preload reference for the last shader is released"), Backend->GetPreloadReferences(64), 0);
		Test.TestEqual(TEXT("Only shaders without an RHI shader keep the late preload references"), Backend->GetTotalPreloadReferences(), NumShaders - 2);
	}
	ShaderMap.ReleaseRHI();
	Test.TestEqual(TEXT("Cleanup after late reference recording leaves no preload references"), Backend->GetTotalPreloadReferences(), 0);
}

void FShaderPreloadOwnershipTest::RunConcurrentShaderPreloadsTest()
{
	FScopedPreloadTestContext _(Test, TEXT("ConcurrentShaderPreloads"), TEXT("Pause two concurrent preloads of shader 40 after each acquired a backend preload reference: the shadermap must end up with one preload reference and both callers must receive the same pending I/O event."));
	constexpr int32 ShaderIndex = 40;
	FShaderMapResource_SharedCode ShaderMap(Instance.Get(), 0, {});
	Backend->HoldReadCompletion();
	FEventRef FirstAcquired(EEventMode::ManualReset);
	FEventRef FirstContinue(EEventMode::ManualReset);
	FEventRef SecondAcquired(EEventMode::ManualReset);
	FEventRef SecondContinue(EEventMode::ManualReset);
	// The call ordinal identifies each worker only because the first one is paused before the second one starts.
	Backend->ShaderPreloadGates.Add({ShaderIndex, 1, FirstAcquired.Get(), FirstContinue.Get()});
	Backend->ShaderPreloadGates.Add({ShaderIndex, 2, SecondAcquired.Get(), SecondContinue.Get()});

	const auto OpenAllGates = [this, &FirstContinue, &SecondContinue]()
	{
		Backend->AllowReadCompletion();
		FirstContinue->Trigger();
		SecondContinue->Trigger();
	};

	FGraphEventArray FirstEvents;
	FGraphEventArray SecondEvents;
	TFuture<void> FirstTask = Async(EAsyncExecution::Thread, [&ShaderMap, &FirstEvents, ShaderIndex]()
	{
		ShaderMap.PreloadShader(ShaderIndex, FirstEvents);
	});

	const bool bFirstAcquired = FirstAcquired->Wait(WaitTimeoutMilliseconds);
	Test.TestTrue(TEXT("The first concurrent preload pauses after acquiring a reference but before recording it"), bFirstAcquired);

	TFuture<void> SecondTask;
	bool bObservationsComplete = bFirstAcquired;
	if (bFirstAcquired)
	{
		SecondTask = Async(EAsyncExecution::Thread, [&ShaderMap, &SecondEvents, ShaderIndex]()
		{
			ShaderMap.PreloadShader(ShaderIndex, SecondEvents);
		});
		bObservationsComplete = SecondAcquired->Wait(WaitTimeoutMilliseconds);
		Test.TestTrue(TEXT("The second concurrent preload pauses after acquiring its own reference"), bObservationsComplete);
	}

	if (bObservationsComplete)
	{
		Test.TestEqual(TEXT("Both concurrent preloads hold a backend preload reference before either records ownership"), Backend->GetPreloadReferences(ShaderIndex), 2);
	}
	else
	{
		// A failed wait must not leave a worker blocked on a gate that only a later step would open.
		OpenAllGates();
	}

	FirstContinue->Trigger();
	SecondContinue->Trigger();
	FirstTask.Get();
	if (SecondTask.IsValid())
	{
		SecondTask.Get();
	}
	Backend->ShaderPreloadGates.Reset();

	Test.TestEqual(TEXT("Concurrent preloads retain one shadermap-owned preload reference"), Backend->GetPreloadReferences(ShaderIndex), 1);
	if (bObservationsComplete)
	{
		const FGraphEventRef PendingRead = FirstEvents.IsEmpty() ? FGraphEventRef() : FirstEvents[0];
		Test.TestTrue(TEXT("The first concurrent caller receives the pending read event"), PendingRead && !PendingRead->IsComplete());
		Test.TestTrue(TEXT("The second concurrent caller receives the same pending read event"), PendingRead && SecondEvents.Contains(PendingRead));
	}
	Test.TestEqual(TEXT("Concurrent preloads share one I/O request"), Backend->GetNumReadRequests(), 1);

	ShaderMap.ReleaseRHI();
	Test.TestEqual(TEXT("Concurrent single-shader preloads leave no preload references"), Backend->GetTotalPreloadReferences(), 0);
	Backend->AllowReadCompletion();
	Backend->WaitForReads();
}

void FShaderPreloadOwnershipTest::RunConcurrentShaderPreloadsWithCreationTest()
{
	FScopedPreloadTestContext _(Test, TEXT("ConcurrentShaderPreloadsWithCreation"), TEXT("Pause two concurrent preloads of shader 41, resume only the first, then create the RHI shader while the second is still paused: the late preload reference must be released without disturbing creation."));
	constexpr int32 ShaderIndex = 41;
	FShaderMapResource_SharedCode ShaderMap(Instance.Get(), 0, {});
	Backend->HoldReadCompletion();
	FEventRef FirstAcquired(EEventMode::ManualReset);
	FEventRef FirstContinue(EEventMode::ManualReset);
	FEventRef SecondAcquired(EEventMode::ManualReset);
	FEventRef SecondContinue(EEventMode::ManualReset);
	FEventRef Created(EEventMode::ManualReset);
	Backend->ShaderPreloadGates.Add({ShaderIndex, 1, FirstAcquired.Get(), FirstContinue.Get()});
	Backend->ShaderPreloadGates.Add({ShaderIndex, 2, SecondAcquired.Get(), SecondContinue.Get()});

	const auto OpenAllGates = [this, &FirstContinue, &SecondContinue]()
	{
		Backend->AllowReadCompletion();
		FirstContinue->Trigger();
		SecondContinue->Trigger();
	};

	FGraphEventArray FirstEvents;
	FGraphEventArray SecondEvents;
	TFuture<void> FirstTask = Async(EAsyncExecution::Thread, [&ShaderMap, &FirstEvents, ShaderIndex]()
	{
		ShaderMap.PreloadShader(ShaderIndex, FirstEvents);
	});

	const bool bFirstAcquired = FirstAcquired->Wait(WaitTimeoutMilliseconds);
	Test.TestTrue(TEXT("The first concurrent preload pauses after acquiring a reference but before recording it"), bFirstAcquired);

	TFuture<void> SecondTask;
	bool bObservationsComplete = bFirstAcquired;
	if (bFirstAcquired)
	{
		SecondTask = Async(EAsyncExecution::Thread, [&ShaderMap, &SecondEvents, ShaderIndex]()
		{
			ShaderMap.PreloadShader(ShaderIndex, SecondEvents);
		});
		bObservationsComplete = SecondAcquired->Wait(WaitTimeoutMilliseconds);
		Test.TestTrue(TEXT("The second concurrent preload pauses after acquiring its own reference"), bObservationsComplete);
	}

	if (!bObservationsComplete)
	{
		OpenAllGates();
	}

	FirstContinue->Trigger();
	FirstTask.Get();

	if (bObservationsComplete)
	{
		Test.TestEqual(TEXT("Resuming one preload leaves the paused preload reference outstanding"), Backend->GetPreloadReferences(ShaderIndex), 2);

		TFuture<FRHIShader*> CreationTask = Async(EAsyncExecution::Thread, [&ShaderMap, &Created, ShaderIndex]()
		{
			FRHIShader* Shader = ShaderMap.GetShader(ShaderIndex);
			Created->Trigger();
			return Shader;
		});
		const bool bReadWaitStarted = Backend->ReadWaitStarted->Wait(WaitTimeoutMilliseconds);
		Test.TestTrue(TEXT("Creation reaches the pending I/O wait while a preload is paused"), bReadWaitStarted);
		if (bReadWaitStarted)
		{
			Test.TestFalse(TEXT("The shadermap has no RHI shader while I/O is held"), ShaderMap.HasShader(ShaderIndex));
		}
		else
		{
			bObservationsComplete = false;
			OpenAllGates();
		}

		Backend->AllowReadCompletion();
		const bool bCreated = Created->Wait(WaitTimeoutMilliseconds);
		Test.TestTrue(TEXT("The RHI shader is created while the second preload is paused"), bCreated);
		if (!bCreated)
		{
			bObservationsComplete = false;
			OpenAllGates();
		}
		Test.TestNotNull(TEXT("Concurrent creation succeeds"), CreationTask.Get());

		if (bObservationsComplete)
		{
			Test.TestEqual(TEXT("Only the paused late preload reference remains after creation"), Backend->GetPreloadReferences(ShaderIndex), 1);
		}
	}

	SecondContinue->Trigger();
	if (SecondTask.IsValid())
	{
		SecondTask.Get();
	}
	Backend->ShaderPreloadGates.Reset();

	if (bObservationsComplete)
	{
		Test.TestEqual(TEXT("The late concurrent preload reference is released"), Backend->GetPreloadReferences(ShaderIndex), 0);
		const FGraphEventRef PendingRead = FirstEvents.IsEmpty() ? FGraphEventRef() : FirstEvents[0];
		Test.TestTrue(TEXT("The first caller's read event is complete after creation"), PendingRead && PendingRead->IsComplete());
		Test.TestTrue(TEXT("The second concurrent caller receives the same read event"), PendingRead && SecondEvents.Contains(PendingRead));
	}
	Test.TestEqual(TEXT("Concurrent preloads and creation share one I/O request"), Backend->GetNumReadRequests(), 1);

	ShaderMap.ReleaseRHI();
	Backend->AllowReadCompletion();
	Backend->WaitForReads();
	Test.TestEqual(TEXT("Concurrent preloads with creation leave no preload references"), Backend->GetTotalPreloadReferences(), 0);
}

void FShaderPreloadOwnershipTest::RunShaderWorkAdmissionGateTest()
{
	using namespace UE::ShaderLibrary;
	FScopedPreloadTestContext _(Test, TEXT("AdmissionGate"), TEXT("Closing the shader work gate must refuse optional scopes, park required scopes only while shader map resources move, and drain admitted scopes before the move."));

	{
		// Between BeginShaderWorkMove and EndShaderWorkMove, an optional scope is refused (both while draining and while moving) and a required scope is admitted while draining; after EndShaderWorkMove, an optional scope is admitted.
		Private::BeginShaderWorkMove();
		{
			FShaderWorkAdmissionScope OptionalScope(EShaderWorkAdmission::Optional);
			Test.TestFalse(TEXT("An optional scope is refused while a close drains"), OptionalScope.IsAdmitted());
		}
		{
			FShaderWorkAdmissionScope RequiredScope(EShaderWorkAdmission::Required);
			Test.TestTrue(TEXT("A required scope is admitted while a close drains"), RequiredScope.IsAdmitted());
		}
		Private::WaitShaderWorkDrained();
		{
			FShaderWorkAdmissionScope OptionalScope(EShaderWorkAdmission::Optional);
			Test.TestFalse(TEXT("An optional scope is refused while shader map resources move"), OptionalScope.IsAdmitted());
		}
		Private::EndShaderWorkMove();
		FShaderWorkAdmissionScope OptionalScope(EShaderWorkAdmission::Optional);
		Test.TestTrue(TEXT("An optional scope is admitted after the move ends"), OptionalScope.IsAdmitted());
	}

	{
		// A required scope on a worker waits while Moving is set, and is admitted after EndShaderWorkMove.
		// Shared so a worker that never wakes can be left behind without touching this stack; a parked scope holds no count.
		TSharedRef<FEventRef> Started = MakeShared<FEventRef>(EEventMode::ManualReset);
		TSharedRef<FEventRef> Admitted = MakeShared<FEventRef>(EEventMode::ManualReset);
		Private::BeginShaderWorkMove();
		Private::WaitShaderWorkDrained();
		TFuture<void> Worker = Async(EAsyncExecution::Thread, [Started, Admitted]()
		{
			(*Started)->Trigger();
			FShaderWorkAdmissionScope RequiredScope(EShaderWorkAdmission::Required);
			if (RequiredScope.IsAdmitted())
			{
				(*Admitted)->Trigger();
			}
		});
		Test.TestTrue(TEXT("The required scope worker starts"), (*Started)->Wait(WaitTimeoutMilliseconds));
		Test.TestFalse(TEXT("A required scope waits while shader map resources move"), (*Admitted)->Wait(100));
		Private::EndShaderWorkMove();
		const bool bAdmittedAfterMove = (*Admitted)->Wait(WaitTimeoutMilliseconds);
		Test.TestTrue(TEXT("A required scope is admitted once the move ends"), bAdmittedAfterMove);
		if (bAdmittedAfterMove)
		{
			Worker.Get();
		}
	}

	{
		// WaitShaderWorkDrained returns only after a worker releases the scope it was admitted to before BeginShaderWorkMove.
		FEventRef Admitted(EEventMode::ManualReset);
		FEventRef CloseBegun(EEventMode::ManualReset);
		FEventRef Released(EEventMode::ManualReset);
		TFuture<void> Worker = Async(EAsyncExecution::Thread, [&Admitted, &CloseBegun, &Released, Timeout = WaitTimeoutMilliseconds]()
		{
			FShaderWorkAdmissionScope OptionalScope(EShaderWorkAdmission::Optional);
			if (OptionalScope.IsAdmitted())
			{
				Admitted->Trigger();
			}
			CloseBegun->Wait(Timeout);
			// Sleep so WaitShaderWorkDrained parks while this scope is held: if it does not wait, it returns first and fails the check.
			// Released is set before the scope's destructor on purpose: after it, a correct WaitShaderWorkDrained could return before the event is set.
			FPlatformProcess::Sleep(0.1f);
			Released->Trigger();
		});
		const bool bAdmitted = Admitted->Wait(WaitTimeoutMilliseconds);
		Test.TestTrue(TEXT("An optional scope is admitted before the close"), bAdmitted);
		Private::BeginShaderWorkMove();
		CloseBegun->Trigger();
		Private::WaitShaderWorkDrained();
		if (bAdmitted)
		{
			Test.TestTrue(TEXT("The drain waits for an admitted scope to be released"), Released->Wait(0));
		}
		Private::EndShaderWorkMove();
		Worker.Get();
	}

	IConsoleVariable* GateCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.ShaderLibrary.ShaderWorkGate"));
	Test.TestNotNull(TEXT("The shader work gate kill switch exists"), GateCVar);
	if (!GateCVar)
	{
		return;
	}
	const bool bSavedGate = GateCVar->GetBool();
	// Restores the value only, not a hotfix tag: fine in automation, where no hotfix sets this CVar.
	ON_SCOPE_EXIT { GateCVar->SetWithCurrentPriority(bSavedGate); };

	{
		// With r.ShaderLibrary.ShaderWorkGate=0, ReleaseOrMoveShaderMapResources returns while a scope is held, and optional scopes are still admitted.
		GateCVar->SetWithCurrentPriority(false);
		FEventRef Admitted(EEventMode::ManualReset);
		FEventRef Release(EEventMode::ManualReset);
		FEventRef Released(EEventMode::ManualReset);
		TFuture<void> Worker = Async(EAsyncExecution::Thread, [&Admitted, &Release, &Released, Timeout = WaitTimeoutMilliseconds]()
		{
			FShaderWorkAdmissionScope OptionalScope(EShaderWorkAdmission::Optional);
			if (OptionalScope.IsAdmitted())
			{
				Admitted->Trigger();
			}
			Release->Wait(Timeout);
			Released->Trigger();
		});
		Test.TestTrue(TEXT("An optional scope is admitted while the gate is off"), Admitted->Wait(WaitTimeoutMilliseconds));
		Instance->ReleaseOrMoveShaderMapResources();
		Test.TestFalse(TEXT("A close does not drain admitted scopes while the gate is off"), Released->Wait(0));
		{
			FShaderWorkAdmissionScope OptionalScope(EShaderWorkAdmission::Optional);
			Test.TestTrue(TEXT("An optional scope is admitted after a close while the gate is off"), OptionalScope.IsAdmitted());
		}
		Release->Trigger();
		Worker.Get();
	}

	{
		// Turning r.ShaderLibrary.ShaderWorkGate on makes WaitShaderWorkDrained wait for a scope admitted while it was 0.
		GateCVar->SetWithCurrentPriority(false);
		FEventRef Admitted(EEventMode::ManualReset);
		FEventRef CloseBegun(EEventMode::ManualReset);
		FEventRef Released(EEventMode::ManualReset);
		TFuture<void> Worker = Async(EAsyncExecution::Thread, [&Admitted, &CloseBegun, &Released, Timeout = WaitTimeoutMilliseconds]()
		{
			FShaderWorkAdmissionScope OptionalScope(EShaderWorkAdmission::Optional);
			if (OptionalScope.IsAdmitted())
			{
				Admitted->Trigger();
			}
			CloseBegun->Wait(Timeout);
			// Sleep so WaitShaderWorkDrained parks while this scope is held: if it does not wait, it returns first and fails the check.
			// Released is set before the scope's destructor on purpose: after it, a correct WaitShaderWorkDrained could return before the event is set.
			FPlatformProcess::Sleep(0.1f);
			Released->Trigger();
		});
		const bool bAdmitted = Admitted->Wait(WaitTimeoutMilliseconds);
		Test.TestTrue(TEXT("An optional scope is admitted while the gate is off before the hotfix"), bAdmitted);
		GateCVar->SetWithCurrentPriority(true);
		Private::BeginShaderWorkMove();
		CloseBegun->Trigger();
		Private::WaitShaderWorkDrained();
		if (bAdmitted)
		{
			Test.TestTrue(TEXT("The drain waits for a scope admitted while the gate was off"), Released->Wait(0));
		}
		Private::EndShaderWorkMove();
		Worker.Get();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FShaderPreloadOwnershipAutomationTest,
	"System.RenderCore.Shaders.PreloadOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FShaderPreloadOwnershipAutomationTest::RunTest(const FString& Parameters)
{
	// The whole test runs in one game thread frame, which can trip the hitch detector; it logs errors.
	// Plain substrings: regex matching always fails on platforms built without ICU.
	AddExpectedMessage(TEXT("Hitch detected on gamethread"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, -1, false);
	AddExpectedMessage(TEXT("Leaving hitch detector"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, -1, false);

	struct FScenario
	{
		const TCHAR* Name;
		void (FShaderPreloadOwnershipTest::*Method)();
		bool bRequiresMultithreading;
	};

	static const FScenario Scenarios[] =
	{
		{ TEXT("SingleShader"), &FShaderPreloadOwnershipTest::RunSingleShaderTests, false },
		{ TEXT("ShaderMap"), &FShaderPreloadOwnershipTest::RunShaderMapTests, false },
		{ TEXT("Package"), &FShaderPreloadOwnershipTest::RunPackageTests, false },
		{ TEXT("LateShaderReference"), &FShaderPreloadOwnershipTest::RunLateShaderReferenceTest, true },
		{ TEXT("LateShaderMapReferences"), &FShaderPreloadOwnershipTest::RunLateShaderMapReferencesTest, true },
		{ TEXT("ConcurrentShaderPreloads"), &FShaderPreloadOwnershipTest::RunConcurrentShaderPreloadsTest, true },
		{ TEXT("ConcurrentShaderPreloadsWithCreation"), &FShaderPreloadOwnershipTest::RunConcurrentShaderPreloadsWithCreationTest, true },
		{ TEXT("AdmissionGate"), &FShaderPreloadOwnershipTest::RunShaderWorkAdmissionGateTest, true },
	};

	for (const FScenario& Scenario : Scenarios)
	{
		if (Scenario.bRequiresMultithreading && !FPlatformProcess::SupportsMultithreading())
		{
			AddInfo(FString::Printf(TEXT("Skipping %s: the platform does not support multithreading."), Scenario.Name));
			continue;
		}
		FShaderPreloadOwnershipTest Fixture(*this);
		(Fixture.*Scenario.Method)();
	}

	FlushRenderingCommands();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
