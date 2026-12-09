// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ComponentVisualizers/EntityComponentVisualizer.h"
#include "ComponentVisualizers/EntityActorComponentVisualizer.h"
#include "ComponentVisualizers/LightEntityComponentVisualizer.h"
#include "ComponentVisualizers/DecalEntityComponentVisualizer.h"
#include "ComponentVisualizer.h"
#include "Editor/UnrealEdEngine.h"
#include "HAL/IConsoleManager.h"
#include "EntityProxyActor.h"
#include "CapsuleLightEntityComponent.h"
#include "SphereLightEntityComponent.h"
#include "SpotLightEntityComponent.h"
#include "RectLightEntityComponent.h"
#include "DirectionalLightEntityComponent.h"
#include "DecalEntityComponent.h"
#include "SceneGraphMassCVarNames.h"
#include "UnrealEdGlobals.h" // GUnrealEd

namespace EntityComponentVisualizerLocals
{
	struct FBridgeVisualizerData
	{
		TSharedPtr<FComponentVisualizer> Visualizer;
		TFunction<const UActorComponent* (verse::component*)> ComponentGetter;
	};

	TMap<FName, FBridgeVisualizerData> EntityComponentVisualizerMap;
}

namespace UE::SceneGraphEditorUtil
{

void RegisterDefaultEntityBridgeVisualizers()
{	
	if (GUnrealEd && UE::SceneGraph::AreEntityProxyActorsEnabled())
	{
		// This proxy component visualizer will forward to the other registered visualizers
		GUnrealEd->RegisterComponentVisualizer(UEntityProxyActorComponent::StaticClass()->GetFName(), MakeShareable(new FEntityActorComponentVisualizer));
	}

	// The following visualizers all rely on the implementation of the components using actor components under the hood
	auto LightComponentGetter = [](verse::component* Component) 
	{ 
		return FLightEntityComponentVisualizer::GetActorComponentForVisualizer(Cast<verse::light_component>(Component));
	};
	TSharedPtr<FComponentVisualizer> LightVisualizer = MakeShared<FLightEntityComponentVisualizer>();

	// Do not register visualizer if EnableITFVisualizer are enabled to avoid double draw
	const IConsoleVariable* const EnableITFVisualizerCVar = IConsoleManager::Get().FindConsoleVariable(UE::SceneGraphConfig::EnableITFVisualizerCVarName);
	const bool bITFVisualizerEnabled = EnableITFVisualizerCVar != nullptr && EnableITFVisualizerCVar->GetBool();
	if (!bITFVisualizerEnabled)
	{
		RegisterEntityComponentBridgeVisualizer(verse::capsule_light_component::StaticClass()->GetFName(), LightVisualizer, LightComponentGetter);
		RegisterEntityComponentBridgeVisualizer(verse::sphere_light_component::StaticClass()->GetFName(), LightVisualizer, LightComponentGetter);
		RegisterEntityComponentBridgeVisualizer(verse::spot_light_component::StaticClass()->GetFName(), LightVisualizer, LightComponentGetter);
		RegisterEntityComponentBridgeVisualizer(verse::rect_light_component::StaticClass()->GetFName(), LightVisualizer, LightComponentGetter);
		RegisterEntityComponentBridgeVisualizer(verse::directional_light_component::StaticClass()->GetFName(), LightVisualizer, LightComponentGetter);
		RegisterEntityComponentBridgeVisualizer(verse::decal_component::StaticClass()->GetFName(), MakeShared<FDecalEntityComponentVisualizer>(),
			[](verse::component* Component) { return FDecalEntityComponentVisualizer::GetActorComponentForVisualizer(Cast<verse::decal_component>(Component)); });
	}
}

void RegisterEntityComponentBridgeVisualizer(FName EntityComponentClassName, TSharedPtr<FComponentVisualizer> BridgeVisualizer,
	TFunction<const UActorComponent* (verse::component*)> BridgeComponentGetter)
{
	if (!ensureAlways(!EntityComponentClassName.IsNone() && BridgeVisualizer && BridgeComponentGetter))
	{
		return;
	}

	EntityComponentVisualizerLocals::EntityComponentVisualizerMap.Add(EntityComponentClassName, { BridgeVisualizer, BridgeComponentGetter });
}

void UnregisterEntityComponentBridgeVisualizer(FName ComponentClassName)
{
	EntityComponentVisualizerLocals::EntityComponentVisualizerMap.Remove(ComponentClassName);
}

TOptional<TPair<TSharedPtr<FComponentVisualizer>, const UActorComponent*>> FindBridgeVisualizer(FName EntityComponentClassName, verse::component* Component)
{
	using namespace EntityComponentVisualizerLocals;

	TOptional<TPair<TSharedPtr<FComponentVisualizer>, const UActorComponent*>> ReturnValue;

	FBridgeVisualizerData* VisualizerData = EntityComponentVisualizerMap.Find(EntityComponentClassName);
	if (VisualizerData && ensure(VisualizerData->Visualizer && VisualizerData->ComponentGetter))
	{
		// A component presenting through Mass has no actor component behind it,
		// so it gets no bridge visualizer rather than a failed lookup.
		if (const UActorComponent* ComponentToUse = VisualizerData->ComponentGetter(Component))
		{
			ReturnValue.Emplace(VisualizerData->Visualizer, ComponentToUse);
		}
	}

	return ReturnValue;
}
}//end UE::SceneGraphEditorUtil