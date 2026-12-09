// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SphereLightEntityComponent.h"

#include "Components/PointLightComponent.h"
#include "Light/MassEngineLightFragments.h"
#include "Misc/NotNull.h"
#include "TransformEntityComponent.h"

#include "SceneGraph.sphere_light_component.gen.ipp"

namespace verse
{
	SPHERE_LIGHT_COMPONENT_IMPL();

	void sphere_light_component::PushValuesToLightComponent()
	{
		Super::PushValuesToLightComponent();
		UpdateIntensity();
		UpdateAttenuationRadius();
		UpdateSourceRadius();
		UpdateFalloff();
	}

	void sphere_light_component::FillLightFragments(FMassLightFragment& OutLight, FMassLightRadianceFragment& OutRadiance, FMassLightInfluenceFragment& OutInfluence
		, FMassLightAssetsFragment& OutAssets) const
	{
		Super::FillLightFragments(OutLight, OutRadiance, OutInfluence, OutAssets);

		OutLight.LightType = EMassLightType::Point;
		OutLight.SourceRadius = static_cast<float>(_SourceRadius.Get());
		OutLight.bUseInverseSquaredFalloff = UseInverseSquaredFalloff.Get();
		OutLight.LightFalloffExponent = static_cast<float>(LightFalloffExponent.Get());
		OutRadiance.Intensity = static_cast<float>(_Intensity.Get());
		OutInfluence.AttenuationRadius = static_cast<float>(_AttenuationRadius.Get().Get(UnsetAttenuationRadius));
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
		PushLightChange<UPointLightComponent>(ELightFragmentFlags::Radiance, [this](TNotNull<UPointLightComponent*> PointLight)
		{
			PointLight->SetIntensity(static_cast<float>(_Intensity.Get()));
		});
	}

	// AttenuationRadius

	TOptional<double> sphere_light_component::GetAttenuationRadius(Eaccessor)
	{
		return _AttenuationRadius.Get();
	}

	void sphere_light_component::SetAttenuationRadius(Eaccessor, TOptional<double> const& InAttenuationRadius)
	{
		_AttenuationRadius.Set(InAttenuationRadius, this);
		UpdateAttenuationRadius();
	}

	void sphere_light_component::OnRep__AttenuationRadius()
	{
		UpdateAttenuationRadius();
	}

	void sphere_light_component::UpdateAttenuationRadius()
	{
		PushLightChange<UPointLightComponent>(ELightFragmentFlags::Influence, [this](TNotNull<UPointLightComponent*> PointLight)
		{
			PointLight->SetAttenuationRadius(static_cast<float>(_AttenuationRadius.Get().Get(UnsetAttenuationRadius)));
		});
	}

	// Source Radius

	double sphere_light_component::GetSourceRadius(Eaccessor)
	{
		return _SourceRadius.Get();
	}

	void sphere_light_component::SetSourceRadius(Eaccessor, double InSourceRadius)
	{
		_SourceRadius.Set(InSourceRadius, this);
		UpdateSourceRadius();
	}

	void sphere_light_component::OnRep__SourceRadius()
	{
		UpdateSourceRadius();
	}

	void sphere_light_component::UpdateSourceRadius()
	{
		PushLightChange<UPointLightComponent>(ELightFragmentFlags::Light, [this](TNotNull<UPointLightComponent*> PointLight)
		{
			PointLight->SetSourceRadius(static_cast<float>(_SourceRadius.Get()));
		});
	}

	void sphere_light_component::UpdateFalloff()
	{
		PushLightChange<UPointLightComponent>(ELightFragmentFlags::Light, [this](TNotNull<UPointLightComponent*> PointLight)
		{
			PointLight->SetUseInverseSquaredFalloff(UseInverseSquaredFalloff.Get());
			PointLight->SetLightFalloffExponent(static_cast<float>(LightFalloffExponent.Get()));
		});
	}

	void sphere_light_component::GetBoundedGlobalBox(FBoundedBox& OutBoundedBox) const
	{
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

	void sphere_light_component::GetBoundedLocalBox(FBoundedBox& OutBoundedBox) const
	{
		// In the entity's own space, like the spot light and the mesh components: the local transform places the entity, not its bounds,
		// so it needs no transform component. An unset radius still lights with UnsetAttenuationRadius, so the bounds use it too.
		const FSphere Sphere(FVector::ZeroVector, _AttenuationRadius.Get().Get(UnsetAttenuationRadius));
		OutBoundedBox = FBoundedBox::FromFBox(FBox(Sphere));
	}

	/////////////////////////////////////////////////////////////////////////////////
	// FN1 Internal Extensions BEGIN

#if WITH_EDITOR
	void sphere_light_component::SetUseInverseSquaredFalloff(const bool bUseInverseSquaredFalloff)
	{
		UseInverseSquaredFalloff.Init(bUseInverseSquaredFalloff, this);
		UpdateFalloff();
	}

	void sphere_light_component::SetLightFalloffExponent(const double InLightFalloffExponent)
	{
		LightFalloffExponent.Init(InLightFalloffExponent, this);
		UpdateFalloff();
	}
#endif // WITH_EDITOR

	// FN1 Internal Extensions END
	/////////////////////////////////////////////////////////////////////////////////
} // namespace verse
