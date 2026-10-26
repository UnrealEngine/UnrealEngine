// Copyright Epic Games, Inc. All Rights Reserved.

#include "Mesh/MassMeshRenderStateHelper.h"

#include "Mass/EntityFragments.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Mesh/MassRenderTransformFragments.h"
#include "MeshComponentHelper.h"

FMassMeshRenderStateHelper::FMassMeshRenderStateHelper(const FMassEntityHandle InEntityHandle, const TNotNull<FMassEntityManager*> InEntityManager, const FMassRenderPrimitiveFragment& RenderPrimitiveFragment, const FMassOverrideMaterialsFragment* OverrideMaterialsFragment)
	: Super(InEntityHandle, InEntityManager, RenderPrimitiveFragment)
{
}

FTransform FMassMeshRenderStateHelper::GetTransform() const
{
	// One archetype lookup for both fragments.
	const FMassEntityView View(GetEntityManager(), EntityHandle);
	return UE::MassEngine::Mesh::GetRenderTransform(View.GetFragmentData<FTransformFragment>(), View.GetFragmentDataPtr<FMassRenderTransformOverrideFragment>());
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
const FMassEditorVisualizationFragment* FMassMeshRenderStateHelper::GetEditorMeshFragment() const
{
	return GetEntityManager().GetConstSharedFragmentDataPtr<FMassEditorVisualizationFragment>(EntityHandle);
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
