// Copyright Epic Games, Inc. All Rights Reserved.

#include "ComponentVisualizers/EntityComponentVisualizerProviders.h"

#include "CapsuleLightEntityComponent.h"
#include "ComponentVisualizerProviderRegistry.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/RectLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "ComponentVisualizers/ComponentIconVisualizer.h"
#include "ComponentVisualizers/DecalComponentVisualizer.h"
#include "ComponentVisualizers/LightComponentVisualizer.h"
#include "ComponentVisualizers/VerseComponentVisualizerProvider.h"
#include "DecalEntityComponent.h"
#include "DirectionalLightEntityComponent.h"
#include "Engine/Texture2D.h"
#include "LightEntityComponent.h"
#include "RectLightEntityComponent.h"
#include "SphereLightEntityComponent.h"
#include "SpotLightEntityComponent.h"
#include "TextureCompiler.h"

namespace UE::InteractiveVisualizers::Entity
{
	namespace EntityComponentVisualizerProvidersLocals
	{
		// The proxy actor's light component per type, so the icon matches its sprite.
		const ULightComponentBase* GetProxyLightComponentDefaults(ESceneGraphLightType LightType)
		{
			switch (LightType)
			{
			case ESceneGraphLightType::Directional:
				return GetDefault<UDirectionalLightComponent>();
			case ESceneGraphLightType::Sphere:
			case ESceneGraphLightType::Capsule:
				return GetDefault<UPointLightComponent>();
			case ESceneGraphLightType::Spot:
				return GetDefault<USpotLightComponent>();
			case ESceneGraphLightType::Rect:
				return GetDefault<URectLightComponent>();
			default:
				return nullptr;
			}
		}
	}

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

		virtual TSharedPtr<UE::InteractiveVisualizers::IVisualizer> MakePersistentVisualizer(
			UE::Editor::DataStorage::RowHandle Row, verse::component& Component) const override
		{
			using namespace EntityComponentVisualizerProvidersLocals;

			// Same predicate as the proxy actor sprite.
			const verse::light_component* Light = Cast<verse::light_component>(&Component);
			const ULightComponentBase* LightDefaults = Light ? GetProxyLightComponentDefaults(Light->GetLightType()) : nullptr;
			if (LightDefaults == nullptr || !UE::SceneGraphLights::UsesEditorLightIcon(*LightDefaults))
			{
				return nullptr;
			}

			UTexture2D* Sprite = LightDefaults->GetEditorSprite();

			// A compiling texture reports its placeholder's size.
			FTextureCompilingManager::Get().FinishCompilation({ Sprite });

			// Matches FSpriteSceneProxy: half extents are 0.25 * scale * texture size.
			const float WorldSize = 0.5f * LightDefaults->GetEditorSpriteScale() * FMath::Max(Sprite->GetSizeX(), Sprite->GetSizeY());
			return MakeComponentIconVisualizer(Row, { .IconPath = FSoftObjectPath(Sprite), .WorldSize = WorldSize });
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
