// Copyright Epic Games, Inc. All Rights Reserved.

#include "LightEntityComponent.h"

#include "Assets/AssetTypes.h"
#include "Colors/VerseColor.h"
#include "Engine/Texture.h"
#include "Engine/TextureLightProfile.h"
#include "Entity.h"
#include "EntityTypedElementSupport.h"
#include "ExecutionEngine.h"
#include "ExecutionManager.h"
#include "Logging/MessageLog.h"
#include "Materials/MaterialInterface.h"
#include "TransformEntityComponent.h"
#include "VerseVM/VVMNames.h"

#include "SceneGraph.light_component.gen.ipp"

#include UE_INLINE_GENERATED_CPP_BY_NAME(LightEntityComponent)

#define LOCTEXT_NAMESPACE "light_component"

DEFINE_LOG_CATEGORY_STATIC(LogLightEntity, Log, All);

namespace verse 
{
	LIGHT_COMPONENT_IMPL();

	void light_component::OnInitializedInternal()
	{
		Super::OnInitializedInternal();

		TransformComponent = UE::SceneGraphAPI::GetOrCreateComponentByType<transform_component>(Entity);
		checkf(TransformComponent.IsValid(), TEXT("This light component is expecting a transform component"));
	}

	void light_component::OnUninitializingInternal()
	{
		TransformComponent.Reset();

		Super::OnUninitializingInternal();
	}

	void light_component::OnAddedToSceneInternal()
	{
		Super::OnAddedToSceneInternal();

		// Consumes the finalized entity transform right after the TransformComputation graph
		FUpdateDependencies Deps;
		Deps.SignaledBy.Add(TransformComponent->GetTransformChangedConnector());
		UpdateTransformConnector = UWorldExecutionSubsystem::GetPrePhysicsTransformUpdatedOrGlobal(GetWorld()).RegisterObject(this, &ThisClass::UpdateTransform, Deps);

		LightProxy = CreateProxyLightActor();

		if (ULightComponent* LightComponent = GetProxyLightComponent_Mutable())
		{
			LightComponent->SetCastShadows(_CastShadows.Get());
			LightComponent->SetLightColor(verse::Colors::ToFColor(_ColorFilter.Get()));
			LightComponent->SetSpecularScale(_SpecularScale.Get());
			LightComponent->SetDiffuseScale(_DiffuseScale.Get());
			LightComponent->SetVisibility(Enabled.Get());

			/////////////////////////////////////////////////////////////////////////////////
			// FN1 Internal Extensions BEGIN

			LightComponent->SetLightingChannels(EnableLightingChannel0.Get(), EnableLightingChannel1.Get(), EnableLightingChannel2.Get());
			LightComponent->SetAffectGlobalIllumination(AffectGlobalIllumination.Get());
			LightComponent->SetIndirectLightingIntensity(IndirectLightingIntensity.Get());
			LightComponent->SetVolumetricScatteringIntensity(VolumetricScatteringIntensity.Get());
			LightComponent->SetCastVolumetricShadow(CastVolumetricShadow.Get());
			LightComponent->SetEnableLightShaftBloom(EnableLightShaftBloom.Get());
			LightComponent->SetBloomScale(BloomScale.Get());
			LightComponent->SetBloomThreshold(BloomThreshold.Get());
			LightComponent->SetBloomMaxBrightness(BloomMaxBrightness.Get());
			LightComponent->SetBloomTint(Colors::ToFColor(BloomTint.Get()));

			UpdateLightFunctionMaterial();
			LightComponent->SetLightFunctionScale(VerseSpatialMath::ToScalarFVector(LightFunctionScale.Get()));
			LightComponent->SetLightFunctionFadeDistance(LightFunctionFadeDistance.Get());
			LightComponent->SetLightFunctionDisabledBrightness(LightFunctionDisabledBrightness.Get());

			UpdateIESProfileTexture();
			LightComponent->SetUseIESBrightness(UseIESIntensity.Get());
			LightComponent->SetIESBrightnessScale(IESIntensityScale.Get());

			// FN1 Internal Extensions END
			/////////////////////////////////////////////////////////////////////////////////

			LightProxy->SetActorTransform(TransformComponent->GetGlobalFTransform());
#if WITH_EDITOR
			LightProxy->SelectionEntity = Entity;
#endif // WITH_EDITOR
		}
		else
		{
			UE_LOGF(LogLightEntity, Error, "LightProxyActor for LightEntityComponent %ls failed to be created!", *GetFName().ToString());
		}
	}

