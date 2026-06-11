// Copyright Epic Games, Inc. All Rights Reserved.

#include "SpotLightEntityComponent.h"

#include "Components/SpotLightComponent.h"
#include "LightEntityComponent_Internal.h"
#include "TransformEntityComponent.h"
#include "VerseVM/VVMNames.h"
#include "Engine/Scene.h"

#include "SceneGraph.spot_light_component.gen.ipp"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SpotLightEntityComponent)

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

				// This will do nothing in an ordinary editor context, but we need to do this to ensure changes get pushed to the proxy in PIE
				UpdateProxyInnerConeAngleDegrees();
				UpdateProxyOuterConeAngleDegrees();
			}
			else if (VerseName == TEXT("_OuterConeAngleDegrees"))
			{
				_InnerConeAngleDegrees.Set(FMath::Min(_InnerConeAngleDegrees.Get(), _OuterConeAngleDegrees.Get()), this);

				// This will do nothing in an ordinary editor context, but we need to do this to ensure changes get pushed to the proxy in PIE
				UpdateProxyInnerConeAngleDegrees();
				UpdateProxyOuterConeAngleDegrees();
			}
		}

		Super::PostEditChangeProperty(PropertyChangedEvent);
	}

#endif

	ALightProxyActor* spot_light_component::CreateProxyLightActor()
	{
		return LightEntityComponentInternal::SpawnDerivedLightProxyActor<ASpotLightProxyActor>(GetWorldChecked());
	}

	USpotLightComponent* spot_light_component::GetSpotLightComponent_Mutable()
	{
		return Cast<USpotLightComponent>(GetProxyLightComponent_Mutable());
	}

	void spot_light_component::OnAddedToSceneInternal()
	{
		Super::OnAddedToSceneInternal();

		UpdateIntensity();
		UpdateAttenuationRadius();
		UpdateInnerConeAngleDegrees();
		UpdateOuterConeAngleDegrees();
		UpdateSourceRadius();

		/////////////////////////////////////////////////////////////////////////////////
		// FN1 Internal Extensions BEGIN

		if (USpotLightComponent* SpotLightComponent = Cast<USpotLightComponent>(GetProxyLightComponent_Mutable()))
		{
			SpotLightComponent->SetUseInverseSquaredFalloff(UseInverseSquaredFalloff.Get());
			SpotLightComponent->SetLightFalloffExponent(LightFalloffExponent.Get());
		}

		// FN1 Internal Extensions END
		/////////////////////////////////////////////////////////////////////////////////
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
		if (USpotLightComponent* SpotLightComponent = Cast<USpotLightComponent>(GetProxyLightComponent_Mutable()))
		{
			SpotLightComponent->SetIntensity(_Intensity.Get());
		}
	}

	// AttenuationRadius

	TOptional<double> spot_light_component::GetAttenuationRadius(Eaccessor)
	{
		return _AttenuationRadius.Get();
	}

	void spot_light_component::SetAttenuationRadius(Eaccessor, TOptional<double> const& InAttenuationRadius)
	{
		_AttenuationRadius.Set(InAttenuationRadius, this);
	}

	void spot_light_component::OnRep__AttenuationRadius()
	{
		UpdateAttenuationRadius();
	}

	void spot_light_component::UpdateAttenuationRadius()
	{
		if (USpotLightComponent* SpotLightComponent = Cast<USpotLightComponent>(GetProxyLightComponent_Mutable()))
		{
			SpotLightComponent->SetAttenuationRadius(_AttenuationRadius.Get().Get(10000.0f));
		}
	}

	// Source Radius

	double spot_light_component::GetSourceRadius(Eaccessor)
	{
		return _SourceRadius.Get();
	}

	void spot_light_component::SetSourceRadius(Eaccessor, double InSourceRadius)
	{
		_SourceRadius.Set(InSourceRadius, this);
	}

	void spot_light_component::OnRep__SourceRadius()
	{
		UpdateSourceRadius();
	}

	void spot_light_component::UpdateSourceRadius()
	{
		if (USpotLightComponent* SpotLightComponent = Cast<USpotLightComponent>(GetProxyLightComponent_Mutable()))
		{
			SpotLightComponent->SetSourceRadius(_SourceRadius.Get());
		}
	}

	// Inner Cone Angle Degrees

	double spot_light_component::GetInnerConeAngleDegrees(Eaccessor)
	{
		return _InnerConeAngleDegrees.Get();
	}

	void spot_light_component::SetInnerConeAngleDegrees(Eaccessor, double InInnerConeAngleDegrees)
	{
		_InnerConeAngleDegrees.Set(InInnerConeAngleDegrees, this);
	}

	void spot_light_component::OnRep__InnerConeAngleDegrees()
	{
		UpdateInnerConeAngleDegrees();
	}

	void spot_light_component::UpdateInnerConeAngleDegrees()
	{
		ConstrainOuterConeRadius();
		UpdateProxyInnerConeAngleDegrees();
	}

	void spot_light_component::UpdateProxyInnerConeAngleDegrees()
	{
		if (USpotLightComponent* SpotLightComponent=Cast<USpotLightComponent>(GetProxyLightComponent_Mutable()))
		{
			SpotLightComponent->SetInnerConeAngle(_InnerConeAngleDegrees.Get());
		}
	}

	void spot_light_component::ConstrainInnerConeRadius()
	{
		const double InnerConeAngleDegreesCurrent = _InnerConeAngleDegrees.Get();
		const double OuterConeAngleDegreesCurrent = _OuterConeAngleDegrees.Get();

		if (InnerConeAngleDegreesCurrent > OuterConeAngleDegreesCurrent)
		{
			_InnerConeAngleDegrees.Set(OuterConeAngleDegreesCurrent, this);
			UpdateProxyInnerConeAngleDegrees();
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
	}

	void spot_light_component::OnRep__OuterConeAngleDegrees()
	{
		UpdateOuterConeAngleDegrees();
	}

	void spot_light_component::UpdateOuterConeAngleDegrees()
	{
		ConstrainInnerConeRadius();
		UpdateProxyOuterConeAngleDegrees();
	}

	void spot_light_component::UpdateProxyOuterConeAngleDegrees()
	{
		if (USpotLightComponent* SpotLightComponent = Cast<USpotLightComponent>(GetProxyLightComponent_Mutable()))
		{
			SpotLightComponent->SetOuterConeAngle(_OuterConeAngleDegrees.Get());
		}
	}

	void spot_light_component::ConstrainOuterConeRadius()
	{
		const double InnerConeAngleDegreesCurrent = _InnerConeAngleDegrees.Get();
		const double OuterConeAngleDegreesCurrent = _OuterConeAngleDegrees.Get();

		if (OuterConeAngleDegreesCurrent < InnerConeAngleDegreesCurrent)
		{
			_OuterConeAngleDegrees.Set(InnerConeAngleDegreesCurrent, this);
			UpdateProxyOuterConeAngleDegrees();
		}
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

		if (USpotLightComponent* LightComponent = GetSpotLightComponent_Mutable())
		{
			LightComponent->SetUseInverseSquaredFalloff(bUseInverseSquaredFalloff);
		}
	}

	void spot_light_component::SetLightFalloffExponent(const double InLightFalloffExponent)
	{
		LightFalloffExponent.Init(InLightFalloffExponent, this);

		if (USpotLightComponent* LightComponent = GetSpotLightComponent_Mutable())
		{
			LightComponent->SetLightFalloffExponent(InLightFalloffExponent);
		}
	}
#endif // WITH_EDITOR

	// FN1 Internal Extensions END
	/////////////////////////////////////////////////////////////////////////////////
} // namespace verse

// Proxy actor
ASpotLightProxyActor::ASpotLightProxyActor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer.SetDefaultSubobjectClass(LightComponentName, USpotLightComponent::StaticClass()))
{
	// Set defaults on the proxy components
	if (USpotLightComponent* LightComp = Cast<USpotLightComponent>(GetLightComponent_Mutable()))
	{
		LightComp->SetIntensityUnits(ELightUnits::Candelas);
	}
}
