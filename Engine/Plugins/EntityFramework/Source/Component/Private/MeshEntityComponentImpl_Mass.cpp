// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshEntityComponentImpl_Mass.h"

#include "Assets/AssetTypes.h"
#include "Engine/StaticMesh.h"
#include "MassEngineTypes.h"
#include "EntityMassHelper.h"
#include "Mass/EntityView.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "MeshEntityComponent.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Mesh/MassRenderTransformFragments.h"
#include "ProfilingDebugging/ResourceSize.h"
#include "SceneGraphMassCVarNames.h"
#include "SceneGraphMassEditorPresentation.h"
#include "VerseVM/VVMNames.h"

DEFINE_LOG_CATEGORY_STATIC(LogMeshEntityComponentMass, Log, All);

namespace UE::SceneGraphConfig
{
	static bool bMassAutoISMRenderingEnabled = false;
	static FAutoConsoleVariableRef CVarMassAutoISMRenderingEnabled(
		MassAutoISMRenderingEnabledCVarName, bMassAutoISMRenderingEnabled,
		TEXT("Whether to enable mass auto instanced static mesh rendering or not which will create one scene proxy per entity.")
	);

	static bool bMassCustomPrimitiveDataEnabled = true;
	static FAutoConsoleVariableRef CVarMassCustomPrimitiveDataEnabled(
		MassCustomPrimitiveDataEnabledCVarName, bMassCustomPrimitiveDataEnabled,
		TEXT("Kill switch for the Mass mesh impl custom primitive data support. When false the impl exposes no custom primitive data store and flushes nothing.")
	);
} // UE::SceneGraphConfig

namespace UE::SceneGraphMass
{
	// Custom primitive data is delivered per primitive, which an ISM group cannot represent per entity,
	// so a mesh that uses it opts out of ISM batching.
	// The kill switch gates the opt-out too: with support disabled nothing can be delivered, so the mesh keeps ISM batching.
	// A MeshDrawCommandStats category is reported per proxy and the ISM group descriptor does not carry it,
	// so a categorized mesh opts out too.
	static bool IsEligibleForISMBatching(const verse::mesh_component& Component, const bool bHasMeshDrawCommandStatsCategory)
	{
		if (!UE::SceneGraphConfig::bMassAutoISMRenderingEnabled || !Cast<UStaticMesh>(Component.GetUEAsset()) || !Component.IsVisible() || bHasMeshDrawCommandStatsCategory)
		{
			return false;
		}
		const bool bUsesCustomPrimitiveData = UE::SceneGraphConfig::bMassCustomPrimitiveDataEnabled && !Component.GetCustomPrimitiveData().Data.IsEmpty();
		return !bUsesCustomPrimitiveData;
	}

	// An invisible mesh still gets a render state when it casts a hidden shadow or affects indirect lighting while hidden,
	// the two flags FMassPrimitiveRenderStateHelper::ShouldCreateRenderState honors on a hidden primitive.
	static bool ShouldPublishVisualization(const verse::mesh_component& Component)
	{
		return Component.IsVisible() || Component.GetCastHiddenShadow() || Component.GetAffectIndirectLightingWhileHidden();
	}
} // UE::SceneGraphMass

