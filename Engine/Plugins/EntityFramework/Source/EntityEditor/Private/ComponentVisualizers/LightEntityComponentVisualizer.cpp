// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ComponentVisualizers/LightEntityComponentVisualizer.h"
#include "ComponentVisualizers.h"
#include "Components/LightComponent.h"
#include "LightEntityComponent.h"
#include "EntityProxyActor.h"
#include "Editor/UnrealEdEngine.h"
#include "UnrealEdGlobals.h"

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
void FLightEntityComponentVisualizer::DrawVisualization(const UActorComponent* Component, const FSceneView* View, FPrimitiveDrawInterface* PDI)
{
	const ULightComponent* LightComponent = Cast<ULightComponent>(Component);
	if (LightComponent == nullptr)
	{
		return;
	}

	// Forward the call to the component visualizer type that's registered for that entity component 
	TSharedPtr<FComponentVisualizer> Visualizer = GUnrealEd->FindComponentVisualizer(LightComponent->GetClass());
	if (!Visualizer.IsValid())
	{
		return;
	}

	Visualizer->DrawVisualization(LightComponent, View, PDI);
}

const UActorComponent* FLightEntityComponentVisualizer::GetActorComponentForVisualizer(verse::light_component* Component)
{
	// Null for a light presenting through Mass, which has no proxy actor to visualize, and for one not in the scene.
	return Component ? Component->GetProxyLightComponent() : nullptr;
}