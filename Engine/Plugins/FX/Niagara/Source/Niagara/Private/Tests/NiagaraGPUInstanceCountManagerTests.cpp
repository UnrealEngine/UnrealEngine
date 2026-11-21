// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "NiagaraGPUInstanceCountManager.h"
#include "NiagaraGpuComputeDispatchInterface.h"
#include "NiagaraCommon.h"
#include "NiagaraRuntimeTestWorld.h"
#include "Engine/World.h"
#include "GPUSortManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "RHIGPUReadback.h"
#include "RHIUtilities.h"

/**
 * Tests drive a private FNiagaraGPUInstanceCountManager instead of the test world's own manager, so they never disturb
 * the counts of live GPU emitters and leave no state behind. A fresh test world keeps view-family state independent of editor rendering. Its GPU dispatch interface is only used for its
 * shader platform and empty-UAV pool, which the manager's passes require.
 *
 * The active RHI selects the reset pass. Run on RHIs with and without RW texture buffer support to cover both
 * paths without changing the process-wide capability while live renderers may be reading it.
 */
namespace NiagaraGPUInstanceCountTests
{
	constexpr int32 MaxReadbackAttempts = 100;

	/** Reads the manager's count buffer through its own readback path. Returns false if the readback never completed. */
	bool ReadBackCounts(FRHICommandListImmediate& RHICmdList, FNiagaraGPUInstanceCountManager& Manager, int32 NumCounts, TArray<uint32>& OutCounts)
	{
		Manager.EnqueueGPUReadback(RHICmdList);
		if (!Manager.HasPendingGPUReadback())
		{
			return false;
		}

		const uint32* Counts = nullptr;
		for (int32 Attempt = 0; Attempt < MaxReadbackAttempts && Counts == nullptr; ++Attempt)
		{
			RHICmdList.SubmitAndBlockUntilGPUIdle();
			Counts = Manager.GetGPUReadback();
		}
		if (Counts == nullptr)
		{
			return false;
		}
		OutCounts.Append(Counts, NumCounts);
		Manager.ReleaseGPUReadback();
		return true;
	}

	/** Copies the five draw-indirect args of one slot into a readable buffer and reads them back. */
	bool ReadBackDrawIndirectArgs(FRHICommandListImmediate& RHICmdList, EShaderPlatform ShaderPlatform, const FNiagaraGPUInstanceCountManager::FIndirectArgSlot& Slot, TArray<uint32>& OutArgs)
	{
		if (!Slot.IsValid() || !Slot.SRV.IsValid())
		{
			return false;
		}

		const int32 FirstArg = int32(Slot.Offset / sizeof(uint32));
		const int32 NumUInts = FirstArg + NIAGARA_DRAW_INDIRECT_ARGS_SIZE;
		FRWBuffer CopyBuffer;
		CopyBuffer.Initialize(RHICmdList, TEXT("NiagaraTestDrawIndirectArgsCopy"), sizeof(uint32), NumUInts, PF_R32_UINT, ERHIAccess::UAVCompute, BUF_Static | BUF_SourceCopy);

		FRHIUnorderedAccessView* TargetUAVs[] = { CopyBuffer.UAV };
		int32 TargetSizes[] = { NumUInts };
		CopyUIntBufferToTargets(RHICmdList, ShaderPlatform, Slot.SRV, TargetUAVs, TargetSizes, 0, UE_ARRAY_COUNT(TargetUAVs));
		RHICmdList.Transition(FRHITransitionInfo(CopyBuffer.UAV, ERHIAccess::UAVCompute, ERHIAccess::CopySrc));

		FRHIGPUBufferReadback Readback(TEXT("NiagaraTestDrawIndirectArgsReadback"));
		Readback.EnqueueCopy(RHICmdList, CopyBuffer.Buffer, NumUInts * sizeof(uint32));
		for (int32 Attempt = 0; Attempt < MaxReadbackAttempts && !Readback.IsReady(); ++Attempt)
		{
			RHICmdList.SubmitAndBlockUntilGPUIdle();
		}
		if (!Readback.IsReady())
		{
			return false;
		}

		const uint32* Data = static_cast<const uint32*>(Readback.Lock(NumUInts * sizeof(uint32)));
		OutArgs.Append(Data + FirstArg, NIAGARA_DRAW_INDIRECT_ARGS_SIZE);
		Readback.Unlock();
		CopyBuffer.Release();
		return true;
	}