void FMeshEntityComponentImpl_Mass::AddToWorld()
{
	verse::mesh_component* Component = GetMeshComponentChecked();
	verse::entity* Entity = Component->GetEntity();
	if (!Entity)
	{
		return;
	}

	// Publishes everything RemoveFromWorld strips, so a mesh re-entering the world after a Disable renders again.
	if (UStaticMesh* StaticMesh = Cast<UStaticMesh>(Component->GetUEAsset()))
	{
		FMassStaticMeshFragment StaticMeshFragment(StaticMesh);
		UE::SceneGraphAPI::Mass::AddConstFragmentToShare(Entity, FInstancedStruct::Make(StaticMeshFragment));

		if (UE::SceneGraphMass::ShouldPublishVisualization(*Component))
		{
			SetupVisualizationMeshFragment(Entity, Component);

#if WITH_EDITOR
			SetupEditorVisualizationMeshFragment(Entity);
			if (Component->IsVisible())
			{
				UE::SceneGraphMass::EditorPresentation::PublishTypedElement(Entity);
			}
#endif // WITH_EDITOR
		}
	}

	// The store is delivered on world entry, mirroring FMeshEntityComponentImpl, which reads it at every proxy creation.
	if (UE::SceneGraphConfig::bMassCustomPrimitiveDataEnabled && !Component->GetCustomPrimitiveData().Data.IsEmpty())
	{
		FMassCustomPrimitiveDataFragment Fragment;
		Fragment.Data = Component->GetCustomPrimitiveData();
		UE::SceneGraphAPI::Mass::AddFragmentInstance(Entity, FConstStructView::Make(Fragment));
	}

	// The custom primitive data usage signal is a non-empty component store;
	// CPD-driving siblings reserve their slots during entity initialization,
	// so the decision runs here, after every sibling initialized, and still inside the deferred Mass creation window.
	if (UE::SceneGraphMass::IsEligibleForISMBatching(*Component, HasMeshDrawCommandStatsCategory()))
	{
		UE::SceneGraphAPI::Mass::AddTag<FMassRenderISMCandidateTag>(Entity);
	}

	// RemoveFromWorld strips the render-only pose with the other presentation fragments, and the render state built next reads it.
	if (Component->HasRenderPoseOverride())
	{
		PublishRenderTransformOverride(Entity);
	}

	bAddedToWorld = true;
}

