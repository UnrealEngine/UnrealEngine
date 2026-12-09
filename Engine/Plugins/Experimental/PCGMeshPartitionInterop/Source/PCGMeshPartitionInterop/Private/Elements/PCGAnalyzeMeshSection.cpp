// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGAnalyzeMeshSection.h"

#include "PCGCollectMaskTiles.h"
#include "PCGDilate.h"
#include "PCGMeshPartitionInteropModule.h"
#include "PCGPositionMask.h"
#include "PCGTextureDownsample.h"
#include "Compute/PCGComputeCommon.h"
#include "Compute/PCGGPUTimingStat.h"
#include "Compute/Data/PCGProxyForGPUData.h"
#include "Compute/Data/PCGRawBufferData.h"
#include "Data/PCGMeshTerrainSectionData.h"
#include "Data/PCGTextureData.h"
#include "Utils/PCGLogErrors.h"

#include "GameFramework/Actor.h"
#include "Math/Vector.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHIStaticStates.h"

#define LOCTEXT_NAMESPACE "PCGAnalyzeMeshSectionElement"

namespace UE::MeshPartition
{

namespace PCGAnalyzeMeshSection
{
	static const FName PositionPinLabel = TEXT("Position");
	static const FName PaddedPositionPinLabel = TEXT("Padded Position");
	static const FName PositionMaskPinLabel = TEXT("Position Mask");
	static const FName TileCoordsPinLabel = TEXT("Tile Coords");
	static const FName NumTilesPinLabel = TEXT("Num Tiles");
}

#if WITH_EDITOR
FText UPCGAnalyzeMeshSectionSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Analyze Mesh Section");
}

FText UPCGAnalyzeMeshSectionSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip", "Analyzes a mesh terrain section's baked position texture, producing a position mask and populated tile data.");
}
#endif // WITH_EDITOR

TArray<FPCGPinProperties> UPCGAnalyzeMeshSectionSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> PinProperties;
	PinProperties.Reserve(2);
	FPCGPinProperties& SectionPin = PinProperties.Emplace_GetRef(PCGPinConstants::DefaultInputLabel, FPCGDataTypeInfoMeshTerrainSection::AsId(), /*bInAllowMultipleConnections=*/false, /*bAllowMultipleData=*/false);
	SectionPin.SetRequiredPin();
	FPCGPinProperties& PositionPin = PinProperties.Emplace_GetRef(PCGAnalyzeMeshSection::PositionPinLabel, EPCGDataType::BaseTexture, /*bInAllowMultipleConnections=*/false, /*bAllowMultipleData=*/false);
	PositionPin.SetRequiredPin();

#if WITH_EDITOR
	SectionPin.Tooltip = LOCTEXT("SectionPinTooltip", "Mesh terrain section to analyze.");
	PositionPin.Tooltip = LOCTEXT("PositionPinTooltip", "Baked section position texture (unpadded).");
#endif // WITH_EDITOR

	return PinProperties;
}

TArray<FPCGPinProperties> UPCGAnalyzeMeshSectionSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> PinProperties;
	PinProperties.Reserve(4);
	FPCGPinProperties& PaddedPositionPin = PinProperties.Emplace_GetRef(PCGAnalyzeMeshSection::PaddedPositionPinLabel, EPCGDataType::Texture);
	PaddedPositionPin.bAllowMultipleData = false;
	FPCGPinProperties& PositionMaskPin = PinProperties.Emplace_GetRef(PCGAnalyzeMeshSection::PositionMaskPinLabel, EPCGDataType::Texture);
	PositionMaskPin.bAllowMultipleData = false;
	FPCGPinProperties& TileCoordsPin = PinProperties.Emplace_GetRef(PCGAnalyzeMeshSection::TileCoordsPinLabel, FPCGDataTypeInfoRawBuffer::AsId());
	TileCoordsPin.bAllowMultipleData = false;
	FPCGPinProperties& NumTilesPin = PinProperties.Emplace_GetRef(PCGAnalyzeMeshSection::NumTilesPinLabel, FPCGDataTypeInfoRawBuffer::AsId());
	NumTilesPin.bAllowMultipleData = false;