	/** Runs the private manager on the render thread using the active RHI capability. */
	template<typename TBody>
	void RunInNativeResetMode(TBody&& Body)
	{
		ENQUEUE_RENDER_COMMAND(NiagaraGPUInstanceCountTest)(
			[Body = Forward<TBody>(Body)](FRHICommandListImmediate& RHICmdList) mutable
			{
				Body(RHICmdList, 0);
			});
		FlushRenderingCommands();
	}

	const TCHAR* ModeName(int32 ModeIndex)
	{
		return GRHISupportsRWTextureBuffers ? TEXT("single args-and-clear pass") : TEXT("separate reset-counts pass");
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraGPUInstanceCountsAcquireInitFreeTest, "Niagara.Runtime.Gpu.InstanceCounts.AcquireInitFreeReuse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

/**
 * Contract: AcquireEntry hands out unique slots; init tasks write the requested counts; freeing a slot resets the
 * caller's offset, and the next draw-indirect update zeroes exactly the freed counts and leaves live counts alone;
 * freed slots are handed out again only after that update. Catches duplicate slots, init tasks that do not land, and
 * a reset pass that clears the wrong counts (which shows up only when args tasks share the task buffer).
 */
bool FNiagaraGPUInstanceCountsAcquireInitFreeTest::RunTest(const FString& Parameters)
{
	using namespace NiagaraGPUInstanceCountTests;

	UE::Niagara::RuntimeTest::FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game, false);
	FNiagaraGpuComputeDispatchInterface* DispatchInterface = FNiagaraGpuComputeDispatchInterface::Get(TestWorld.GetWorld());
	if (!TestNotNull(TEXT("World has a Niagara GPU dispatcher"), DispatchInterface))
	{
		return false;
	}
	if (!TestTrue(TEXT("Compute shaders are allowed on this platform"), FNiagaraUtilities::AllowComputeShaders(DispatchInterface->GetShaderPlatform())))
	{
		return false;
	}

	constexpr int32 NumSlots = 6;
	const int32 FreedIndices[] = { 1, 4 };

	struct FModeResult
	{
		bool bFirstViewFamily = false;
		TArray<uint32> Acquired;
		TArray<uint32> InitValues;
		bool bInitReadback = false;
		TArray<uint32> CountsAfterInit;
		bool bFreeEntryResetOffset = false;
		bool bPendingFreeBeforeUpdate = false;
		bool bPendingFreeAfterUpdate = true;
		TArray<uint32> ReacquiredBeforeUpdate;
		bool bFreeReadback = false;
		TArray<uint32> CountsAfterFree;
		TArray<uint32> Reacquired;
		uint32 NextAcquired = INDEX_NONE;
	};
	FModeResult Results[1];

	RunInNativeResetMode(
		[&Results, &FreedIndices, DispatchInterface](FRHICommandListImmediate& RHICmdList, int32 ModeIndex)
		{
			FModeResult& Result = Results[ModeIndex];
			Result.bFirstViewFamily = DispatchInterface->IsFirstViewFamily();
			if (!Result.bFirstViewFamily)
			{
				return;
			}

			FNiagaraGPUInstanceCountManager Manager(DispatchInterface->GetShaderPlatform());
			Manager.InitRHI(RHICmdList);
			Manager.ResizeBuffers(RHICmdList, NumSlots);

			for (int32 Index = 0; Index < NumSlots; ++Index)
			{
				const uint32 Slot = Manager.AcquireEntry();
				Result.Acquired.Add(Slot);
				// Distinct, non-zero values so a cleared or swapped count is visible.
				const uint32 Value = 100u + 7u * uint32(Index);
				Result.InitValues.Add(Value);
				if (Slot != INDEX_NONE)
				{
					Manager.AddInstanceCountInitTask(Slot, Value);
				}
			}
			if (Result.Acquired.Contains(uint32(INDEX_NONE)) || TSet<uint32>(Result.Acquired).Num() != NumSlots)
			{
				Manager.ReleaseRHI();
				return;
			}
			Manager.ProcessInitInstanceCountTasks(DispatchInterface, RHICmdList);
			Result.bInitReadback = ReadBackCounts(RHICmdList, Manager, NumSlots, Result.CountsAfterInit);

			// Free one slot through each API.
			uint32 FreedOffset = Result.Acquired[FreedIndices[0]];
			Manager.FreeEntry(FreedOffset);
			Result.bFreeEntryResetOffset = FreedOffset == INDEX_NONE;
			const uint32 SecondFreed[] = { Result.Acquired[FreedIndices[1]] };
			Manager.FreeEntryArray(SecondFreed);
			Result.bPendingFreeBeforeUpdate = Manager.HasEntriesPendingFree();
			for (int32 Index = 0; Index < UE_ARRAY_COUNT(FreedIndices); ++Index)
			{
				Result.ReacquiredBeforeUpdate.Add(Manager.AcquireEntry());
			}

			// Live slots also get draw-indirect tasks, so the clear tasks sit after args tasks in the task buffer.
			for (int32 Index = 0; Index < NumSlots; ++Index)
			{
				if (Index != FreedIndices[0] && Index != FreedIndices[1])
				{
					Manager.AddDrawIndirect(RHICmdList, Result.Acquired[Index], 6, 0, false, false, ENiagaraGpuComputeTickStage::PreInitViews);
				}
			}

			Manager.UpdateDrawIndirectBuffers(DispatchInterface, RHICmdList, ENiagaraGPUCountUpdatePhase::PreOpaque);
			Result.bPendingFreeAfterUpdate = Manager.HasEntriesPendingFree();
			Result.bFreeReadback = ReadBackCounts(RHICmdList, Manager, NumSlots, Result.CountsAfterFree);
			Manager.UpdateDrawIndirectBuffers(DispatchInterface, RHICmdList, ENiagaraGPUCountUpdatePhase::PostOpaque);

			for (int32 Index = 0; Index < UE_ARRAY_COUNT(FreedIndices); ++Index)
			{
				Result.Reacquired.Add(Manager.AcquireEntry());
			}
			Result.NextAcquired = Manager.AcquireOrAllocateEntry(RHICmdList);

			Manager.ReleaseRHI();
		});

	for (int32 ModeIndex = 0; ModeIndex < UE_ARRAY_COUNT(Results); ++ModeIndex)
	{
		const FModeResult& Result = Results[ModeIndex];
		const FString Mode = ModeName(ModeIndex);
		if (!TestTrue(FString::Printf(TEXT("[%s] Dispatcher is on the first view family, so freed counts are cleared"), *Mode), Result.bFirstViewFamily))
		{
			continue;
		}

		TSet<uint32> UniqueSlots;
		for (const uint32 Slot : Result.Acquired)
		{
			TestNotEqual(FString::Printf(TEXT("[%s] AcquireEntry returns a valid slot after ResizeBuffers"), *Mode), Slot, uint32(INDEX_NONE));
			UniqueSlots.Add(Slot);
		}
		TestEqual(FString::Printf(TEXT("[%s] AcquireEntry returns unique slots"), *Mode), UniqueSlots.Num(), NumSlots);
		if (UniqueSlots.Num() != NumSlots || UniqueSlots.Contains(INDEX_NONE))
		{
			continue;
		}

		if (TestTrue(FString::Printf(TEXT("[%s] Count readback after init completes"), *Mode), Result.bInitReadback))
		{
			for (int32 Index = 0; Index < NumSlots; ++Index)
			{
				const uint32 Slot = Result.Acquired[Index];
				if (TestTrue(FString::Printf(TEXT("[%s] Readback covers slot %u"), *Mode, Slot), Result.CountsAfterInit.IsValidIndex(Slot)))
				{
					TestEqual(FString::Printf(TEXT("[%s] Init task wrote the requested count to slot %u"), *Mode, Slot), Result.CountsAfterInit[Slot], Result.InitValues[Index]);
				}
			}
		}

		TestTrue(FString::Printf(TEXT("[%s] FreeEntry resets the caller's offset to INDEX_NONE"), *Mode), Result.bFreeEntryResetOffset);
		TestTrue(FString::Printf(TEXT("[%s] Freed entries are pending until the update clears them"), *Mode), Result.bPendingFreeBeforeUpdate);
		for (const uint32 Slot : Result.ReacquiredBeforeUpdate)
		{
			TestTrue(FString::Printf(TEXT("[%s] A pending free cannot be reacquired before clearing"), *Mode), Slot == INDEX_NONE || (Slot != Result.Acquired[FreedIndices[0]] && Slot != Result.Acquired[FreedIndices[1]]));
			if (Slot != INDEX_NONE)
			{
				TestFalse(FString::Printf(TEXT("[%s] Pre-update acquisition cannot return a slot already in use"), *Mode), UniqueSlots.Contains(Slot));
				UniqueSlots.Add(Slot);
			}
		}
		TestFalse(FString::Printf(TEXT("[%s] PreOpaque consumes every pending free"), *Mode), Result.bPendingFreeAfterUpdate);

		if (TestTrue(FString::Printf(TEXT("[%s] Count readback after free completes"), *Mode), Result.bFreeReadback))
		{
			for (int32 Index = 0; Index < NumSlots; ++Index)
			{
				const uint32 Slot = Result.Acquired[Index];
				const bool bFreed = Index == FreedIndices[0] || Index == FreedIndices[1];
				if (!Result.CountsAfterFree.IsValidIndex(Slot))
				{
					AddError(FString::Printf(TEXT("[%s] Readback after free does not cover slot %u"), *Mode, Slot));
					continue;
				}
				if (bFreed)
				{
					TestEqual(FString::Printf(TEXT("[%s] PreOpaque resets freed slot %u to zero"), *Mode, Slot), Result.CountsAfterFree[Slot], 0u);
				}
				else
				{
					TestEqual(FString::Printf(TEXT("[%s] Live slot %u keeps its count through the reset pass"), *Mode, Slot), Result.CountsAfterFree[Slot], Result.InitValues[Index]);
				}
			}
		}

		TSet<uint32> ExpectedReuse = { Result.Acquired[FreedIndices[0]], Result.Acquired[FreedIndices[1]] };
		TSet<uint32> ActualReuse(Result.Reacquired);
		TestTrue(FString::Printf(TEXT("[%s] Freed slots are handed out again after the update"), *Mode), ActualReuse.Num() == ExpectedReuse.Num() && ActualReuse.Includes(ExpectedReuse));
		TestNotEqual(FString::Printf(TEXT("[%s] Acquire after reuse returns a valid slot"), *Mode), Result.NextAcquired, uint32(INDEX_NONE));
		TestFalse(FString::Printf(TEXT("[%s] Acquire after reuse does not return a slot still in use"), *Mode), UniqueSlots.Contains(Result.NextAcquired));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraGPUInstanceCountsDrawIndirectArgsTest, "Niagara.Runtime.Gpu.InstanceCounts.DrawIndirectArgs",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

/**
 * Contract: AddDrawIndirect returns a slot whose args the next update of the matching phase fills with
 * (indices per instance, instance count, start index, 0, 0). The instance count comes from the count buffer, or from
 * the culled count buffer for culled draws, and is doubled for instanced stereo. Draws ready after opaque are written
 * only by the post-opaque update. Identical requests share a slot. Catches renderers that would draw nothing, the
 * wrong number of instances or the wrong index range.
 */
bool FNiagaraGPUInstanceCountsDrawIndirectArgsTest::RunTest(const FString& Parameters)
{
	using namespace NiagaraGPUInstanceCountTests;

	UE::Niagara::RuntimeTest::FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game, false);
	FNiagaraGpuComputeDispatchInterface* DispatchInterface = FNiagaraGpuComputeDispatchInterface::Get(TestWorld.GetWorld());
	if (!TestNotNull(TEXT("World has a Niagara GPU dispatcher"), DispatchInterface))
	{
		return false;
	}
	if (!TestTrue(TEXT("Compute shaders are allowed on this platform"), FNiagaraUtilities::AllowComputeShaders(DispatchInterface->GetShaderPlatform())))
	{
		return false;
	}

	struct FDrawCase
	{
		const TCHAR* Name;
		int32 CountSlotIndex;		// Index into the acquired count slots; INDEX_NONE selects the culled count entry.
		uint32 NumIndicesPerInstance;
		uint32 StartIndexLocation;
		bool bInstancedStereo;
		ENiagaraGpuComputeTickStage::Type ReadyTickStage;
		uint32 ExpectedInstanceCount;
	};
	// Count slot values are 5, 9 and 0; every culled count is 7.
	const uint32 SlotCounts[] = { 5u, 9u, 0u };
	constexpr uint32 CulledCount = 7u;
	const FDrawCase Cases[] =
	{
		{ TEXT("Count from the instance count buffer"), 0, 6, 0, false, ENiagaraGpuComputeTickStage::PreInitViews, 5u },
		{ TEXT("Own indices, count and start index"), 1, 3, 30, false, ENiagaraGpuComputeTickStage::PostInitViews, 9u },
		{ TEXT("Empty emitter draws zero instances"), 2, 6, 0, false, ENiagaraGpuComputeTickStage::PreInitViews, 0u },
		{ TEXT("Instanced stereo doubles the count"), 0, 6, 0, true, ENiagaraGpuComputeTickStage::PreInitViews, 10u },
		{ TEXT("Culled draw reads the culled count"), INDEX_NONE, 6, 12, false, ENiagaraGpuComputeTickStage::PreInitViews, CulledCount },
		{ TEXT("Post-opaque draw"), 1, 4, 0, false, ENiagaraGpuComputeTickStage::PostOpaqueRender, 9u },
	};
	constexpr int32 NumCases = UE_ARRAY_COUNT(Cases);

	struct FModeResult
	{
		bool bFirstViewFamily = false;
		bool bAllSlotsAcquired = false;
		bool bCulledBufferAcquired = false;
		bool bDuplicateSharesSlot = false;
		TSet<TPair<FRHIBuffer*, uint32>> SlotIdentities;
		TArray<uint32> ArgsAfterPreOpaque[NumCases];
		TArray<uint32> ArgsAfterPostOpaque[NumCases];
		bool bPreOpaqueReadback = true;
		bool bPostOpaqueReadback = true;
	};
	FModeResult Results[1];

	RunInNativeResetMode(
		[&Results, &Cases, &SlotCounts, DispatchInterface](FRHICommandListImmediate& RHICmdList, int32 ModeIndex)
		{
			FModeResult& Result = Results[ModeIndex];
			Result.bFirstViewFamily = DispatchInterface->IsFirstViewFamily();
			if (!Result.bFirstViewFamily)
			{
				return;
			}
			const EShaderPlatform ShaderPlatform = DispatchInterface->GetShaderPlatform();

			FNiagaraGPUInstanceCountManager Manager(ShaderPlatform);
			Manager.InitRHI(RHICmdList);
			Manager.ResizeBuffers(RHICmdList, UE_ARRAY_COUNT(SlotCounts));

			TArray<uint32> CountSlots;
			Result.bAllSlotsAcquired = true;
			for (int32 Index = 0; Index < UE_ARRAY_COUNT(SlotCounts); ++Index)
			{
				const uint32 Slot = Manager.AcquireEntry();
				Result.bAllSlotsAcquired &= Slot != INDEX_NONE;
				CountSlots.Add(Slot);
				if (Slot != INDEX_NONE)
				{
					Manager.AddInstanceCountInitTask(Slot, SlotCounts[Index]);
				}
			}
			if (!Result.bAllSlotsAcquired)
			{
				Manager.ReleaseRHI();
				return;
			}
			Manager.ProcessInitInstanceCountTasks(DispatchInterface, RHICmdList);

			const uint32 CulledEntry = Manager.AcquireCulledEntry();
			FRWBuffer* CulledCounts = Manager.AcquireCulledCountsBuffer(RHICmdList);
			Result.bCulledBufferAcquired = CulledCounts != nullptr && CulledCounts->UAV.IsValid();
			if (Result.bCulledBufferAcquired)
			{
				// Stand in for view culling: every culled entry holds CulledCount.
				RHICmdList.ClearUAVUint(CulledCounts->UAV, FUintVector4(CulledCount, CulledCount, CulledCount, CulledCount));
				RHICmdList.Transition(FRHITransitionInfo(CulledCounts->UAV, ERHIAccess::UAVCompute, ERHIAccess::UAVCompute));
			}

			TArray<FNiagaraGPUInstanceCountManager::FIndirectArgSlot> Slots;
			for (const FDrawCase& Case : Cases)
			{
				const bool bCulled = Case.CountSlotIndex == INDEX_NONE;
				const uint32 CountOffset = bCulled ? CulledEntry : CountSlots[Case.CountSlotIndex];
				Slots.Add(Manager.AddDrawIndirect(RHICmdList, CountOffset, Case.NumIndicesPerInstance, Case.StartIndexLocation, Case.bInstancedStereo, bCulled, Case.ReadyTickStage));
				Result.SlotIdentities.Add(TPair<FRHIBuffer*, uint32>(Slots.Last().Buffer.GetReference(), Slots.Last().Offset));
			}
			const FDrawCase& FirstCase = Cases[0];
			const FNiagaraGPUInstanceCountManager::FIndirectArgSlot Duplicate = Manager.AddDrawIndirect(RHICmdList, CountSlots[FirstCase.CountSlotIndex], FirstCase.NumIndicesPerInstance, FirstCase.StartIndexLocation, FirstCase.bInstancedStereo, false, FirstCase.ReadyTickStage);
			Result.bDuplicateSharesSlot = Duplicate.Offset == Slots[0].Offset && Duplicate.Buffer == Slots[0].Buffer;

			Manager.UpdateDrawIndirectBuffers(DispatchInterface, RHICmdList, ENiagaraGPUCountUpdatePhase::PreOpaque);
			for (int32 CaseIndex = 0; CaseIndex < Slots.Num(); ++CaseIndex)
			{
				Result.bPreOpaqueReadback &= ReadBackDrawIndirectArgs(RHICmdList, ShaderPlatform, Slots[CaseIndex], Result.ArgsAfterPreOpaque[CaseIndex]);
			}
			Manager.UpdateDrawIndirectBuffers(DispatchInterface, RHICmdList, ENiagaraGPUCountUpdatePhase::PostOpaque);
			for (int32 CaseIndex = 0; CaseIndex < Slots.Num(); ++CaseIndex)
			{
				Result.bPostOpaqueReadback &= ReadBackDrawIndirectArgs(RHICmdList, ShaderPlatform, Slots[CaseIndex], Result.ArgsAfterPostOpaque[CaseIndex]);
			}

			Manager.ReleaseRHI();
		});

	for (int32 ModeIndex = 0; ModeIndex < UE_ARRAY_COUNT(Results); ++ModeIndex)
	{
		const FModeResult& Result = Results[ModeIndex];
		const FString Mode = ModeName(ModeIndex);
		if (!TestTrue(FString::Printf(TEXT("[%s] Dispatcher is on the first view family"), *Mode), Result.bFirstViewFamily)
			|| !TestTrue(FString::Printf(TEXT("[%s] Count slots are acquired"), *Mode), Result.bAllSlotsAcquired)
			|| !TestTrue(FString::Printf(TEXT("[%s] Culled count buffer is acquired"), *Mode), Result.bCulledBufferAcquired))
		{
			continue;
		}
		TestTrue(FString::Printf(TEXT("[%s] Identical draw requests share one args slot"), *Mode), Result.bDuplicateSharesSlot);
		TestEqual(FString::Printf(TEXT("[%s] Each distinct draw gets its own args slot"), *Mode), Result.SlotIdentities.Num(), NumCases);

		if (!TestTrue(FString::Printf(TEXT("[%s] Args readback completes"), *Mode), Result.bPreOpaqueReadback && Result.bPostOpaqueReadback))
		{
			continue;
		}

		for (int32 CaseIndex = 0; CaseIndex < NumCases; ++CaseIndex)
		{
			const FDrawCase& Case = Cases[CaseIndex];
			const bool bPostOpaque = Case.ReadyTickStage == ENiagaraGpuComputeTickStage::PostOpaqueRender;
			const uint32 Expected[NIAGARA_DRAW_INDIRECT_ARGS_SIZE] = { Case.NumIndicesPerInstance, Case.ExpectedInstanceCount, Case.StartIndexLocation, 0u, 0u };
			const uint32 Zero[NIAGARA_DRAW_INDIRECT_ARGS_SIZE] = { 0u, 0u, 0u, 0u, 0u };
			const TCHAR* ArgNames[NIAGARA_DRAW_INDIRECT_ARGS_SIZE] = { TEXT("IndexCountPerInstance"), TEXT("InstanceCount"), TEXT("StartIndexLocation"), TEXT("BaseVertexLocation"), TEXT("StartInstanceLocation") };

			const uint32* ExpectedPreOpaque = bPostOpaque ? Zero : Expected;
			for (int32 Arg = 0; Arg < NIAGARA_DRAW_INDIRECT_ARGS_SIZE; ++Arg)
			{
				TestEqual(FString::Printf(TEXT("[%s] %s: %s after the pre-opaque update%s"), *Mode, Case.Name, ArgNames[Arg], bPostOpaque ? TEXT(" (not yet written)") : TEXT("")),
					Result.ArgsAfterPreOpaque[CaseIndex][Arg], ExpectedPreOpaque[Arg]);
				TestEqual(FString::Printf(TEXT("[%s] %s: %s after the post-opaque update"), *Mode, Case.Name, ArgNames[Arg]),
					Result.ArgsAfterPostOpaque[CaseIndex][Arg], Expected[Arg]);
			}
		}
	}
	return true;
}

#endif