void FMeshEntityComponentImpl_Mass::RemoveFromWorld()
{
	verse::mesh_component* Component = GetMeshComponentChecked();
	bAddedToWorld = false;

	UE::SceneGraphAPI::Mass::RemoveElements(Component->GetEntity(),
		{ FMassStaticMeshFragment::StaticStruct()
		, FMassVisualizationMeshFragment::StaticStruct()
		, FMassOverrideMaterialsFragment::StaticStruct()
		, FMassCustomPrimitiveDataFragment::StaticStruct()
		, FMassRenderTransformOverrideFragment::StaticStruct()
#if WITH_EDITOR
		// Not the typed element fragment: it is the entity's, and a light on the same entity carries its hit proxy through it too.
		, FMassEditorVisualizationFragment::StaticStruct()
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

void FMeshEntityComponentImpl_Mass::SetParameterFromProperty(const FProperty* InProperty)
{
	if (const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(InProperty))
	{
		verse::mesh_component* MeshComponent = GetMeshComponentChecked();
		if (verse::material* Material = Cast<verse::material>(ObjectProperty->GetObjectPropertyValue_InContainer(MeshComponent)))
		{
			if (int32 SlotIndex = GetMaterialSlotIndex(Verse::Names::UEPropToVerseFName(ObjectProperty->GetFName())); SlotIndex != INDEX_NONE)
			{
				MeshComponent->SetMaterial(Material, SlotIndex);
			}
		}
		return;
	}

	// Every other property that reaches here is a visualization flag (Visible, HiddenInGame, CastShadow, ...) that Verse writes
	// straight into its native backing var, bypassing the native setters; OnVisualPropertyChanged re-reads them all and absorbs same-value writes.
	OnVisualPropertyChanged();
}

void FMeshEntityComponentImpl_Mass::OnVisualPropertyChanged()
{
	verse::mesh_component* Component = GetMeshComponentChecked();
	verse::entity* Entity = Component->GetEntity();

	// Outside the world nothing is published, and AddToWorld reads every flag when it publishes.
	if (!IsAddedToWorld())
	{
		return;
	}

	bool bChanged = false;
	if (UE::SceneGraphMass::ShouldPublishVisualization(*Component))
	{
		bChanged = SetupVisualizationMeshFragment(Entity, Component);

#if WITH_EDITOR
		// The editor hides an invisible mesh through bHiddenInEditor, so that flag follows Visible.
		const FMassEditorVisualizationFragment EditorFragment = BuildEditorVisualizationFragment();
		const FMassEntityView EditorView = UE::SceneGraphAPI::Mass::GetEntityView(Entity);
		const FMassEditorVisualizationFragment* LiveEditorFragment = EditorView.IsValid() ? EditorView.GetConstSharedFragmentDataPtr<FMassEditorVisualizationFragment>() : nullptr;
		if (LiveEditorFragment ? LiveEditorFragment->bHiddenInEditor != EditorFragment.bHiddenInEditor : EditorFragment.bHiddenInEditor)
		{
			UpdateEditorVisualizationMeshFragment(UE::Mass::Signals::MeshVisualPropertyChanged);
		}
#endif // WITH_EDITOR
	}
	else
	{
		// A mesh that is invisible and neither casts a hidden shadow nor affects indirect lighting carries no visualization fragments,
		// matching the composition AddToWorld builds for one.
		// Their removal dispatches the render-state destroy observers, so nothing is left to signal.
		UE::SceneGraphAPI::Mass::RemoveElements<FMassVisualizationMeshFragment, FMassOverrideMaterialsFragment>(Entity);
	}

	// A visibility flip reconciles the candidacy AddToWorld decided.
	// A mesh turning invisible leaves ISM batching, and the ISM destroy observer tombstones its live instance on the tag removal.
	// A mesh turning visible re-enters under the AddToWorld eligibility.
	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Entity);
	const bool bWasCandidate = View.IsValid() && View.HasTag<FMassRenderISMCandidateTag>();
	const bool bShouldBeCandidate = UE::SceneGraphMass::IsEligibleForISMBatching(*Component, HasMeshDrawCommandStatsCategory());
	if (bShouldBeCandidate)
	{
		UE::SceneGraphAPI::Mass::AddTag<FMassRenderISMCandidateTag>(Entity);
	}
	else
	{
		UE::SceneGraphAPI::Mass::RemoveTag<FMassRenderISMCandidateTag>(Entity);
	}
	bChanged |= !View.IsValid() || bWasCandidate != bShouldBeCandidate;

	// The signal sends a batched instance down the dirty processor's slow path (proxy teardown and re-key),
	// so a same-value write must not raise it.
	if (bChanged)
	{
		UE::SceneGraphAPI::Mass::Signal(Entity, UE::Mass::Signals::MeshVisualPropertyChanged);
	}
}

#if MESH_DRAW_COMMAND_STATS
void FMeshEntityComponentImpl_Mass::SetMeshDrawCommandStatsCategory(const FName InCategory)
{
	if (MeshDrawCommandStatsCategory == InCategory)
	{
		return;
	}

	MeshDrawCommandStatsCategory = InCategory;

	// Outside the world, AddToWorld stages the category with the first fragment.
	OnVisualPropertyChanged();
}
#endif // MESH_DRAW_COMMAND_STATS

bool FMeshEntityComponentImpl_Mass::HasMeshDrawCommandStatsCategory() const
{
#if MESH_DRAW_COMMAND_STATS
	return !MeshDrawCommandStatsCategory.IsNone();
#else
	return false;
#endif // MESH_DRAW_COMMAND_STATS
}

bool FMeshEntityComponentImpl_Mass::IsAddedToWorld() const
{
	return bAddedToWorld;
}

const FBoxSphereBounds& FMeshEntityComponentImpl_Mass::GetBounds() const
{
	CachedWorldBounds = ComputeBounds(GetMeshComponentChecked()->GetTransform());
	return CachedWorldBounds;
}

FBoxSphereBounds FMeshEntityComponentImpl_Mass::GetLocalBounds() const
{
	return ComputeBounds(FTransform::Identity);
}

FBoxSphereBounds FMeshEntityComponentImpl_Mass::ComputeBounds(const FTransform& LocalToWorld) const
{
	if (const UStaticMesh* StaticMesh = Cast<UStaticMesh>(GetMeshComponentChecked()->GetUEAsset()))
	{
		return StaticMesh->GetBounds().TransformBy(LocalToWorld);
	}
	return FBoxSphereBounds(LocalToWorld.GetLocation(), FVector::ZeroVector, 0.f);
}

void FMeshEntityComponentImpl_Mass::PrecachePSOs()
{
	// @Todo implement for mass
}

int32 FMeshEntityComponentImpl_Mass::GetNumMaterials() const
{
	if (const UStaticMesh* StaticMesh = Cast<UStaticMesh>(GetMeshComponentChecked()->GetUEAsset()))
	{
		return StaticMesh->GetStaticMaterials().Num();
	}
	return 0;
}

int32 FMeshEntityComponentImpl_Mass::GetMaterialSlotIndex(FName InMaterialSlotName) const
{
	if (const UStaticMesh* StaticMesh = Cast<UStaticMesh>(GetMeshComponentChecked()->GetUEAsset()))
	{
		return StaticMesh->GetMaterialIndex(InMaterialSlotName);
	}
	return INDEX_NONE;
}

void FMeshEntityComponentImpl_Mass::GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize)
{
	CumulativeResourceSize.AddDedicatedSystemMemoryBytes(sizeof(FMeshEntityComponentImpl_Mass));
	CumulativeResourceSize.AddDedicatedSystemMemoryBytes(OverrideMaterials.GetAllocatedSize());
	CumulativeResourceSize.AddDedicatedSystemMemoryBytes(PreviousOverrideMaterials.GetAllocatedSize());
}

void FMeshEntityComponentImpl_Mass::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObjects(OverrideMaterials);
	Collector.AddReferencedObjects(PreviousOverrideMaterials);
}

