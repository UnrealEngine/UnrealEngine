// Copyright Epic Games, Inc. All Rights Reserved.

#include "LightEntityComponent.h"

#include "Assets/AssetTypes.h"
#include "Colors/VerseColor.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/LightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/RectLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Engine/Level.h"
#include "Engine/Texture.h"
#include "Engine/TextureLightProfile.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityMassHelper.h"
#include "ExecutionEngine.h"
#include "ExecutionManager.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Light/MassEngineLightFragments.h"
#include "LightProxyActor.h"
#include "Logging/MessageLog.h"
#include "MassEngineTypes.h"
#include "Materials/MaterialInterface.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Misc/NotNull.h"
#include "SceneGraphMassCVarNames.h"
#include "SceneGraphMassEditorPresentation.h"
#include "Sprite/MassEngineSpriteFragments.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/StructView.h"
#include "TransformEntityComponent.h"
#include "UObject/Class.h"
#include "UObject/PropertyPortFlags.h"
#include "VerseVM/VVMNames.h"

#include "SceneGraph.light_component.gen.ipp"

#define LOCTEXT_NAMESPACE "light_component"

DEFINE_LOG_CATEGORY_STATIC(LogLightEntity, Log, All);

namespace UE::SceneGraphConfig
{
	static bool bMassLightsRenderingEnabled = true;

	static FAutoConsoleVariableRef CVarMassLightsRenderingEnabled(
		MassLightsRenderingEnabledCVarName, bMassLightsRenderingEnabled,
		TEXT("Present SceneGraph local lights (sphere, capsule, spot, rect) through Mass light entities instead of proxy actors. ")
		TEXT("Applies to lights initialized after the change, in game and editor worlds."));
} // UE::SceneGraphConfig

namespace UE::SceneGraphLights
{

#if WITH_EDITOR

	// Read only: lights read it on creation.
	static bool bUseEditorLightIcon = true;
	static FAutoConsoleVariableRef CVarUseEditorLightIcon(
		TEXT("Editor.ITFVisualizer.EnableLightPersistentVisualizers"),
		bUseEditorLightIcon,
		TEXT("If true, verse light components show an editor icon instead of a sprite.\n"),
		ECVF_ReadOnly);

	bool UsesEditorLightIcon(const ULightComponentBase& LightComponent)
	{
		if (!bUseEditorLightIcon || LightComponent.GetEditorSprite() == nullptr)
		{
			return false;
		}

		// Defined in UnrealEd, which this runtime module cannot link.
		const IConsoleVariable* EnableITFVisualizerCVar = IConsoleManager::Get().FindConsoleVariable(UE::SceneGraphConfig::EnableITFVisualizerCVarName);
		return EnableITFVisualizerCVar != nullptr && EnableITFVisualizerCVar->GetBool();
	}

	/**
	 * The category the editor's per-view sprite visibility toggles use for lights,
	 * matching ULightComponentBase::OnRegister.
	 */
	static const FName SpriteCategory(TEXT("Lighting"));

	/**
	 * The light component class presenting one SceneGraph light type,
	 * whose class default object owns that type's editor icon.
	 */
	static const ULightComponentBase* GetLightComponentClassDefaults(const ESceneGraphLightType LightType)
	{
		switch (LightType)
		{
		case ESceneGraphLightType::Sphere:
		case ESceneGraphLightType::Capsule:
			return GetDefault<UPointLightComponent>();
		case ESceneGraphLightType::Spot:
			return GetDefault<USpotLightComponent>();
		case ESceneGraphLightType::Rect:
			return GetDefault<URectLightComponent>();
		case ESceneGraphLightType::Directional:
			return GetDefault<UDirectionalLightComponent>();
		default:
			return nullptr;
		}
	}

	bool UsesEditorLightIcon(const ESceneGraphLightType LightType)
	{
		const ULightComponentBase* LightComponentDefaults = GetLightComponentClassDefaults(LightType);
		return LightComponentDefaults != nullptr && UsesEditorLightIcon(*LightComponentDefaults);
	}

#endif // WITH_EDITOR

} // UE::SceneGraphLights


namespace verse
{
	LIGHT_COMPONENT_IMPL();

	/** The fragments and the const shared assets as last handed to Mass. */
	struct light_component::FPublishedLightFragments
	{
		FMassLightFragment Light;
		FMassLightRadianceFragment Radiance;
		FMassLightInfluenceFragment Influence;
		FMassLightAssetsFragment Assets;
#if WITH_EDITOR
		/**
		 * The sprite's editor visualization state as last published, so a setter that owns one flag republishes the whole fragment.
		 */
		FMassEditorSpriteVisualizationFragment EditorVisualization;
#endif // WITH_EDITOR
	};

	light_component::light_component() = default;
	light_component::~light_component() = default;

