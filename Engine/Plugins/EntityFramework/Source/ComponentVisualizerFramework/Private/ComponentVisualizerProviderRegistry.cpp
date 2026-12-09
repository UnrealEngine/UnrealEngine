// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ComponentVisualizerProviderRegistry.h"

namespace UE::InteractiveVisualizers::Entity
{

FComponentVisualizerProviderRegistry& FComponentVisualizerProviderRegistry::Get()
{
	static FComponentVisualizerProviderRegistry Instance;
	return Instance;
}

FComponentVisualizerProviderHandle FComponentVisualizerProviderRegistry::Register(TSharedRef<IComponentVisualizerProvider> Provider)
{
	if (!ensure(IsInGameThread()))
	{
		return FComponentVisualizerProviderHandle();
	}

	FComponentVisualizerProviderHandle Handle;
	Handle.InternalId = NextHandleId++;

	Providers.Add(FEntry{ Handle, Provider });

	return Handle;
}

void FComponentVisualizerProviderRegistry::Unregister(FComponentVisualizerProviderHandle Handle)
{
	if (!ensure(IsInGameThread()))
	{
		return;
	}

	Providers.RemoveAll([Handle](const FEntry& Entry) { return Entry.Handle == Handle; });
}

void FComponentVisualizerProviderRegistry::GatherImpliedComponents(UObject* ContextObject, TArray<verse::component*>& OutComponents) const
{
	for (const FEntry& Entry : Providers)
	{
		Entry.Provider->GatherImpliedComponents(ContextObject, OutComponents);
	}
}

TSharedPtr<UE::InteractiveVisualizers::IVisualizer> FComponentVisualizerProviderRegistry::MakeVisualizer(
	UE::Editor::DataStorage::RowHandle Row, verse::component& Component) const
{
	for (const FEntry& Entry : Providers)
	{
		if (TSharedPtr<UE::InteractiveVisualizers::IVisualizer> Visualizer = Entry.Provider->MakeVisualizer(Row, Component))
		{
			return Visualizer;
		}
	}

	return nullptr;
}

TSharedPtr<UE::InteractiveVisualizers::IVisualizer> FComponentVisualizerProviderRegistry::MakePersistentVisualizer(
	UE::Editor::DataStorage::RowHandle Row, verse::component& Component) const
{
	for (const FEntry& Entry : Providers)
	{
		if (TSharedPtr<UE::InteractiveVisualizers::IVisualizer> Visualizer = Entry.Provider->MakePersistentVisualizer(Row, Component))
		{
			return Visualizer;
		}
	}

	return nullptr;
}

} // namespace UE::InteractiveVisualizers::Entity
