// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshEntityComponentImpl_Mass.h"

#include "EntityTypedElementSupport.h"
#include "MassEngineTypes.h"
#include "EntityMassHelper.h"
#include "Mass/EntityView.h"
#include "MeshEntityComponent.h"
#include "Mesh/MassEngineMeshFragments.h"

namespace UE::SceneGraphConfig
{
	static bool bMassAutoISMRenderingEnabled = true;
	static FAutoConsoleVariableRef CVarMassAutoISMRenderingEnabled(
		TEXT("SceneGraph.MassAutoISMRenderingEnabled"), bMassAutoISMRenderingEnabled,
		TEXT("Whether to enable mass auto instanced static mesh rendering or not which will create one scene proxy per entity.")
	);
} // UE::SceneGraphConfig

void FMeshEntityComponentImpl_Mass::InitializeMass(TNotNull<verse::entity*> Entity)
{
	verse::mesh_component* Component = GetMeshComponentChecked();

	// Static mesh information
	if (UStaticMesh* StaticMesh = Cast<UStaticMesh>(Component->GetUEAsset()))
	{
		FMassStaticMeshFragment StaticMeshFragment(StaticMesh);
		UE::SceneGraphAPI::Mass::AddConstFragmentToShare(Entity, FInstancedStruct::Make(StaticMeshFragment));

		// Mesh information
		if (Component->IsVisible())
		{
			SetupVisualizationMeshFragment(Entity, Component);

#if WITH_EDITOR
			SetupEditorVisualizationMeshFragment(Entity);

			{
				FMassTypeElementFragment TypeElementFragment;
				TypeElementFragment.TypeElementHandle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(Entity, /*bAllowCreate*/true);

				UE::SceneGraphAPI::Mass::AddInitializationFragment(Entity, FStructView::Make(TypeElementFragment));
			}
#endif // WITH_EDITOR

			if (UE::SceneGraphConfig::bMassAutoISMRenderingEnabled)
			{
				UE::SceneGraphAPI::Mass::AddTag<FMassRenderISMCandidateTag>(Entity);
			}

		}
	}
}

void FMeshEntityComponentImpl_Mass::AddToWorld()
{
	// Nothing to do
}

void FMeshEntityComponentImpl_Mass::RemoveFromWorld()
{
	verse::mesh_component* Component = GetMeshComponentChecked();

	UE::SceneGraphAPI::Mass::RemoveElements(Component->GetEntity(),
		{ FMassStaticMeshFragment::StaticStruct()
		, FMassVisualizationMeshFragment::StaticStruct()
		, FMassOverrideMaterialsFragment::StaticStruct()
#if WITH_EDITOR
		, FMassTypeElementFragment::StaticStruct()
		, FMassEditorVisualizationMeshFragment::StaticStruct()
#endif // WITH_EDITOR
		, FMassRenderISMCandidateTag::StaticStruct()
		});
}

void FMeshEntityComponentImpl_Mass::BeginSimulation()
{
	// Nothing to do
}

void FMeshEntityComponentImpl_Mass::EndSimulation()
{
	// Nothing to do
}

UBodySetup* FMeshEntityComponentImpl_Mass::GetBodySetup() const
{
	verse::mesh_component* Component = GetMeshComponentChecked();

	if (UStaticMesh* StaticMesh = Cast<UStaticMesh>(Component->GetUEAsset()))
	{
		return StaticMesh->GetBodySetup();
	}
	return nullptr;
}

void FMeshEntityComponentImpl_Mass::UpdateMeshTransform(float DeltaTime)
{
	// @Todo implement for mass
}

void FMeshEntityComponentImpl_Mass::SetParameterFromProperty(const FProperty* InProperty)
{
	// @Todo implement for mass
}

void FMeshEntityComponentImpl_Mass::OnVisualPropertyChanged()
{
	verse::mesh_component* Component = GetMeshComponentChecked();
	verse::entity* Entity = Component->GetEntity();

	SetupVisualizationMeshFragment(Entity, Component);
	UE::SceneGraphAPI::Mass::Signal(Entity, UE::Mass::Signals::MeshVisualPropertyChanged);
}

bool FMeshEntityComponentImpl_Mass::IsAddedToWorld()
{
	verse::mesh_component* MeshComponent = GetMeshComponent();
	checkf(MeshComponent, TEXT("We should always have an MeshComponent as our outer"));
	return MeshComponent->IsInScene() == TOptional<EVerseTrue>{EVerseTrue::Value};
}

const FBoxSphereBounds& FMeshEntityComponentImpl_Mass::GetBounds() const
{
	static FBoxSphereBounds DefaultBounds;
	return DefaultBounds;
}

FBoxSphereBounds FMeshEntityComponentImpl_Mass::GetLocalBounds() const
{
	return FBoxSphereBounds();
}

void FMeshEntityComponentImpl_Mass::PrecachePSOs()
{
	// @Todo implement for mass
}

int32 FMeshEntityComponentImpl_Mass::GetNumMaterials() const
{
	// @Todo implement for mass
	return 0;
}

int32 FMeshEntityComponentImpl_Mass::GetMaterialSlotIndex(FName InMaterialSlotName) const
{
	// @Todo implement for mass
	return INDEX_NONE;
}


