// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ComponentVisualizer.h"

class UActorComponent;

//~ Visualizer used when proxy actors are used, which forwards the calls to "bridge" visualizers
//~  obtained from UE::SceneGraphEditorUtil::FindBridgeVisualizer. This visualizer is temporary
//~  because actor proxies will be removed. The bridge visualizers are also temporary because
//~  they are based on entity components using actor components under the hood.
class FEntityActorComponentVisualizer : public FComponentVisualizer
{
public:

	FEntityActorComponentVisualizer() {}
	virtual ~FEntityActorComponentVisualizer() = default;

	/** Show this visualizer if the component is directly is selected */
	virtual bool ShouldShowForSelectedSubcomponents(const UActorComponent* Component) override;
	
	/** Draw visualization for the supplied component */
	virtual void DrawVisualization(const UActorComponent* Component, const FSceneView* View, FPrimitiveDrawInterface* PDI) override;
	
	/** Draw HUD on viewport for the supplied component */
	virtual void DrawVisualizationHUD(const UActorComponent* Component, const FViewport* Viewport, const FSceneView* View, FCanvas* Canvas) override;
};
