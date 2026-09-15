// Copyright Epic Games, Inc. All Rights Reserved.

#include "SpotLightEntityComponent.h"

#include "Components/SpotLightComponent.h"
#include "Light/MassEngineLightFragments.h"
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

	void spot_light_component::OnInitializedInternal()
	{
		// The two angles are authored independently, so restore inner <= outer before either presentation reads them.
		ConstrainOuterConeRadius();

		Super::OnInitializedInternal();
	}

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
		PushLightChange<USpotLightComponent>([this](TNotNull<USpotLightComponent*> SpotLight)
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
		PushLightChange<USpotLightComponent>([this](TNotNull<USpotLightComponent*> SpotLight)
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
		PushLightChange<USpotLightComponent>([this](TNotNull<USpotLightComponent*> SpotLight)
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
		_InnerConeAngleDegrees.Set(InInnerConeAngleDegrees, this);
		ConstrainOuterConeRadius();
		UpdateInnerConeAngleDegrees();
		UpdateOuterConeAngleDegrees();
	}

	void spot_light_component::OnRep__InnerConeAngleDegrees()
	{
		ConstrainOuterConeRadius();
		UpdateInnerConeAngleDegrees();
		UpdateOuterConeAngleDegrees();
	}

	void spot_light_component::UpdateInnerConeAngleDegrees()
	{
		PushLightChange<USpotLightComponent>([this](TNotNull<USpotLightComponent*> SpotLight)
		{
			SpotLight->SetInnerConeAngle(static_cast<float>(_InnerConeAngleDegrees.Get()));
		});
	}

	void spot_light_component::ConstrainInnerConeRadius()
	{
		const double InnerConeAngleDegreesCurrent = _InnerConeAngleDegrees.Get();
		const double OuterConeAngleDegreesCurrent = _OuterConeAngleDegrees.Get();

		if (InnerConeAngleDegreesCurrent > OuterConeAngleDegreesCurrent)
		{
			_InnerConeAngleDegrees.Set(OuterConeAngleDegreesCurrent, this);
		}
	}

	// Outer Cone Angle Degrees

	double spot_light_component::GetOuterConeAngleDegrees(Eaccessor)
	{
		return _OuterConeAngleDegrees.Get();
	}

	void spot_light_component::SetOuterConeAngleDegrees(Eaccessor, double InOuterConeAngleDegrees)
	{
		_OuterConeAngleDegrees.Set(InOuterConeAngleDegrees, this);
		ConstrainInnerConeRadius();
		UpdateInnerConeAngleDegrees();
		UpdateOuterConeAngleDegrees();
	}

	void spot_light_component::OnRep__OuterConeAngleDegrees()
	{
		ConstrainInnerConeRadius();
		UpdateInnerConeAngleDegrees();
		UpdateOuterConeAngleDegrees();
	}

	void spot_light_component::UpdateOuterConeAngleDegrees()
	{
		PushLightChange<USpotLightComponent>([this](TNotNull<USpotLightComponent*> SpotLight)
		{
			SpotLight->SetOuterConeAngle(static_cast<float>(_OuterConeAngleDegrees.Get()));
		});
	}

	void spot_light_component::ConstrainOuterConeRadius()
	{
		const double InnerConeAngleDegreesCurrent = _InnerConeAngleDegrees.Get();
		const double OuterConeAngleDegreesCurrent = _OuterConeAngleDegrees.Get();

		if (OuterConeAngleDegreesCurrent < InnerConeAngleDegreesCurrent)
		{
			_OuterConeAngleDegrees.Set(InnerConeAngleDegreesCurrent, this);
		}
	}

	void spot_light_component::UpdateFalloff()
	{
		PushLightChange<USpotLightComponent>([this](TNotNull<USpotLightComponent*> SpotLight)
		{
			SpotLight->SetUseInverseSquaredFalloff(UseInverseSquaredFalloff.Get());
			SpotLight->SetLightFalloffExponent(static_cast<float>(LightFalloffExponent.Get()));
		});
	}

	void spot_light_component::GetBoundedGlobalBox(FBoundedBox& OutBoundedBox) const
	{
		if (TransformComponent.IsValid() && _AttenuationRadius.Get().IsSet())
		{
			FSphere::FReal CosConeAngle = FMath::Cos(_OuterConeAngleDegrees.Get() * UE_PI / 180.0);
			FSphere::FReal SinConeAngle = FMath::Sin(_OuterConeAngleDegrees.Get() * UE_PI / 180.0);
			const FSphere Sphere = FMath::ComputeBoundingSphereForCone(TransformComponent->GetGlobalFTransform().GetTranslation(), TransformComponent->GetGlobalFTransform().GetRotation().GetForwardVector(), _AttenuationRadius.Get().GetValue(), CosConeAngle, SinConeAngle);
			OutBoundedBox = FBoundedBox::FromFBox(FBox(Sphere));
		}
		else
		{
			OutBoundedBox = FBoundedBox();
		}
	}

	void spot_light_component::GetBoundedLocalBox(FBoundedBox& OutBoundedBox) const
	{
		if (TransformComponent.IsValid() && _AttenuationRadius.Get().IsSet())
		{
			FSphere::FReal CosConeAngle = FMath::Cos(_OuterConeAngleDegrees.Get() * UE_PI / 180.0);
			FSphere::FReal SinConeAngle = FMath::Sin(_OuterConeAngleDegrees.Get() * UE_PI / 180.0);
			const FSphere Sphere = FMath::ComputeBoundingSphereForCone(FVector::ZeroVector, FVector::ForwardVector, _AttenuationRadius.Get().GetValue(), CosConeAngle, SinConeAngle);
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
