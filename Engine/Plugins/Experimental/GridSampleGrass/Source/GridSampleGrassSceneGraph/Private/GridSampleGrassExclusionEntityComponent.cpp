// Copyright Epic Games, Inc. All Rights Reserved.

#include "GridSampleGrassExclusionEntityComponent.h"

#include "Bounded.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Entity.h"
#include "GridSampleGrassEntityComponent.h"
#include "MeshEntityComponent.h"
#include "Misc/App.h"
#include "UObject/Package.h"
#include "VerseStm.h"

#include "GridSampleGrass.grid_sample_grass_exclusion_component.gen.ipp"


namespace verse
{
GRID_SAMPLE_GRASS_EXCLUSION_COMPONENT_IMPL();

void grid_sample_grass_exclusion_component::OnAddedToSceneInternal()
{
	Super::OnAddedToSceneInternal();
	if (FApp::CanEverRender() && GetWorld() && GetWorld()->GetNetMode() != NM_DedicatedServer)
	{
		// Internal lifecycle callbacks also run on clients, where the grass is rendered.
		RefreshExclusion();
	}
}

void grid_sample_grass_exclusion_component::OnRemovingFromSceneInternal()
{
	StopExclusion();
	Super::OnRemovingFromSceneInternal();
}

void grid_sample_grass_exclusion_component::BeginDestroy()
{
	StopExclusion();
	Super::BeginDestroy();
}

void grid_sample_grass_exclusion_component::StopExclusion()
{
	MeshObserver.Stop();
	Meshes.Empty();
	GridSampleGrassExclusion::RemoveMeshSource(this);
}

void grid_sample_grass_exclusion_component::RefreshExclusion()
{
	// Only committed settings may change the native coverage cache.
	AutoRTFM::OnCommit([WeakThis = TWeakObjectPtr<grid_sample_grass_exclusion_component>(this)]
	{
		if (grid_sample_grass_exclusion_component* Component = WeakThis.Get())
		{
			Component->UpdateExclusion();
		}
	});
}

void grid_sample_grass_exclusion_component::Enable()
{
	SetEnabled(true);
}
void grid_sample_grass_exclusion_component::Disable()
{
	SetEnabled(false);
}
TOptional<EVerseTrue> grid_sample_grass_exclusion_component::IsEnabled() const
{
	return Enabled.Get() ? TOptional<EVerseTrue>(EVerseTrue::Value) : TOptional<EVerseTrue>();
}

void grid_sample_grass_exclusion_component::SetEnabled(bool Value)
{
	if (Enabled.Get() != Value)
	{
		Enabled.Set(Value, this);
		RefreshExclusion();
	}
}

void grid_sample_grass_exclusion_component::OnRep_Enabled() { RefreshExclusion(); }

bool grid_sample_grass_exclusion_component::GetIncludeDescendantMeshes(Eaccessor)
{
	return IncludeDescendants.Get();
}
void grid_sample_grass_exclusion_component::SetIncludeDescendantMeshes(Eaccessor, bool Value)
{
	if (IncludeDescendants.Get() != Value)
	{
		IncludeDescendants.Set(Value, this);
		RefreshExclusion();
	}
}

void grid_sample_grass_exclusion_component::OnRep_IncludeDescendants() { RefreshExclusion(); }

double grid_sample_grass_exclusion_component::GetEdgeOffset(Eaccessor)
{
	return EdgeOffsetCm.Get();
}
void grid_sample_grass_exclusion_component::SetEdgeOffset(Eaccessor, double Value)
{
	if (EdgeOffsetCm.Get() != Value)
	{
		EdgeOffsetCm.Set(Value, this);
		RefreshExclusion();
	}
}

void grid_sample_grass_exclusion_component::OnRep_EdgeOffsetCm() { RefreshExclusion(); }

bool grid_sample_grass_exclusion_component::GetUseTightFootprint(Eaccessor)
{
	return TightFootprint.Get();
}
void grid_sample_grass_exclusion_component::SetUseTightFootprint(Eaccessor, bool Value)
{
	if (TightFootprint.Get() != Value)
	{
		TightFootprint.Set(Value, this);
		RefreshExclusion();
	}
}

void grid_sample_grass_exclusion_component::OnRep_TightFootprint() { RefreshExclusion(); }

bool grid_sample_grass_exclusion_component::GetOnlyAffectNearGround(Eaccessor)
{
	return OnlyNearGround.Get();
}
void grid_sample_grass_exclusion_component::SetOnlyAffectNearGround(Eaccessor, bool Value)
{
	if (OnlyNearGround.Get() != Value)
	{
		OnlyNearGround.Set(Value, this);
		RefreshExclusion();
	}
}

void grid_sample_grass_exclusion_component::OnRep_OnlyNearGround() { RefreshExclusion(); }

double grid_sample_grass_exclusion_component::GetMaxGroundGap(Eaccessor)
{
	return MaxGroundGapCm.Get();
}
void grid_sample_grass_exclusion_component::SetMaxGroundGap(Eaccessor, double Value)
{
	if (MaxGroundGapCm.Get() != Value)
	{
		MaxGroundGapCm.Set(Value, this);
		RefreshExclusion();
	}
}

void grid_sample_grass_exclusion_component::OnRep_MaxGroundGapCm() { RefreshExclusion(); }

#if WITH_EDITOR
void grid_sample_grass_exclusion_component::PostEditUndo()
{
	Super::PostEditUndo();
	RefreshExclusion();
}

void grid_sample_grass_exclusion_component::PostEditChangeProperty(FPropertyChangedEvent& Event)
{
	Super::PostEditChangeProperty(Event);
	RefreshExclusion();
}
#endif

void grid_sample_grass_exclusion_component::UpdateExclusion()
{
	UWorld* World = GetWorld();
	if (!FApp::CanEverRender() || !World || World->GetNetMode() == NM_DedicatedServer || !Enabled.Get() || !IsInScene() || !GetEntity())
	{
		StopExclusion();
		return;
	}
	MeshObserver.Start(this, IncludeDescendants.Get(), FSimpleDelegate::CreateUObject(this, &ThisClass::GatherExclusion));
	GatherExclusion();
}

void grid_sample_grass_exclusion_component::GatherExclusion()
{
	if (!GridSampleGrassSceneGraph::IsGrassEnabled() || !MeshObserver.IsActive() || !Enabled.Get() || !IsInScene() || IsGarbageCollecting() || UE::IsSavingPackage())
	{
		return;
	}
	GridSampleGrassExclusion::FSettings Settings;
	const float Offset = (float)EdgeOffsetCm.Get();
	Settings.EdgeOffsetCm = FMath::IsFinite(Offset) ? Offset : 0.0f;
	Settings.bTightFootprint = TightFootprint.Get();
	if (OnlyNearGround.Get())
	{
		const float Gap = (float)MaxGroundGapCm.Get();
		Settings.MaxGroundGapCm = FMath::IsFinite(Gap) ? FMath::Max(0.0f, Gap) : 50.0f;
	}
	Meshes.Reset();
	for (const GridSampleGrassSceneGraph::FMeshObserver::FMeshSubscription& Entry : MeshObserver.GetMeshes())
	{
		if (mesh_component* Mesh = Entry.Mesh.Get(); Mesh && Mesh->IsInScene() && Mesh->IsEnabled())
		{
			FBoundedBox Bounds;
			Mesh->GetBoundedLocalBox(Bounds);
			const FTransform Transform = Mesh->GetRenderTransform();
			if (Bounds.bValid && !Transform.ContainsNaN())
			{
				Meshes.Add({Cast<UStaticMesh>(Mesh->GetUEAsset()), FBoundedBox::ToFBox(Bounds), Transform});
			}
		}
	}
	GridSampleGrassExclusion::SetMeshSource(this, Settings, Meshes);
}
}
