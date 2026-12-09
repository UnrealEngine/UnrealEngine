// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGGenerateMeshTerrainScatteringData.h"

#include "PCGGrassMask.h"
#include "PCGLayerInfo.h"
#include "PCGMeshPartitionInteropModule.h"
#include "PCGParamData.h"
#include "PCGScatteringData.h"
#include "PCGTextureDownsample.h"
#include "Compute/PCGComputeCommon.h"
#include "Compute/PCGGPUTimingStat.h"
#include "Compute/Data/PCGProxyForGPUData.h"
#include "Compute/Data/PCGRawBufferData.h"
#include "Data/PCGTexture2DArrayData.h"
#include "Data/PCGTexture2DBaseData.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Utils/PCGLogErrors.h"

#include "RenderGraphBuilder.h"
#include "RenderGraphResources.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHIStaticStates.h"
#include "Misc/StringBuilder.h"

#define LOCTEXT_NAMESPACE "PCGGenerateMeshTerrainScatteringDataElement"

namespace UE::MeshPartition
{

namespace PCGGenerateMeshTerrainScatteringData
{
	static const FName PositionPinLabel = TEXT("Position");
	static const FName PositionMaskPinLabel = TEXT("Position Mask");
	static const FName TileCoordsPinLabel = TEXT("Tile Coords");
	static const FName NumTilesPinLabel = TEXT("Num Tiles");
	static const FName GrassMapsPinLabel = TEXT("Grass Maps");
	static const FName LayerDataPinLabel = TEXT("Layer Data");
	static const FName TexelSizePinLabel = TEXT("Texel Size");
	static const FName LayerInfoPinLabel = TEXT("Layer Info");
	static const FName ScatteringDataPinLabel = TEXT("Scattering Data");
	static const FName NumScatteringThreadsPinLabel = TEXT("NumScatteringThreads");

	/** Raw buffer node input: either GPU-resident (used in place) or CPU values (uploaded). */
	struct FRawBufferInput
	{
		TRefCountPtr<FRDGPooledBuffer> PooledBuffer;
		TArray<uint32> CPUData;

		bool IsValid() const { return PooledBuffer || !CPUData.IsEmpty(); }
	};
}

#if WITH_EDITOR
FText UPCGGenerateMeshTerrainScatteringDataSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Generate MeshTerrain Scattering Data");
}

FText UPCGGenerateMeshTerrainScatteringDataSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip", "Generates mesh terrain scattering data. Consumes the outputs of Analyze Mesh Section plus externally generated grass maps.");
}
#endif // WITH_EDITOR

void UPCGGenerateMeshTerrainScatteringDataSettings::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

	// Transient (never saved to assets), but must still reach the settings CRC (non-persistent) and the execution-time settings duplicate (PPF_Duplicate) made for overridable params.
	if (!Ar.IsPersistent() || (Ar.GetPortFlags() & PPF_Duplicate))
	{
		Ar << DebugGrassLayer;
	}
}

