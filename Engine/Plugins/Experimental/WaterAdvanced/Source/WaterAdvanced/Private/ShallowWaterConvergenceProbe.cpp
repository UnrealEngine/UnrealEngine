// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "ShallowWaterConvergenceProbe.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "Math/IntPoint.h"
#include "Math/IntVector.h"
#include "Math/Vector4.h"
#include "Misc/ScopeLock.h"
#include "PooledRenderTarget.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RenderTargetPool.h"
#include "RHICommandList.h"
#include "RHIDefinitions.h"
#include "RHIGPUReadback.h"
#include "RHIResources.h"
#include "RHIShaderPlatform.h"
#include "Shader.h"
#include "ShaderParameterStruct.h"
#include "TextureResource.h"

class FShallowWaterConvergenceCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FShallowWaterConvergenceCS);
	SHADER_USE_PARAMETER_STRUCT(FShallowWaterConvergenceCS, FGlobalShader);

	static constexpr int32 ThreadGroupSize = 16;

	/** float4 entries written per thread group; see the shader for the layout. */
	static constexpr uint32 PartialsPerGroup = 2;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, CurrentGrid)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, PreviousGrid)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, OutPartials)
		SHADER_PARAMETER(FIntPoint, GridSize)
		SHADER_PARAMETER(int32, NumGroupsX)
		SHADER_PARAMETER(float, WetDepthThreshold)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		// Editor-only: without the flag check the cooker would add this shader to every target's global shader map.
		return EnumHasAllFlags(Parameters.Flags, EShaderPermutationFlags::HasEditorOnlyData)
			&& IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);
		OutEnvironment.SetDefine(TEXT("PARTIALS_PER_GROUP"), PartialsPerGroup);
	}
};

IMPLEMENT_GLOBAL_SHADER(FShallowWaterConvergenceCS, "/Plugin/Experimental/WaterAdvanced/ShallowWaterConvergence.usf", "MainCS", SF_Compute);

FShallowWaterConvergenceProbe::FShallowWaterConvergenceProbe() = default;
FShallowWaterConvergenceProbe::~FShallowWaterConvergenceProbe() = default;

void FShallowWaterConvergenceProbe::Update(FTextureRenderTargetResource* SimGridResource, float DeltaSeconds, float SampleIntervalSeconds, float WetDepthThreshold)
{
	if (SimGridResource == nullptr)
	{
		return;
	}

	const int32 CommandGeneration = Generation.GetValue();

	// Safe to capture the raw resource: its release is a render command queued after this one.
	ENQUEUE_RENDER_COMMAND(ShallowWaterConvergenceUpdate)(
		[Probe = AsShared(), SimGridResource, CommandGeneration, DeltaSeconds, SampleIntervalSeconds, WetDepthThreshold](FRHICommandListImmediate& RHICmdList)
		{
			Probe->Update_RenderThread(RHICmdList, SimGridResource, CommandGeneration, DeltaSeconds, SampleIntervalSeconds, WetDepthThreshold);
		});
}

void FShallowWaterConvergenceProbe::Reset()
{
	Generation.Increment();

	FScopeLock Lock(&ResultsLock);
	CompletedResults.Reset();
}

bool FShallowWaterConvergenceProbe::PopResult(FShallowWaterConvergenceResult& OutResult)
{
	FScopeLock Lock(&ResultsLock);

	const int32 CurrentGeneration = Generation.GetValue();
	while (CompletedResults.Num() > 0)
	{
		const FShallowWaterConvergenceResult Next = CompletedResults[0];
		CompletedResults.RemoveAt(0, EAllowShrinking::No);

		if (Next.Generation == CurrentGeneration)
		{
			OutResult = Next;
			return true;
		}
	}

	return false;
}

void FShallowWaterConvergenceProbe::PollReadback_RenderThread(int32 CommandGeneration)
{
	if (!bReadbackPending || !Readback->IsReady())
	{
		return;
	}

	bReadbackPending = false;

	const uint32 NumPartials = PendingNumGroups * FShallowWaterConvergenceCS::PartialsPerGroup;
	const FVector4f* Partials = static_cast<const FVector4f*>(Readback->Lock(NumPartials * sizeof(FVector4f)));
	if (Partials == nullptr)
	{
		return;
	}

	FShallowWaterConvergenceResult Result;
	Result.Generation = CommandGeneration;
	Result.IntervalSeconds = PendingIntervalSeconds;
	Result.SampleTimeSeconds = PendingSampleTimeSeconds;

	for (uint32 GroupIndex = 0; GroupIndex < PendingNumGroups; ++GroupIndex)
	{
		const FVector4f& ChangeSums = Partials[GroupIndex * FShallowWaterConvergenceCS::PartialsPerGroup];
		const FVector4f& StateSums = Partials[GroupIndex * FShallowWaterConvergenceCS::PartialsPerGroup + 1];

		Result.WetTexelCount += static_cast<uint32>(ChangeSums.X);
		Result.SumDeltaSpeed += ChangeSums.Y;
		Result.SumDeltaDepth += ChangeSums.Z;
		Result.SumDepth += ChangeSums.W;
		Result.SumSpeed += StateSums.X;
		Result.NonFiniteTexelCount += static_cast<uint32>(StateSums.Y);
		Result.CurrentWetTexelCount += static_cast<uint32>(StateSums.Z);
	}
	Readback->Unlock();

	FScopeLock Lock(&ResultsLock);
	CompletedResults.Add(Result);
}

