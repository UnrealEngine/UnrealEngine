// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CapsuleLightEntityComponent.h"

#include "Components/PointLightComponent.h"
#include "Light/MassEngineLightFragments.h"
#include "Misc/NotNull.h"
#include "TransformEntityComponent.h"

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
		UpdateFalloff();
	}

	void capsule_light_component::FillLightFragments(FMassLightFragment& OutLight, FMassLightRadianceFragment& OutRadiance, FMassLightInfluenceFragment& OutInfluence
		, FMassLightAssetsFragment& OutAssets) const
	{
		Super::FillLightFragments(OutLight, OutRadiance, OutInfluence, OutAssets);

		// A capsule is a point light with a source length.
		OutLight.LightType = EMassLightType::Point;
		OutLight.SourceRadius = static_cast<float>(_SourceRadius.Get());
		OutLight.SourceLength = static_cast<float>(_SourceLength.Get());
		OutLight.bUseInverseSquaredFalloff = UseInverseSquaredFalloff.Get();
		OutLight.LightFalloffExponent = static_cast<float>(LightFalloffExponent.Get());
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
		PushLightChange<UPointLightComponent>(ELightFragmentFlags::Radiance, [this](TNotNull<UPointLightComponent*> PointLight)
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
		PushLightChange<UPointLightComponent>(ELightFragmentFlags::Influence, [this](TNotNull<UPointLightComponent*> PointLight)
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
		PushLightChange<UPointLightComponent>(ELightFragmentFlags::Light, [this](TNotNull<UPointLightComponent*> PointLight)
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
		PushLightChange<UPointLightComponent>(ELightFragmentFlags::Light, [this](TNotNull<UPointLightComponent*> PointLight)
		{
			PointLight->SetSourceLength(static_cast<float>(_SourceLength.Get()));
		});
	}

	void capsule_light_component::UpdateFalloff()
	{
		PushLightChange<UPointLightComponent>(ELightFragmentFlags::Light, [this](TNotNull<UPointLightComponent*> PointLight)
		{
			PointLight->SetUseInverseSquaredFalloff(UseInverseSquaredFalloff.Get());
			PointLight->SetLightFalloffExponent(static_cast<float>(LightFalloffExponent.Get()));
		});
	}

	void capsule_light_component::GetBoundedGlobalBox(FBoundedBox& OutBoundedBox) const
	{
		// The capsule shape only sets where the light comes from; what it lights is the attenuation sphere around the entity, like a sphere light.
		// An unset radius still lights with UnsetAttenuationRadius, so the bounds use it too. The entity's scale applies, as it does to the local box.
		if (TransformComponent.IsValid())
		{
			const FSphere Sphere(FVector::ZeroVector, _AttenuationRadius.Get().Get(UnsetAttenuationRadius));
			OutBoundedBox = FBoundedBox::FromFBox(ComputeGlobalSphereBox(Sphere, TransformComponent->GetGlobalFTransform()));
		}
		else
		{
			OutBoundedBox = FBoundedBox();
		}
	}

	void capsule_light_component::GetBoundedLocalBox(FBoundedBox& OutBoundedBox) const
	{
		// In the entity's own space, so it needs no transform component. An unset radius still lights with UnsetAttenuationRadius, so the bounds use it too.
		const FSphere Sphere(FVector::ZeroVector, _AttenuationRadius.Get().Get(UnsetAttenuationRadius));
		OutBoundedBox = FBoundedBox::FromFBox(FBox(Sphere));
	}

	/////////////////////////////////////////////////////////////////////////////////
	// FN1 Internal Extensions BEGIN

#if WITH_EDITOR
	void capsule_light_component::SetUseInverseSquaredFalloff(const bool bUseInverseSquaredFalloff)
	{
		UseInverseSquaredFalloff.Init(bUseInverseSquaredFalloff, this);
		UpdateFalloff();
	}

	void capsule_light_component::SetLightFalloffExponent(const double InLightFalloffExponent)
	{
		LightFalloffExponent.Init(InLightFalloffExponent, this);
		UpdateFalloff();
	}
#endif // WITH_EDITOR

	// FN1 Internal Extensions END
	/////////////////////////////////////////////////////////////////////////////////
} // namespace verse
