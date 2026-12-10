// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mesh/MassPrimitiveRenderStateHelper.h"

struct FMassEditorVisualizationFragment;
struct FMassVisualizationMeshFragment;
class UMaterialInterface;
struct FMaterialRelevance;
struct FMassOverrideMaterialsFragment;

/**
 * Helper to handle all the communication to the renderer from Mass for all type of meshes 
 */
struct FMassMeshRenderStateHelper : public FMassPrimitiveRenderStateHelper
{
public:
	using Super = FMassPrimitiveRenderStateHelper;

	FMassMeshRenderStateHelper(FMassEntityHandle InEntityHandle, TNotNull<FMassEntityManager*> InEntityManager, const FMassRenderPrimitiveFragment& RenderPrimitiveFragment, const FMassOverrideMaterialsFragment* OverrideMaterialsFragment);
	virtual ~FMassMeshRenderStateHelper() override = default;

	/**
	 * The mesh's render transform override when it has one, else the entity's render pose.
	 * Render-only when the entity has the override or a render offset.
	 */
	virtual FMassPrimitiveRenderPose GetRenderPose(const FMassEntityView& EntityView) const override;

	FMaterialRelevance GetMaterialRelevance(EShaderPlatform InShaderPlatform) const;

	void GetMaterialSlotsOverlayMaterial(TArray<TObjectPtr<UMaterialInterface>>& OutMaterialSlotOverlayMaterials) const;

	//Get the asset material slot overlay material
	virtual void GetDefaultMaterialSlotsOverlayMaterial(TArray<TObjectPtr<UMaterialInterface>>& AssetMaterialSlotOverlayMaterials) const = 0;

	virtual const TArray<TObjectPtr<UMaterialInterface>>& GetComponentMaterialSlotsOverlayMaterial() const = 0;
	virtual UMaterialInterface* GetOverlayMaterial() const = 0;

	const FMassOverrideMaterialsFragment* GetOverrideMaterialsFragment() const;
	const FMassVisualizationMeshFragment& GetMeshFragment() const;
#if WITH_EDITOR
	const FMassEditorVisualizationFragment* GetEditorMeshFragment() const;
#endif // WITH_EDITOR

	/**
	 * The override slots resolved from the fragment's weak references; a slot whose material is gone reads as null (no override).
	 * Returned by value: the fragment holds weak references, so there is no TObjectPtr storage to view. FStaticMeshComponentHelper::GetMaterial
	 * calls this once per slot; the inline allocator keeps those calls off the heap for meshes with up to 8 slots.
	 */
	TArray<TObjectPtr<UMaterialInterface>, TInlineAllocator<8>> GetOverrideMaterials() const;
};