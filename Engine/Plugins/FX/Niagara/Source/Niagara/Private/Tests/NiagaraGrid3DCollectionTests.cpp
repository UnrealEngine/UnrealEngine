// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "NiagaraDataInterfaceGrid3DCollection.h"
#include "NiagaraComputeExecutionContext.h"
#include "NiagaraGPUSystemTick.h"
#include "NiagaraGpuComputeDispatchInterface.h"
#include "NiagaraRenderGraphUtils.h"
#include "NiagaraScriptBase.h"
#include "NiagaraSimStageData.h"
#include "NiagaraSimStageExecutionData.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Math/Float16Color.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHICommandList.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraGrid3DCollectionClearTest, "System.Niagara.Grid3DCollection.SparseStageClearing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FNiagaraGrid3DCollectionClearTest::RunTest(const FString& Parameters)
{
	FNiagaraGpuComputeDispatchInterface* DispatchInterface = nullptr;
	for (const FWorldContext& WorldContext : GEngine->GetWorldContexts())
	{
		if (UWorld* World = WorldContext.World())
		{
			DispatchInterface = FNiagaraGpuComputeDispatchInterface::Get(World);
			if (DispatchInterface)
			{
				break;
			}
		}
	}
	if (!TestNotNull(TEXT("World has a Niagara GPU dispatcher"), DispatchInterface))
	{
		return false;
	}

	struct FClearCase
	{
		const TCHAR* Name;
		FIntVector ElementCount;
		bool bClear;
		bool bReadInput;
		bool bReadOutput;
		float ExpectedValue;
		float LegacyExpectedValue;
		// The grid has a second buffer although this stage has no input read, as after a buffered stage
		bool bSecondBuffer = false;
	};
	const FClearCase Cases[] =
	{
		{ TEXT("Sparse writes clear reused data"), FIntVector(1, 1, 1), true, false, false, 0.0f, 42.0f },
		{ TEXT("Empty source clears reused data"), FIntVector(0, 1, 1), true, false, false, 0.0f, 42.0f },
		{ TEXT("In-place reads preserve data"), FIntVector(1, 1, 1), true, false, true, 42.0f, 42.0f },
		{ TEXT("In-place reads write the current buffer of a buffered grid"), FIntVector(1, 1, 1), true, false, true, 42.0f, 42.0f, true },
		{ TEXT("Explicit opt-out preserves data"), FIntVector(1, 1, 1), false, false, false, 42.0f, 42.0f },
		{ TEXT("Full-grid stage preserves data"), FIntVector(2, 2, 2), true, false, false, 42.0f, 42.0f },
		{ TEXT("Buffered writes clear destination"), FIntVector(1, 1, 1), true, true, false, 0.0f, 0.0f },
		{ TEXT("Buffered output reads retain clear behavior"), FIntVector(1, 1, 1), true, true, true, 0.0f, 0.0f },
	};
	IConsoleVariable* ClearSparseWritesCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("fx.Niagara.Grid3D.ClearSparseWrites"));
	if (!TestNotNull(TEXT("Sparse clearing CVar is registered"), ClearSparseWritesCVar))
	{
		return false;
	}
	const int32 OriginalClearSparseWrites = ClearSparseWritesCVar->GetInt();
	ON_SCOPE_EXIT
	{
		ClearSparseWritesCVar->SetWithCurrentPriority(OriginalClearSparseWrites);
		FlushRenderingCommands();
	};

	// Exercise rollback and re-enable without rebuilding or restarting the renderer.
	const int32 ClearSparseWritesModes[] = { 1, 0, 1 };
	for (const int32 ClearSparseWrites : ClearSparseWritesModes)
	{
		ClearSparseWritesCVar->SetWithCurrentPriority(ClearSparseWrites);
		AddInfo(FString::Printf(TEXT("ClearSparseWrites=%d"), ClearSparseWrites));
		TArray<TArray<FFloat16Color>> Results;
		TArray<TArray<FFloat16Color>> InputResults;
		Results.SetNum(UE_ARRAY_COUNT(Cases));
		InputResults.SetNum(UE_ARRAY_COUNT(Cases));

		FNiagaraDataInterfaceProxyGrid3DCollectionProxy Proxy;
		const FName GridName("Emitter.TestGrid");
		Proxy.SetSourceDIName(GridName);
		ENQUEUE_RENDER_COMMAND(TestGrid3DClearing)(
			[&Proxy, &Cases, &Results, &InputResults, GridName, DispatchInterface](FRHICommandListImmediate& RHICmdList)
			{
				for (int32 CaseIndex = 0; CaseIndex < UE_ARRAY_COUNT(Cases); ++CaseIndex)
				{
					const FClearCase& TestCase = Cases[CaseIndex];
					FNiagaraGPUSystemTick SystemTick;
					FNiagaraComputeExecutionContext ComputeContext;
					ComputeContext.SimStageExecData = MakeShared<FNiagaraSimStageExecutionData>();
					FSimulationStageMetaData& Metadata = ComputeContext.SimStageExecData->SimStageMetaData.AddDefaulted_GetRef();
					Metadata.OutputDestinations.Add(GridName);
					Metadata.IterationSourceType = ENiagaraIterationSource::DirectSet;
					if (TestCase.bReadInput)
					{
						Metadata.InputDataInterfaces.Add(GridName);
					}
					// An unrelated output read must not suppress clearing this grid.
					Metadata.OutputReadDataInterfaces.Add(FName("Emitter.OtherGrid"));
					if (TestCase.bReadOutput)
					{
						Metadata.OutputReadDataInterfaces.Add(GridName);
					}
					FNiagaraComputeInstanceData InstanceData;
					InstanceData.Context = &ComputeContext;
					FNiagaraSimStageData StageData;
					StageData.StageIndex = 0;
					StageData.StageMetaData = &Metadata;
					StageData.DispatchArgs.ElementCount = TestCase.ElementCount;

					FGrid3DCollectionRWInstanceData_RenderThread& Grid = Proxy.SystemInstancesToProxyData_RT.Add(SystemTick.SystemInstanceID);
					Grid.NumCells = FIntVector(2, 2, 2);
					Grid.PixelFormat = PF_FloatRGBA;
					Grid.ClearBeforeNonIterationStage = TestCase.bClear;
					FRDGBuilder GraphBuilder(RHICmdList);
					for (int32 BufferIndex = 0; BufferIndex < ((TestCase.bReadInput || TestCase.bSecondBuffer) ? 2 : 1); ++BufferIndex)
					{
						Grid.BeginSimulate(GraphBuilder, true);
						AddClearUAVPass(GraphBuilder, Grid.DestinationData->GetOrCreateUAV(GraphBuilder), FVector4f(42.0f));
						Grid.EndSimulate();
					}
					FGrid3DBuffer* InputBuffer = Grid.CurrentData;
					FNDIGpuComputePreStageContext PreStageContext(GraphBuilder, *DispatchInterface, SystemTick, InstanceData, StageData);
					PreStageContext.SetDataInterfaceProxy(&Proxy);
					Proxy.PreStage(PreStageContext);
					FGrid3DBuffer* OutputBuffer = Grid.DestinationData;
					GraphBuilder.SetTextureAccessFinal(OutputBuffer->GetOrCreateTexture(GraphBuilder), ERHIAccess::CopySrc);
					if (TestCase.bReadInput)
					{
						GraphBuilder.SetTextureAccessFinal(InputBuffer->GetOrCreateTexture(GraphBuilder), ERHIAccess::CopySrc);
					}
					GraphBuilder.Execute();
					RHICmdList.Read3DSurfaceFloatData(OutputBuffer->GetPooledTexture()->GetRHI(), FIntRect(0, 0, 2, 2), FIntPoint(0, 2), Results[CaseIndex]);
					if (TestCase.bReadInput)
					{
						RHICmdList.Read3DSurfaceFloatData(InputBuffer->GetPooledTexture()->GetRHI(), FIntRect(0, 0, 2, 2), FIntPoint(0, 2), InputResults[CaseIndex]);
					}
					Proxy.SystemInstancesToProxyData_RT.Empty();
				}
			});
		FlushRenderingCommands();

		for (int32 CaseIndex = 0; CaseIndex < UE_ARRAY_COUNT(Cases); ++CaseIndex)
		{
			const FClearCase& TestCase = Cases[CaseIndex];
			TestEqual(TestCase.Name, Results[CaseIndex].Num(), 8);
			for (const FFloat16Color& Value : Results[CaseIndex])
			{
				TestEqual(TestCase.Name, Value.R.GetFloat(), (ClearSparseWrites != 0 ? TestCase.ExpectedValue : TestCase.LegacyExpectedValue));
			}
			if (TestCase.bReadInput)
			{
				TestEqual(TEXT("Buffered source remains readable"), InputResults[CaseIndex].Num(), 8);
				for (const FFloat16Color& Value : InputResults[CaseIndex])
				{
					TestEqual(TEXT("Buffered source is preserved"), Value.R.GetFloat(), 42.0f);
				}
			}
		}
	}
	return true;
}

#endif
