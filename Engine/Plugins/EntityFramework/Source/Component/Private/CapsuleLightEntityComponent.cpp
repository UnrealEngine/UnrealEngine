// Copyright Epic Games, Inc. All Rights Reserved.

#include "CapsuleLightEntityComponent.h"

#include "Components/PointLightComponent.h"
#include "Light/MassEngineLightFragments.h"
#include "Misc/NotNull.h"

#include "SceneGraph.capsule_light_component.gen.ipp"

namespace verse
{
	CAPSULE_LIGHT_COMPONENT_IMPL();

	void capsule_light_component::PushValuesToLightComponent()
	{
		Super::PushValuesToLightComponent();
		UpdateIntensity();
		UpdateAttenuationRadius();
		UpdateSourceRadius();
		UpdateSourceLength();
	}

	void capsule_light_component::FillLightFragments(FMassLightFragment& OutLight, FMassLightRadianceFragment& OutRadiance, FMassLightInfluenceFragment& OutInfluence
		, FMassLightAssetsFragment& OutAssets) const
	{
		Super::FillLightFragments(OutLight, OutRadiance, OutInfluence, OutAssets);

		// A capsule is a point light with a source length.
		OutLight.LightType = EMassLightType::Point;
		OutLight.SourceRadius = static_cast<float>(_SourceRadius.Get());
		OutLight.SourceLength = static_cast<float>(_SourceLength.Get());
		OutRadiance.Intensity = static_cast<float>(_Intensity.Get());
		OutInfluence.AttenuationRadius = static_cast<float>(_AttenuationRadius.Get().Get(UnsetAttenuationRadius));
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
		PushLightChange<UPointLightComponent>([this](TNotNull<UPointLightComponent*> PointLight)
		{
			PointLight->SetIntensity(static_cast<float>(_Intensity.Get()));
		});
	}

	// AttenuationRadius

	TOptional<double> capsule_light_component::GetAttenuationRadius(Eaccessor)
	{
		return _AttenuationRadius.Get();
	}

	void capsule_light_component::SetAttenuationRadius(Eaccessor, TOptional<double> const& InAttenuationRadius)
	{
		_AttenuationRadius.Set(InAttenuationRadius, this);
		UpdateAttenuationRadius();
	}

	void capsule_light_component::OnRep__AttenuationRadius()
	{
		UpdateAttenuationRadius();
	}

	void capsule_light_component::UpdateAttenuationRadius()
	{
		PushLightChange<UPointLightComponent>([this](TNotNull<UPointLightComponent*> PointLight)
		{
			PointLight->SetAttenuationRadius(static_cast<float>(_AttenuationRadius.Get().Get(UnsetAttenuationRadius)));
		});
	}

	// Source Radius

	double capsule_light_component::GetSourceRadius(Eaccessor)
	{
		return _SourceRadius.Get();
	}

	void capsule_light_component::SetSourceRadius(Eaccessor, double InSourceRadius)
	{
		_SourceRadius.Set(InSourceRadius, this);
		UpdateSourceRadius();
	}

	void capsule_light_component::OnRep__SourceRadius()
	{
		UpdateSourceRadius();
	}

	void capsule_light_component::UpdateSourceRadius()
	{
		PushLightChange<UPointLightComponent>([this](TNotNull<UPointLightComponent*> PointLight)
		{
			PointLight->SetSourceRadius(static_cast<float>(_SourceRadius.Get()));
		});
	}

	// Source Length

	double capsule_light_component::GetSourceLength(Eaccessor)
	{
		return _SourceLength.Get();
	}

	void capsule_light_component::SetSourceLength(Eaccessor, double InSourceLength)
	{
		_SourceLength.Set(InSourceLength, this);
		UpdateSourceLength();
	}

	void capsule_light_component::OnRep__SourceLength()
	{
		UpdateSourceLength();
	}

	void capsule_light_component::UpdateSourceLength()
	{
		PushLightChange<UPointLightComponent>([this](TNotNull<UPointLightComponent*> PointLight)
		{
			PointLight->SetSourceLength(static_cast<float>(_SourceLength.Get()));
		});
	}
}