	void light_component::OnRemovingFromSceneInternal()
	{
		if (UpdateTransformConnector.IsConnected())
		{
			FExecutionManager::Get().Unregister(UpdateTransformConnector);
		}

		if (LightProxy)
		{
			GetWorldChecked()->DestroyActor(LightProxy.Get());
			LightProxy = nullptr;
		}

#if WITH_EDITOR
		if (SelectedCorrespondingActor && SelectedCorrespondingActor->IsUnreachable())
		{
			SelectedCorrespondingActor = nullptr;
		}
#endif	// WITH_EDITOR

		Super::OnRemovingFromSceneInternal();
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
		if (ULightComponent* LightComponent = GetProxyLightComponent_Mutable())
		{
			LightComponent->SetCastShadows(_CastShadows.Get());
		}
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
		if (ULightComponent* LightComponent = GetProxyLightComponent_Mutable())
		{
			LightComponent->SetSpecularScale(_SpecularScale.Get());
		}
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
		if (ULightComponent* LightComponent = GetProxyLightComponent_Mutable())
		{
			LightComponent->SetDiffuseScale(_DiffuseScale.Get());
		}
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
		if (ULightComponent* LightComponent = GetProxyLightComponent_Mutable())
		{
			LightComponent->SetLightColor(verse::Colors::ToFColor(_ColorFilter.Get()));
		}
	}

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

	void light_component::UpdateEnabled()
	{
		if (ULightComponent* LightComponent = GetProxyLightComponent_Mutable())
		{
			LightComponent->SetVisibility(Enabled.Get());
		}
	}

	void light_component::OnRep_Enabled()
	{
		UpdateEnabled();
	}

	const ULightComponent* light_component::GetProxyLightComponent() const
	{
		if (LightProxy)
		{
			return LightProxy->GetLightComponent();
		}

		return nullptr;
	}

	ULightComponent* light_component::GetProxyLightComponent_Mutable()
	{
		if (LightProxy)
		{
			return LightProxy->GetLightComponent_Mutable();
		}

		return nullptr;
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
			UpdateIESProfileTexture();
		}
	}

	void light_component::SetHiddenInEditor(bool bInHidden)
	{
		if (LightProxy)
		{
			LightProxy->SetIsTemporarilyHiddenInEditor(bInHidden);
		}
	}

	void light_component::SetRenderAsSelected(bool bInSelected)
	{
		if (LightProxy)
		{
			LightProxy->bRenderSelected = bInSelected;
			LightProxy->PushSelectionToProxies();
			LightProxy->MarkComponentsRenderStateDirty();
		}
	}

#endif // WITH_EDITOR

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

		if (ULightComponent* LightComponent = GetProxyLightComponent_Mutable())
		{
			LightComponent->SetAffectGlobalIllumination(bInAffectGlobalIllumination);
		}
	}

	void light_component::SetIndirectLightingIntensity(const double InIndirectLightingIntensity)
	{
		IndirectLightingIntensity.Init(InIndirectLightingIntensity, this);

		if (ULightComponent* LightComponent = GetProxyLightComponent_Mutable())
		{
			LightComponent->SetIndirectLightingIntensity(InIndirectLightingIntensity);
		}
	}

	void light_component::SetVolumetricScatteringIntensity(const double InVolumetricScatteringIntensity)
	{
		VolumetricScatteringIntensity.Init(InVolumetricScatteringIntensity, this);

		if (ULightComponent* LightComponent = GetProxyLightComponent_Mutable())
		{
			LightComponent->SetVolumetricScatteringIntensity(InVolumetricScatteringIntensity);
		}
	}

	void light_component::SetCastVolumetricShadow(bool bInCastVolumetricShadow)
	{
		CastVolumetricShadow.Init(bInCastVolumetricShadow, this);
		
		if (ULightComponent* LightComponent = GetProxyLightComponent_Mutable())
		{
			LightComponent->SetCastVolumetricShadow(bInCastVolumetricShadow);
		}
	}

	void light_component::SetEnableLightShaftBloom(const bool bInEnableLightShaftBloom)
	{
		EnableLightShaftBloom.Init(bInEnableLightShaftBloom, this);

		if (ULightComponent* LightComponent = GetProxyLightComponent_Mutable())
		{
			LightComponent->SetEnableLightShaftBloom(bInEnableLightShaftBloom);
		}
	}

	void light_component::SetBloomScale(const double InBloomScale)
	{
		BloomScale.Init(InBloomScale, this);

		if (ULightComponent* LightComponent = GetProxyLightComponent_Mutable())
		{
			LightComponent->SetBloomScale(InBloomScale);
		}
	}

	void light_component::SetBloomThreshold(const double InBloomThreshold)
	{
		BloomThreshold.Init(InBloomThreshold, this);

		if (ULightComponent* LightComponent = GetProxyLightComponent_Mutable())
		{
			LightComponent->SetBloomThreshold(InBloomThreshold);
		}
	}

	void light_component::SetBloomMaxBrightness(const double InBloomMaxBrightness)
	{
		BloomMaxBrightness.Init(InBloomMaxBrightness, this);

		if (ULightComponent* LightComponent = GetProxyLightComponent_Mutable())
		{
			LightComponent->SetBloomMaxBrightness(InBloomMaxBrightness);
		}
	}

	void light_component::SetBloomTintFromFColor(const FColor InBloomTint)
	{
		BloomTint.Init(verse::Colors::ToColor(InBloomTint), this);

		if (ULightComponent* LightComponent = GetProxyLightComponent_Mutable())
		{
			LightComponent->SetBloomTint(InBloomTint);
		}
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

		UpdateLightFunctionMaterial();
	}

	void light_component::SetLightFunctionScaleFromFVector(const FVector& InLightFunctionScale)
	{
		LightFunctionScale.Init(VerseSpatialMath::FromFVector(InLightFunctionScale), this);

		if (ULightComponent* LightComponent = GetProxyLightComponent_Mutable())
		{
			LightComponent->SetLightFunctionScale(InLightFunctionScale);
		}
	}

	void light_component::SetLightFunctionFadeDistance(const double InLightFunctionFadeDistance)
	{
		LightFunctionFadeDistance.Init(InLightFunctionFadeDistance, this);

		if (ULightComponent* LightComponent = GetProxyLightComponent_Mutable())
		{
			LightComponent->SetLightFunctionFadeDistance(InLightFunctionFadeDistance);
		}
	}

	void light_component::SetLightFunctionDisabledBrightness(const double InLightFunctionDisabledBrightness)
	{
		LightFunctionDisabledBrightness.Init(InLightFunctionDisabledBrightness, this);

		if (ULightComponent* LightComponent = GetProxyLightComponent_Mutable())
		{
			LightComponent->SetLightFunctionDisabledBrightness(InLightFunctionDisabledBrightness);
		}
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

		UpdateIESProfileTexture();
	}

	void light_component::SetUseIESIntensity(const bool bInUseIESIntensity)
	{
		UseIESIntensity.Init(bInUseIESIntensity, this);

		if (ULightComponent* LightComponent = GetProxyLightComponent_Mutable())
		{
			LightComponent->SetUseIESBrightness(UseIESIntensity.Get());
		}
	}

	void light_component::SetIESIntensityScale(const double InIESIntensityScale)
	{
		IESIntensityScale.Init(InIESIntensityScale, this);

		if (ULightComponent* LightComponent = GetProxyLightComponent_Mutable())
		{
			LightComponent->SetIESBrightnessScale(InIESIntensityScale);
		}
	}

