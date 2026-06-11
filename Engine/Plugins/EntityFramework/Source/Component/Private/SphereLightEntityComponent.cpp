// Copyright Epic Games, Inc. All Rights Reserved.

#include "SphereLightEntityComponent.h"
#include "LightEntityComponent_Internal.h"
#include "Components/PointLightComponent.h"
#include "TransformEntityComponent.h"
#include "Engine/Scene.h"

#include "SceneGraph.sphere_light_component.gen.ipp"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SphereLightEntityComponent)

namespace verse 
{
	SPHERE_LIGHT_COMPONENT_IMPL();

	ALightProxyActor* sphere_light_component::CreateProxyLightActor()
	{
		return LightEntityComponentInternal::SpawnDerivedLightProxyActor<ASphereLightProxyActor>(GetWorldChecked());
	}

	UPointLightComponent* sphere_light_component::GetPointLightComponent_Mutable()
	{
		return Cast<UPointLightComponent>(GetProxyLightComponent_Mutable());
	}

	void sphere_light_component::OnAddedToSceneInternal()
	{
		Super::OnAddedToSceneInternal();

		UpdateIntensity();
		UpdateAttenuationRadius();
		UpdateSourceRadius();

		/////////////////////////////////////////////////////////////////////////////////
		// FN1 Internal Extensions BEGIN

		if (UPointLightComponent* PointLightComponent = Cast<UPointLightComponent>(GetProxyLightComponent_Mutable()))
		{
			PointLightComponent->SetUseInverseSquaredFalloff(UseInverseSquaredFalloff.Get());
			PointLightComponent->SetLightFalloffExponent(LightFalloffExponent.Get());
		}

		// FN1 Internal Extensions END
		/////////////////////////////////////////////////////////////////////////////////
	}

	// Intensity

	double sphere_light_component::GetIntensity(Eaccessor)
	{
		return _Intensity.Get();
	}

	void sphere_light_component::SetIntensity(Eaccessor, double InIntensity)
	{
		_Intensity.Set(InIntensity, this);
		UpdateIntensity();
	}

	void sphere_light_component::OnRep__Intensity()
	{
		UpdateIntensity();
	}

	void sphere_light_component::UpdateIntensity()
	{
		if (UPointLightComponent* PointLightComponent = Cast<UPointLightComponent>(GetProxyLightComponent_Mutable()))
		{
			PointLightComponent->SetIntensity(_Intensity.Get());
		}
	}

	// AttenuationRadius

	TOptional<double> sphere_light_component::GetAttenuationRadius(Eaccessor)
	{
		return _AttenuationRadius.Get();
	}

	void sphere_light_component::SetAttenuationRadius(Eaccessor, TOptional<double> const& InAttenuationRadius)
	{
		_AttenuationRadius.Set(InAttenuationRadius, this);
	}

	void sphere_light_component::OnRep__AttenuationRadius()
	{
		UpdateAttenuationRadius();
	}

	void sphere_light_component::UpdateAttenuationRadius()
	{
		if (UPointLightComponent* PointLightComponent = Cast<UPointLightComponent>(GetProxyLightComponent_Mutable()))
		{
			// Renderer doesn't support optional attenuation radius yet. Simply set a large radius when value not set.
			PointLightComponent->SetAttenuationRadius(_AttenuationRadius.Get().Get(10000.0));
		}
	}

	// Source Radius

	double sphere_light_component::GetSourceRadius(Eaccessor)
	{
		return _SourceRadius.Get();
	}

	void sphere_light_component::SetSourceRadius(Eaccessor, double InSourceRadius)
	{
		_SourceRadius.Set(InSourceRadius, this);
	}

	void sphere_light_component::OnRep__SourceRadius()
	{
		UpdateSourceRadius();
	}

	void sphere_light_component::UpdateSourceRadius()
	{
		if (UPointLightComponent* PointLightComponent = Cast<UPointLightComponent>(GetProxyLightComponent_Mutable()))
		{
			PointLightComponent->SetSourceRadius(_SourceRadius.Get());
		}
	}

	void sphere_light_component::GetBoundedGlobalBox(FBoundedBox& OutBoundedBox) const
	{
		if (TransformComponent.IsValid() && _AttenuationRadius.Get().IsSet())
		{
			const FSphere Sphere(TransformComponent->GetGlobalFTransform().GetTranslation(), _AttenuationRadius.Get().GetValue());
			OutBoundedBox = FBoundedBox::FromFBox(FBox(Sphere));
		}
		else
		{
			OutBoundedBox = FBoundedBox();
		}
	}

	void sphere_light_component::GetBoundedLocalBox(FBoundedBox& OutBoundedBox) const
	{
		if (TransformComponent.IsValid() && _AttenuationRadius.Get().IsSet())
		{
			const FSphere Sphere(TransformComponent->GetLocalFTransform().GetTranslation(), _AttenuationRadius.Get().GetValue());
			OutBoundedBox = FBoundedBox::FromFBox(FBox(Sphere));
		}
		else
		{
			OutBoundedBox = FBoundedBox();
		}
	}

	/////////////////////////////////////////////////////////////////////////////////
	// FN1 Internal Extensions BEGIN

#if WITH_EDITOR
	void sphere_light_component::SetUseInverseSquaredFalloff(const bool bUseInverseSquaredFalloff)
	{
		UseInverseSquaredFalloff.Init(bUseInverseSquaredFalloff, this);

		if (UPointLightComponent* LightComponent = GetPointLightComponent_Mutable())
		{
			LightComponent->SetUseInverseSquaredFalloff(bUseInverseSquaredFalloff);
		}
	}

	void sphere_light_component::SetLightFalloffExponent(const double InLightFalloffExponent)
	{
		LightFalloffExponent.Init(InLightFalloffExponent, this);

		if (UPointLightComponent* LightComponent = GetPointLightComponent_Mutable())
		{
			LightComponent->SetLightFalloffExponent(InLightFalloffExponent);
		}
	}
#endif // WITH_EDITOR

	// FN1 Internal Extensions END
	/////////////////////////////////////////////////////////////////////////////////
} // namespace verse

// Proxy actor
ASphereLightProxyActor::ASphereLightProxyActor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer.SetDefaultSubobjectClass(LightComponentName, UPointLightComponent::StaticClass()))
{
	// Set defaults on the proxy components
	if (UPointLightComponent* LightComp = Cast<UPointLightComponent>(GetLightComponent_Mutable()))
	{
		LightComp->SetIntensityUnits(ELightUnits::Candelas);
	}
}