	bool light_component::ShouldPresentThroughMass() const
	{
		// EMassLightType has no directional entry: a directional light is a single-instance scene feature, not a per-entity one.
		if (!UE::SceneGraphConfig::bMassLightsRenderingEnabled || GetLightType() == ESceneGraphLightType::Directional || !UE::SceneGraphAPI::Mass::IsMassEnabled())
		{
			return false;
		}

		// A level-loaded entity initializes before AddedToScene assigns its world, so fall back to its level.
		// OwningWorld, not the outer: a streamed sublevel is outered to its own package world, which has no net driver.
		const UWorld* World = GetWorld();
		if (!World)
		{
			if (const ULevel* Level = GetTypedOuter<ULevel>())
			{
				World = Level->OwningWorld ? Level->OwningWorld.Get() : Level->GetTypedOuter<UWorld>();
			}
		}

		// A dedicated server has no scene to light.
		// The level editor world does present through Mass:
		// the light publishes an editor sprite carrying its entity hit proxy, so it stays selectable without a proxy actor.
		// Not IsEditorWorld, which also covers asset editor preview worlds.
		// Those keep the proxy actor.
		return World && (World->IsGameWorld() || World->WorldType == EWorldType::Editor) && World->GetNetMode() != NM_DedicatedServer;
	}

	void light_component::OnInitializedInternal()
	{
		Super::OnInitializedInternal();

		TransformComponent = UE::SceneGraphAPI::GetOrCreateComponentByType<transform_component>(Entity);
		checkf(TransformComponent.IsValid(), TEXT("This light component is expecting a transform component"));

		bPresentsThroughMass = ShouldPresentThroughMass();
		if (bPresentsThroughMass)
		{
			// Publishing before the entity is built folds the fragments into its creation instead of a later archetype move.
			// The assets are resolved now, ahead of scene entry, so this first publish already carries them.
			LoadPresentationAssets();
			PublishedLightFragments = MakeUnique<FPublishedLightFragments>();
			FPublishedLightFragments& Fragments = *PublishedLightFragments;
			FillLightFragments(Fragments.Light, Fragments.Radiance, Fragments.Influence, Fragments.Assets);
			UE::SceneGraphAPI::Mass::AddFragmentInstances(GetEntityChecked(), Fragments.Light, Fragments.Radiance, Fragments.Influence);
			UE::SceneGraphAPI::Mass::AddConstFragmentToShare(GetEntityChecked(), FInstancedStruct::Make(Fragments.Assets));
#if WITH_EDITOR
			PublishEditorFragments();
#endif // WITH_EDITOR
		}
	}

	void light_component::OnUninitializingInternal()
	{
		PublishedLightFragments.Reset();
		bPresentsThroughMass = false;
		TransformComponent.Reset();

		Super::OnUninitializingInternal();
	}

	void light_component::OnAddedToSceneInternal()
	{
		Super::OnAddedToSceneInternal();

		if (bPresentsThroughMass)
		{
			// The fragments were published at initialization, and the SceneGraph transform flush writes FTransformFragment.
			// Disabling SceneGraph.CreateMassEntity in between leaves the light with neither fragments nor a proxy actor.
			ensureMsgf(UE::SceneGraphAPI::Mass::IsMassEnabled()
				, TEXT("SceneGraph.CreateMassEntity was disabled after light '%s' chose its Mass presentation")
				, *GetPathName());
			return;
		}

		// Consumes the finalized entity transform right after the TransformComputation graph.
		FUpdateDependencies Deps;
		Deps.SignaledBy.Add(TransformComponent->GetTransformChangedConnector());
		UpdateTransformConnector = UWorldExecutionSubsystem::GetPrePhysicsTransformUpdatedOrGlobal(GetWorld()).RegisterObject(this, &ThisClass::UpdateTransform, Deps);

		LoadPresentationAssets();
		SpawnLightProxy();
		PushValuesToLightComponent();
	}

	void light_component::OnRemovingFromSceneInternal()
	{
		if (UpdateTransformConnector.IsConnected())
		{
			FExecutionManager::Get().Unregister(UpdateTransformConnector);
		}

		if (bPresentsThroughMass)
		{
			// Serves the component-only removal, where the entity stays.
			// Stripping the authored fragments dispatches the strip observer, and the destroy observer releases the proxy when the render-state fragment removal flushes.
			// When the whole entity leaves, entity::RemovingFromScene has already marked its Mass entity pending destroy, so this call is a no-op.
			// DestroyMassEntity then releases the proxy.
			if (entity* OwningEntity = GetEntity())
			{
				// Only what this component owns.
				// The typed element fragment is the entity's and stays: a mesh on the same entity carries its hit proxy through it too.
				UE::SceneGraphAPI::Mass::RemoveElements(OwningEntity,
					{ FMassLightFragment::StaticStruct()
					, FMassLightRadianceFragment::StaticStruct()
					, FMassLightInfluenceFragment::StaticStruct()
					, FMassLightAssetsFragment::StaticStruct()
#if WITH_EDITOR
					, FMassEditorSpriteFragment::StaticStruct()
					, FMassEditorSpriteVisualizationFragment::StaticStruct()
#endif // WITH_EDITOR
					});
			}
			// A setter arriving before the entity leaves the scene must not republish onto the stripped entity.
			PublishedLightFragments.Reset();
		}
		else if (IsValid(LightProxy))
		{
			GetWorldChecked()->DestroyActor(LightProxy);
		}
		LightProxy = nullptr;

#if WITH_EDITOR
		if (SelectedCorrespondingActor && SelectedCorrespondingActor->IsUnreachable())
		{
			SelectedCorrespondingActor = nullptr;
		}
#endif	// WITH_EDITOR

		Super::OnRemovingFromSceneInternal();
	}

