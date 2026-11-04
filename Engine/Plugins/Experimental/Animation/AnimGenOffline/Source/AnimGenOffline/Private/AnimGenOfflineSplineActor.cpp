// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimGenOfflineSplineActor.h"

AAnimGenOfflineSplineActor::AAnimGenOfflineSplineActor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
#if WITH_EDITORONLY_DATA
	// Override the parent rail's default. bShowRailVisualization is Transient so it is never saved.
	// Without this the rail-preview meshes reappear each time the spawnable is re-spawned.
	bShowRailVisualization = false;
#endif
}

UCineSplineComponent* AAnimGenOfflineSplineActor::GetSplineComponent() const
{
	return GetCineSplineComponent();
}
