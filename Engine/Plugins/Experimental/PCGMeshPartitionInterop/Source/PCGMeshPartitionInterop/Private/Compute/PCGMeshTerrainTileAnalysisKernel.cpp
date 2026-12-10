// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Compute/PCGMeshTerrainTileAnalysisKernel.h"

#include "Compute/PCGComputeCommon.h"
#include "Compute/PCGDataBinding.h"
#include "Compute/PCGDataDescription.h"
#include "Compute/PCGMeshTerrainSamplerCommon.h"
#include "Compute/PCGMeshTerrainTileAnalysisDataInterface.h"
#include "Compute/Data/PCGRawBufferData.h"
#include "Data/PCGMeshTerrainSectionData.h"
#include "Data/PCGTexture2DArrayData.h"
#include "Graph/PCGGPUGraphCompilationContext.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMeshTerrainTileAnalysisKernel)

#define LOCTEXT_NAMESPACE "PCGMeshTerrainTileAnalysisKernel"

namespace UE::MeshPartition
{

bool UPCGMeshTerrainTileAnalysisKernel::IsKernelDataValid(const UPCGDataBinding* InBinding, FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGMeshTerrainTileAnalysisKernel::IsKernelDataValid);

	if (!Super::IsKernelDataValid(InBinding, InContext))
	{
		return false;
	}

	if (!InBinding)
	{
		return true;
	}

	// Every overlapping section is baked at once, each in a slice as large as the largest section, so the positions array can outgrow GPU memory when the generation bounds cover many sections.
	const TSharedPtr<const FPCGDataCollectionDesc> PositionsDesc = InBinding->GetCachedKernelPinDataDesc(this, PCGMeshTerrainSampler::PositionsPinLabel, /*bIsInput=*/false);

	if (PositionsDesc && PCGComputeHelpers::IsBufferSizeTooLarge(PCGComputeHelpers::ComputeSizeBytes(PositionsDesc), /*bInLogError=*/false))
	{
		PCG_KERNEL_VALIDATION_ERR(InContext, GetSettings(), LOCTEXT("PositionsTooLarge", "The overlapping mesh terrain sections need more GPU memory than is available. Partition the graph onto a smaller grid size or increase the surface texel size."));
		return false;
	}

	return true;
}

TSharedPtr<const FPCGDataCollectionDesc> UPCGMeshTerrainTileAnalysisKernel::ComputeOutputBindingDataDesc(FName InOutputPinLabel, UPCGDataBinding* InBinding) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGMeshTerrainTileAnalysisKernel::ComputeOutputBindingDataDesc);
	check(InBinding);

	TSharedPtr<FPCGDataCollectionDesc> Description = FPCGDataCollectionDesc::MakeShared();
	const PCGMeshTerrainSampler::FSamplerLayout Layout = PCGMeshTerrainSampler::ComputeSamplerLayout(InBinding, this, /*bLogErrors=*/false);

	// When nothing can be sampled no tile groups run, so the counts stay zero.
	if (InOutputPinLabel == PCGMeshTerrainSampler::NumTilesPinLabel)
	{
		Description->GetDataDescriptionsMutable().Emplace(FPCGDataTypeInfoRawBuffer::AsId(), FMath::Max(1, Layout.Sections.Num()));
		return Description;
	}

	if (InOutputPinLabel == PCGMeshTerrainSampler::PositionsPinLabel)
	{
		// The texture array data interface needs a texture to bind, so an empty layout still describes a single texel.
		const FIntPoint SliceResolution = Layout.IsEmpty() ? FIntPoint(1, 1) : Layout.SliceResolution;
		const int32 NumSlices = FMath::Max(1, Layout.Sections.Num());

		FPCGDataDesc& Data = Description->GetDataDescriptionsMutable().Emplace_GetRef(FPCGDataTypeInfoTexture2DArray::AsId(), FIntVector4(SliceResolution.X, SliceResolution.Y, NumSlices, 0));
		Data.SetTextureArraySize(static_cast<uint16>(NumSlices));
		// The sampler interpolates positions, so both formats are float. It filters by hand to pad uncovered texels, so the texture is never filtered by a sampler.
		Data.SetRenderTargetFormat(Layout.bFullPrecisionPositions ? EPCGRenderTargetFormat::RGBA32f : EPCGRenderTargetFormat::RGBA16f);
		Data.SetTextureFilter(EPCGTextureFilter::Point);
	}
	else if (ensure(InOutputPinLabel == PCGMeshTerrainSampler::TileCoordsPinLabel) && Layout.NumTiles > 0)
	{
		Description->GetDataDescriptionsMutable().Emplace(FPCGDataTypeInfoRawBuffer::AsId(), static_cast<int32>(Layout.NumTiles) * PCGMeshTerrainSampler::TileCoordsStride);
	}

	return Description;
}

