// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SpotLightEntityComponent.h"

#include "Components/SpotLightComponent.h"
#include "Light/MassEngineLightFragments.h"
#include "Lights/LightUnitConversion.h"
#include "Misc/NotNull.h"
#include "TransformEntityComponent.h"
#include "VerseVM/VVMNames.h"

#include "SceneGraph.spot_light_component.gen.ipp"

namespace verse
{
	SPOT_LIGHT_COMPONENT_IMPL();

#if WITH_EDITOR

	void spot_light_component::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
	{
		if (PropertyChangedEvent.Property)
		{
			const FString VerseName = Verse::Names::UEPropToVerseName(PropertyChangedEvent.Property->GetFName());
			if (VerseName == TEXT("_InnerConeAngleDegrees"))
			{
				_OuterConeAngleDegrees.Set(FMath::Max(_InnerConeAngleDegrees.Get(), _OuterConeAngleDegrees.Get()), this);

				// This will do nothing in an ordinary editor context, but we need to do this to ensure changes get pushed to the presentation in PIE
				UpdateInnerConeAngleDegrees();
				UpdateOuterConeAngleDegrees();
			}
			else if (VerseName == TEXT("_OuterConeAngleDegrees"))
			{
				_InnerConeAngleDegrees.Set(FMath::Min(_InnerConeAngleDegrees.Get(), _OuterConeAngleDegrees.Get()), this);

				// This will do nothing in an ordinary editor context, but we need to do this to ensure changes get pushed to the presentation in PIE
				UpdateInnerConeAngleDegrees();
				UpdateOuterConeAngleDegrees();
			}
		}

		Super::PostEditChangeProperty(PropertyChangedEvent);
	}

#endif

	void spot_light_component::PushValuesToLightComponent()
	{
		Super::PushValuesToLightComponent();
		UpdateIntensity();
		UpdateAttenuationRadius();
		UpdateSourceRadius();
		UpdateInnerConeAngleDegrees();
		UpdateOuterConeAngleDegrees();
		UpdateFalloff();
	}

	void spot_light_component::FillLightFragments(FMassLightFragment& OutLight, FMassLightRadianceFragment& OutRadiance, FMassLightInfluenceFragment& OutInfluence
		, FMassLightAssetsFragment& OutAssets) const
	{
		Super::FillLightFragments(OutLight, OutRadiance, OutInfluence, OutAssets);

		OutLight.LightType = EMassLightType::Spot;
		OutLight.SourceRadius = static_cast<float>(_SourceRadius.Get());
		OutLight.InnerConeAngle = static_cast<float>(_InnerConeAngleDegrees.Get());
		OutLight.OuterConeAngle = static_cast<float>(_OuterConeAngleDegrees.Get());
		OutLight.bUseInverseSquaredFalloff = UseInverseSquaredFalloff.Get();
		OutLight.LightFalloffExponent = static_cast<float>(LightFalloffExponent.Get());
		OutRadiance.Intensity = static_cast<float>(_Intensity.Get());
		OutInfluence.AttenuationRadius = static_cast<float>(_AttenuationRadius.Get().Get(UnsetAttenuationRadius));
	}

	// Intensity

	double spot_light_component::GetIntensity(Eaccessor)
	{
		return _Intensity.Get();
	}

	void spot_light_component::SetIntensity(Eaccessor, double InIntensity)
	{
		_Intensity.Set(InIntensity, this);
		UpdateIntensity();
	}

	void spot_light_component::OnRep__Intensity()
	{
		UpdateIntensity();
	}

	void spot_light_component::UpdateIntensity()
	{
		PushLightChange<USpotLightComponent>(ELightFragmentFlags::Radiance, [this](TNotNull<USpotLightComponent*> SpotLight)
		{
			SpotLight->SetIntensity(static_cast<float>(_Intensity.Get()));
		});
	}

	// AttenuationRadius

	TOptional<double> spot_light_component::GetAttenuationRadius(Eaccessor)
	{
		return _AttenuationRadius.Get();
	}

	void spot_light_component::SetAttenuationRadius(Eaccessor, TOptional<double> const& InAttenuationRadius)
	{
		_AttenuationRadius.Set(InAttenuationRadius, this);
		UpdateAttenuationRadius();
	}

	void spot_light_component::OnRep__AttenuationRadius()
	{
		UpdateAttenuationRadius();
	}

	void spot_light_component::UpdateAttenuationRadius()
	{
		PushLightChange<USpotLightComponent>(ELightFragmentFlags::Influence, [this](TNotNull<USpotLightComponent*> SpotLight)
		{
			SpotLight->SetAttenuationRadius(static_cast<float>(_AttenuationRadius.Get().Get(UnsetAttenuationRadius)));
		});
	}

	// Source Radius

	double spot_light_component::GetSourceRadius(Eaccessor)
	{
		return _SourceRadius.Get();
	}

	void spot_light_component::SetSourceRadius(Eaccessor, double InSourceRadius)
	{
		_SourceRadius.Set(InSourceRadius, this);
		UpdateSourceRadius();
	}

	void spot_light_component::OnRep__SourceRadius()
	{
		UpdateSourceRadius();
	}

	void spot_light_component::UpdateSourceRadius()
	{
		PushLightChange<USpotLightComponent>(ELightFragmentFlags::Light, [this](TNotNull<USpotLightComponent*> SpotLight)
		{
			SpotLight->SetSourceRadius(static_cast<float>(_SourceRadius.Get()));
		});
	}

