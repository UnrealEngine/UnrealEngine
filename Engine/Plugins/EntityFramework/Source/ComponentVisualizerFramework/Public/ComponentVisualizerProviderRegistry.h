// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "DataStorage/Handles.h"
#include "IComponentVisualizerProvider.h"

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

struct FComponentVisualizerProviderHandle
{
	bool IsValid() const { return InternalId != INDEX_NONE; }
	void Reset() { InternalId = INDEX_NONE; }
	bool operator==(const FComponentVisualizerProviderHandle& Other) const { return InternalId == Other.InternalId; }

private:
	friend class FComponentVisualizerProviderRegistry;
	int32 InternalId = INDEX_NONE;
};

/**
 * Registry of IComponentVisualizerProviders. The component visualizer factory consults it at
 * runtime. Can be registered from any module, on the game thread.
 */
class FComponentVisualizerProviderRegistry
{
public:
	COMPONENTVISUALIZERFRAMEWORK_API static FComponentVisualizerProviderRegistry& Get();


	COMPONENTVISUALIZERFRAMEWORK_API FComponentVisualizerProviderHandle Register(TSharedRef<IComponentVisualizerProvider> Provider);
	COMPONENTVISUALIZERFRAMEWORK_API void Unregister(FComponentVisualizerProviderHandle Handle);

	/** Appends the components implied by ContextObject across all providers. */
	COMPONENTVISUALIZERFRAMEWORK_API void GatherImpliedComponents(UObject* ContextObject, TArray<verse::component*>& OutComponents) const;

	/** Returns the first non-null visualizer any provider builds for Component, or null. */
	COMPONENTVISUALIZERFRAMEWORK_API TSharedPtr<UE::InteractiveVisualizers::IVisualizer> MakeVisualizer(
		UE::Editor::DataStorage::RowHandle Row, verse::component& Component) const;

	/** Returns the first non-null persistent visualizer any provider builds for Component, or null. */
	COMPONENTVISUALIZERFRAMEWORK_API TSharedPtr<UE::InteractiveVisualizers::IVisualizer> MakePersistentVisualizer(
		UE::Editor::DataStorage::RowHandle Row, verse::component& Component) const;

private:
	struct FEntry
	{
		FComponentVisualizerProviderHandle Handle;
		TSharedRef<IComponentVisualizerProvider> Provider;
	};

	TArray<FEntry> Providers;
	int32 NextHandleId = 0;
};

} // namespace UE::InteractiveVisualizers::Entity
