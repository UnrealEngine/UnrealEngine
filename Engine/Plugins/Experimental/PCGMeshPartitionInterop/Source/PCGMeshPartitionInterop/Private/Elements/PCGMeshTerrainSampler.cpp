// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGMeshTerrainSampler.h"

#include "Compute/PCGComputeCommon.h"
#include "Compute/PCGKernelHelpers.h"
#include "Compute/PCGMeshTerrainSamplerCommon.h"
#include "Compute/PCGMeshTerrainSamplerKernel.h"
#include "Compute/PCGMeshTerrainTileAnalysisKernel.h"
#include "Data/PCGMeshTerrainSectionData.h"
#include "Utils/PCGLogErrors.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMeshTerrainSampler)

#define LOCTEXT_NAMESPACE "PCGMeshTerrainSampler"

namespace UE::MeshPartition
{
class FPCGMeshTerrainSamplerGPUOnlyElement : public IPCGElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override
	{
		PCGLog::LogErrorOnGraph(LOCTEXT("GPURequired", "Mesh Terrain Sampler requires GPU execution."), Context);
		return true;
	}
};

UPCGMeshTerrainSamplerSettings::UPCGMeshTerrainSamplerSettings()
{
	bExecuteOnGPU = true;
}

#if WITH_EDITOR
void UPCGMeshTerrainSamplerSettings::CreateKernels(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, const UPCGNode* InNode, TArray<UPCGComputeKernel*>& OutKernels, TArray<FPCGKernelEdge>& OutEdges) const
{
	PCGKernelHelpers::FCreateKernelParams Params(InObjectOuter, this, InNode);
	UPCGMeshTerrainSamplerKernel* SamplerKernel = PCGKernelHelpers::CreateKernel<UPCGMeshTerrainSamplerKernel>(InOutContext, Params, OutKernels, OutEdges);

	// The analysis kernel only feeds the sampler kernel.
	Params.NodeOutputPinsToWire.Empty();
	UPCGMeshTerrainTileAnalysisKernel* AnalysisKernel = PCGKernelHelpers::CreateKernel<UPCGMeshTerrainTileAnalysisKernel>(InOutContext, Params, OutKernels, OutEdges);

	OutEdges.Emplace(FPCGPinReference(AnalysisKernel, PCGMeshTerrainSampler::PositionsPinLabel), FPCGPinReference(SamplerKernel, PCGMeshTerrainSampler::PositionsPinLabel));
	OutEdges.Emplace(FPCGPinReference(AnalysisKernel, PCGMeshTerrainSampler::TileCoordsPinLabel), FPCGPinReference(SamplerKernel, PCGMeshTerrainSampler::TileCoordsPinLabel));
	OutEdges.Emplace(FPCGPinReference(AnalysisKernel, PCGMeshTerrainSampler::NumTilesPinLabel), FPCGPinReference(SamplerKernel, PCGMeshTerrainSampler::NumTilesPinLabel));
}
#endif

TArray<FPCGPinProperties> UPCGMeshTerrainSamplerSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(PCGPinConstants::DefaultInputLabel, FPCGDataTypeInfoMeshTerrainSection::AsId(), /*bAllowMultipleConnections=*/false, /*bAllowMultipleData=*/true).SetRequiredPin();
	return Pins;
}

TArray<FPCGPinProperties> UPCGMeshTerrainSamplerSettings::OutputPinProperties() const
{
	return { FPCGPinProperties(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Point) };
}

FPCGElementPtr UPCGMeshTerrainSamplerSettings::CreateElement() const
{
	return MakeShared<FPCGMeshTerrainSamplerGPUOnlyElement>();
}

}

#undef LOCTEXT_NAMESPACE
