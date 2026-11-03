// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compute/PCGMeshTerrainTileAnalysisKernel.h"

#include "Compute/PCGComputeCommon.h"
#include "Compute/PCGDataBinding.h"
#include "Compute/PCGDataDescription.h"
#include "Compute/PCGMeshTerrainSamplerCommon.h"
#include "Compute/PCGMeshTerrainTileAnalysisDataInterface.h"
#include "Compute/Data/PCGRawBufferData.h"
#include "Data/PCGMeshTerrainSectionData.h"
#include "Graph/PCGGPUGraphCompilationContext.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMeshTerrainTileAnalysisKernel)

#define LOCTEXT_NAMESPACE "PCGMeshTerrainTileAnalysisKernel"

namespace UE::MeshPartition
{

bool UPCGMeshTerrainTileAnalysisKernel::IsKernelDataValid(const UPCGDataBinding* InBinding, FPCGContext* InContext) const
{
	if (!Super::IsKernelDataValid(InBinding, InContext))
	{
		return false;
	}

	if (!InBinding)
	{
		return true;
	}

	if (InBinding->GetPinInputDataIndices(this, PCGPinConstants::DefaultInputLabel).Num() > 1)
	{
		PCG_KERNEL_VALIDATION_ERR(InContext, GetSettings(), LOCTEXT("MultipleSections", "Mesh Terrain Sampler accepts one section per execution. Use a loop to sample multiple sections."));
		return false;
	}

	return true;
}

TSharedPtr<const FPCGDataCollectionDesc> UPCGMeshTerrainTileAnalysisKernel::ComputeOutputBindingDataDesc(FName InOutputPinLabel, UPCGDataBinding* InBinding) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGMeshTerrainTileAnalysisKernel::ComputeOutputBindingDataDesc);
	check(InBinding);

	TSharedPtr<FPCGDataCollectionDesc> Description = FPCGDataCollectionDesc::MakeShared();

	// The count does not depend on the layout. When the section cannot be sampled no tile groups run, so it stays zero.
	if (InOutputPinLabel == PCGMeshTerrainSampler::NumTilesPinLabel)
	{
		Description->GetDataDescriptionsMutable().Emplace(FPCGDataTypeInfoRawBuffer::AsId(), /*NumElements=*/1);
		return Description;
	}

	const TOptional<PCGMeshTerrainSampler::FSectionLayout> Layout = PCGMeshTerrainSampler::ComputeSectionLayout(InBinding, this, /*bLogErrors=*/false);

	if (!Layout)
	{
		return Description;
	}

	if (InOutputPinLabel == PCGMeshTerrainSampler::PositionsPinLabel)
	{
		FPCGDataDesc& Data = Description->GetDataDescriptionsMutable().Emplace_GetRef(EPCGDataType::BaseTexture, Layout->Resolution);
		// The sampler interpolates positions bilinearly, so both formats are float.
		Data.SetRenderTargetFormat(Layout->bFullPrecisionPositions ? EPCGRenderTargetFormat::RGBA32f : EPCGRenderTargetFormat::RGBA16f);
		Data.SetTextureFilter(EPCGTextureFilter::Bilinear);
	}
	else if (ensure(InOutputPinLabel == PCGMeshTerrainSampler::TileCoordsPinLabel))
	{
		const FIntPoint NumTiles = Layout->GetNumTiles();
		Description->GetDataDescriptionsMutable().Emplace(FPCGDataTypeInfoRawBuffer::AsId(), NumTiles.X * NumTiles.Y * PCGMeshTerrainSampler::TileCoordsStride);
	}

	return Description;
}

int UPCGMeshTerrainTileAnalysisKernel::ComputeThreadCount(const UPCGDataBinding* InBinding) const
{
	// The shader runs one 64-thread group per tile, one thread per texel.
	static_assert(PCGMeshTerrainSampler::TileSize * PCGMeshTerrainSampler::TileSize == 64, "Tile analysis maps each tile to one 64-thread group.");

	// TileCoords has room for two values per tile.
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
	OutPins.Emplace(PCGPinConstants::DefaultInputLabel, FPCGDataTypeInfoMeshTerrainSection::AsId(), /*bAllowMultipleConnections=*/false, /*bAllowMultipleData=*/false);
}

void UPCGMeshTerrainTileAnalysisKernel::GetOutputPins(TArray<FPCGPinPropertiesGPU>& OutPins) const
{
	OutPins.Emplace_GetRef(PCGMeshTerrainSampler::PositionsPinLabel, EPCGDataType::BaseTexture).bAllowMultipleData = false;
	OutPins.Emplace_GetRef(PCGMeshTerrainSampler::TileCoordsPinLabel, FPCGDataTypeInfoRawBuffer::AsId()).bAllowMultipleData = false;
	OutPins.Emplace_GetRef(PCGMeshTerrainSampler::NumTilesPinLabel, FPCGDataTypeInfoRawBuffer::AsId()).bAllowMultipleData = false;
}

#if WITH_EDITOR
FString UPCGMeshTerrainTileAnalysisKernel::GetCookedSource(FPCGGPUCompilationContext& InOutContext) const
{
	const FStringFormatNamedArguments Defines = { { TEXT("TileSize"), PCGMeshTerrainSampler::TileSize } };
	return FString::Format(*Super::GetCookedSource(InOutContext), Defines);
}

void UPCGMeshTerrainTileAnalysisKernel::CreateAdditionalInputDataInterfaces(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, TArray<TObjectPtr<UComputeDataInterface>>& OutDataInterfaces) const
{
	Super::CreateAdditionalInputDataInterfaces(InOutContext, InObjectOuter, OutDataInterfaces);

	UPCGMeshTerrainTileAnalysisDataInterface* DataInterface = InOutContext.NewObject_AnyThread<UPCGMeshTerrainTileAnalysisDataInterface>(InObjectOuter);
	DataInterface->SetProducerKernel(this);
	OutDataInterfaces.Add(DataInterface);
}

bool UPCGMeshTerrainTileAnalysisKernel::UploadInputPinDataToGPU(FName InPinLabel) const
{
	// The section is consumed by the data provider, which bakes it before dispatch.
	return InPinLabel != PCGPinConstants::DefaultInputLabel;
}
#endif

}

#undef LOCTEXT_NAMESPACE
