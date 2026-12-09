// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Component.h"
#include "GridSampleGrassEntityComponent.h"
#include "GridSampleGrassExclusion.h"
#include "GridSampleGrass.grid_sample_grass_exclusion_component.gen.h"

namespace verse
{
class grid_sample_grass_exclusion_component : public component
{
	GRID_SAMPLE_GRASS_EXCLUSION_COMPONENT_DEF();

public:
	GRIDSAMPLEGRASSSCENEGRAPH_API virtual void OnAddedToSceneInternal() override;
	GRIDSAMPLEGRASSSCENEGRAPH_API virtual void OnRemovingFromSceneInternal() override;
	GRIDSAMPLEGRASSSCENEGRAPH_API virtual void BeginDestroy() override;
	GRIDSAMPLEGRASSSCENEGRAPH_API static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	GRIDSAMPLEGRASSSCENEGRAPH_API void RefreshExclusion();
	GRIDSAMPLEGRASSSCENEGRAPH_API void Enable();
	GRIDSAMPLEGRASSSCENEGRAPH_API void Disable();
	GRIDSAMPLEGRASSSCENEGRAPH_API TOptional<EVerseTrue> IsEnabled() const;
	GRIDSAMPLEGRASSSCENEGRAPH_API bool GetIncludeDescendantMeshes(Eaccessor);
	GRIDSAMPLEGRASSSCENEGRAPH_API void SetIncludeDescendantMeshes(Eaccessor, bool Value);
	GRIDSAMPLEGRASSSCENEGRAPH_API double GetEdgeOffset(Eaccessor);
	GRIDSAMPLEGRASSSCENEGRAPH_API void SetEdgeOffset(Eaccessor, double Value);
	GRIDSAMPLEGRASSSCENEGRAPH_API bool GetUseTightFootprint(Eaccessor);
	GRIDSAMPLEGRASSSCENEGRAPH_API void SetUseTightFootprint(Eaccessor, bool Value);
	GRIDSAMPLEGRASSSCENEGRAPH_API bool GetOnlyAffectNearGround(Eaccessor);
	GRIDSAMPLEGRASSSCENEGRAPH_API void SetOnlyAffectNearGround(Eaccessor, bool Value);
	GRIDSAMPLEGRASSSCENEGRAPH_API double GetMaxGroundGap(Eaccessor);
	GRIDSAMPLEGRASSSCENEGRAPH_API void SetMaxGroundGap(Eaccessor, double Value);
	GRIDSAMPLEGRASSSCENEGRAPH_API double GetFadeStartGap(Eaccessor);
	GRIDSAMPLEGRASSSCENEGRAPH_API void SetFadeStartGap(Eaccessor, double Value);
	const FGridSampleGrassEntityOutline& GetOutline() const { return _Outline.Get(); }
	GRIDSAMPLEGRASSSCENEGRAPH_API void SetOutline(const FGridSampleGrassEntityOutline& Outline);
	GRIDSAMPLEGRASSSCENEGRAPH_API Egrid_sample_grass_exclusion_shape GetShape(Eaccessor);
	GRIDSAMPLEGRASSSCENEGRAPH_API void SetShape(Eaccessor, Egrid_sample_grass_exclusion_shape Value);
	GRIDSAMPLEGRASSSCENEGRAPH_API Egrid_sample_grass_exclusion_update_rate GetUpdateRate(Eaccessor);
	GRIDSAMPLEGRASSSCENEGRAPH_API void SetUpdateRate(Eaccessor, Egrid_sample_grass_exclusion_update_rate Value);
	/** True when the authored outline was chosen as the shape, even while it has too few points to be used. */
	GRIDSAMPLEGRASSSCENEGRAPH_API bool HasCustomOutlineShape() const;
	/** Trace the real shape of the tracked meshes seen from above, in the entity's own space. False when there is nothing to trace. */
	GRIDSAMPLEGRASSSCENEGRAPH_API bool MakeMeshOutline(FGridSampleGrassEntityOutline& OutOutline) const;
	GRIDSAMPLEGRASSSCENEGRAPH_API FTransform GetOutlineTransform() const;
	/** The outline as straight pieces, empty while it has too few points. Drawing and the real shape both use this. */
	GRIDSAMPLEGRASSSCENEGRAPH_API void SampleOutline(TArray<FVector2D>& OutPoints) const;

#if WITH_EDITOR
	GRIDSAMPLEGRASSSCENEGRAPH_API void EditOutline(const FGridSampleGrassEntityOutline& Outline, EPropertyChangeType::Type ChangeType = EPropertyChangeType::ValueSet);
	GRIDSAMPLEGRASSSCENEGRAPH_API UGridSampleGrassOutlineComponent* GetOutlinePreview();
	GRIDSAMPLEGRASSSCENEGRAPH_API virtual void PostEditUndo() override;
	GRIDSAMPLEGRASSSCENEGRAPH_API virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
#endif

private:
	void SetEnabled(bool Value);
	TPtr<bool> Enabled;
	TPtr<bool> IncludeDescendants;
	TPtr<double> EdgeOffsetCm;
	TPtr<bool> TightFootprint;
	TPtr<bool> OnlyNearGround;
	TPtr<double> MaxGroundGapCm;
	TPtr<double> FadeStartGapCm;
	TPtr<FGridSampleGrassEntityOutline> _Outline;
	TPtr<Egrid_sample_grass_exclusion_shape> ShapeSource;
	void OnRep_ShapeSource();
	TPtr<Egrid_sample_grass_exclusion_update_rate> UpdateRateSetting;
	void OnRep_UpdateRateSetting();

	void OnRep__Outline();
	void UpdateExclusion();
	void OnRep_Enabled();
	void OnRep_IncludeDescendants();
	void OnRep_EdgeOffsetCm();
	void OnRep_TightFootprint();
	void OnRep_OnlyNearGround();
	void OnRep_MaxGroundGapCm();
	void OnRep_FadeStartGapCm();
	void StopExclusion();
	void GatherExclusion();
	GridSampleGrassSceneGraph::FMeshObserver MeshObserver;
	TArray<GridSampleGrassExclusion::FMeshInstance> Meshes;
#if WITH_EDITOR
	TObjectPtr<UGridSampleGrassOutlineComponent> OutlinePreview;
#endif
};
}
