// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Materials/MaterialRelevance.h"
#include "PrimitiveSceneProxyDesc.h"
#include "GeometryCollection/GeometryCollectionEditorSelection.h"

class UGeometryCollection;
class UGeometryCollectionComponent;
class UMaterialInterface;
struct FGeometryCollectionDynamicData;

/**
 * Everything FGeometryCollectionSceneProxy and FNaniteGeometryCollectionSceneProxy read when they are constructed.
 * Filled from a UGeometryCollectionComponent by InitializeFromGeometryCollectionComponent, so the proxies can be built
 * without a component.
 */
struct FGeometryCollectionSceneProxyDesc : public FPrimitiveSceneProxyDesc
{
	GEOMETRYCOLLECTIONENGINE_API FGeometryCollectionSceneProxyDesc();
	GEOMETRYCOLLECTIONENGINE_API explicit FGeometryCollectionSceneProxyDesc(const UGeometryCollectionComponent* InComponent);
	GEOMETRYCOLLECTIONENGINE_API virtual ~FGeometryCollectionSceneProxyDesc();

	/** Fills the desc from a component. DynamicData is left unset: the caller allocates it right before building the proxy. */
	GEOMETRYCOLLECTIONENGINE_API void InitializeFromGeometryCollectionComponent(const UGeometryCollectionComponent* InComponent);

	/** The material for a slot, or null for an index with no material. */
	GEOMETRYCOLLECTIONENGINE_API UMaterialInterface* GetMaterial(int32 MaterialIndex) const;

	/** Asks the component when there is one; without a component, the desc materials and the bone selected material, as the component reports. */
	GEOMETRYCOLLECTIONENGINE_API virtual void GetUsedMaterials(TArray<UMaterialInterface*>& OutMaterials, bool bGetDebugMaterials = false) const override;

	/** The asset to render. Must be non-null to build a proxy. */
	const UGeometryCollection* RestCollection = nullptr;

	/**
	 * Initial transforms for the proxy, allocated from the dynamic data pool (UGeometryCollectionComponent::InitDynamicData).
	 * The proxy built from this desc takes ownership and releases it: build exactly one proxy per allocation.
	 */
	FGeometryCollectionDynamicData* DynamicData = nullptr;

	/** Resolved material per slot (override material, else rest collection material). Non-owning: the producer keeps the objects alive. */
	TArray<UMaterialInterface*> Materials;

	/** Number of material slots of the rest collection; Materials may hold more entries when there are more override materials. */
	int32 NumMaterials = 0;

	FMaterialRelevance MaterialRelevance;
	FCollisionResponseContainer CollisionResponse;
	FColor WireframeColor = FColor(0, 255, 255, 255);
	FMatrix RenderMatrix = FMatrix::Identity;

	bool bEnableBoneSelection = false;

#if GEOMETRYCOLLECTION_EDITOR_SELECTION
	bool bIsTransformSelectionMode = false;
#endif

#if WITH_EDITOR
	bool bShowBoneColors = false;
	bool bSuppressSelectionMaterial = false;

	/** Per vertex bone colors; only filled when bShowBoneColors or bEnableBoneSelection is set. */
	TArray<FColor> BoneColors;
#endif
};
