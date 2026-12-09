// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ComponentVisualizers/EntityActorComponentVisualizer.h"
#include "ComponentVisualizers/EntityComponentVisualizer.h"
#include "EntityProxyActor.h"

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
bool FEntityActorComponentVisualizer::ShouldShowForSelectedSubcomponents(const UActorComponent* Component)
{
	if (const UEntityProxyActorComponent* EntityActorComponent = Cast<UEntityProxyActorComponent>(Component))
	{
		if (TObjectPtr<verse::component> EntityComponent = EntityActorComponent->GetEntityComponent())
		{
			UClass* CurrentClass = EntityComponent->GetClass();
			while (CurrentClass)
			{
				TOptional<TPair<TSharedPtr<FComponentVisualizer>, const UActorComponent*>> VisualizerData = UE::SceneGraphEditorUtil::FindBridgeVisualizer(
					CurrentClass->GetFName(), EntityComponent);
				if (VisualizerData && VisualizerData->Key && VisualizerData->Value)
				{
					return VisualizerData->Key->ShouldShowForSelectedSubcomponents(VisualizerData->Value);
				}
				CurrentClass = CurrentClass->GetSuperClass();
			}
		}		
	}

	return FComponentVisualizer::ShouldShowForSelectedSubcomponents(Component);
}

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
void FEntityActorComponentVisualizer::DrawVisualization(const UActorComponent* Component, const FSceneView* View, FPrimitiveDrawInterface* PDI)
{
	if (const UEntityProxyActorComponent* EntityActorComponent = Cast<UEntityProxyActorComponent>(Component))
	{
		if (TObjectPtr<verse::component> EntityComponent = EntityActorComponent->GetEntityComponent())
		{
			UClass* CurrentClass = EntityComponent->GetClass();
			while (CurrentClass)
			{
				TOptional<TPair<TSharedPtr<FComponentVisualizer>, const UActorComponent*>> VisualizerData = UE::SceneGraphEditorUtil::FindBridgeVisualizer(
					CurrentClass->GetFName(), EntityComponent);
				if (VisualizerData && VisualizerData->Key && VisualizerData->Value)
				{
					return VisualizerData->Key->DrawVisualization(VisualizerData->Value, View, PDI);
				}
				CurrentClass = CurrentClass->GetSuperClass();
			}
		}
	}

	FComponentVisualizer::DrawVisualization(Component, View, PDI);
}

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
void FEntityActorComponentVisualizer::DrawVisualizationHUD(const UActorComponent* Component, const FViewport* Viewport, const FSceneView* View, FCanvas* Canvas)
{
	if (const UEntityProxyActorComponent* EntityActorComponent = Cast<UEntityProxyActorComponent>(Component))
	{
		if (TObjectPtr<verse::component> EntityComponent = EntityActorComponent->GetEntityComponent())
		{
			UClass* CurrentClass = EntityComponent->GetClass();
			while (CurrentClass)
			{
				TOptional<TPair<TSharedPtr<FComponentVisualizer>, const UActorComponent*>> VisualizerData = UE::SceneGraphEditorUtil::FindBridgeVisualizer(
					CurrentClass->GetFName(), EntityComponent);
				if (VisualizerData && VisualizerData->Key && VisualizerData->Value)
				{
					return VisualizerData->Key->DrawVisualizationHUD(VisualizerData->Value, Viewport, View, Canvas);
				}
				CurrentClass = CurrentClass->GetSuperClass();
			}
		}
	}

	FComponentVisualizer::DrawVisualizationHUD(Component, Viewport, View, Canvas);
}