	void light_component::SpawnLightProxy()
	{
		check(!LightProxy);

		FActorSpawnParameters SpawnParameters;
		// Keeps the proxy out of undo/redo.
		SpawnParameters.ObjectFlags = RF_Transient;
#if WITH_EDITOR
		SpawnParameters.bHideFromSceneOutliner = true;
		SpawnParameters.bTemporaryEditorActor = true;
#endif // WITH_EDITOR

		LightProxy = GetWorldChecked()->SpawnActor<ALightProxyActor>(ALightProxyActor::GetProxyActorClass(GetLightType()), SpawnParameters);
		ULightComponent* ProxyLightComponent = GetProxyLightComponent_Mutable();
		if (!ProxyLightComponent)
		{
			UE_LOGF(LogLightEntity, Error, "Light proxy actor for %ls failed to spawn", *GetFName().ToString());
			return;
		}

		ProxyLightComponent->SetCastShadows(_CastShadows.Get());
		ProxyLightComponent->SetLightColor(Colors::ToFColor(_ColorFilter.Get()));
		ProxyLightComponent->SetSpecularScale(static_cast<float>(_SpecularScale.Get()));
		ProxyLightComponent->SetDiffuseScale(static_cast<float>(_DiffuseScale.Get()));
		ProxyLightComponent->SetVisibility(Enabled.Get());

		ProxyLightComponent->SetLightingChannels(EnableLightingChannel0.Get(), EnableLightingChannel1.Get(), EnableLightingChannel2.Get());
		ProxyLightComponent->SetAffectGlobalIllumination(AffectGlobalIllumination.Get());
		ProxyLightComponent->SetIndirectLightingIntensity(static_cast<float>(IndirectLightingIntensity.Get()));
		ProxyLightComponent->SetVolumetricScatteringIntensity(static_cast<float>(VolumetricScatteringIntensity.Get()));
		ProxyLightComponent->SetCastVolumetricShadow(CastVolumetricShadow.Get());
		ProxyLightComponent->SetEnableLightShaftBloom(EnableLightShaftBloom.Get());
		ProxyLightComponent->SetBloomScale(static_cast<float>(BloomScale.Get()));
		ProxyLightComponent->SetBloomThreshold(static_cast<float>(BloomThreshold.Get()));
		ProxyLightComponent->SetBloomMaxBrightness(static_cast<float>(BloomMaxBrightness.Get()));
		ProxyLightComponent->SetBloomTint(Colors::ToFColor(BloomTint.Get()));

		ProxyLightComponent->SetLightFunctionMaterial(GetLoadedLightFunctionMaterial());
		ProxyLightComponent->SetLightFunctionScale(VerseSpatialMath::ToScalarFVector(LightFunctionScale.Get()));
		ProxyLightComponent->SetLightFunctionFadeDistance(static_cast<float>(LightFunctionFadeDistance.Get()));
		ProxyLightComponent->SetLightFunctionDisabledBrightness(static_cast<float>(LightFunctionDisabledBrightness.Get()));

		ProxyLightComponent->SetIESTexture(GetLoadedIESProfileTexture());
		ProxyLightComponent->SetUseIESBrightness(UseIESIntensity.Get());
		ProxyLightComponent->SetIESBrightnessScale(static_cast<float>(IESIntensityScale.Get()));

		LightProxy->SetActorTransform(TransformComponent->GetGlobalFTransform());
#if WITH_EDITOR
		LightProxy->SetSelectionEntity(GetEntity());
		// A re-added light spawns a fresh proxy, which must come back as the light left.
		LightProxy->SetIsTemporarilyHiddenInEditor(bHiddenInEditor);
		LightProxy->SetRenderSelected(bRenderAsSelected);
#endif // WITH_EDITOR
	}

	void light_component::FillLightFragments(FMassLightFragment& OutLight, FMassLightRadianceFragment& OutRadiance, FMassLightInfluenceFragment& OutInfluence
		, FMassLightAssetsFragment& OutAssets) const
	{
		// Enabled folds into bAffectsWorld: a disabled light keeps its fragments and never reaches the scene.
		// So does the editor's hidden state, which on the actor path hides the proxy actor's light component.
		OutLight.bAffectsWorld = Enabled.Get();
#if WITH_EDITORONLY_DATA
		OutLight.bAffectsWorld &= !bHiddenInEditor;
#endif // WITH_EDITORONLY_DATA
		OutLight.bCastDynamicShadow = _CastShadows.Get();
		OutLight.bCastVolumetricShadow = CastVolumetricShadow.Get();
		OutLight.bAffectGlobalIllumination = AffectGlobalIllumination.Get();
		OutLight.LightingChannels.bChannel0 = EnableLightingChannel0.Get();
		OutLight.LightingChannels.bChannel1 = EnableLightingChannel1.Get();
		OutLight.LightingChannels.bChannel2 = EnableLightingChannel2.Get();
		OutLight.bUseIESBrightness = UseIESIntensity.Get();
		OutLight.IESBrightnessScale = static_cast<float>(IESIntensityScale.Get());
		OutLight.LightFunctionScale = VerseSpatialMath::ToScalarFVector(LightFunctionScale.Get());
		OutLight.LightFunctionFadeDistance = static_cast<float>(LightFunctionFadeDistance.Get());
		OutLight.LightFunctionDisabledBrightness = static_cast<float>(LightFunctionDisabledBrightness.Get());
		OutLight.bEnableLightShaftBloom = EnableLightShaftBloom.Get();
		OutLight.BloomScale = static_cast<float>(BloomScale.Get());
		OutLight.BloomThreshold = static_cast<float>(BloomThreshold.Get());
		OutLight.BloomMaxBrightness = static_cast<float>(BloomMaxBrightness.Get());
		OutLight.BloomTint = Colors::ToFColor(BloomTint.Get());

		// The same sRGB to linear conversion ULightComponent::SetLightColor applies on the actor path.
		OutRadiance.LightColor = FLinearColor(Colors::ToFColor(_ColorFilter.Get()));
		OutRadiance.IntensityUnits = LocalLightIntensityUnits;
		OutRadiance.IndirectLightingScale = static_cast<float>(IndirectLightingIntensity.Get());
		OutRadiance.VolumetricScatteringIntensity = static_cast<float>(VolumetricScatteringIntensity.Get());
		OutRadiance.SpecularScale = static_cast<float>(_SpecularScale.Get());
		OutRadiance.DiffuseScale = static_cast<float>(_DiffuseScale.Get());

		OutAssets.IESTexture = GetLoadedIESProfileTexture();
		OutAssets.LightFunctionMaterial = GetLoadedLightFunctionMaterial();
	}

