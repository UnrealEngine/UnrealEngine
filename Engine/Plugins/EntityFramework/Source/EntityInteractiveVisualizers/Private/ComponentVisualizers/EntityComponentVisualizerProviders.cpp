// Copyright Epic Games, Inc. All Rights Reserved.

#include "ComponentVisualizers/EntityComponentVisualizerProviders.h"

#include "CapsuleLightEntityComponent.h"
#include "ComponentVisualizerProviderRegistry.h"
#include "ComponentVisualizers/DecalComponentVisualizer.h"
#include "ComponentVisualizers/LightComponentVisualizer.h"
#include "ComponentVisualizers/VerseComponentVisualizerProvider.h"
#include "DecalEntityComponent.h"
#include "DirectionalLightEntityComponent.h"
#include "LightEntityComponent.h"
#include "RectLightEntityComponent.h"
#include "SphereLightEntityComponent.h"
#include "SpotLightEntityComponent.h"

namespace UE::InteractiveVisualizers::Entity
{
	// Provider for the dedicated light-component visualizers
	class FLightVisualizerProvider final : public TVerseComponentVisualizerProvider<verse::light_component>
	{
	public:
		virtual TSharedPtr<UE::InteractiveVisualizers::IVisualizer> MakeVisualizer(
			UE::Editor::DataStorage::RowHandle Row, verse::component& Component) const override
		{
			if (Cast<verse::spot_light_component>(&Component) != nullptr)
			{
				return MakeShared<FSpotLightComponentVisualizer>(Row);
			}
			if (Cast<verse::capsule_light_component>(&Component) != nullptr)
			{
				return MakeShared<FCapsuleLightComponentVisualizer>(Row);
			}
			if (Cast<verse::sphere_light_component>(&Component) != nullptr)
			{
				return MakeShared<FSphereLightComponentVisualizer>(Row);
			}
			if (Cast<verse::rect_light_component>(&Component) != nullptr)
			{
				return MakeShared<FRectLightComponentVisualizer>(Row);
			}
			if (Cast<verse::directional_light_component>(&Component) != nullptr)
			{
				return MakeShared<FDirectionalLightComponentVisualizer>(Row);
			}
			return nullptr;
		}
	};

	// Provider for the dedicated decal-component visualizer
	class FDecalVisualizerProvider final : public TVerseComponentVisualizerProvider<verse::decal_component>
	{
	public:
		virtual TSharedPtr<UE::InteractiveVisualizers::IVisualizer> MakeVisualizer(
			UE::Editor::DataStorage::RowHandle Row, verse::component& Component) const override
		{
			if (Cast<verse::decal_component>(&Component) != nullptr)
			{
				return MakeShared<FDecalComponentVisualizer>(Row);
			}
			return nullptr;
		}
	};

	// Handles for every provider registered below; released on shutdown.
	static TArray<FComponentVisualizerProviderHandle> GProviderHandles;

	void RegisterEntityComponentVisualizerProviders()
	{
		if (GProviderHandles.Num() > 0)
		{
			return;
		}

		FComponentVisualizerProviderRegistry& Registry = FComponentVisualizerProviderRegistry::Get();
		GProviderHandles.Add(Registry.Register(MakeShared<FLightVisualizerProvider>()));
		GProviderHandles.Add(Registry.Register(MakeShared<FDecalVisualizerProvider>()));
		// Register additional entity component visualizer providers here.
	}

	void UnregisterEntityComponentVisualizerProviders()
	{
		FComponentVisualizerProviderRegistry& Registry = FComponentVisualizerProviderRegistry::Get();
		for (const FComponentVisualizerProviderHandle& Handle : GProviderHandles)
		{
			Registry.Unregister(Handle);
		}
		GProviderHandles.Reset();
	}
} // namespace UE::InteractiveVisualizers::Entity
