// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	DynamicPrimitiveDrawing.inl: Dynamic primitive drawing implementation.
=============================================================================*/

#pragma once

#include "CoreTypes.h"
#include "CoreFwd.h"
#include "Materials/MaterialRenderProxy.h"

class FBatchedElements;
class FDynamicPrimitiveResource;
class FHitProxyConsumer;
class FHitProxyId;
class FPrimitiveDrawInterface;
class FRenderTask;
class FRHICommandList;
class FTexture;
class FViewElementPDI;
class FViewInfo;
class HHitProxy;
struct FMath;
struct FMeshBatch;
struct FMeshBatchElement;
struct TStatId;
template<typename TTask> class TGraphTask;

inline FViewElementPDI::FViewElementPDI(FViewInfo* InViewInfo,FHitProxyConsumer* InHitProxyConsumer, FGPUScenePrimitiveCollector* InDynamicPrimitiveCollector):
	FPrimitiveDrawInterface(InViewInfo),
	ViewInfo(InViewInfo),
	HitProxyConsumer(InHitProxyConsumer),
	DynamicPrimitiveCollector(InDynamicPrimitiveCollector)
{}

inline FViewElementPDI::FViewElementPDI(const FSceneView* InView, FRecordedViewElements& InRecordedElements, FHitProxyConsumer* InHitProxyConsumer):
	FPrimitiveDrawInterface(InView),
	RecordedElements(&InRecordedElements),
	HitProxyConsumer(InHitProxyConsumer),
	DynamicPrimitiveCollector(nullptr)
{}

inline bool FViewElementPDI::IsHitTesting()
{
	return HitProxyConsumer != NULL;
}
inline void FViewElementPDI::SetHitProxy(HHitProxy* HitProxy)
{
	// Change the current hit proxy.
	CurrentHitProxy = HitProxy;
	CurrentHitProxyId = HitProxy ? HitProxy->Id : FHitProxyId();

	if(HitProxyConsumer && HitProxy)
	{
		// Notify the hit proxy consumer of the new hit proxy.
		HitProxyConsumer->AddHitProxy(HitProxy);
	}
}

inline void FViewElementPDI::SetHitProxy(FHitProxyId HitProxyId)
{
	CurrentHitProxy = nullptr;
	CurrentHitProxyId = HitProxyId;
}

inline void FViewElementPDI::RegisterDynamicResource(FDynamicPrimitiveResource* DynamicResource)
{
	if (RecordedElements)
	{
		// Initialized when the scene renderer is constructed from the recorded elements.
		RecordedElements->DynamicResources.Add(DynamicResource);
	}
	else
	{
		check(IsInRenderingThread());
		ViewInfo->DynamicResources.Add(DynamicResource);
		DynamicResource->InitPrimitiveResource(FRHICommandListImmediate::Get());
	}
}

inline FBatchedElements& FViewElementPDI::GetElements(uint8 DepthPriorityGroup) const
{
	if (RecordedElements)
	{
		return DepthPriorityGroup ? RecordedElements->TopBatchedViewElements : RecordedElements->BatchedViewElements;
	}
	return DepthPriorityGroup ? ViewInfo->TopBatchedViewElements : ViewInfo->BatchedViewElements;
}

inline void FViewElementPDI::DrawSprite(
	const FVector& Position,
	float SizeX,
	float SizeY,
	const FTexture* Sprite,
	const FLinearColor& Color,
	uint8 DepthPriorityGroup,
	float U,
	float UL,
	float V,
	float VL,
	uint8 BlendMode,
	float OpacityMaskRefVal
	)
{
	FBatchedElements &Elements = GetElements(DepthPriorityGroup);

	Elements.AddSprite(
		Position,
		SizeX,
		SizeY,
		Sprite,
		Color,
		CurrentHitProxyId,
		U, UL, V, VL,
		BlendMode,
		OpacityMaskRefVal
	);
}

inline void FViewElementPDI::AddReserveLines(uint8 DepthPriorityGroup, int32 NumLines, bool bDepthBiased, bool bThickLines)
{
	FBatchedElements& Elements = GetElements(DepthPriorityGroup);

	Elements.AddReserveLines(NumLines, bDepthBiased, bThickLines);
}

inline void FViewElementPDI::DrawLine(
	const FVector& Start,
	const FVector& End,
	const FLinearColor& Color,
	uint8 DepthPriorityGroup,
	float Thickness,
	float DepthBias,
	bool bScreenSpace
	)
{
	FBatchedElements &Elements = GetElements(DepthPriorityGroup);

	Elements.AddLine(
		Start,
		End,
		Color,
		CurrentHitProxyId,
		Thickness,
		DepthBias,
		bScreenSpace
	);
}

inline void FViewElementPDI::DrawTranslucentLine(
	const FVector& Start,
	const FVector& End,
	const FLinearColor& Color,
	uint8 DepthPriorityGroup,
	float Thickness,
	float DepthBias,
	bool bScreenSpace
)
{
	FBatchedElements& Elements = GetElements(DepthPriorityGroup);

	Elements.AddTranslucentLine(
		Start,
		End,
		Color,
		CurrentHitProxyId,
		Thickness,
		DepthBias,
		bScreenSpace
	);
}

