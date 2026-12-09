// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "DataStorage/Handles.h"

namespace verse
{
	class component;
}

namespace UE::InteractiveVisualizers
{
	class IVisualizer;
}

namespace UE::InteractiveVisualizers::Entity
{

/**
 * Visualizer factory provider interface for Entity Components. To be registered through FComponentVisualizerProviderRegistry.
 */
class IComponentVisualizerProvider
{
public:
	virtual ~IComponentVisualizerProvider() = default;

	/** Appends every component this provider handles that ContextObject implies (itself, or its subtree). ContextObject is whatever drives the gather (a selection today; a manual/other-process trigger later). */
	virtual void GatherImpliedComponents(UObject* ContextObject, TArray<verse::component*>& OutComponents) const = 0;

	/** Builds the visualizer for a component this provider handles (keyed by its TEDS row), or null otherwise. */
	virtual TSharedPtr<UE::InteractiveVisualizers::IVisualizer> MakeVisualizer(UE::Editor::DataStorage::RowHandle Row, verse::component& Component) const = 0;

	/** Builds the visualizer kept for the lifetime of the component's row, regardless of selection, or null. */
	virtual TSharedPtr<UE::InteractiveVisualizers::IVisualizer> MakePersistentVisualizer(UE::Editor::DataStorage::RowHandle Row, verse::component& Component) const
	{
		return nullptr;
	}
};

} // namespace UE::InteractiveVisualizers::Entity
