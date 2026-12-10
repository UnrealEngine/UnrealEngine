// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "NiagaraDispatchIndirect.h"
#include "Containers/DynamicRHIResourceArray.h"
#include "GlobalShader.h"
#include "Misc/AutomationTest.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "RHIGPUReadback.h"
#include "RHIUtilities.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraDispatchIndirectArgsGenTest, "Niagara.Runtime.Gpu.DispatchIndirectArgs.ThreadGroupCounts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

/**
 * Contract: for every dispatch info, FNiagaraDispatchIndirectArgsGenCS writes, at that dispatch's own args slot,
 * the thread-group counts ceil(element count / thread group size) per axis followed by the element counts.
 * An axis without a counter counts as 1 element, except X which counts as 0. An empty source, or a count that
 * needs more groups than the RHI allows on an axis, gives zero groups. Catches indirect simulation stages that
 * skip their last partial group, run on empty data, or write another dispatch's args.
 */
bool FNiagaraDispatchIndirectArgsGenTest::RunTest(const FString& Parameters)
{
	constexpr uint32 NoCounter = uint32(INDEX_NONE);
	constexpr uint32 ArgsPerDispatch = sizeof(FNiagaraDispatchIndirectParametersCS) / sizeof(uint32);
	static_assert(ArgsPerDispatch == 8, "Dispatch args are a uint4 of group counts and a uint4 of thread counts.");

	// Element counts the dispatches read, by counter offset.
	const uint32 OverLimitCount = uint32(GRHIMaxDispatchThreadGroupsPerDimension.X) + 1u;
	const uint32 ElementCounts[] = { 100u, 64u, 0u, 7u, 1u, OverLimitCount, 11u, uint32(GRHIMaxDispatchThreadGroupsPerDimension.Y) + 1u, uint32(GRHIMaxDispatchThreadGroupsPerDimension.Z) + 1u };

	struct FDispatchCase
	{
		const TCHAR* Name;
		FUintVector CounterOffsets;
		FIntVector ThreadGroupSize;
	};
	const FDispatchCase Cases[] =
	{
		{ TEXT("Partial last group rounds up"), FUintVector(0, NoCounter, NoCounter), FIntVector(64, 1, 1) },
		{ TEXT("Exact multiple of the group size"), FUintVector(1, NoCounter, NoCounter), FIntVector(64, 1, 1) },
		{ TEXT("Empty source dispatches nothing"), FUintVector(2, NoCounter, NoCounter), FIntVector(64, 1, 1) },
		{ TEXT("Three axes round up independently"), FUintVector(0, 3, 6), FIntVector(8, 4, 3) },
		{ TEXT("No X counter dispatches nothing"), FUintVector(NoCounter, NoCounter, NoCounter), FIntVector(64, 1, 1) },
		{ TEXT("Single element needs one group"), FUintVector(4, NoCounter, NoCounter), FIntVector(32, 1, 1) },
		{ TEXT("Over the X RHI group limit dispatches nothing"), FUintVector(5, NoCounter, NoCounter), FIntVector(1, 1, 1) },
		{ TEXT("Over the Y RHI group limit dispatches nothing"), FUintVector(4, 7, NoCounter), FIntVector(1, 1, 1) },
		{ TEXT("Over the Z RHI group limit dispatches nothing"), FUintVector(4, NoCounter, 8), FIntVector(1, 1, 1) },
	};
	constexpr int32 NumCases = UE_ARRAY_COUNT(Cases);

	// Slots are assigned in reverse so a dispatch that writes slot DispatchIndex instead of its own slot is visible.
	TArray<FNiagaraDispatchIndirectInfoCS> DispatchInfos;
	for (int32 CaseIndex = 0; CaseIndex < NumCases; ++CaseIndex)
	{
		DispatchInfos.Emplace(Cases[CaseIndex].CounterOffsets, Cases[CaseIndex].ThreadGroupSize, uint32(NumCases - 1 - CaseIndex));
	}

	TArray<uint32> Args;
	bool bReadbackComplete = false;
	ENQUEUE_RENDER_COMMAND(NiagaraDispatchIndirectArgsGenTest)(
		[&Args, &bReadbackComplete, &DispatchInfos, &ElementCounts](FRHICommandListImmediate& RHICmdList)
		{
			TResourceArray<uint32> CountData;
			CountData.Append(ElementCounts, UE_ARRAY_COUNT(ElementCounts));
			FRWBuffer CountBuffer;
			CountBuffer.Initialize(RHICmdList, TEXT("NiagaraTestDispatchElementCounts"), sizeof(uint32), CountData.Num(), PF_R32_UINT, ERHIAccess::SRVCompute, BUF_Static, &CountData);

			const uint32 ArgsBufferBytes = NumCases * sizeof(FNiagaraDispatchIndirectParametersCS);
			FRHIGPUBufferReadback Readback(TEXT("NiagaraTestDispatchIndirectArgsReadback"));
			{
				FRDGBuilder GraphBuilder(RHICmdList);

				const uint32 InfosBytes = DispatchInfos.Num() * sizeof(FNiagaraDispatchIndirectInfoCS);
				FRDGBufferRef InfosBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), InfosBytes / sizeof(uint32)), TEXT("NiagaraTestDispatchInfos"));
				GraphBuilder.QueueBufferUpload(InfosBuffer, DispatchInfos.GetData(), InfosBytes);
				FRDGBufferDesc ArgsDesc = FRDGBufferDesc::CreateIndirectDesc<FNiagaraDispatchIndirectParametersCS>(NumCases);
				ArgsDesc.Usage |= BUF_SourceCopy;
				FRDGBufferRef ArgsBuffer = GraphBuilder.CreateBuffer(ArgsDesc, TEXT("NiagaraTestDispatchIndirectArgs"));
				AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(ArgsBuffer, PF_R32_UINT), 0xdeadbeefu);

				FNiagaraDispatchIndirectArgsGenCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FNiagaraDispatchIndirectArgsGenCS::FParameters>();
				PassParameters->DispatchInfos = GraphBuilder.CreateSRV(InfosBuffer, PF_R32_UINT);
				PassParameters->NumDispatchInfos = DispatchInfos.Num();
				PassParameters->MaxGroupsPerDimension = FUintVector3(GRHIMaxDispatchThreadGroupsPerDimension);
				PassParameters->InstanceCounts = CountBuffer.SRV;
				PassParameters->RWDispatchIndirectArgs = GraphBuilder.CreateUAV(ArgsBuffer, PF_R32_UINT);

				TShaderMapRef<FNiagaraDispatchIndirectArgsGenCS> ComputeShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
				FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("NiagaraTestDispatchIndirectArgsGen"), ComputeShader, PassParameters,
					FIntVector(FMath::DivideAndRoundUp(DispatchInfos.Num(), FNiagaraDispatchIndirectArgsGenCS::ThreadCount), 1, 1));

				AddEnqueueCopyPass(GraphBuilder, &Readback, ArgsBuffer, ArgsBufferBytes);
				GraphBuilder.Execute();
			}

			for (int32 Attempt = 0; Attempt < 100 && !Readback.IsReady(); ++Attempt)
			{
				RHICmdList.SubmitAndBlockUntilGPUIdle();
			}
			bReadbackComplete = Readback.IsReady();
			if (bReadbackComplete)
			{
				const uint32* Data = static_cast<const uint32*>(Readback.Lock(ArgsBufferBytes));
				Args.Append(Data, ArgsBufferBytes / sizeof(uint32));
				Readback.Unlock();
			}
			CountBuffer.Release();
		});
	FlushRenderingCommands();

	if (!TestTrue(TEXT("Dispatch args readback completes"), bReadbackComplete) || !TestEqual(TEXT("Readback covers every dispatch"), Args.Num(), int32(NumCases * ArgsPerDispatch)))
	{
		return false;
	}

	const FUintVector MaxGroups(GRHIMaxDispatchThreadGroupsPerDimension);
	for (int32 CaseIndex = 0; CaseIndex < NumCases; ++CaseIndex)
	{
		const FDispatchCase& Case = Cases[CaseIndex];

		// Element counts per axis: a missing counter means no work on X and a single row on Y and Z.
		uint32 Threads[3];
		uint32 Groups[3];
		bool bDispatch = true;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const uint32 Offset = Case.CounterOffsets[Axis];
			Threads[Axis] = Offset != NoCounter ? ElementCounts[Offset] : (Axis == 0 ? 0u : 1u);
			const uint32 GroupSize = uint32(Case.ThreadGroupSize[Axis]);
			Groups[Axis] = GroupSize > 0 ? (Threads[Axis] / GroupSize) + (Threads[Axis] % GroupSize != 0 ? 1u : 0u) : 0u;
			bDispatch &= Threads[Axis] > 0 && GroupSize > 0 && Groups[Axis] <= MaxGroups[Axis];
		}

		const uint32 Slot = DispatchInfos[CaseIndex].IndirectArgsOffset;
		const uint32* SlotArgs = Args.GetData() + Slot * ArgsPerDispatch;
		const TCHAR* AxisNames[] = { TEXT("X"), TEXT("Y"), TEXT("Z") };
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			TestEqual(FString::Printf(TEXT("%s: group count %s"), Case.Name, AxisNames[Axis]), SlotArgs[Axis], bDispatch ? Groups[Axis] : 0u);
			TestEqual(FString::Printf(TEXT("%s: element count %s"), Case.Name, AxisNames[Axis]), SlotArgs[4 + Axis], Threads[Axis]);
		}
		TestEqual(FString::Printf(TEXT("%s: group count padding"), Case.Name), SlotArgs[3], 0u);
		TestEqual(FString::Printf(TEXT("%s: element count padding"), Case.Name), SlotArgs[7], 0u);
	}
	return true;
}

#endif
