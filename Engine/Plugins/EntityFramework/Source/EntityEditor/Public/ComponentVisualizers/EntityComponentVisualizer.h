// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Optional.h"
#include "Templates/SharedPointerFwd.h"

class FName;
class FComponentVisualizer;
class UActorComponent;
namespace verse
{
	class component;
}

namespace UE::SceneGraphEditorUtil
{
	void RegisterDefaultEntityBridgeVisualizers();

	/** Register an actor component visualizer to draw visualizations for entity components that use bridge/hack actor components under the hood */
	ENTITYEDITOR_API void RegisterEntityComponentBridgeVisualizer(FName EntityComponentClassName, TSharedPtr<FComponentVisualizer> BridgeVisualizer,
		TFunction<const UActorComponent*(verse::component*)> BridgeComponentGetter);

	/** Unregister the actor component visualizer registered to draw visualizations for entity components that use bridge/hack actor components under the hood */
	ENTITYEDITOR_API void UnregisterEntityComponentBridgeVisualizer(FName ComponentClassName);

	/** Find an actor component visualizer used to visualize an entity component that uses a bridge/hack actor component under the hood */
	ENTITYEDITOR_API TOptional<TPair<TSharedPtr<FComponentVisualizer>, const UActorComponent*>> FindBridgeVisualizer(
		FName EntityComponentClassName, verse::component* Component);
}