TArray<FPCGPinProperties> UPCGGenerateMeshTerrainScatteringDataSettings::InputPinProperties() const
{
	using namespace PCGGenerateMeshTerrainScatteringData;

	TArray<FPCGPinProperties> PinProperties;
	PinProperties.Reserve(7);
	FPCGPinProperties& PositionPin = PinProperties.Emplace_GetRef(PositionPinLabel, EPCGDataType::BaseTexture, /*bInAllowMultipleConnections=*/false, /*bAllowMultipleData=*/false);
	PositionPin.SetRequiredPin();
	FPCGPinProperties& PositionMaskPin = PinProperties.Emplace_GetRef(PositionMaskPinLabel, EPCGDataType::BaseTexture, /*bInAllowMultipleConnections=*/false, /*bAllowMultipleData=*/false);
	PositionMaskPin.SetRequiredPin();
	FPCGPinProperties& TileCoordsPin = PinProperties.Emplace_GetRef(TileCoordsPinLabel, FPCGDataTypeInfoRawBuffer::AsId(), /*bInAllowMultipleConnections=*/false, /*bAllowMultipleData=*/false);
	TileCoordsPin.SetRequiredPin();
	FPCGPinProperties& NumTilesPin = PinProperties.Emplace_GetRef(NumTilesPinLabel, FPCGDataTypeInfoRawBuffer::AsId(), /*bInAllowMultipleConnections=*/false, /*bAllowMultipleData=*/false);
	NumTilesPin.SetRequiredPin();
	FPCGPinProperties& GrassMapsPin = PinProperties.Emplace_GetRef(GrassMapsPinLabel, FPCGDataTypeInfoTexture2DArray::AsId(), /*bInAllowMultipleConnections=*/false, /*bAllowMultipleData=*/false);
	GrassMapsPin.SetRequiredPin();
	FPCGPinProperties& LayerDataPin = PinProperties.Emplace_GetRef(LayerDataPinLabel, FPCGDataTypeInfoRawBuffer::AsId(), /*bInAllowMultipleConnections=*/false, /*bAllowMultipleData=*/false);
	LayerDataPin.SetRequiredPin();
	FPCGPinProperties& TexelSizePin = PinProperties.Emplace_GetRef(TexelSizePinLabel, FPCGDataTypeInfoRawBuffer::AsId(), /*bInAllowMultipleConnections=*/false, /*bAllowMultipleData=*/false);
	TexelSizePin.SetRequiredPin();

#if WITH_EDITOR
	PositionPin.Tooltip = LOCTEXT("PositionPinTooltip", "Padded position texture from Analyze Mesh Section.");
	PositionMaskPin.Tooltip = LOCTEXT("PositionMaskPinTooltip", "Position mask texture from Analyze Mesh Section.");
	TileCoordsPin.Tooltip = LOCTEXT("TileCoordsPinTooltip", "Populated tile coordinates from Analyze Mesh Section; drives the sparse dispatch.");
	NumTilesPin.Tooltip = LOCTEXT("NumTilesPinTooltip", "Populated tile count from Analyze Mesh Section.");
	GrassMapsPin.Tooltip = LOCTEXT("GrassMapsPinTooltip", "Grass map texture array providing per-layer coverage. Resolution must match the Position Mask.");
	LayerDataPin.Tooltip = LOCTEXT("LayerDataPinTooltip", "Buffer of one summed density float per grass layer.");
	TexelSizePin.Tooltip = LOCTEXT("TexelSizePinTooltip", "Buffer holding the mask texel size in centimeters.");
#endif // WITH_EDITOR

	return PinProperties;
}

TArray<FPCGPinProperties> UPCGGenerateMeshTerrainScatteringDataSettings::OutputPinProperties() const
{
	using namespace PCGGenerateMeshTerrainScatteringData;

	TArray<FPCGPinProperties> PinProperties;
	PinProperties.Reserve(3);
	FPCGPinProperties& LayerInfoPin = PinProperties.Emplace_GetRef(LayerInfoPinLabel, FPCGDataTypeInfoRawBuffer::AsId());
	LayerInfoPin.bAllowMultipleData = false;
	FPCGPinProperties& ScatteringDataPin = PinProperties.Emplace_GetRef(ScatteringDataPinLabel, FPCGDataTypeInfoRawBuffer::AsId());
	ScatteringDataPin.bAllowMultipleData = false;
	FPCGPinProperties& NumScatteringThreadsPin = PinProperties.Emplace_GetRef(NumScatteringThreadsPinLabel, EPCGDataType::Param);
	NumScatteringThreadsPin.bAllowMultipleData = false;

#if WITH_EDITOR
	LayerInfoPin.Tooltip = LOCTEXT("LayerInfoPinTooltip", "Per-layer info buffer: int2 { TargetLod, MaxCellCount }.");
	ScatteringDataPin.Tooltip = LOCTEXT("ScatteringDataPinTooltip", "Scattering seed data buffer for downstream custom HLSL.");
	NumScatteringThreadsPin.Tooltip = LOCTEXT("NumScatteringThreadsPinTooltip", "Thread count for the downstream custom HLSL dispatch.");
#endif // WITH_EDITOR

	return PinProperties;
}

FPCGElementPtr UPCGGenerateMeshTerrainScatteringDataSettings::CreateElement() const
{
	return MakeShared<FPCGGenerateMeshTerrainScatteringDataElement>();
}

