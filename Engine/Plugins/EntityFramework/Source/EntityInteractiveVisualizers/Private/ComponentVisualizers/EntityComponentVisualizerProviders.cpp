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
#include "ParticleSystemEntityComponent.h"
#include "RectLightEntityComponent.h"
#include "SoundComponent.h"
#include "SphereLightEntityComponent.h"
#include "SpotLightEntityComponent.h"
#include "TextDisplayComponent.h"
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

		// Relative scale ANiagaraActor, ADecalActor, ATextRenderActor and USceneComponent give their sprite.
		constexpr float ActorSpriteScale = 0.5f;

		TSharedPtr<UE::InteractiveVisualizers::IVisualizer> MakeSpriteIconVisualizer(
			UE::Editor::DataStorage::RowHandle Row, UTexture2D* Sprite, float SpriteScale, FName SpriteCategory)
		{
			if (Sprite == nullptr)
			{
				return nullptr;
			}

			// A compiling texture reports its placeholder's size.
			FTextureCompilingManager::Get().FinishCompilation({ Sprite });

			// Matches FSpriteSceneProxy: half extents are 0.25 * scale * texture size.
			const float WorldSize = 0.5f * SpriteScale * FMath::Max(Sprite->GetSizeX(), Sprite->GetSizeY());
			return MakeComponentIconVisualizer(
				Row, { .IconPath = FSoftObjectPath(Sprite), .WorldSize = WorldSize, .SpriteCategory = SpriteCategory });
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

			return MakeSpriteIconVisualizer(Row, LightDefaults->GetEditorSprite(), LightDefaults->GetEditorSpriteScale(), TEXT("Lighting"));
		}
	};

	/** Gives ComponentType the editor sprite its actor counterpart shows, in the same Sprites show category. */
	template <typename ComponentType>
	class TSpriteIconProvider : public TVerseComponentVisualizerProvider<ComponentType>
	{
	public:
		TSpriteIconProvider(const TCHAR* InSpritePath, FName InSpriteCategory)
			: SpritePath(InSpritePath)
			, SpriteCategory(InSpriteCategory)
		{
		}

		virtual TSharedPtr<UE::InteractiveVisualizers::IVisualizer> MakeVisualizer(
			UE::Editor::DataStorage::RowHandle Row, verse::component& Component) const override
		{
			return nullptr;
		}

		virtual TSharedPtr<UE::InteractiveVisualizers::IVisualizer> MakePersistentVisualizer(
			UE::Editor::DataStorage::RowHandle Row, verse::component& Component) const override
		{
			using namespace EntityComponentVisualizerProvidersLocals;

			if (Cast<ComponentType>(&Component) == nullptr)
			{
				return nullptr;
			}

			UTexture2D* Sprite = Cast<UTexture2D>(SpritePath.TryLoad());
			ensureMsgf(Sprite != nullptr, TEXT("Component sprite '%s' is not a loadable UTexture2D."), *SpritePath.ToString());
			return MakeSpriteIconVisualizer(Row, Sprite, ActorSpriteScale, SpriteCategory);
		}

	private:
		const FSoftObjectPath SpritePath;
		const FName SpriteCategory;
	};

	// Provider for the dedicated decal-component visualizer
	class FDecalVisualizerProvider final : public TSpriteIconProvider<verse::decal_component>
	{
	public:
		using TSpriteIconProvider<verse::decal_component>::TSpriteIconProvider;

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
		GProviderHandles.Add(Registry.Register(MakeShared<FDecalVisualizerProvider>(
			TEXT("/Engine/EditorResources/S_DecalActorIcon.S_DecalActorIcon"), TEXT("Decals"))));
		GProviderHandles.Add(Registry.Register(MakeShared<TSpriteIconProvider<verse::particle_system_component>>(
			TEXT("/Niagara/Icons/S_ParticleSystem.S_ParticleSystem"), TEXT("Effects"))));
		GProviderHandles.Add(Registry.Register(MakeShared<TSpriteIconProvider<verse::sound_component>>(
			TEXT("/Engine/EditorResources/AudioIcons/S_AudioComponent.S_AudioComponent"), TEXT("Sounds"))));
		GProviderHandles.Add(Registry.Register(MakeShared<TSpriteIconProvider<verse::text_display_component>>(
			TEXT("/Engine/EditorResources/S_TextRenderActorIcon.S_TextRenderActorIcon"), TEXT("Misc"))));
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