	void light_component::PublishLightFragments()
	{
		if (!PublishedLightFragments)
		{
			return;
		}

		FPublishedLightFragments Fragments;
		FillLightFragments(Fragments.Light, Fragments.Radiance, Fragments.Influence, Fragments.Assets);

		// Unchanged values stop here, as ULightComponent's setters stop them on the actor path.
		// The cold fragment is compared through reflection (FLightingChannels has no equality); the three the flicker path touches compare memberwise.
		const bool bLightChanged = !FMassLightFragment::StaticStruct()->CompareScriptStruct(&PublishedLightFragments->Light, &Fragments.Light, PPF_None);
		const bool bRadianceChanged = PublishedLightFragments->Radiance != Fragments.Radiance;
		const bool bInfluenceChanged = PublishedLightFragments->Influence != Fragments.Influence;
		const bool bAssetsChanged = PublishedLightFragments->Assets != Fragments.Assets;
		// Anything but a radiance-only change rebuilds the scene proxy.
		const bool bNonRadianceChanged = bLightChanged || bInfluenceChanged || bAssetsChanged;
		if (!bRadianceChanged && !bNonRadianceChanged)
		{
			return;
		}

		// Only the fragments that changed travel: a flickering light rewrites its radiance every frame and must not drag the cold fragments along.
		TArray<FConstStructView, TInlineAllocator<3>> ChangedFragments;
		if (bLightChanged)
		{
			ChangedFragments.Add(FConstStructView::Make(Fragments.Light));
		}
		if (bRadianceChanged)
		{
			ChangedFragments.Add(FConstStructView::Make(Fragments.Radiance));
		}
		if (bInfluenceChanged)
		{
			ChangedFragments.Add(FConstStructView::Make(Fragments.Influence));
		}
		if (!ChangedFragments.IsEmpty())
		{
			UE::SceneGraphAPI::Mass::AddFragmentInstances(GetEntityChecked(), ChangedFragments);
		}
		if (bAssetsChanged)
		{
			// A const shared fragment is swapped for the interned value of the new set rather than written in place.
			UE::SceneGraphAPI::Mass::SwapConstFragmentToShare(GetEntityChecked(), FInstancedStruct::Make(Fragments.Assets));
		}
#if WITH_EDITOR
		// The sprite's state is not part of this publish; the setters that own it republish it on their own.
		Fragments.EditorVisualization = PublishedLightFragments->EditorVisualization;
#endif // WITH_EDITOR
		*PublishedLightFragments = MoveTemp(Fragments);

		// A radiance-only change updates the live scene proxy in place, like ULightComponent::SetIntensity does; anything else rebuilds it.
		// Before scene entry the entity has no Mass state to signal, and its creation consumes the fragments as just published.
		if (IsInScene().IsSet())
		{
			const FName Signal = bNonRadianceChanged ? UE::Mass::Signals::LightRenderStateInvalidated : UE::Mass::Signals::LightDynamicPropertyChanged;
			UE::SceneGraphAPI::Mass::Signal(GetEntityChecked(), Signal);
		}
	}

	void light_component::LoadPresentationAssets() const
	{
		if (const TOptional<TNonNullPtr<verse::material>>& LightFunctionMaterialValue = LightFunctionMaterial.Get(); LightFunctionMaterialValue.IsSet())
		{
			LightFunctionMaterialValue.GetValue().Get()->Get(/*bLoadIfNotFound*/ true);
		}
		if (const TOptional<TNonNullPtr<verse::texture>>& IESProfileTextureValue = IESProfileTexture.Get(); IESProfileTextureValue.IsSet())
		{
			IESProfileTextureValue.GetValue().Get()->Get(/*bLoadIfNotFound*/ true);
		}
	}

	UMaterialInterface* light_component::GetLoadedLightFunctionMaterial() const
	{
		const TOptional<TNonNullPtr<verse::material>>& LightFunctionMaterialValue = LightFunctionMaterial.Get();
		if (LightFunctionMaterialValue.IsSet() && LightFunctionMaterialValue.GetValue().Get()->Get(/*bLoadIfNotFound*/ false) != nullptr)
		{
			return LightFunctionMaterialValue.GetValue().Get()->GetMaterialInterface();
		}
		return nullptr;
	}