bool FPCGGenerateMeshTerrainScatteringDataElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGGenerateMeshTerrainScatteringDataElement::ExecuteInternal);
	check(InContext);

	using namespace PCGGenerateMeshTerrainScatteringData;

	FPCGGenerateMeshTerrainScatteringDataContext* Context = static_cast<FPCGGenerateMeshTerrainScatteringDataContext*>(InContext);

	auto GetFirstInputData = [Context](const FName PinLabel) -> const UPCGData*
	{
		const TArray<FPCGTaggedData> Inputs = Context->InputData.GetInputsByPin(PinLabel);
		return !Inputs.IsEmpty() ? Inputs[0].Data.Get() : nullptr;
	};

	// The density/LOD math needs the original (unpadded) channel texture resolution; falls back to the Position input's resolution when not overridden.
	auto GetUnpaddedResolution = [Context, &GetFirstInputData]() -> FIntPoint
	{
		const UPCGGenerateMeshTerrainScatteringDataSettings* Settings = Context->GetInputSettings<UPCGGenerateMeshTerrainScatteringDataSettings>();
		check(Settings);

		if (Settings->ChannelTextureResolutionX > 0 && Settings->ChannelTextureResolutionY > 0)
		{
			return FIntPoint(Settings->ChannelTextureResolutionX, Settings->ChannelTextureResolutionY);
		}

		const UPCGTexture2DBaseData* PositionData = Cast<UPCGTexture2DBaseData>(GetFirstInputData(PositionPinLabel));
		return PositionData ? PositionData->GetResolution() : FIntPoint::ZeroValue;
	};

	const UPCGTexture2DBaseData* PositionMaskData = Cast<UPCGTexture2DBaseData>(GetFirstInputData(PositionMaskPinLabel));
	const UPCGTexture2DBaseData* GrassMapsData = Cast<UPCGTexture2DBaseData>(GetFirstInputData(GrassMapsPinLabel));

	// Generate the grass mask: position mask combined with grass map coverage.
	if (!Context->bEnqueuedGrassMask && PositionMaskData && GrassMapsData)
	{
		// Prefer the exported pooled texture (upstream analyze/bake outputs) over re-wrapping the RHI in a new pooled target; fall back to the RHI for texture-object-backed data.
		auto GetTextureInput = [](const UPCGTexture2DBaseData* Data, TRefCountPtr<IPooledRenderTarget>& OutHandle, FTextureRHIRef& OutRHI)
		{
			if (Data->GetResourceType() == EPCGTextureResourceType::ExportedTexture)
			{
				OutHandle = Data->GetRefCountedTexture();
			}
			else
			{
				OutRHI = Data->GetRHI();
			}
			return OutHandle || OutRHI;
		};

		TRefCountPtr<IPooledRenderTarget> PositionMaskHandle;
		FTextureRHIRef PositionMaskRHI;
		TRefCountPtr<IPooledRenderTarget> GrassMapsHandle;
		FTextureRHIRef GrassMapsRHI;

		if (!GetTextureInput(PositionMaskData, PositionMaskHandle, PositionMaskRHI) || !GetTextureInput(GrassMapsData, GrassMapsHandle, GrassMapsRHI))
		{
			PCGLog::LogErrorOnGraph(LOCTEXT("MissingInputRHI", "Position Mask or Grass Maps GPU resource is not available."), Context);
			return true;
		}

		auto GetRawBufferInput = [&GetFirstInputData](const FName PinLabel) -> FRawBufferInput
		{
			FRawBufferInput Result;
			const UPCGData* Data = GetFirstInputData(PinLabel);

			if (const UPCGProxyForGPUData* Proxy = Cast<UPCGProxyForGPUData>(Data))
			{
				if (const TSharedPtr<const FPCGProxyForGPUDataCollection> GPUInfo = Proxy->GetGPUInfo())
				{
					Result.PooledBuffer = GPUInfo->GetBuffer();
				}
			}
			else if (const UPCGRawBufferData* RawData = Cast<UPCGRawBufferData>(Data))
			{
				Result.CPUData = RawData->GetConstData();
			}

			if (!Result.IsValid())
			{
				UE_LOGF(LogPCGMegaMeshInterop, Warning, "Pin '%ls': no usable raw buffer input (%ls).", *PinLabel.ToString(), Data ? *Data->GetClass()->GetName() : TEXT("no data"));
			}

			return Result;
		};

		// Tile inputs drive the sparse dispatch and the downstream layer info / seeding cell math.
		FRawBufferInput TileCoordsInput = GetRawBufferInput(TileCoordsPinLabel);
		FRawBufferInput NumTilesInput = GetRawBufferInput(NumTilesPinLabel);
		FRawBufferInput LayerDataInput = GetRawBufferInput(LayerDataPinLabel);
		FRawBufferInput TexelSizeInput = GetRawBufferInput(TexelSizePinLabel);

		const FIntPoint UnpaddedResolution = GetUnpaddedResolution();

		// Tile coords address grass map texels 1:1 and downstream passes interpret them in the grass mask mip grid, so the resolutions must match.
		if (!TileCoordsInput.IsValid() || !NumTilesInput.IsValid() || PositionMaskData->GetResolution() != GrassMapsData->GetResolution())
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("TileInputsUnusable", "Tile inputs are unusable, or the Grass Maps resolution ({0}x{1}) does not match the Position Mask ({2}x{3})."),
				GrassMapsData->GetResolution().X, GrassMapsData->GetResolution().Y, PositionMaskData->GetResolution().X, PositionMaskData->GetResolution().Y), Context);
			return true;
		}

		const UPCGGenerateMeshTerrainScatteringDataSettings* Settings = Context->GetInputSettings<UPCGGenerateMeshTerrainScatteringDataSettings>();
		check(Settings);
		const int32 DebugGrassLayer = Settings->DebugGrassLayer;

		Context->bIsPaused = true;