	// Inner Cone Angle Degrees

	double spot_light_component::GetInnerConeAngleDegrees(Eaccessor)
	{
		return _InnerConeAngleDegrees.Get();
	}

	void spot_light_component::SetInnerConeAngleDegrees(Eaccessor, double InInnerConeAngleDegrees)
	{
		// The authored angles stay independent at runtime; both presentations clamp inner to outer when they read the pair.
		_InnerConeAngleDegrees.Set(InInnerConeAngleDegrees, this);
		UpdateInnerConeAngleDegrees();
	}

	void spot_light_component::OnRep__InnerConeAngleDegrees()
	{
		UpdateInnerConeAngleDegrees();
	}

	void spot_light_component::UpdateInnerConeAngleDegrees()
	{
		PushLightChange<USpotLightComponent>(ELightFragmentFlags::Light, [this](TNotNull<USpotLightComponent*> SpotLight)
		{
			SpotLight->SetInnerConeAngle(static_cast<float>(_InnerConeAngleDegrees.Get()));
		});
	}

	// Outer Cone Angle Degrees

	double spot_light_component::GetOuterConeAngleDegrees(Eaccessor)
	{
		return _OuterConeAngleDegrees.Get();
	}

	void spot_light_component::SetOuterConeAngleDegrees(Eaccessor, double InOuterConeAngleDegrees)
	{
		// The authored angles stay independent at runtime; both presentations clamp inner to outer when they read the pair.
		_OuterConeAngleDegrees.Set(InOuterConeAngleDegrees, this);
		UpdateOuterConeAngleDegrees();
	}

	void spot_light_component::OnRep__OuterConeAngleDegrees()
	{
		UpdateOuterConeAngleDegrees();
	}

	void spot_light_component::UpdateOuterConeAngleDegrees()
	{
		PushLightChange<USpotLightComponent>(ELightFragmentFlags::Light, [this](TNotNull<USpotLightComponent*> SpotLight)
		{
			SpotLight->SetOuterConeAngle(static_cast<float>(_OuterConeAngleDegrees.Get()));
		});
	}

	void spot_light_component::UpdateFalloff()
	{
		PushLightChange<USpotLightComponent>(ELightFragmentFlags::Light, [this](TNotNull<USpotLightComponent*> SpotLight)
		{
			SpotLight->SetUseInverseSquaredFalloff(UseInverseSquaredFalloff.Get());
			SpotLight->SetLightFalloffExponent(static_cast<float>(LightFalloffExponent.Get()));
		});
	}

	/** Bounding sphere of the cone in the entity's own space, where the light points along +X. */
	static FSphere ComputeSpotLightConeSphere(double AttenuationRadius, double InnerConeAngleDegrees, double OuterConeAngleDegrees)
	{
		// The renderer draws the cone with the angles clamped like USpotLightComponent does, so the bounds use the same clamp;
		// an unclamped angle past 90 degrees would also make ComputeBoundingSphereForCone undersize the cone.
		const double OuterConeAngleRadians = UE::Lights::ClampSpotConeAngles(static_cast<float>(InnerConeAngleDegrees), static_cast<float>(OuterConeAngleDegrees)).Y;
		return FMath::ComputeBoundingSphereForCone(FVector::ZeroVector, FVector::ForwardVector, AttenuationRadius, FMath::Cos(OuterConeAngleRadians), FMath::Sin(OuterConeAngleRadians));
	}

	void spot_light_component::GetBoundedGlobalBox(FBoundedBox& OutBoundedBox) const
	{
		// An unset radius still lights with UnsetAttenuationRadius, so the bounds use it too. The entity's scale applies, as it does to the local box.
		if (TransformComponent.IsValid())
		{
			const FSphere Sphere = ComputeSpotLightConeSphere(_AttenuationRadius.Get().Get(UnsetAttenuationRadius), _InnerConeAngleDegrees.Get(), _OuterConeAngleDegrees.Get());
			OutBoundedBox = FBoundedBox::FromFBox(ComputeGlobalSphereBox(Sphere, TransformComponent->GetGlobalFTransform()));
		}
		else
		{
			OutBoundedBox = FBoundedBox();
		}
	}

	void spot_light_component::GetBoundedLocalBox(FBoundedBox& OutBoundedBox) const
	{
		// In the entity's own space, so it needs no transform component. An unset radius still lights with UnsetAttenuationRadius, so the bounds use it too.
		OutBoundedBox = FBoundedBox::FromFBox(FBox(ComputeSpotLightConeSphere(_AttenuationRadius.Get().Get(UnsetAttenuationRadius), _InnerConeAngleDegrees.Get(), _OuterConeAngleDegrees.Get())));
	}

	/////////////////////////////////////////////////////////////////////////////////
	// FN1 Internal Extensions BEGIN

#if WITH_EDITOR
	void spot_light_component::SetUseInverseSquaredFalloff(const bool bUseInverseSquaredFalloff)
	{
		UseInverseSquaredFalloff.Init(bUseInverseSquaredFalloff, this);
		UpdateFalloff();
	}

	void spot_light_component::SetLightFalloffExponent(const double InLightFalloffExponent)
	{
		LightFalloffExponent.Init(InLightFalloffExponent, this);
		UpdateFalloff();
	}
#endif // WITH_EDITOR

	// FN1 Internal Extensions END
	/////////////////////////////////////////////////////////////////////////////////
} // namespace verse