#if WITH_EDITOR
void FMeshEntityComponentImpl_Mass::SetupEditorVisualizationMeshFragment(TNotNull<verse::entity*> Entity) const
{
	FMassEditorVisualizationMeshFragment EditorMeshFragment;
	EditorMeshFragment.bShouldRenderSelected = bRenderAsSelected;
	EditorMeshFragment.bHiddenInEditor = bHiddenInEditor;
	EditorMeshFragment.bLevelInstanceEditingState = bLevelInstanceEditingState;
	// Swap adds the fragment on the initial InitializeMass path and replaces the value in a single archetype/chunk change on later updates;
	// same-value calls are absorbed inside SwapConstFragmentToShare.
	UE::SceneGraphAPI::Mass::SwapConstFragmentToShare(Entity, FInstancedStruct::Make(EditorMeshFragment));
}

void FMeshEntityComponentImpl_Mass::UpdateEditorVisualizationMeshFragment(const FName SignalName) const
{
	verse::mesh_component* Component = GetMeshComponentChecked();
	verse::entity* Entity = Component->GetEntity();

	SetupEditorVisualizationMeshFragment(Entity);
	UE::SceneGraphAPI::Mass::Signal(Entity, SignalName);
}

void FMeshEntityComponentImpl_Mass::SetRenderAsSelected(bool bSelected)
{
	if (bRenderAsSelected != bSelected)
	{
		bRenderAsSelected = bSelected;

		UpdateEditorVisualizationMeshFragment(UE::Mass::Signals::SelectionChanged);
	}
}

void FMeshEntityComponentImpl_Mass::SetLevelInstanceEditingState(bool bInLevelInstanceEditingState)
{
	if (bLevelInstanceEditingState != bInLevelInstanceEditingState)
	{
		bLevelInstanceEditingState = bInLevelInstanceEditingState;

		UpdateEditorVisualizationMeshFragment(UE::Mass::Signals::LevelEditingStateChanged);
	}
}

void FMeshEntityComponentImpl_Mass::SetHiddenInEditor(bool bHidden)
{
	if (bHiddenInEditor != bHidden)
	{
		bHiddenInEditor = bHidden;

		UpdateEditorVisualizationMeshFragment(UE::Mass::Signals::MeshVisualPropertyChanged);
	}
}

bool FMeshEntityComponentImpl_Mass::IsHiddenInEditor() const
{
	return bHiddenInEditor;
}
#endif // WITH_EDITOR


void FMeshEntityComponentImpl_Mass::SetupVisualizationMeshFragment(TNotNull<verse::entity*> Entity, TNotNull<verse::mesh_component*> Component) const
{
	// Mesh parameters
	FMassVisualizationMeshFragment MeshFragment;
	MeshFragment.HiddenInGame = Component->GetHiddenInGame();
	MeshFragment.CastShadow = Component->GetCastShadow();
	MeshFragment.CastShadowAsTwoSided = Component->GetCastShadowAsTwoSided();
	MeshFragment.CastHiddenShadow = Component->GetCastHiddenShadow();
	MeshFragment.AffectDynamicIndirectLighting = Component->GetAffectDynamicIndirectLighting();
	MeshFragment.AffectIndirectLightingWhileHidden = Component->GetAffectIndirectLightingWhileHidden();
	MeshFragment.ReceivesDecals = Component->GetReceivesDecals();
	MeshFragment.TranslucencySortPriority = Component->GetTranslucencySortPriority();
	MeshFragment.NeverDistanceCull = Component->GetNeverDistanceCull();
	MeshFragment.CastFarShadow = Component->GetCastFarShadow();
	MeshFragment.CastInsetShadow = Component->GetCastInsetShadow();
	MeshFragment.CastContactShadow = Component->GetCastContactShadow();
	MeshFragment.RenderCustomDepth = Component->GetRenderCustomDepth();
	MeshFragment.CustomDepthStencilValue = Component->GetCustomDepthStencilValue();
	MeshFragment.LightingChannels = Component->GetLightingChannels();
	MeshFragment.VisibleInReflections = Component->GetVisibleInReflections();

	// Materials information
	FMassOverrideMaterialsFragment OverrideMaterialsFragment;
	GetMaterialsFromComponent(OverrideMaterialsFragment.OverrideMaterials);

	const bool bHasMaterials = OverrideMaterialsFragment.OverrideMaterials.Num() > 0;

	// Swap replaces the value in a single archetype/chunk change on a live entity,
	// covers the pre-creation pending composition through the same call, and absorbs same-value calls internally.
	UE::SceneGraphAPI::Mass::SwapConstFragmentToShare(Entity, FInstancedStruct::Make(MeshFragment));

	if (bHasMaterials)
	{
		UE::SceneGraphAPI::Mass::SwapConstFragmentToShare(Entity, FInstancedStruct::Make(OverrideMaterialsFragment));
	}
	else
	{
		// Unconditional: deciding from the live value is wrong inside a deferred window (a queued add is not visible yet),
		// and the removal is a cheap no-op when the fragment is absent.
		UE::SceneGraphAPI::Mass::RemoveConstFragmentToShare<FMassOverrideMaterialsFragment>(Entity);
	}
}