	UTextureLightProfile* light_component::GetLoadedIESProfileTexture() const
	{
		const TOptional<TNonNullPtr<verse::texture>>& IESProfileTextureValue = IESProfileTexture.Get();
		return IESProfileTextureValue.IsSet() ? Cast<UTextureLightProfile>(IESProfileTextureValue.GetValue().Get()->Get(/*bLoadIfNotFound*/ false)) : nullptr;
	}

	//------------------------------------------------------------------------------------------------
	// CastShadows
	bool light_component::GetCastShadows(Eaccessor)
	{
		return _CastShadows.Get();
	}

	void light_component::SetCastShadows(Eaccessor, bool bInCastShadows)
	{
		_CastShadows.Set(bInCastShadows, this);
		UpdateCastShadows();
	}

	void light_component::OnRep__CastShadows()
	{
		UpdateCastShadows();
	}

	void light_component::UpdateCastShadows()
	{
		PushLightChange([this](TNotNull<ULightComponent*> ProxyLight)
		{
			ProxyLight->SetCastShadows(_CastShadows.Get());
		});
	}

	//------------------------------------------------------------------------------------------------
	// SpecularScale
	double light_component::GetSpecularScale(Eaccessor)
	{
		return _SpecularScale.Get();
	}

	void light_component::SetSpecularScale(Eaccessor, double InSpecularScale)
	{
		_SpecularScale.Set(InSpecularScale, this);
		UpdateSpecularScale();
	}

	void light_component::OnRep__SpecularScale()
	{
		UpdateSpecularScale();
	}

	void light_component::UpdateSpecularScale()
	{
		PushLightChange([this](TNotNull<ULightComponent*> ProxyLight)
		{
			ProxyLight->SetSpecularScale(static_cast<float>(_SpecularScale.Get()));
		});
	}

	//------------------------------------------------------------------------------------------------
	// DiffuseScale
	double light_component::GetDiffuseScale(Eaccessor)
	{
		return _DiffuseScale.Get();
	}

	void light_component::SetDiffuseScale(Eaccessor, double InDiffuseScale)
	{
		_DiffuseScale.Set(InDiffuseScale, this);
		UpdateDiffuseScale();
	}

	void light_component::OnRep__DiffuseScale()
	{
		UpdateDiffuseScale();
	}

	void light_component::UpdateDiffuseScale()
	{
		PushLightChange([this](TNotNull<ULightComponent*> ProxyLight)
		{
			ProxyLight->SetDiffuseScale(static_cast<float>(_DiffuseScale.Get()));
		});
	}

	//------------------------------------------------------------------------------------------------
	// ColorFilter
	void light_component::GetColorFilter(Eaccessor, verse::color& ColorFilterOut)
	{
		ColorFilterOut = _ColorFilter.Get();
	}

	void light_component::SetColorFilter(Eaccessor, verse::color const& InColorFilter)
	{
		_ColorFilter.Set(InColorFilter, this);
		UpdateColorFilter();
	}

	void light_component::OnRep__ColorFilter()
	{
		UpdateColorFilter();
	}

	void light_component::UpdateColorFilter()
	{
		PushLightChange([this](TNotNull<ULightComponent*> ProxyLight)
		{
			ProxyLight->SetLightColor(Colors::ToFColor(_ColorFilter.Get()));
		});
	}

	//------------------------------------------------------------------------------------------------
	// Enabled
	void light_component::Enable()
	{
		Enabled = true;
		UpdateEnabled();
	}

	void light_component::Disable()
	{
		Enabled = false;
		UpdateEnabled();
	}

	TOptional<EVerseTrue> light_component::IsEnabled()
	{
		return (Enabled.Get() && IsInScene()) ? TOptional<EVerseTrue>{EVerseTrue::Value} : TOptional<EVerseTrue>{};
	}

	void light_component::OnRep_Enabled()
	{
		UpdateEnabled();
	}

	void light_component::UpdateEnabled()
	{
		PushLightChange([this](TNotNull<ULightComponent*> ProxyLight)
		{
			ProxyLight->SetVisibility(Enabled.Get());
		});
	}

	const ULightComponent* light_component::GetProxyLightComponent() const
	{
		return GetProxyLightComponent_Mutable();
	}

	ULightComponent* light_component::GetProxyLightComponent_Mutable() const
	{
		return LightProxy ? LightProxy->GetLightComponent() : nullptr;
	}

#if WITH_EDITOR

	void light_component::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
	{
		Super::PostEditChangeProperty(PropertyChangedEvent);

		const FString PropertyName = Verse::Names::Private::UnmangleCasedName(PropertyChangedEvent.GetPropertyName());
		if (PropertyName == GET_MEMBER_NAME_STRING_VIEW_CHECKED(light_component, IESProfileTexture))
		{
			if (IESProfileTexture.Get().IsSet())
			{
				// IESProfileTexture only accepts UTextureLightProfile assets
				UTexture* UnrealIESProfileTexture = IESProfileTexture.Get().GetValue().Get()->Get<UTexture>();
				if (IsValid(UnrealIESProfileTexture) && UnrealIESProfileTexture->IsA<UTextureLightProfile>() == false)
				{
					FMessageLog("MapCheck")
						.Message(EMessageSeverity::Error, LOCTEXT("Texture_MustBeLightProfile", "Only light profile textures may be used with IES light settings"))
						->SetIdentifier(*GetPathName());
					FMessageLog("MapCheck").Open(EMessageSeverity::Error);

					const TOptional<TNonNullPtr<verse::texture>> NullTexture;
					IESProfileTexture.Init(NullTexture, this);
				}
			}
			LoadPresentationAssets();
			UpdateIESProfileTexture();
		}
		else if (PropertyName == GET_MEMBER_NAME_STRING_VIEW_CHECKED(light_component, LightFunctionMaterial))
		{
			LoadPresentationAssets();
			UpdateLightFunctionMaterial();
		}
	}