#endif // WITH_EDITOR

	void light_component::UpdateLightingChannels()
	{
		if (ULightComponent* LightComponent = GetProxyLightComponent_Mutable())
		{
			LightComponent->SetLightingChannels(EnableLightingChannel0.Get(), EnableLightingChannel1.Get(), EnableLightingChannel2.Get());
		}
	}

	void light_component::UpdateLightFunctionMaterial()
	{
		if (ULightComponent* LightComponent = GetProxyLightComponent_Mutable())
		{
			UMaterialInterface* LightFunctionMaterialInterface = nullptr;
			if (LightFunctionMaterial.Get().IsSet())
			{
				LightFunctionMaterialInterface = LightFunctionMaterial.Get().GetValue().Get()->GetMaterialInterface();
			}

			LightComponent->SetLightFunctionMaterial(LightFunctionMaterialInterface);
		}
	}

	void light_component::UpdateIESProfileTexture()
	{
		if (ULightComponent* LightComponent = GetProxyLightComponent_Mutable())
		{
			UTextureLightProfile* UnrealProfileTexture = nullptr;
			if (IESProfileTexture.Get().IsSet())
			{
				UnrealProfileTexture = IESProfileTexture.Get().GetValue().Get()->Get<UTextureLightProfile>();
			}

			LightComponent->SetIESTexture(UnrealProfileTexture);
		}
	}

	// FN1 Internal Extensions END
	/////////////////////////////////////////////////////////////////////////////////
} // namespace verse



const FName ALightProxyActor::LightComponentName(TEXT("LightComponent"));

ALightProxyActor::ALightProxyActor(const FObjectInitializer& ObjectInitializer)
{
	LightComponent = ObjectInitializer.CreateDefaultSubobject<ULightComponent, UPointLightComponent>(this, LightComponentName);
	bReplicates = false;

	SetRootComponent(LightComponent);
}

const ULightComponent* ALightProxyActor::GetLightComponent() const
{
	return LightComponent;
}

ULightComponent* ALightProxyActor::GetLightComponent_Mutable() const
{
	return LightComponent;
}

#if WITH_EDITOR

bool ALightProxyActor::IsSelectedInEditor() const
{
	return bRenderSelected;
}

FTypedElementHandle ALightProxyActor::GetSelectionElement(FTypedElementListConstPtr InCurrentSelection, const ETypedElementSelectionMethod InSelectionMethod) const
{
	return UE::EntityTypedElementSupport::GetEntitySelectionElement(SelectionEntity.Get());
}

#endif // WITH_EDITOR

#undef LOCTEXT_NAMESPACE