void FMeshEntityComponentImpl_Mass::FlushCustomPrimitiveDataToScene()
{
	verse::entity* Entity = GetMeshComponentChecked()->GetEntity();
	if (!Entity || !UE::SceneGraphConfig::bMassCustomPrimitiveDataEnabled)
	{
		return;
	}

	// An ISM-batched entity shares one primitive with its group, so per-primitive custom data cannot reach it (UE-392781 tracks per-instance delivery).
	// The data is still staged below: it renders if the entity ever rebuilds on the per-entity-proxy path.
	if (!bWarnedCustomPrimitiveDataOnISM)
	{
		const FMassEntityView EntityView = UE::SceneGraphAPI::Mass::GetEntityView(Entity);
		if (EntityView.IsValid() && EntityView.HasTag<FMassRenderISMCandidateTag>())
		{
			bWarnedCustomPrimitiveDataOnISM = true;
			UE_LOGF(LogMeshEntityComponentMass, Warning,
				"Custom primitive data written to '%ls' will not render: the mesh is ISM-batched."
				" Stage custom primitive data before the entity enters the scene to opt out of ISM batching.",
				*GetNameSafe(GetMeshComponentChecked()));
		}
	}

	FMassCustomPrimitiveDataFragment Fragment;
	Fragment.Data = GetMeshComponentChecked()->GetCustomPrimitiveData();
	UE::SceneGraphAPI::Mass::AddFragmentInstance(Entity, FConstStructView::Make(Fragment));
	UE::SceneGraphAPI::Mass::Signal(Entity, UE::Mass::Signals::MeshVisualPropertyChanged);
}

void FMeshEntityComponentImpl_Mass::OnRenderTransformOverrideChanged()
{
	// Outside the world AddToWorld publishes the render pose, so only a presented mesh needs the fragment and the redraw now.
	verse::entity* Entity = GetMeshComponentChecked()->GetEntity();
	if (!Entity || !IsAddedToWorld())
	{
		return;
	}

	PublishRenderTransformOverride(Entity);
	UE::SceneGraphAPI::Mass::Signal(Entity, UE::Mass::Signals::RenderTransformChanged);
}