#if HAS_GPU_STATS && PCG_PROFILING_ENABLED
		TUniquePtr<TPromise<FPCGGPUTimingData>> TimingPromise = Context->CreateGPUTimingPromise();
#endif // HAS_GPU_STATS && PCG_PROFILING_ENABLED

		ENQUEUE_RENDER_COMMAND(PCGGenerateMeshTerrainScatteringDataGrassMask)(
			[ContextHandle = Context->GetOrCreateHandle(), PositionMaskHandle = MoveTemp(PositionMaskHandle), PositionMaskRHI = MoveTemp(PositionMaskRHI), GrassMapsHandle = MoveTemp(GrassMapsHandle), GrassMapsRHI = MoveTemp(GrassMapsRHI), TileCoordsInput = MoveTemp(TileCoordsInput), NumTilesInput = MoveTemp(NumTilesInput), LayerDataInput = MoveTemp(LayerDataInput), TexelSizeInput = MoveTemp(TexelSizeInput), UnpaddedResolution, DebugGrassLayer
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

				FPCGContext::FSharedContext<FPCGGenerateMeshTerrainScatteringDataContext> SharedContext(ContextHandle);
				FPCGGenerateMeshTerrainScatteringDataContext* LocalContext = SharedContext.Get();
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
						GPUStat = new FPCGGPUTimingStat(TEXT("PCGGenerateMeshTerrainScatteringDataGrassMask"), TEXT("PCG Generate MeshTerrain Scattering Data - Grass Mask"), MoveTemp(*TimingPromise));
						TimingPromise.Reset();
					}
					const ERDGScopeFlags ScopeFlags = GPUStat ? ERDGScopeFlags::Stat : ERDGScopeFlags::None;
					RDG_EVENT_SCOPE_IMPL(GraphBuilder, true, ScopeFlags, GPUStat, TEXT("PCGGenerateMeshTerrainScatteringDataGrassMask"), nullptr);
#else
					RDG_EVENT_SCOPE(GraphBuilder, "PCGGenerateMeshTerrainScatteringDataGrassMask");
#endif // HAS_GPU_STATS && PCG_PROFILING_ENABLED

					FRDGTextureRef GrassMaps = GraphBuilder.RegisterExternalTexture(GrassMapsHandle ? GrassMapsHandle : CreateRenderTarget(GrassMapsRHI, TEXT("PCGScatteringData.GrassMaps")));
					FRDGTextureRef PositionMask = GraphBuilder.RegisterExternalTexture(PositionMaskHandle ? PositionMaskHandle : CreateRenderTarget(PositionMaskRHI, TEXT("PCGScatteringData.PositionMask")));

					// Output matches the grass maps resolution and slice count. RenderTargetable + independent slices so the downsample pass can render each mip/slice.
					FRDGTextureDesc GrassMaskDesc = FRDGTextureDesc::Create2DArray(
						GrassMaps->Desc.Extent,
						PCGComputeHelpers::GetUAVCompatibleOutputFormat(PF_G8),
						FClearValueBinding::Black,
						TexCreate_ShaderResource | TexCreate_UAV | TexCreate_RenderTargetable | TexCreate_TargetArraySlicesIndependently,
						GrassMaps->Desc.ArraySize);
					GrassMaskDesc.NumMips = FMath::FloorLog2(FMath::Max(GrassMaps->Desc.Extent.X, GrassMaps->Desc.Extent.Y)) + 1;
					
					FRDGTextureRef GrassMask = GraphBuilder.CreateTexture(GrassMaskDesc, TEXT("PCGScatteringData.GrassMask"));

					auto RegisterOrUpload = [&GraphBuilder](const FRawBufferInput& Input, const TCHAR* Name) -> FRDGBufferRef
					{
						if (Input.PooledBuffer)
						{
							return GraphBuilder.RegisterExternalBuffer(Input.PooledBuffer);
						}

						FRDGBufferRef Buffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(Input.CPUData.Num() * sizeof(uint32)), Name);
						GraphBuilder.QueueBufferUpload(Buffer, Input.CPUData.GetData(), Input.CPUData.Num() * sizeof(uint32));
						return Buffer;
					};

					FRDGBufferRef NumTiles = RegisterOrUpload(NumTilesInput, TEXT("PCGScatteringData.NumTiles"));
					FRDGBufferRef TileCoords = RegisterOrUpload(TileCoordsInput, TEXT("PCGScatteringData.TileCoords"));

					bool bPassAdded = false;
					{
						RDG_EVENT_SCOPE(GraphBuilder, "GrassMask");
						bPassAdded = PCGGrassMask::AddGrassMaskSparsePass(GraphBuilder, GrassMaps, PositionMask, GrassMask, TileCoords, NumTiles);
					}

					if (bPassAdded)
					{
						{
							RDG_EVENT_SCOPE(GraphBuilder, "GrassMaskMipChain");

							PCGTextureDownsample::FParams DownsampleParams;
							DownsampleParams.Texture = GrassMask;
							DownsampleParams.Sampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
							DownsampleParams.NumSlices = GrassMaskDesc.ArraySize;
							DownsampleParams.Mode = EPCGTextureDownsampleMode::Max;
							PCGTextureDownsample::DownsampleTexture(GraphBuilder, DownsampleParams);
						}

						// Layer info analysis reads the mask's Max mips, so it runs after the downsample.
						if (LayerDataInput.IsValid() && TexelSizeInput.IsValid() && NumTiles && UnpaddedResolution.X > 0 && UnpaddedResolution.Y > 0)
						{
							RDG_EVENT_SCOPE(GraphBuilder, "LayerInfo");

							PCGLayerInfo::FLayerInfoOutputs LayerOutputs = PCGLayerInfo::AddLayerInfoPass(
								GraphBuilder,
								GrassMask,
								RegisterOrUpload(LayerDataInput, TEXT("PCGScatteringData.LayerData")),
								RegisterOrUpload(TexelSizeInput, TEXT("PCGScatteringData.TexelSize")),
								NumTiles,
								UnpaddedResolution,
								DebugGrassLayer);

							if (LayerOutputs.LayerInfo && LayerOutputs.TotalMaxNumCells)
							{
								LocalContext->LayerInfoBuffer = GraphBuilder.ConvertToExternalBuffer(LayerOutputs.LayerInfo);
								LocalContext->LayerInfoSizeBytes = LayerOutputs.LayerInfo->Desc.GetSize();

								// Read the total cell count back to the CPU; it sizes the scattering seeds buffer and dispatch exactly (second render command).
								LocalContext->TotalCellsReadback = MakeShared<FRHIGPUBufferReadback>(TEXT("PCGScatteringData.TotalCells"));
								AddEnqueueCopyPass(GraphBuilder, LocalContext->TotalCellsReadback.Get(), LayerOutputs.TotalMaxNumCells, sizeof(uint32));

							}
						}
						else
						{
							UE_LOGF(LogPCGMegaMeshInterop, Verbose, "Layer info skipped: Layer Data / Texel Size inputs not provided or position resolution unavailable.");
						}

						LocalContext->GrassMaskTexture = GraphBuilder.ConvertToExternalTexture(GrassMask);
						LocalContext->TileCoordsBuffer = GraphBuilder.ConvertToExternalBuffer(TileCoords);
						GraphBuilder.SetTextureAccessFinal(GrassMask, ERHIAccess::SRVCompute);
					}
					else
					{
						PCGLog::LogErrorOnGraph(LOCTEXT("GrassMaskPassFailed", "Failed to add grass mask pass."), LocalContext);
					}
				}

				GraphBuilder.Execute();
			});

		Context->bEnqueuedGrassMask = true;

		// Sleeps until the render command's scope exit clears bIsPaused (set above, pre-enqueue, to avoid racing the render thread).
		return false;
	}

	// Second phase: wait for the total cell count readback, then run the seeds analysis in a second render command sized exactly to it.
	if (Context->TotalCellsReadback && !Context->bEnqueuedScatteringData)
	{
		if (!Context->TotalCellsReadback->IsReady())
		{
			Context->PauseUntilNextFrame();
			return false;
		}

		Context->bEnqueuedScatteringData = true;

		const FIntPoint UnpaddedResolution = GetUnpaddedResolution();

		if (Context->GrassMaskTexture && Context->LayerInfoBuffer && Context->TileCoordsBuffer)
		{
			Context->bIsPaused = true;

#if HAS_GPU_STATS && PCG_PROFILING_ENABLED
			TUniquePtr<TPromise<FPCGGPUTimingData>> TimingPromise = Context->CreateGPUTimingPromise();
#endif // HAS_GPU_STATS && PCG_PROFILING_ENABLED

			ENQUEUE_RENDER_COMMAND(PCGGenerateMeshTerrainScatteringDataSeeds)(
				[ContextHandle = Context->GetOrCreateHandle(), TileCoordsBuffer = Context->TileCoordsBuffer, UnpaddedResolution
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

					FPCGContext::FSharedContext<FPCGGenerateMeshTerrainScatteringDataContext> SharedContext(ContextHandle);
					FPCGGenerateMeshTerrainScatteringDataContext* LocalContext = SharedContext.Get();
					if (!LocalContext)
					{
						return;
					}

					ON_SCOPE_EXIT
					{
						LocalContext->bIsPaused = false;
					};

					// The readback lock is only legal on the render thread.
					uint32 TotalCells = 0;
					if (LocalContext->TotalCellsReadback.IsValid())
					{
						if (const void* ReadbackData = LocalContext->TotalCellsReadback->Lock(sizeof(uint32)))
						{
							TotalCells = *static_cast<const uint32*>(ReadbackData);
							LocalContext->TotalCellsReadback->Unlock();
						}
						LocalContext->TotalCellsReadback.Reset();
					}

					UE_LOGF(LogPCGMegaMeshInterop, Verbose, "Scattering data: seeding %u cell(s).", TotalCells);

					// No candidate cells: still emit a zeroed seed buffer and a zero thread count so downstream kernels bind valid (empty) inputs.
					if (TotalCells == 0)
					{
						FRDGBuilder GraphBuilder(RHICmdList);

						FRDGBufferDesc SeedsDesc = FRDGBufferDesc::CreateByteAddressDesc(4 * sizeof(uint32));
						SeedsDesc.Usage |= BUF_SourceCopy;
						FRDGBufferRef EmptySeeds = GraphBuilder.CreateBuffer(SeedsDesc, TEXT("PCGScatteringData.Seeds"));
						AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(EmptySeeds), 0u);

						LocalContext->ScatteringDataBuffer = GraphBuilder.ConvertToExternalBuffer(EmptySeeds);
						LocalContext->ScatteringDataSizeBytes = SeedsDesc.GetSize();
						GraphBuilder.SetBufferAccessFinal(EmptySeeds, ERHIAccess::CopySrc);

						LocalContext->NumScatteringThreads = 0;
						LocalContext->bNumScatteringThreadsValid = true;

						GraphBuilder.Execute();
						return;
					}

					FRDGBuilder GraphBuilder(RHICmdList);

					{
#if HAS_GPU_STATS && PCG_PROFILING_ENABLED
						UE::RHI::GPUProfiler::FGPUStat* GPUStat = nullptr;
						if (TimingPromise)
						{
							GPUStat = new FPCGGPUTimingStat(TEXT("PCGGenerateMeshTerrainScatteringDataSeeds"), TEXT("PCG Generate MeshTerrain Scattering Data - Scattering Seeds"), MoveTemp(*TimingPromise));
							TimingPromise.Reset();
						}
						const ERDGScopeFlags ScopeFlags = GPUStat ? ERDGScopeFlags::Stat : ERDGScopeFlags::None;
						RDG_EVENT_SCOPE_IMPL(GraphBuilder, true, ScopeFlags, GPUStat, TEXT("PCGGenerateMeshTerrainScatteringDataSeeds"), nullptr);
#else
						RDG_EVENT_SCOPE(GraphBuilder, "PCGGenerateMeshTerrainScatteringDataSeeds");
#endif // HAS_GPU_STATS && PCG_PROFILING_ENABLED

						FRDGTextureRef GrassMask = GraphBuilder.RegisterExternalTexture(LocalContext->GrassMaskTexture);
						FRDGBufferRef LayerInfoBuffer = GraphBuilder.RegisterExternalBuffer(LocalContext->LayerInfoBuffer);
						FRDGBufferRef TileCoords = GraphBuilder.RegisterExternalBuffer(TileCoordsBuffer);

						PCGScatteringData::FScatteringDataOutputs SeedOutputs = PCGScatteringData::AddScatteringDataPass(GraphBuilder, GrassMask, LayerInfoBuffer, TileCoords, UnpaddedResolution, static_cast<int32>(TotalCells));

						if (SeedOutputs.Seeds && SeedOutputs.NumThreads)
						{
							LocalContext->ScatteringDataBuffer = GraphBuilder.ConvertToExternalBuffer(SeedOutputs.Seeds);
							LocalContext->ScatteringDataSizeBytes = SeedOutputs.Seeds->Desc.GetSize();
							GraphBuilder.SetBufferAccessFinal(SeedOutputs.Seeds, ERHIAccess::CopySrc);

							// The thread count is emitted as a CPU attribute set, so read it back.
							LocalContext->NumThreadsReadback = MakeShared<FRHIGPUBufferReadback>(TEXT("PCGScatteringData.NumThreads"));
							AddEnqueueCopyPass(GraphBuilder, LocalContext->NumThreadsReadback.Get(), SeedOutputs.NumThreads, sizeof(uint32));
						}
					}

					GraphBuilder.Execute();
				});

			// Sleeps until the render command's scope exit clears bIsPaused (set above, pre-enqueue, to avoid racing the render thread).
			return false;
		}

		UE_LOGF(LogPCGMegaMeshInterop, Warning, "Scattering seeds skipped: missing grass mask (%d), layer info (%d) or tile coords (%d).",
			Context->GrassMaskTexture ? 1 : 0, Context->LayerInfoBuffer ? 1 : 0, Context->TileCoordsBuffer ? 1 : 0);
	}

	// Third phase: consume the thread count readback. The lock is only legal on the render thread, so hop over there for it.
	if (Context->NumThreadsReadback)
	{
		if (!Context->NumThreadsReadback->IsReady())
		{
			Context->PauseUntilNextFrame();
			return false;
		}

		Context->bIsPaused = true;

		ENQUEUE_RENDER_COMMAND(PCGGenerateMeshTerrainScatteringDataNumThreads)(
			[ContextHandle = Context->GetOrCreateHandle()](FRHICommandListImmediate& RHICmdList)
			{
				FPCGContext::FSharedContext<FPCGGenerateMeshTerrainScatteringDataContext> SharedContext(ContextHandle);
				FPCGGenerateMeshTerrainScatteringDataContext* LocalContext = SharedContext.Get();
				if (!LocalContext)
				{
					return;
				}

				ON_SCOPE_EXIT
				{
					LocalContext->bIsPaused = false;
				};

				if (LocalContext->NumThreadsReadback.IsValid())
				{
					if (const void* ReadbackData = LocalContext->NumThreadsReadback->Lock(sizeof(uint32)))
					{
						LocalContext->NumScatteringThreads = *static_cast<const uint32*>(ReadbackData);
						LocalContext->bNumScatteringThreadsValid = true;
						LocalContext->NumThreadsReadback->Unlock();
					}
					LocalContext->NumThreadsReadback.Reset();
				}
			});

		// Sleeps until the render command's scope exit clears bIsPaused (set above, pre-enqueue, to avoid racing the render thread).
		return false;
	}

	if (Context->GrassMaskTexture)
	{
		// Layer info as a GPU proxy: int2 { TargetLod, MaxCellCount } per layer.
		if (UPCGProxyForGPUData* LayerInfoProxy = UPCGProxyForGPUData::CreateForRawBuffer(Context, Context->LayerInfoBuffer, Context->LayerInfoSizeBytes))
		{
			FPCGTaggedData& LayerInfoOutput = Context->OutputData.TaggedData.Emplace_GetRef();
			LayerInfoOutput.Data = LayerInfoProxy;
			LayerInfoOutput.Pin = LayerInfoPinLabel;
		}

		// Scattering seeds as a GPU proxy: uint4 { asuint(UVStart.xy), asuint(UVExtent), LayerIndex } per seed, compacted from the front, zeroed past the live count.
		if (UPCGProxyForGPUData* ScatteringDataProxy = UPCGProxyForGPUData::CreateForRawBuffer(Context, Context->ScatteringDataBuffer, Context->ScatteringDataSizeBytes))
		{
			FPCGTaggedData& ScatteringDataOutput = Context->OutputData.TaggedData.Emplace_GetRef();
			ScatteringDataOutput.Data = ScatteringDataProxy;
			ScatteringDataOutput.Pin = ScatteringDataPinLabel;
		}

		if (Context->bNumScatteringThreadsValid)
		{
			const int32 NumThreadsValue = static_cast<int32>(Context->NumScatteringThreads);
			UPCGParamData* NumThreadsData = FPCGContext::NewObject_AnyThread<UPCGParamData>(Context);
			FPCGMetadataAttribute<int32>* Attribute = NumThreadsData->Metadata->CreateAttribute<int32>(TEXT("NumScatteringThreads"), NumThreadsValue, /*bAllowsInterpolation=*/false, /*bOverrideParent=*/false);
			Attribute->SetValue(NumThreadsData->Metadata->AddEntry(), NumThreadsValue);

			FPCGTaggedData& NumThreadsOutput = Context->OutputData.TaggedData.Emplace_GetRef();
			NumThreadsOutput.Data = NumThreadsData;
			NumThreadsOutput.Pin = NumScatteringThreadsPinLabel;
		}
		else
		{
			UE_LOGF(LogPCGMegaMeshInterop, Warning, "Scattering data: NumScatteringThreads not emitted (readback did not complete).");
		}
	}
	else if (Context->bEnqueuedGrassMask)
	{
		PCGLog::LogErrorOnGraph(LOCTEXT("GrassMaskFailed", "Failed to generate grass mask."), Context);
	}
	else if (PositionMaskData || GrassMapsData)
	{
		PCGLog::LogWarningOnGraph(LOCTEXT("MissingGrassMaskInputs", "Position Mask and Grass Maps texture inputs are both required to generate the grass mask."), Context);
	}
	else
	{
		// Both inputs empty is normal for partition cells with no grass coverage; required-pin culling already handles unwired pins.
		UE_LOGF(LogPCGMegaMeshInterop, Verbose, "Grass mask skipped: Position Mask and Grass Maps inputs are empty.");
	}

	return true;
}

} // namespace UE::MeshPartition

#undef LOCTEXT_NAMESPACE
