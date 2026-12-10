// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Mesh/MassMeshRenderStateHelper.h"

#include "Mass/EntityFragments.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"
#include "MassEngineRenderPoseFragments.h"
#include "MassEngineRenderPoseUtils.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Mesh/MassRenderTransformFragments.h"
#include "MeshComponentHelper.h"

FMassMeshRenderStateHelper::FMassMeshRenderStateHelper(const FMassEntityHandle InEntityHandle, const TNotNull<FMassEntityManager*> InEntityManager, const FMassRenderPrimitiveFragment& RenderPrimitiveFragment, const FMassOverrideMaterialsFragment* OverrideMaterialsFragment)
	: Super(InEntityHandle, InEntityManager, RenderPrimitiveFragment)
{
}

FMassPrimitiveRenderPose FMassMeshRenderStateHelper::GetRenderPose(const FMassEntityView& EntityView) const
{
	// One read of the override and of the render offset gives the transform and tells whether it is a render-only pose.
	if (const FMassMeshRenderTransformOverrideFragment* RenderTransformOverrideFragment = EntityView.GetFragmentDataPtr<FMassMeshRenderTransformOverrideFragment>())
	{
		return FMassPrimitiveRenderPose{.Transform = RenderTransformOverrideFragment->Transform, .bRenderOnly = true};
	}
	const FMassRenderOffsetFragment* RenderOffsetFragment = EntityView.GetFragmentDataPtr<FMassRenderOffsetFragment>();
	return FMassPrimitiveRenderPose
		{
			.Transform = UE::MassEngine::RenderPose::GetRenderTransform(EntityView.GetFragmentData<FTransformFragment>(), RenderOffsetFragment),
			.bRenderOnly = RenderOffsetFragment != nullptr,
		};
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