void FMeshEntityComponentImpl_Mass::PublishRenderTransformOverride(const TNotNull<verse::entity*> Entity) const
{
	const verse::mesh_component* Component = GetMeshComponentChecked();
	if (Component->HasRenderPoseOverride())
	{
		FMassRenderTransformOverrideFragment Fragment;
		if (const TOptional<FTransform>& RenderTransformOverride = Component->GetRenderTransformOverride(); RenderTransformOverride.IsSet())
		{
			Fragment.Transform = RenderTransformOverride.GetValue();
			Fragment.bOverrideTransform = true;
		}
		if (const TOptional<TPair<FVector, FQuat>>& RenderOffset = Component->GetRenderOffset(); RenderOffset.IsSet())
		{
			Fragment.OffsetTranslation = RenderOffset->Key;
			Fragment.OffsetRotation = RenderOffset->Value;
			Fragment.bApplyOffset = true;
		}
		UE::SceneGraphAPI::Mass::AddFragmentInstance(Entity, FConstStructView::Make(Fragment));
	}
	else
	{
		UE::SceneGraphAPI::Mass::RemoveElements<FMassRenderTransformOverrideFragment>(Entity);
	}
}

#if WITH_EDITOR
FMassEditorVisualizationFragment FMeshEntityComponentImpl_Mass::BuildEditorVisualizationFragment() const
{
	FMassEditorVisualizationFragment EditorFragment;
	EditorFragment.bShouldRenderSelected = bRenderAsSelected;
	EditorFragment.bHiddenInEditor = bHiddenInEditor || !GetMeshComponentChecked()->IsVisible();
	EditorFragment.bLevelInstanceEditingState = bLevelInstanceEditingState;
	return EditorFragment;
}

void FMeshEntityComponentImpl_Mass::SetupEditorVisualizationMeshFragment(const TNotNull<verse::entity*> Entity) const
{
	UE::SceneGraphMass::EditorPresentation::PublishVisualizationState(Entity, FInstancedStruct::Make(BuildEditorVisualizationFragment()));
}