int UPCGMeshTerrainTileAnalysisKernel::ComputeThreadCount(const UPCGDataBinding* InBinding) const
{
	// The shader runs one 64-thread group per tile, one thread per texel.
	static_assert(PCGMeshTerrainSampler::TileSize * PCGMeshTerrainSampler::TileSize == 64, "Tile analysis maps each tile to one 64-thread group.");

	// TileCoords has room for two values per tile of every section.
	const TSharedPtr<const FPCGDataCollectionDesc> Description = InBinding->GetCachedKernelPinDataDesc(this, PCGMeshTerrainSampler::TileCoordsPinLabel, /*bIsInput=*/false);
	const int NumTiles = Description && !Description->GetDataDescriptions().IsEmpty() ? Description->GetDataDescriptions()[0].GetElementCount().X / PCGMeshTerrainSampler::TileCoordsStride : 0;
	return NumTiles * PCGMeshTerrainSampler::TileSize * PCGMeshTerrainSampler::TileSize;
}

bool UPCGMeshTerrainTileAnalysisKernel::DoesOutputPinRequireZeroInitialization(FName InOutputPinLabel) const
{
	// Tile threads append to the list by incrementing the count.
	return InOutputPinLabel == PCGMeshTerrainSampler::NumTilesPinLabel;
}

void UPCGMeshTerrainTileAnalysisKernel::GetInputPins(TArray<FPCGPinProperties>& OutPins) const
{
	OutPins.Emplace(PCGPinConstants::DefaultInputLabel, FPCGDataTypeInfoMeshTerrainSection::AsId(), /*bAllowMultipleConnections=*/false, /*bAllowMultipleData=*/true);
}

void UPCGMeshTerrainTileAnalysisKernel::GetOutputPins(TArray<FPCGPinPropertiesGPU>& OutPins) const
{
	OutPins.Emplace_GetRef(PCGMeshTerrainSampler::PositionsPinLabel, FPCGDataTypeInfoTexture2DArray::AsId()).bAllowMultipleData = false;
	OutPins.Emplace_GetRef(PCGMeshTerrainSampler::TileCoordsPinLabel, FPCGDataTypeInfoRawBuffer::AsId()).bAllowMultipleData = false;
	OutPins.Emplace_GetRef(PCGMeshTerrainSampler::NumTilesPinLabel, FPCGDataTypeInfoRawBuffer::AsId()).bAllowMultipleData = false;
}

#if WITH_EDITOR
FString UPCGMeshTerrainTileAnalysisKernel::GetCookedSource(FPCGGPUCompilationContext& InOutContext) const
{
	const FStringFormatNamedArguments Defines = { { TEXT("TileSize"), PCGMeshTerrainSampler::TileSize } };
	return FString::Format(*Super::GetCookedSource(InOutContext), Defines);
}

UPCGComputeDataInterface* UPCGMeshTerrainTileAnalysisKernel::CreateOutputPinDataInterface(const PCGComputeHelpers::FCreateDataInterfaceParams& InParams) const
{
	check(InParams.Context);
	check(InParams.PinProperties);
	check(InParams.ObjectOuter);

	// The graph is split after this kernel, so Positions gets a data interface on each side of the split. On the output side we use the tile analysis data interface,
	// which unwraps into the texture and exports it. On the sampler's input side we use the default texture array data interface, which reads the exported texture.
	// We use bProducedByCPU to detect which side of the split we are on, because for the input side the producer is in the other graph.
	if (InParams.PinProperties->Label == PCGMeshTerrainSampler::PositionsPinLabel && !InParams.bProducedByCPU)
	{
		UPCGMeshTerrainTileAnalysisDataInterface* DataInterface = InParams.Context->NewObject_AnyThread<UPCGMeshTerrainTileAnalysisDataInterface>(InParams.ObjectOuter);
		DataInterface->SetRequiresExport(InParams.bRequiresExport);
		return DataInterface;
	}

	return Super::CreateOutputPinDataInterface(InParams);
}

bool UPCGMeshTerrainTileAnalysisKernel::UploadInputPinDataToGPU(FName InPinLabel) const
{
	// The section is consumed by the data provider, which bakes it before dispatch.
	return InPinLabel != PCGPinConstants::DefaultInputLabel;
}
#endif

}

#undef LOCTEXT_NAMESPACE