	void light_component::PublishEditorFragments()
	{
		checkf(PublishedLightFragments, TEXT("The Mass initialization publish allocates the published fragments before calling this"));

		// The handle the sprite's hit proxy carries, so clicking the icon selects this entity.
		// Published even without the sprite, since a mesh on the same entity carries its hit proxy through it.
		UE::SceneGraphMass::EditorPresentation::PublishTypedElement(GetEntityChecked());

		// The editor draws its own light icon, so the Mass sprite would be a second one.
		if (UE::SceneGraphLights::UsesEditorLightIcon(GetLightType()))
		{
			return;
		}

		// The icon itself: fixed per light class, so it is published once and never republished.
		UTexture2D* Sprite = nullptr;
		float SpriteScale = 1.0f;
		if (const ULightComponentBase* LightComponentDefaults = UE::SceneGraphLights::GetLightComponentClassDefaults(GetLightType()))
		{
			Sprite = LightComponentDefaults->GetEditorSprite();
			SpriteScale = LightComponentDefaults->GetEditorSpriteScale();
		}
		UE::SceneGraphMass::EditorPresentation::PublishSprite(GetEntityChecked(), Sprite, SpriteScale, UE::SceneGraphLights::SpriteCategory);

		// The sprite's visualization state,
		// which the selection and hidden setters then republish through PublishEditorVisualizationFragment.
		PublishedLightFragments->EditorVisualization.bHiddenInEditor = bHiddenInEditor;
		PublishedLightFragments->EditorVisualization.bShouldRenderSelected = bRenderAsSelected;
		UE::SceneGraphMass::EditorPresentation::PublishVisualizationState(GetEntityChecked(), FInstancedStruct::Make(PublishedLightFragments->EditorVisualization));
	}

	void light_component::PublishEditorVisualizationFragment(const FName SignalName)
	{
		checkf(PublishedLightFragments, TEXT("The callers check this: a setter arriving outside the published window has nothing to republish onto"));

		// No sprite was published, so there is no visualization state to republish onto.
		if (UE::SceneGraphLights::UsesEditorLightIcon(GetLightType()))
		{
			return;
		}

		UE::SceneGraphMass::EditorPresentation::RepublishVisualizationState(GetEntityChecked(), FInstancedStruct::Make(PublishedLightFragments->EditorVisualization)
			, SignalName);
	}

	void light_component::SetHiddenInEditor(bool bInHidden)
	{
		if (bHiddenInEditor == bInHidden)
		{
			return;
		}
		bHiddenInEditor = bInHidden;

		if (bPresentsThroughMass)
		{
			if (PublishedLightFragments)
			{
				// The light itself: bAffectsWorld follows the hidden state, so the light proxy goes with the icon.
				PublishLightFragments();

				// The icon: the sprite proxy takes its editor visibility at construction, so this is a rebuild rather than an in-place update.
				PublishedLightFragments->EditorVisualization.bHiddenInEditor = bInHidden;
				PublishEditorVisualizationFragment(UE::Mass::Signals::EditorSpriteVisualizationChanged);
			}
		}
		else if (LightProxy)
		{
			LightProxy->SetIsTemporarilyHiddenInEditor(bInHidden);
		}
	}

	void light_component::SetRenderAsSelected(bool bInSelected)
	{
		if (bRenderAsSelected == bInSelected)
		{
			return;
		}
		bRenderAsSelected = bInSelected;

		if (bPresentsThroughMass)
		{
			if (PublishedLightFragments)
			{
				PublishedLightFragments->EditorVisualization.bShouldRenderSelected = bInSelected;
				PublishEditorVisualizationFragment(UE::Mass::Signals::SelectionChanged);
			}
		}
		else if (LightProxy)
		{
			LightProxy->SetRenderSelected(bInSelected);
		}
	}

#endif // WITH_EDITOR

	FBox light_component::ComputeGlobalSphereBox(const FSphere& LocalSphere, const FTransform& GlobalTransform)
	{
		// Row-vector convention: world axis I of a transformed direction D is Sum(D[J] * M[J][I]), at most |D| times the length of column I
		const FMatrix Matrix = GlobalTransform.ToMatrixWithScale();
		const FVector Extent(
			LocalSphere.W * FVector(Matrix.M[0][0], Matrix.M[1][0], Matrix.M[2][0]).Size(),
			LocalSphere.W * FVector(Matrix.M[0][1], Matrix.M[1][1], Matrix.M[2][1]).Size(),
			LocalSphere.W * FVector(Matrix.M[0][2], Matrix.M[1][2], Matrix.M[2][2]).Size());
		return FBox::BuildAABB(GlobalTransform.TransformPosition(LocalSphere.Center), Extent);
	}

