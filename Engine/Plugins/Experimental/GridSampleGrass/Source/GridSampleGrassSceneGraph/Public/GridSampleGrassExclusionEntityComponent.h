// Copyright Epic Games, Inc. All Rights Reserved.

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

#if WITH_EDITOR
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

	void UpdateExclusion();
	void OnRep_Enabled();
	void OnRep_IncludeDescendants();
	void OnRep_EdgeOffsetCm();
	void OnRep_TightFootprint();
	void OnRep_OnlyNearGround();
	void OnRep_MaxGroundGapCm();
	void StopExclusion();
	void GatherExclusion();
	GridSampleGrassSceneGraph::FMeshObserver MeshObserver;
	TArray<GridSampleGrassExclusion::FMeshInstance> Meshes;
};
}