#if WITH_EDITOR
	PaddedPositionPin.Tooltip = LOCTEXT("PaddedPositionPinTooltip", "Input positions dilated outward to pad the section edge.");
	PositionMaskPin.Tooltip = LOCTEXT("PositionMaskPinTooltip", "Mask of position texels that fall inside the generation bounds.");
	TileCoordsPin.Tooltip = LOCTEXT("TileCoordsPinTooltip", "Coordinates of populated tiles, for sparse downstream dispatch.");
	NumTilesPin.Tooltip = LOCTEXT("NumTilesPinTooltip", "Number of populated tiles.");
#endif // WITH_EDITOR

	return PinProperties;
}

FPCGElementPtr UPCGAnalyzeMeshSectionSettings::CreateElement() const
{
	return MakeShared<FPCGAnalyzeMeshSectionElement>();
}

void FPCGAnalyzeMeshSectionContext::AddExtraStructReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(PaddedPositionData);
	Collector.AddReferencedObject(PositionMaskData);
}

bool FPCGAnalyzeMeshSectionElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGAnalyzeMeshSectionElement::ExecuteInternal);
	check(InContext);

	using namespace PCGAnalyzeMeshSection;

	FPCGAnalyzeMeshSectionContext* Context = static_cast<FPCGAnalyzeMeshSectionContext*>(InContext);
	const TArray<FPCGTaggedData> Inputs = Context->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);
	if (Inputs.IsEmpty())
	{
		return true;
	}

	if (Inputs.Num() > 1)
	{
		PCGLog::InputOutput::LogFirstInputOnlyWarning(PCGPinConstants::DefaultInputLabel, Context);
	}

	const UPCGMeshTerrainSectionData* SectionData = Cast<UPCGMeshTerrainSectionData>(Inputs[0].Data.Get());
	if (!SectionData)
	{
		return true;
	}

	const TArray<FPCGTaggedData> PositionInputs = Context->InputData.GetInputsByPin(PositionPinLabel);
	const UPCGTexture2DSingleBaseData* PositionData = !PositionInputs.IsEmpty() ? Cast<UPCGTexture2DSingleBaseData>(PositionInputs[0].Data.Get()) : nullptr;

	if (!PositionData)
	{
		PCGLog::LogWarningOnGraph(LOCTEXT("MissingPositionInput", "Position input must be a texture containing baked section positions."), Context);
		return true;
	}

	// Dispatch position mask compute shader
	if (!Context->bEnqueuedPositionMaskAnalysis)
	{
		if (!Context->ExecutionSource.IsValid())
		{
			PCGLog::LogErrorOnGraph(LOCTEXT("NoExecutionSource", "No execution source available to provide generation bounds."), Context);
			return true;
		}

		AActor* SectionActor = SectionData->GetSectionActor();
		if (!SectionActor)
		{
			PCGLog::LogWarningOnGraph(LOCTEXT("InvalidActorForBounds", "Input section actor is no longer valid."), Context);
			return true;
		}

		// Matches GetComponentBoundsMin/Max() in custom HLSL kernels.
		const FBox SourceBounds = Context->ExecutionSource->GetExecutionState().GetBounds();
		const FVector3f BoundsMin(SourceBounds.Min);
		const FVector3f BoundsMax(SourceBounds.Max);
		const FMatrix44f LocalToWorld = FMatrix44f(SectionActor->GetActorTransform().ToMatrixWithScale());

		// Tolerance: approximate world-space texel size of the position texture from the section's footprint.
		const FIntPoint PositionResolution = PositionData->GetResolution();
		const FVector SectionSize = SectionActor->GetComponentsBoundingBox().GetSize();
		const float TexelSize = static_cast<float>(FMath::Max(SectionSize.X, SectionSize.Y)) / FMath::Max3(1, PositionResolution.X, PositionResolution.Y);

		// One dilate iteration extends content a texel into empty regions, enough for bilinear samples at mask edges to read valid positions.
		constexpr int32 PaddingIterations = 1;

		// Mask is square power-of-two so the mip chain divides cleanly down to 1x1.
		const int32 MaskResolution = FMath::Max(
			static_cast<int32>(1u << FMath::CeilLogTwo(FMath::Max(1, PositionResolution.X))),
			static_cast<int32>(1u << FMath::CeilLogTwo(FMath::Max(1, PositionResolution.Y))));

		// The input is either an exported pooled texture (bake node) or backed by a texture object.
		TRefCountPtr<IPooledRenderTarget> PositionHandle;
		FTextureRHIRef PositionRHI;
		if (PositionData->GetResourceType() == EPCGTextureResourceType::ExportedTexture)
		{
			PositionHandle = PositionData->GetRefCountedTexture();
		}
		else
		{
			PositionRHI = PositionData->GetRHI();
		}

		if (!PositionHandle && !PositionRHI)
		{
			PCGLog::LogWarningOnGraph(LOCTEXT("PositionNotResident", "Position input texture has no GPU resource."), Context);
			return true;
		}

		Context->bIsPaused = true;

#if HAS_GPU_STATS && PCG_PROFILING_ENABLED
		TUniquePtr<TPromise<FPCGGPUTimingData>> TimingPromise = Context->CreateGPUTimingPromise();
#endif // HAS_GPU_STATS && PCG_PROFILING_ENABLED

		ENQUEUE_RENDER_COMMAND(PCGAnalyzeMeshSectionPositionMask)(
			[ContextHandle = Context->GetOrCreateHandle(), LocalToWorld, BoundsMin, BoundsMax, TexelSize, PaddingIterations, MaskResolution
			, PositionHandle = MoveTemp(PositionHandle), PositionRHI = MoveTemp(PositionRHI)
#if HAS_GPU_STATS && PCG_PROFILING_ENABLED
			, TimingPromise = MoveTemp(TimingPromise)
#endif
			](FRHICommandListImmediate& RHICmdList) mutable
			{
#if HAS_GPU_STATS && PCG_PROFILING_ENABLED
				// TPromise asserts in its destructor if never set. Fulfil empty on any early-out; the GPU stat below takes ownership otherwise.
				ON_SCOPE_EXIT
				{
					if (TimingPromise)
					{
						TimingPromise->SetValue(FPCGGPUTimingData{});
					}
				};
#endif // HAS_GPU_STATS && PCG_PROFILING_ENABLED

				FPCGContext::FSharedContext<FPCGAnalyzeMeshSectionContext> SharedContext(ContextHandle);
				FPCGAnalyzeMeshSectionContext* LocalContext = SharedContext.Get();
				if (!LocalContext)
				{
					return;
				}

				ON_SCOPE_EXIT
				{
					LocalContext->bIsPaused = false;
				};

				FRDGBuilder GraphBuilder(RHICmdList);

				{
#if HAS_GPU_STATS && PCG_PROFILING_ENABLED
					UE::RHI::GPUProfiler::FGPUStat* GPUStat = nullptr;
					if (TimingPromise)
					{
						GPUStat = new FPCGGPUTimingStat(TEXT("PCGAnalyzeMeshSection"), TEXT("PCG Analyze Mesh Section"), MoveTemp(*TimingPromise));
						TimingPromise.Reset();
					}
					const ERDGScopeFlags ScopeFlags = GPUStat ? ERDGScopeFlags::Stat : ERDGScopeFlags::None;
					RDG_EVENT_SCOPE_IMPL(GraphBuilder, true, ScopeFlags, GPUStat, TEXT("PCGAnalyzeMeshSection"), nullptr);
#else
					RDG_EVENT_SCOPE(GraphBuilder, "PCGAnalyzeMeshSection");
#endif // HAS_GPU_STATS && PCG_PROFILING_ENABLED

					const TRefCountPtr<IPooledRenderTarget> PositionPooled = PositionHandle ? PositionHandle : CreateRenderTarget(PositionRHI, TEXT("PCGAnalyzeMeshSection.Position"));
					FRDGTextureRef PositionTexture = GraphBuilder.RegisterExternalTexture(PositionPooled);

					// Padded copy of the positions; the dilate pass renders, so it needs RenderTargetable.
					const FRDGTextureDesc PaddedDesc = FRDGTextureDesc::Create2D(PositionTexture->Desc.Extent, PositionTexture->Desc.Format, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_RenderTargetable);
					FRDGTextureRef PaddedPositionTexture = GraphBuilder.CreateTexture(PaddedDesc, TEXT("PCGAnalyzeMeshSection.PaddedPosition"));

					// Square power-of-two R8 mask (promoted where R8 UAV stores/draws are unsupported, e.g. GLES). The chain stops at the tile-collection mip: deeper mips are never read - the full chain is regenerated downstream on the combined grass mask.
					constexpr uint32 TileSize = 8;
					FRDGTextureDesc MaskDesc = FRDGTextureDesc::Create2D(FIntPoint(MaskResolution, MaskResolution), PCGComputeHelpers::GetUAVCompatibleOutputFormat(PF_R8), FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_UAV | TexCreate_RenderTargetable);
					MaskDesc.NumMips = static_cast<uint8>(FMath::Min(FMath::FloorLog2(static_cast<uint32>(MaskResolution)) + 1, FMath::FloorLog2(TileSize) + 1));
					FRDGTextureRef MaskTexture = GraphBuilder.CreateTexture(MaskDesc, TEXT("PCGAnalyzeMeshSection.Mask"));

					// The CS writes at the position texture's resolution; the square power-of-two mask receives it as mip 0 below.
					const FRDGTextureDesc CSMaskDesc = FRDGTextureDesc::Create2D(PositionTexture->Desc.Extent, MaskTexture->Desc.Format, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_UAV);
					FRDGTextureRef CSMask = GraphBuilder.CreateTexture(CSMaskDesc, TEXT("PCGAnalyzeMeshSection.MaskAtPositionRes"));

					{
						RDG_EVENT_SCOPE(GraphBuilder, "PositionMask");

						// Analysis reads the UNPADDED positions: padding texels must not enter the mask, or downstream scattering would spend work on them.
						PCGPositionMask::AddPositionMaskPass(GraphBuilder, PositionTexture, CSMask, LocalToWorld, BoundsMin, BoundsMax, TexelSize);
					}

					{
						RDG_EVENT_SCOPE(GraphBuilder, "MaskMipChain");

						// Zero the padding (0 = outside bounds, safe for Max mips), corner-copy the mask in, then build the mip chain.
						AddClearRenderTargetPass(GraphBuilder, MaskTexture);
						AddCopyTexturePass(GraphBuilder, CSMask, MaskTexture, FRHICopyTextureInfo());

						PCGTextureDownsample::FParams DownsampleParams;
						DownsampleParams.Texture = MaskTexture;
						DownsampleParams.Sampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
						DownsampleParams.Mode = EPCGTextureDownsampleMode::Max;
						PCGTextureDownsample::DownsampleTexture(GraphBuilder, DownsampleParams);
					}

					{
						RDG_EVENT_SCOPE(GraphBuilder, "CollectMaskTiles");

						// Collect populated tile coords so downstream passes only dispatch 8x8 thread groups where the mask overlaps the generation volume.
						PCGCollectMaskTiles::FCollectMaskTilesOutputs TileOutputs = PCGCollectMaskTiles::AddCollectMaskTilesPass(GraphBuilder, MaskTexture, FMath::Min(FMath::FloorLog2(TileSize), static_cast<uint32>(MaskTexture->Desc.NumMips - 1)));
						if (TileOutputs.TileCoords && TileOutputs.TileCount)
						{
							LocalContext->TileCoordsBuffer = GraphBuilder.ConvertToExternalBuffer(TileOutputs.TileCoords);
							LocalContext->TileCountBuffer = GraphBuilder.ConvertToExternalBuffer(TileOutputs.TileCount);
							LocalContext->TileCoordsSizeBytes = TileOutputs.TileCoords->Desc.GetSize();

							// Num Tiles output: the count copied out of the indirect args. Byte-address so raw buffer data interfaces can view it; SourceCopy for readback.
							FRDGBufferDesc NumTilesDesc = FRDGBufferDesc::CreateByteAddressDesc(sizeof(uint32));
							NumTilesDesc.Usage |= BUF_SourceCopy;
							FRDGBufferRef NumTilesBuffer = GraphBuilder.CreateBuffer(NumTilesDesc, TEXT("PCGAnalyzeMeshSection.NumTiles"));
							AddCopyBufferPass(GraphBuilder, NumTilesBuffer, /*DstOffset=*/0, TileOutputs.TileCount, /*SrcOffset=*/0, sizeof(uint32));
							LocalContext->NumTilesBuffer = GraphBuilder.ConvertToExternalBuffer(NumTilesBuffer);

							// CopySrc so the proxy outputs support GPU->CPU readback.
							GraphBuilder.SetBufferAccessFinal(TileOutputs.TileCoords, ERHIAccess::CopySrc);
							GraphBuilder.SetBufferAccessFinal(NumTilesBuffer, ERHIAccess::CopySrc);
						}
					}

					{
						RDG_EVENT_SCOPE(GraphBuilder, "PadPositions");

						// Padding runs last, on the output only: copy the input positions and dilate content into empty texels so downstream sampling never reads holes.
						AddCopyTexturePass(GraphBuilder, PositionTexture, PaddedPositionTexture, FRHICopyTextureInfo());
						PCGDilate::AddDilatePass(GraphBuilder, PaddedPositionTexture, PaddingIterations);
					}

					// Export the texture outputs; the game thread wraps them as texture data once the command completes.
					LocalContext->PaddedPositionHandle = GraphBuilder.ConvertToExternalTexture(PaddedPositionTexture);
					LocalContext->PositionMaskHandle = GraphBuilder.ConvertToExternalTexture(MaskTexture);
					GraphBuilder.SetTextureAccessFinal(PaddedPositionTexture, ERHIAccess::SRVMask);
					GraphBuilder.SetTextureAccessFinal(MaskTexture, ERHIAccess::SRVMask);
				}

				GraphBuilder.Execute();
			});

		Context->bEnqueuedPositionMaskAnalysis = true;

		// Sleeps until the render command's scope exit clears bIsPaused (set above, pre-enqueue, to avoid racing the render thread).
		return false;
	}

	// Render command finished. Missing handles mean the analysis failed (already logged).
	if (!Context->PaddedPositionHandle || !Context->PositionMaskHandle)
	{
		return true;
	}

	if (!Context->bCreatedOutputData)
	{
		Context->PaddedPositionData = FPCGContext::NewObject_AnyThread<UPCGTextureData>(Context);
		Context->PaddedPositionData->TexelSize = PositionData->TexelSize;

		const FIntPoint MaskExtent = Context->PositionMaskHandle->GetDesc().Extent;
		Context->PositionMaskData = FPCGContext::NewObject_AnyThread<UPCGTextureData>(Context);
		// Same formula as the position texture: local surface [-1,1] spans 2 units; the mask is square so one axis suffices.
		Context->PositionMaskData->TexelSize = 2.0f / FMath::Max(1, MaskExtent.X);

		UE_LOGF(LogPCGMegaMeshInterop, Verbose, "Position mask created: %dx%d, NumMips=%d.", MaskExtent.X, MaskExtent.Y, static_cast<int32>(Context->PositionMaskHandle->GetDesc().NumMips));

		// Output both textures.
		FPCGTaggedData& PositionOutput = Context->OutputData.TaggedData.Emplace_GetRef();
		PositionOutput.Data = Context->PaddedPositionData;
		PositionOutput.Pin = PaddedPositionPinLabel;

		FPCGTaggedData& MaskOutput = Context->OutputData.TaggedData.Emplace_GetRef();
		MaskOutput.Data = Context->PositionMaskData;
		MaskOutput.Pin = PositionMaskPinLabel;

		// Tile coords as a GPU proxy: a raw buffer of int2 mip texel coords. Sized worst-case; the live count is in the Num Tiles output.
		if (UPCGProxyForGPUData* TileCoordsProxy = UPCGProxyForGPUData::CreateForRawBuffer(Context, Context->TileCoordsBuffer, Context->TileCoordsSizeBytes))
		{
			FPCGTaggedData& TileCoordsOutput = Context->OutputData.TaggedData.Emplace_GetRef();
			TileCoordsOutput.Data = TileCoordsProxy;
			TileCoordsOutput.Pin = TileCoordsPinLabel;
		}

		// Tile count as a GPU proxy: a raw buffer holding a single uint32.
		if (UPCGProxyForGPUData* NumTilesProxy = UPCGProxyForGPUData::CreateForRawBuffer(Context, Context->NumTilesBuffer, sizeof(uint32)))
		{
			FPCGTaggedData& NumTilesOutput = Context->OutputData.TaggedData.Emplace_GetRef();
			NumTilesOutput.Data = NumTilesProxy;
			NumTilesOutput.Pin = NumTilesPinLabel;
		}

		Context->bCreatedOutputData = true;
	}

	// Initialize can defer; poll until both are ready.
	bool bAllInitialized = Context->PaddedPositionData->Initialize(Context->PaddedPositionHandle, /*InTextureIndex=*/0, PositionData->GetTransform());
	// The mask is square pow2, so only a sub-rect maps to the section footprint; consumed by texel on the GPU, so no world transform applies.
	bAllInitialized &= Context->PositionMaskData->Initialize(Context->PositionMaskHandle, /*InTextureIndex=*/0, FTransform::Identity);

	if (!bAllInitialized)
	{
		Context->PauseUntilNextFrame();
		return false;
	}

	return true;
}

} // namespace UE::MeshPartition

#undef LOCTEXT_NAMESPACE
