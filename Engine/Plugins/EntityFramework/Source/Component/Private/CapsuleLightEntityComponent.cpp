// Copyright Epic Games, Inc. All Rights Reserved.

#include "CapsuleLightEntityComponent.h"
#include "LightEntityComponent_Internal.h"
#include "Components/PointLightComponent.h"
#include "Engine/Scene.h"
#include "SceneGraph.capsule_light_component.gen.ipp"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CapsuleLightEntityComponent)

namespace verse 
{
	CAPSULE_LIGHT_COMPONENT_IMPL();

	ALightProxyActor* capsule_light_component::CreateProxyLightActor()
	{
		return LightEntityComponentInternal::SpawnDerivedLightProxyActor<APointLightProxyActor>(GetWorldChecked());
	}

	void capsule_light_component::OnAddedToSceneInternal()
	{
		Super::OnAddedToSceneInternal();

		UpdateIntensity();
		UpdateAttenuationRadius();
		UpdateSourceRadius();
		UpdateSourceLength();
	}

	// Intensity

	double capsule_light_component::GetIntensity(Eaccessor)
	{
		return _Intensity.Get();
	}

	void capsule_light_component::SetIntensity(Eaccessor, double InIntensity)
	{
		_Intensity.Set(InIntensity, this);
		UpdateIntensity();
	}

	void capsule_light_component::OnRep__Intensity()
	{
		UpdateIntensity();
	}

	void capsule_light_component::UpdateIntensity()
	{
		if (UPointLightComponent* PointLightComponent = Cast<UPointLightComponent>(GetProxyLightComponent_Mutable()))
		{
			PointLightComponent->SetIntensity(_Intensity.Get());
		}
	}

	// AttenuationRadius

	TOptional<double> capsule_light_component::GetAttenuationRadius(Eaccessor)
	{
		return _AttenuationRadius.Get();
	}

	void capsule_light_component::SetAttenuationRadius(Eaccessor, TOptional<double> const& InAttenuationRadius)
	{
		_AttenuationRadius.Set(InAttenuationRadius, this);
	}

	void capsule_light_component::OnRep__AttenuationRadius()
	{
		UpdateAttenuationRadius();
	}

	void capsule_light_component::UpdateAttenuationRadius()
	{
		if (UPointLightComponent* PointLightComponent = Cast<UPointLightComponent>(GetProxyLightComponent_Mutable()))
		{
			PointLightComponent->SetAttenuationRadius(_AttenuationRadius.Get().Get(10000.0f));
		}
	}

	// Source Radius

	double capsule_light_component::GetSourceRadius(Eaccessor)
	{
		return _SourceRadius.Get();
	}

	void capsule_light_component::SetSourceRadius(Eaccessor, double InSourceRadius)
	{
		_SourceRadius.Set(InSourceRadius, this);
	}

	void capsule_light_component::OnRep__SourceRadius()
	{
		UpdateSourceRadius();
	}

	void capsule_light_component::UpdateSourceRadius()
	{
		if (UPointLightComponent* PointLightComponent = Cast<UPointLightComponent>(GetProxyLightComponent_Mutable()))
		{
			PointLightComponent->SetSourceRadius(_SourceRadius.Get());
		}
	}

	//------------------------------------------------------------------------------------------------
	// Source Length
	double capsule_light_component::GetSourceLength(Eaccessor)
	{
		return _SourceLength.Get();
	}

	void capsule_light_component::SetSourceLength(Eaccessor, double InSourceLength)
	{
		_SourceLength.Set(InSourceLength, this);
	}

	void capsule_light_component::OnRep__SourceLength()
	{
		UpdateSourceLength();
	}

	void capsule_light_component::UpdateSourceLength()
	{
		if (UPointLightComponent* PointLightComponent = Cast<UPointLightComponent>(GetProxyLightComponent_Mutable()))
		{
			PointLightComponent->SetSourceLength(_SourceLength.Get());
		}
	}
}

// Proxy actor
APointLightProxyActor::APointLightProxyActor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer.SetDefaultSubobjectClass(LightComponentName, UPointLightComponent::StaticClass()))
{
	// Set defaults on the proxy components
	if (UPointLightComponent* LightComp = Cast<UPointLightComponent>(GetLightComponent_Mutable()))
	{
		LightComp->SetIntensityUnits(ELightUnits::Candelas);
	}
}