void FShallowWaterConvergenceProbe::Update_RenderThread(
	FRHICommandListImmediate& RHICmdList,
	FTextureRenderTargetResource* SimGridResource,
	int32 CommandGeneration,
	float DeltaSeconds,
	float SampleIntervalSeconds,
	float WetDepthThreshold)
{
	if (CommandGeneration != RenderThreadGeneration)
	{
		RenderThreadGeneration = CommandGeneration;
		PreviousGrid.SafeRelease();
		// A copy may still be in flight into the readback's staging buffer, and re-enqueueing into it would race its
		// fence on the RHI thread, so start over with a fresh readback instead. RHI deletion is deferred, so this is safe.
		if (bReadbackPending)
		{
			Readback.Reset();
			bReadbackPending = false;
		}
		SecondsSinceSnapshot = 0.f;
		ElapsedSeconds = 0.f;
	}

	PollReadback_RenderThread(CommandGeneration);

	FRHITexture* CurrentTexture = SimGridResource->GetRenderTargetTexture();
	if (CurrentTexture == nullptr)
	{
		return;
	}

	SecondsSinceSnapshot += DeltaSeconds;
	ElapsedSeconds += DeltaSeconds;

	const FIntPoint GridSize = CurrentTexture->GetSizeXY();
	const bool bHasPreviousGrid = PreviousGrid.IsValid()
		&& PreviousGrid->GetDesc().Extent == GridSize
		&& PreviousGrid->GetDesc().Format == CurrentTexture->GetFormat();
	const bool bSampleDue = bHasPreviousGrid && !bReadbackPending && SecondsSinceSnapshot >= SampleIntervalSeconds;

	if (bHasPreviousGrid && !bSampleDue)
	{
		return;
	}

	FRDGBuilder GraphBuilder(RHICmdList);

	FRDGTextureRef CurrentGridTexture = GraphBuilder.RegisterExternalTexture(CreateRenderTarget(CurrentTexture, TEXT("ShallowWaterConvergence.Current")));
	FRDGTextureRef PreviousGridTexture = nullptr;

	if (bHasPreviousGrid)
	{
		PreviousGridTexture = GraphBuilder.RegisterExternalTexture(PreviousGrid);
	}
	else
	{
		PreviousGridTexture = GraphBuilder.CreateTexture(
			FRDGTextureDesc::Create2D(GridSize, CurrentGridTexture->Desc.Format, FClearValueBinding::Black, TexCreate_ShaderResource),
			TEXT("ShallowWaterConvergence.Previous"));
		SecondsSinceSnapshot = 0.f;
	}

	if (bSampleDue)
	{
		const FIntVector GroupCount = FComputeShaderUtils::GetGroupCount(GridSize, FShallowWaterConvergenceCS::ThreadGroupSize);
		const uint32 NumGroups = GroupCount.X * GroupCount.Y;
		const uint32 NumPartials = NumGroups * FShallowWaterConvergenceCS::PartialsPerGroup;

		FRDGBufferDesc PartialsDesc = FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f), NumPartials);
		PartialsDesc.Usage |= BUF_SourceCopy;
		FRDGBufferRef PartialsBuffer = GraphBuilder.CreateBuffer(PartialsDesc, TEXT("ShallowWaterConvergence.Partials"));

		FShallowWaterConvergenceCS::FParameters* Parameters = GraphBuilder.AllocParameters<FShallowWaterConvergenceCS::FParameters>();
		Parameters->CurrentGrid = CurrentGridTexture;
		Parameters->PreviousGrid = PreviousGridTexture;
		Parameters->OutPartials = GraphBuilder.CreateUAV(PartialsBuffer);
		Parameters->GridSize = GridSize;
		Parameters->NumGroupsX = GroupCount.X;
		Parameters->WetDepthThreshold = WetDepthThreshold;

		TShaderMapRef<FShallowWaterConvergenceCS> ComputeShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("ShallowWaterConvergence"), ComputeShader, Parameters, GroupCount);

		if (!Readback.IsValid())
		{
			Readback = MakeUnique<FRHIGPUBufferReadback>("ShallowWaterConvergenceReadback");
		}
		AddEnqueueCopyPass(GraphBuilder, Readback.Get(), PartialsBuffer, NumPartials * sizeof(FVector4f));
		bReadbackPending = true;
		PendingNumGroups = NumGroups;
		PendingIntervalSeconds = SecondsSinceSnapshot;
		PendingSampleTimeSeconds = ElapsedSeconds;
		SecondsSinceSnapshot = 0.f;
	}

	// Declared after the reduction so RDG orders the overwrite behind the read of the old snapshot.
	AddCopyTexturePass(GraphBuilder, CurrentGridTexture, PreviousGridTexture);

	if (!bHasPreviousGrid)
	{
		// RDG validation rejects extracting a texture no pass has written yet, so this must follow the copy.
		GraphBuilder.QueueTextureExtraction(PreviousGridTexture, &PreviousGrid);
	}

	GraphBuilder.Execute();
}

#endif // WITH_EDITOR