void FMeshEntityComponentImpl_Mass::UpdateEditorVisualizationMeshFragment(const FName SignalName) const
{
	// Outside the world RemoveFromWorld stripped the fragment, and AddToWorld publishes it from the current flags.
	if (!IsAddedToWorld())
	{
		return;
	}

	verse::entity* Entity = GetMeshComponentChecked()->GetEntity();
	UE::SceneGraphMass::EditorPresentation::RepublishVisualizationState(Entity, FInstancedStruct::Make(BuildEditorVisualizationFragment()), SignalName);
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


bool FMeshEntityComponentImpl_Mass::NullOutUnassignedDefaultMaterials(TArray<TObjectPtr<UMaterialInterface>>& InOutOverrideMaterials)
{
	UMaterialInterface* UnassignedSlotDefault = UMaterial::GetDefaultMaterial(MD_Surface);

	bool bAnyExplicitOverride = false;
	for (TObjectPtr<UMaterialInterface>& SlotMaterial : InOutOverrideMaterials)
	{
		if (SlotMaterial == UnassignedSlotDefault)
		{
			SlotMaterial = nullptr;
		}
		bAnyExplicitOverride |= SlotMaterial != nullptr;
	}

	return bAnyExplicitOverride;
}

void FMeshEntityComponentImpl_Mass::BuildVisualizationMeshFragment(TNotNull<const verse::mesh_component*> Component,
	FMassVisualizationMeshFragment& OutFragment)
{
	// An invisible mesh reaches here only to keep its hidden shadow or hidden indirect lighting, so it is not drawn.
	OutFragment.HiddenInGame = Component->GetHiddenInGame() || !Component->IsVisible();
	OutFragment.CastShadow = Component->GetCastShadow();
	OutFragment.CastShadowAsTwoSided = Component->GetCastShadowAsTwoSided();
	OutFragment.CastHiddenShadow = Component->GetCastHiddenShadow();
	OutFragment.AffectDynamicIndirectLighting = Component->GetAffectDynamicIndirectLighting();
	OutFragment.AffectIndirectLightingWhileHidden = Component->GetAffectIndirectLightingWhileHidden();
	OutFragment.ReceivesDecals = Component->GetReceivesDecals();
	OutFragment.TranslucencySortPriority = Component->GetTranslucencySortPriority();
	OutFragment.NeverDistanceCull = Component->GetNeverDistanceCull();
	OutFragment.CastFarShadow = Component->GetCastFarShadow();
	OutFragment.CastInsetShadow = Component->GetCastInsetShadow();
	OutFragment.CastContactShadow = Component->GetCastContactShadow();
	OutFragment.RenderCustomDepth = Component->GetRenderCustomDepth();
	OutFragment.CustomDepthStencilValue = Component->GetCustomDepthStencilValue();
	OutFragment.LightingChannels = Component->GetLightingChannels();
	OutFragment.VisibleInReflections = Component->GetVisibleInReflections();
	OutFragment.VisibleInRayTracing = Component->GetVisibleInRayTracing();
}

bool FMeshEntityComponentImpl_Mass::BuildOverrideMaterialsFragment(TNotNull<const verse::mesh_component*> Component,
	FMassOverrideMaterialsFragment& OutFragment)
{
	TArray<TObjectPtr<UMaterialInterface>> Materials;
	Component->GetUEMaterials(Materials);

	// The component snapshot is slot-aligned and includes untouched Verse field defaults; only explicitly
	// assigned slots become overrides.
	const bool bHasExplicitOverrides = NullOutUnassignedDefaultMaterials(Materials);

	OutFragment.OverrideMaterials.Reset(Materials.Num());
	OutFragment.OverrideMaterials.Append(Materials);
	return bHasExplicitOverrides;
}

bool FMeshEntityComponentImpl_Mass::SetupVisualizationMeshFragment(TNotNull<verse::entity*> Entity, TNotNull<verse::mesh_component*> Component)
{
	// Mesh parameters
	FMassVisualizationMeshFragment MeshFragment;
	BuildVisualizationMeshFragment(Component, MeshFragment);
#if MESH_DRAW_COMMAND_STATS
	MeshFragment.MeshDrawCommandStatsCategory = MeshDrawCommandStatsCategory;
#endif // MESH_DRAW_COMMAND_STATS

	// Materials information
	FMassOverrideMaterialsFragment OverrideMaterialsFragment;
	const bool bHasExplicitOverrides = BuildOverrideMaterialsFragment(Component, OverrideMaterialsFragment);

	// The fragment references the materials weakly; OverrideMaterials keeps them alive
	TArray<TObjectPtr<UMaterialInterface>> StagedMaterials;
	StagedMaterials.Reserve(OverrideMaterialsFragment.OverrideMaterials.Num());
	for (const TWeakObjectPtr<UMaterialInterface>& Material : OverrideMaterialsFragment.OverrideMaterials)
	{
		StagedMaterials.Add(Material.Get());
	}

	// Only a real change rotates the generations: a same-value setup (any other visual property) must not drop the
	// previous materials while the render state built from them may still be waiting for its rebuild
	if (StagedMaterials != OverrideMaterials)
	{
		PreviousOverrideMaterials = MoveTemp(OverrideMaterials);
		OverrideMaterials = MoveTemp(StagedMaterials);
	}

	// Swap replaces the value in a single archetype/chunk change on a live entity,
	// covers the pre-creation pending composition through the same call, and absorbs same-value calls internally.
	bool bMeshFragmentChanged = true;
	UE::SceneGraphAPI::Mass::SwapConstFragmentToShare(Entity, FInstancedStruct::Make(MeshFragment), &bMeshFragmentChanged);

	bool bOverridesChanged = true;
	if (bHasExplicitOverrides)
	{
		UE::SceneGraphAPI::Mass::SwapConstFragmentToShare(Entity, FInstancedStruct::Make(OverrideMaterialsFragment), &bOverridesChanged);
	}
	else
	{
		// RemoveConstFragmentToShare cannot report a removal, so the change is read off the live entity beforehand.
		// That read is authoritative outside a deferred window; inside one the mesh fragment swap above already reported changed.
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Entity);
		bOverridesChanged = !View.IsValid() || View.GetConstSharedFragmentDataPtr<FMassOverrideMaterialsFragment>() != nullptr;
		UE::SceneGraphAPI::Mass::RemoveConstFragmentToShare<FMassOverrideMaterialsFragment>(Entity);
	}
	return bMeshFragmentChanged || bOverridesChanged;
}