	void light_component::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
	{
		Super::AddReferencedObjects(InThis, Collector);

		light_component* LightComponent = (light_component*)InThis;
		check(LightComponent);

		Collector.AddReferencedObject(LightComponent->LightProxy, LightComponent);
#if WITH_EDITOR
		Collector.AddReferencedObject(LightComponent->SelectedCorrespondingActor, LightComponent);
#endif //WITH_EDITOR
	}

	void light_component::UpdateTransform(/*const*/ float DeltaTime)
	{
		if (LightProxy)
		{
			LightProxy->SetActorTransform(TransformComponent->GetGlobalFTransform());
		}
	}

	void light_component::UpdateLightingChannels()
	{
		PushLightChange([this](TNotNull<ULightComponent*> ProxyLight)
		{
			ProxyLight->SetLightingChannels(EnableLightingChannel0.Get(), EnableLightingChannel1.Get(), EnableLightingChannel2.Get());
		});
	}

	void light_component::UpdateLightFunctionMaterial()
	{
		PushLightChange([this](TNotNull<ULightComponent*> ProxyLight)
		{
			ProxyLight->SetLightFunctionMaterial(GetLoadedLightFunctionMaterial());
		});
	}

	void light_component::UpdateIESProfileTexture()
	{
		PushLightChange([this](TNotNull<ULightComponent*> ProxyLight)
		{
			ProxyLight->SetIESTexture(GetLoadedIESProfileTexture());
		});
	}

	/////////////////////////////////////////////////////////////////////////////////
	// FN1 Internal Extensions BEGIN

#if WITH_EDITOR
	FLightingChannels light_component::GetLightingChannelsNative() const
	{
		FLightingChannels LightingChannels;
		LightingChannels.bChannel0 = EnableLightingChannel0.Get();
		LightingChannels.bChannel1 = EnableLightingChannel1.Get();
		LightingChannels.bChannel2 = EnableLightingChannel2.Get();
		return LightingChannels;
	}

	FColor light_component::GetBloomTintNative() const
	{
		return Colors::ToFColor(BloomTint.Get());
	}

	UMaterialInterface* light_component::GetLightFunctionMaterialNative() const
	{
		if (LightFunctionMaterial.Get().IsSet())
		{
			return LightFunctionMaterial.Get().GetValue()->Get<UMaterialInterface>();
		}
		return nullptr;
	}

	FVector light_component::GetLightFunctionScaleNative() const
	{
		return VerseSpatialMath::ToFVector(LightFunctionScale.Get());
	}

	UTextureLightProfile* light_component::GetIESProfileTextureNative() const
	{
		if (IESProfileTexture.Get().IsSet())
		{
			return Cast<UTextureLightProfile>(IESProfileTexture.Get().GetValue()->Get<UTexture>());
		}
		return nullptr;
	}

	bool light_component::IsEnabledNativeEditor() const
	{
		// We explicitly do NOT want to check IsInScene() here because that will always return false in the editor
		// when checking entities from the default object for an entity prefab
		return Enabled.Get();
	}

	void light_component::SetEnableLightingChannel0(const bool bInEnableLightingChannel0)
	{
		EnableLightingChannel0.Init(bInEnableLightingChannel0, this);
		UpdateLightingChannels();
	}

	void light_component::SetEnableLightingChannel1(const bool bInEnableLightingChannel1)
	{
		EnableLightingChannel1.Init(bInEnableLightingChannel1, this);
		UpdateLightingChannels();
	}

	void light_component::SetEnableLightingChannel2(const bool bInEnableLightingChannel2)
	{
		EnableLightingChannel2.Init(bInEnableLightingChannel2, this);
		UpdateLightingChannels();
	}

	void light_component::SetAffectGlobalIllumination(const bool bInAffectGlobalIllumination)
	{
		AffectGlobalIllumination.Init(bInAffectGlobalIllumination, this);
		PushLightChange([bInAffectGlobalIllumination](TNotNull<ULightComponent*> ProxyLight)
		{
			ProxyLight->SetAffectGlobalIllumination(bInAffectGlobalIllumination);
		});
	}

	void light_component::SetIndirectLightingIntensity(const double InIndirectLightingIntensity)
	{
		IndirectLightingIntensity.Init(InIndirectLightingIntensity, this);
		PushLightChange([InIndirectLightingIntensity](TNotNull<ULightComponent*> ProxyLight)
		{
			ProxyLight->SetIndirectLightingIntensity(static_cast<float>(InIndirectLightingIntensity));
		});
	}

	void light_component::SetVolumetricScatteringIntensity(const double InVolumetricScatteringIntensity)
	{
		VolumetricScatteringIntensity.Init(InVolumetricScatteringIntensity, this);
		PushLightChange([InVolumetricScatteringIntensity](TNotNull<ULightComponent*> ProxyLight)
		{
			ProxyLight->SetVolumetricScatteringIntensity(static_cast<float>(InVolumetricScatteringIntensity));
		});
	}

	void light_component::SetCastVolumetricShadow(const bool bInCastVolumetricShadow)
	{
		CastVolumetricShadow.Init(bInCastVolumetricShadow, this);
		PushLightChange([bInCastVolumetricShadow](TNotNull<ULightComponent*> ProxyLight)
		{
			ProxyLight->SetCastVolumetricShadow(bInCastVolumetricShadow);
		});
	}

	void light_component::SetEnableLightShaftBloom(const bool bInEnableLightShaftBloom)
	{
		EnableLightShaftBloom.Init(bInEnableLightShaftBloom, this);
		PushLightChange([bInEnableLightShaftBloom](TNotNull<ULightComponent*> ProxyLight)
		{
			ProxyLight->SetEnableLightShaftBloom(bInEnableLightShaftBloom);
		});
	}

