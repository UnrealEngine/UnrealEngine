// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ComponentVisualizers/DecalEntityComponentVisualizer.h"
#include "ComponentVisualizers.h"
#include "DecalEntityComponent.h"
#include "Components/DecalComponent.h"
#include "EntityProxyActor.h"
#include "Editor/UnrealEdEngine.h"
#include "UnrealEdGlobals.h"
#include "PrimitiveDrawingUtils.h"

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
void FDecalEntityComponentVisualizer::DrawVisualization(const UActorComponent* Component, const FSceneView* View, FPrimitiveDrawInterface* PDI)
{
	const UDecalComponent* DecalComponent = Cast<UDecalComponent>(Component);
	if (DecalComponent == nullptr)
	{
		return;
	}

	// Forward the call to the component visualizer type that's registered for that entity component 
	TSharedPtr<FComponentVisualizer> Visualizer = GUnrealEd->FindComponentVisualizer(DecalComponent->GetClass());
	if (!Visualizer.IsValid())
	{
		return;
	}

	// Draw Debug Arrow
	DrawDirectionalArrow(PDI, DecalComponent->GetComponentTransform().ToMatrixNoScale(), FColor(80, 80, 200, 255), 50.0f, 5.0f, SDPG_World);

	// Forward more visualization to UDecalComponent.
	Visualizer->DrawVisualization(DecalComponent, View, PDI);
} 

const UActorComponent* FDecalEntityComponentVisualizer::GetActorComponentForVisualizer(verse::decal_component* Component)
{
	if (Component)
	{
		return Component->GetProxyDecalComponent();
	}
	return nullptr;
}