inline void FViewElementPDI::DrawPoint(
	const FVector& Position,
	const FLinearColor& Color,
	float PointSize,
	uint8 DepthPriorityGroup
	)
{
	float ScaledPointSize = PointSize;

	bool bIsPerspective = (View->ViewMatrices.GetViewToClip().M[3][3] < 1.0f) ? true : false;
	if( !bIsPerspective )
	{
		const float ZoomFactor = FMath::Min<float>(View->ViewMatrices.GetViewToClip().M[0][0], View->ViewMatrices.GetViewToClip().M[1][1]);
		ScaledPointSize = ScaledPointSize / ZoomFactor;
	}

	FBatchedElements &Elements = GetElements(DepthPriorityGroup);

	Elements.AddPoint(
		Position,
		ScaledPointSize,
		Color,
		CurrentHitProxyId
	);
}

inline bool MeshBatchHasPrimitives(const FMeshBatch& Mesh)
{
	bool bHasPrimitives = true;
	const int32 NumElements = Mesh.Elements.Num();
	for (int32 ElementIndex = 0; ElementIndex < NumElements; ++ElementIndex)
	{
		const FMeshBatchElement& Element = Mesh.Elements[ElementIndex];
		bHasPrimitives = bHasPrimitives && Element.NumPrimitives > 0 && Element.NumInstances > 0;
	}
	return bHasPrimitives;
}

inline void AddViewMeshElementPrimitiveData(FMeshBatch& Mesh, FGPUScenePrimitiveCollector& DynamicPrimitiveCollector, ERHIFeatureLevel::Type FeatureLevel)
{
	const bool bPrimitiveShaderDataComesFromSceneBuffer = Mesh.VertexFactory->SupportsGPUScene(FeatureLevel);

	for (int32 ElementIndex = 0; ElementIndex < Mesh.Elements.Num(); ElementIndex++)
	{
		if (bPrimitiveShaderDataComesFromSceneBuffer)
		{
			checkf(!Mesh.Elements[ElementIndex].PrimitiveUniformBuffer,
				TEXT("FMeshBatch was assigned a PrimitiveUniformBuffer even though Vertex Factory %s fetches primitive shader data through a Scene buffer.  The assigned PrimitiveUniformBuffer cannot be respected.  Use PrimitiveUniformBufferResource instead for dynamic primitive data, or leave both null to get FPrimitiveSceneProxy->UniformBuffer."), Mesh.VertexFactory->GetType()->GetName());
		}

		checkf(bPrimitiveShaderDataComesFromSceneBuffer || Mesh.Elements[ElementIndex].PrimitiveUniformBufferResource != NULL,
			TEXT("FMeshBatch was not properly setup.  The primitive uniform buffer must be specified."));
	}

	// If we are maintaining primitive scene data on the GPU, copy the primitive uniform buffer data to a unified array so it can be uploaded later
	if (bPrimitiveShaderDataComesFromSceneBuffer)
	{
		for (int32 Index = 0; Index < Mesh.Elements.Num(); ++Index)
		{
			FMeshBatchElement& Element = Mesh.Elements[Index];
			const TUniformBuffer<FPrimitiveUniformShaderParameters>* PrimitiveUniformBufferResource = Element.PrimitiveUniformBufferResource;

			if (PrimitiveUniformBufferResource)
			{
				Element.PrimitiveIdMode = PrimID_DynamicPrimitiveShaderData;
				DynamicPrimitiveCollector.Add(
					Element.DynamicPrimitiveData,
					*reinterpret_cast<const FPrimitiveUniformShaderParameters*>(PrimitiveUniformBufferResource->GetContents()),
					Element.NumInstances,
					Element.DynamicPrimitiveIndex,
					Element.DynamicPrimitiveInstanceSceneDataOffset);
			}
		}
	}

	Mesh.MaterialRenderProxy->UpdateUniformExpressionCacheIfNeeded(FeatureLevel);
}

inline int32 FViewElementPDI::DrawMesh(const FMeshBatch& Mesh)
{
	if (ensure(MeshBatchHasPrimitives(Mesh)))
	{
		uint8 DPGIndex = Mesh.DepthPriorityGroup;
		FMeshBatch* NewMesh = new FMeshBatch(Mesh);
		if (CurrentHitProxyId != FHitProxyId())
		{
			NewMesh->BatchHitProxyId = CurrentHitProxyId;
		}

		if (RecordedElements)
		{
			// The dynamic primitive data is collected when the scene renderer is constructed from the recorded elements.
			RecordedElements->bHasTranslucentViewMeshElements = true;
			(DPGIndex == SDPG_Foreground ? RecordedElements->TopViewMeshElements : RecordedElements->ViewMeshElements).Add(NewMesh);
			return 1;
		}

		check(DynamicPrimitiveCollector);

		// Keep track of view mesh elements whether that have translucency.
		ViewInfo->bHasTranslucentViewMeshElements |= true;//Mesh.IsTranslucent() ? 1 : 0;

		// Get the correct element list based on dpg index
		// Translucent view mesh elements in the foreground dpg are not supported yet
		TIndirectArray<FMeshBatch, SceneRenderingAllocator>& ViewMeshElementList = ( ( DPGIndex == SDPG_Foreground  ) ? ViewInfo->TopViewMeshElements : ViewInfo->ViewMeshElements );
		ViewMeshElementList.Add(NewMesh);

		ENQUEUE_RENDER_COMMAND(FCopyDynamicPrimitiveShaderData)(
			[NewMesh, DynamicPrimitiveCollectorForRT = DynamicPrimitiveCollector, FeatureLevel = ViewInfo->GetFeatureLevel()](FRHICommandListImmediate& RHICmdList)
			{
				AddViewMeshElementPrimitiveData(*NewMesh, *DynamicPrimitiveCollectorForRT, FeatureLevel);
			});

		return 1;
	}
	return 0;
}

