// Copyright Epic Games, Inc. All Rights Reserved.

#include "Mesh/MassMeshRenderStateHelper.h"

#include "Mass/EntityManager.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "MeshComponentHelper.h"

FMassMeshRenderStateHelper::FMassMeshRenderStateHelper(const FMassEntityHandle InEntityHandle, const TNotNull<FMassEntityManager*> InEntityManager, const FMassRenderPrimitiveFragment& RenderPrimitiveFragment, const FMassOverrideMaterialsFragment* OverrideMaterialsFragment)
	: Super(InEntityHandle, InEntityManager, RenderPrimitiveFragment)
{
}

void FMassMeshRenderStateHelper::GetMaterialSlotsOverlayMaterial(TArray<TObjectPtr<UMaterialInterface>>& OutMaterialSlotOverlayMaterials) const
{
	FMeshComponentHelper::GetMaterialSlotsOverlayMaterial(*this, OutMaterialSlotOverlayMaterials);
}

FMaterialRelevance FMassMeshRenderStateHelper::GetMaterialRelevance(const EShaderPlatform InShaderPlatform) const
{
	return FMeshComponentHelper::GetMaterialRelevance(*this, InShaderPlatform);
}

const FMassOverrideMaterialsFragment* FMassMeshRenderStateHelper::GetOverrideMaterialsFragment() const
{
	return GetEntityManager().GetConstSharedFragmentDataPtr<FMassOverrideMaterialsFragment>(EntityHandle);
}

const FMassVisualizationMeshFragment& FMassMeshRenderStateHelper::GetMeshFragment() const
{
	return GetEntityManager().GetConstSharedFragmentDataChecked<FMassVisualizationMeshFragment>(EntityHandle);
}

#if WITH_EDITOR
const FMassEditorVisualizationMeshFragment* FMassMeshRenderStateHelper::GetEditorMeshFragment() const
{
	return GetEntityManager().GetConstSharedFragmentDataPtr<FMassEditorVisualizationMeshFragment>(EntityHandle);
}
#endif // WITH_EDITOR

TArray<TObjectPtr<UMaterialInterface>, TInlineAllocator<8>> FMassMeshRenderStateHelper::GetOverrideMaterials() const
{
	TArray<TObjectPtr<UMaterialInterface>, TInlineAllocator<8>> OverrideMaterials;
	if (const FMassOverrideMaterialsFragment* OverrideMaterialFragment = GetOverrideMaterialsFragment())
	{
		OverrideMaterials.Reserve(OverrideMaterialFragment->OverrideMaterials.Num());
		for (const TWeakObjectPtr<UMaterialInterface>& Material : OverrideMaterialFragment->OverrideMaterials)
		{
			OverrideMaterials.Add(Material.Get());
		}
	}
	return OverrideMaterials;
}