	void light_component::SetBloomScale(const double InBloomScale)
	{
		BloomScale.Init(InBloomScale, this);
		PushLightChange([InBloomScale](TNotNull<ULightComponent*> ProxyLight)
		{
			ProxyLight->SetBloomScale(static_cast<float>(InBloomScale));
		});
	}

	void light_component::SetBloomThreshold(const double InBloomThreshold)
	{
		BloomThreshold.Init(InBloomThreshold, this);
		PushLightChange([InBloomThreshold](TNotNull<ULightComponent*> ProxyLight)
		{
			ProxyLight->SetBloomThreshold(static_cast<float>(InBloomThreshold));
		});
	}

	void light_component::SetBloomMaxBrightness(const double InBloomMaxBrightness)
	{
		BloomMaxBrightness.Init(InBloomMaxBrightness, this);
		PushLightChange([InBloomMaxBrightness](TNotNull<ULightComponent*> ProxyLight)
		{
			ProxyLight->SetBloomMaxBrightness(static_cast<float>(InBloomMaxBrightness));
		});
	}

	void light_component::SetBloomTintFromFColor(const FColor InBloomTint)
	{
		BloomTint.Init(verse::Colors::ToColor(InBloomTint), this);
		PushLightChange([InBloomTint](TNotNull<ULightComponent*> ProxyLight)
		{
			ProxyLight->SetBloomTint(InBloomTint);
		});
	}

	void light_component::SetLightFunctionMaterialFromMaterialInterface(const UMaterialInterface* InLightFunctionMaterial)
	{
		if (IsValid(InLightFunctionMaterial))
		{
			TNonNullPtr<verse::material> NewLightFunctionMaterial = NewObject<verse::material>(this);
			NewLightFunctionMaterial->SetAssetPath(InLightFunctionMaterial->GetPathName());

			LightFunctionMaterial.Init(TOptional<TNonNullPtr<verse::material>> { NewLightFunctionMaterial }, this);
		}
		else
		{
			TOptional<TNonNullPtr<verse::material>> EmptyMaterial;
			LightFunctionMaterial.Init(EmptyMaterial, this);
		}

		LoadPresentationAssets();
		UpdateLightFunctionMaterial();
	}

	void light_component::SetLightFunctionScaleFromFVector(const FVector& InLightFunctionScale)
	{
		LightFunctionScale.Init(VerseSpatialMath::FromFVector(InLightFunctionScale), this);
		PushLightChange([InLightFunctionScale](TNotNull<ULightComponent*> ProxyLight)
		{
			ProxyLight->SetLightFunctionScale(InLightFunctionScale);
		});
	}

	void light_component::SetLightFunctionFadeDistance(const double InLightFunctionFadeDistance)
	{
		LightFunctionFadeDistance.Init(InLightFunctionFadeDistance, this);
		PushLightChange([InLightFunctionFadeDistance](TNotNull<ULightComponent*> ProxyLight)
		{
			ProxyLight->SetLightFunctionFadeDistance(static_cast<float>(InLightFunctionFadeDistance));
		});
	}

	void light_component::SetLightFunctionDisabledBrightness(const double InLightFunctionDisabledBrightness)
	{
		LightFunctionDisabledBrightness.Init(InLightFunctionDisabledBrightness, this);
		PushLightChange([InLightFunctionDisabledBrightness](TNotNull<ULightComponent*> ProxyLight)
		{
			ProxyLight->SetLightFunctionDisabledBrightness(static_cast<float>(InLightFunctionDisabledBrightness));
		});
	}

	void light_component::SetIESProfileTextureFromProfileTexture(const UTextureLightProfile* InIESProfileTexture)
	{
		if (IsValid(InIESProfileTexture))
		{
			TNonNullPtr<verse::texture> NewProfileTexture = NewObject<verse::texture>(this);
			NewProfileTexture->SetAssetPath(InIESProfileTexture->GetPathName());

			IESProfileTexture.Init(TOptional<TNonNullPtr<verse::texture>> { NewProfileTexture }, this);
		}
		else
		{
			TOptional<TNonNullPtr<verse::texture>> EmptyTexture;
			IESProfileTexture.Init(EmptyTexture, this);
		}

		LoadPresentationAssets();
		UpdateIESProfileTexture();
	}

	void light_component::SetUseIESIntensity(const bool bInUseIESIntensity)
	{
		UseIESIntensity.Init(bInUseIESIntensity, this);
		PushLightChange([bInUseIESIntensity](TNotNull<ULightComponent*> ProxyLight)
		{
			ProxyLight->SetUseIESBrightness(bInUseIESIntensity);
		});
	}

	void light_component::SetIESIntensityScale(const double InIESIntensityScale)
	{
		IESIntensityScale.Init(InIESIntensityScale, this);
		PushLightChange([InIESIntensityScale](TNotNull<ULightComponent*> ProxyLight)
		{
			ProxyLight->SetIESBrightnessScale(static_cast<float>(InIESIntensityScale));
		});
	}

#endif // WITH_EDITOR

	// FN1 Internal Extensions END
	/////////////////////////////////////////////////////////////////////////////////
} // namespace verse

#undef LOCTEXT_NAMESPACE
