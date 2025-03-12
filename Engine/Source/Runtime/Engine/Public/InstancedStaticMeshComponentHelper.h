// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "StaticMeshComponentHelper.h"
#include "Rendering/NaniteResourcesHelper.h"
#include "Engine/InstancedStaticMesh.h"
#include "NaniteVertexFactory.h"
#include "PSOPrecacheFwd.h"
#include "PSOPrecache.h"

/** Helper class used to share implementation for different InstancedStaticMeshComponent types */
class FInstancedStaticMeshComponentHelper
{
public:
	using GetComponentRenderMatrixFn = TFunctionRef<FMatrix()>;

	template<class T>
	static void CollectPSOPrecacheData(const T& Component, GetComponentRenderMatrixFn, const FPSOPrecacheParams& BasePrecachePSOParams, FMaterialInterfacePSOPrecacheParamsList& OutParams);

private:
	// Dummy instance buffer used for PSO pre-caching
	class FDummyStaticMeshInstanceBuffer : public FStaticMeshInstanceBuffer
	{
	public:
		FDummyStaticMeshInstanceBuffer()
			: FStaticMeshInstanceBuffer(GMaxRHIFeatureLevel, false /*InRequireCPUAccess*/)
		{
			InstanceData = MakeShared<FStaticMeshInstanceData, ESPMode::ThreadSafe>(GVertexElementTypeSupport.IsSupported(VET_Half2));
		}
	};

	static TGlobalResource<FDummyStaticMeshInstanceBuffer> DummyStaticMeshInstanceBuffer;
};

template<class T>
void FInstancedStaticMeshComponentHelper::CollectPSOPrecacheData(const T& Component, GetComponentRenderMatrixFn GetComponentRenderMatrix, const FPSOPrecacheParams& BasePrecachePSOParams, FMaterialInterfacePSOPrecacheParamsList& OutParams)
{
	if (Component.GetStaticMesh() == nullptr || Component.GetStaticMesh()->GetRenderData() == nullptr)
	{
		return;
	}

	const bool bCanUseGPUScene = UseGPUScene(GMaxRHIShaderPlatform, GMaxRHIFeatureLevel);
	FStaticMeshInstanceBuffer* InstanceBuffer = bCanUseGPUScene ? nullptr : &FInstancedStaticMeshComponentHelper::DummyStaticMeshInstanceBuffer;
	int32 LightMapCoordinateIndex = Component.GetStaticMesh()->GetLightMapCoordinateIndex();

	auto ISMC_GetElements = [LightMapCoordinateIndex, InstanceBuffer, &Component](const FStaticMeshLODResources& LODRenderData, int32 LODIndex, bool bSupportsManualVertexFetch, FVertexDeclarationElementList& Elements)
	{
		FInstancedStaticMeshDataType InstanceData;
		FInstancedStaticMeshVertexFactory::FDataType Data;
		const FColorVertexBuffer* ColorVertexBuffer = LODRenderData.bHasColorVertexData ? &(LODRenderData.VertexBuffers.ColorVertexBuffer) : nullptr;
		if (Component.LODData.IsValidIndex(LODIndex) && Component.LODData[LODIndex].OverrideVertexColors)
		{
			ColorVertexBuffer = Component.LODData[LODIndex].OverrideVertexColors;
		}
		FInstancedStaticMeshVertexFactory::InitInstancedStaticMeshVertexFactoryComponents(LODRenderData.VertexBuffers, ColorVertexBuffer, InstanceBuffer, nullptr /*VertexFactory*/, LightMapCoordinateIndex, bSupportsManualVertexFetch, Data, InstanceData);
		FInstancedStaticMeshVertexFactory::GetVertexElements(GMaxRHIFeatureLevel, EVertexInputStreamType::Default, bSupportsManualVertexFetch, Data, InstanceData, Elements);
	};

	Nanite::FMaterialAudit NaniteMaterials{};
	if (Nanite::FNaniteResourcesHelper::ShouldCreateNaniteProxy(Component, &NaniteMaterials))
	{
		FStaticMeshComponentHelper::CollectPSOPrecacheDataImpl(Component, GetComponentRenderMatrix, &FNaniteVertexFactory::StaticType, BasePrecachePSOParams, ISMC_GetElements, OutParams);
	}
	else
	{
		FStaticMeshComponentHelper::CollectPSOPrecacheDataImpl(Component, GetComponentRenderMatrix, &FInstancedStaticMeshVertexFactory::StaticType, BasePrecachePSOParams, ISMC_GetElements, OutParams);
	}
}