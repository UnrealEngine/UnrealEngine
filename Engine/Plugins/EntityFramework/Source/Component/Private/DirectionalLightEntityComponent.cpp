// Copyright Epic Games, Inc. All Rights Reserved.

#include "DirectionalLightEntityComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "LightEntityComponent_Internal.h"
#include "SceneGraph.directional_light_component.gen.ipp"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DirectionalLightEntityComponent)

namespace verse
{
	DIRECTIONAL_LIGHT_COMPONENT_IMPL();

	ALightProxyActor* directional_light_component::CreateProxyLightActor()
	{
		return LightEntityComponentInternal::SpawnDerivedLightProxyActor<ADirectionalLightProxyActor>(GetWorldChecked());
	}

	UDirectionalLightComponent* directional_light_component::GetDirectionalLightComponent_Mutable()
	{
		return Cast<UDirectionalLightComponent>(GetProxyLightComponent_Mutable());
	}

	void directional_light_component::OnAddedToSceneInternal()
	{
		Super::OnAddedToSceneInternal();

		UpdateIlluminance();
		UpdateSourceAngleDegrees();

		/////////////////////////////////////////////////////////////////////////////////
		// FN1 Internal Extensions BEGIN

		if (UDirectionalLightComponent* LightComponent = Cast<UDirectionalLightComponent>(GetProxyLightComponent_Mutable()))
		{
			LightComponent->SetDynamicShadowDistanceMovableLight(DynamicShadowDistance.Get());
			LightComponent->SetDynamicShadowDistanceStationaryLight(DynamicShadowDistance.Get());
			LightComponent->SetDynamicShadowCascades(NumDynamicShadowCascades.Get());
			LightComponent->SetCascadeDistributionExponent(CascadeDistributionExponent.Get());
			LightComponent->SetCascadeTransitionFraction(CascadeTransitionFraction.Get());
			LightComponent->SetShadowDistanceFadeoutFraction(CascadeDistanceFadeoutFraction.Get());
			LightComponent->FarShadowCascadeCount = FarShadowCascadeCount.Get();
			LightComponent->FarShadowDistance = FarShadowDistance.Get();
			LightComponent->SetEnableLightShaftOcclusion(EnableLightShaftOcclusion.Get());
			LightComponent->SetOcclusionMaskDarkness(OcclusionMaskDarkness.Get());
			LightComponent->SetOcclusionDepthRange(OcclusionDepthRange.Get());
		}

		// FN1 Internal Extensions END
		/////////////////////////////////////////////////////////////////////////////////
	}

	// Illuminance

	double directional_light_component::GetIlluminance(Eaccessor)
	{
		return _Illuminance.Get();
	}
	
	void directional_light_component::SetIlluminance(Eaccessor, double InIlluminance)
	{
		_Illuminance.Set(InIlluminance, this);
		UpdateIlluminance();
	}

	void directional_light_component::OnRep__Illuminance()
	{
		UpdateIlluminance();
	}

	void directional_light_component::UpdateIlluminance()
	{
		if (UDirectionalLightComponent* LightComponent = Cast<UDirectionalLightComponent>(GetProxyLightComponent_Mutable()))
		{
			LightComponent->SetIntensity(_Illuminance.Get());
		}
	}

	// SourceAngleDegrees

	double directional_light_component::GetSourceAngleDegrees(Eaccessor)
	{
		return _SourceAngleDegrees.Get();
	}
	
	void directional_light_component::SetSourceAngleDegrees(Eaccessor, double InSourceAngleDegrees)
	{
		_SourceAngleDegrees.Set(InSourceAngleDegrees, this);
		UpdateSourceAngleDegrees();
	}

	void directional_light_component::OnRep__SourceAngleDegrees()
	{
		UpdateSourceAngleDegrees();
	}

	void directional_light_component::UpdateSourceAngleDegrees()
	{
		if (UDirectionalLightComponent* LightComponent = Cast<UDirectionalLightComponent>(GetProxyLightComponent_Mutable()))
		{
			LightComponent->SetLightSourceAngle(_SourceAngleDegrees.Get());
		}
	}

	/////////////////////////////////////////////////////////////////////////////////
	// FN1 Internal Extensions BEGIN

#if WITH_EDITOR
	void directional_light_component::SetDynamicShadowDistance(const double InDynamicShadowDistance)
	{
		DynamicShadowDistance.Init(InDynamicShadowDistance, this);

		if (UDirectionalLightComponent* LightComponent = GetDirectionalLightComponent_Mutable())
		{
			LightComponent->SetDynamicShadowDistanceMovableLight(InDynamicShadowDistance);
			LightComponent->SetDynamicShadowDistanceStationaryLight(InDynamicShadowDistance);
		}
	}

	void directional_light_component::SetNumDynamicShadowCascades(const int64 InNumDynamicShadowCascades)
	{
		NumDynamicShadowCascades.Init(InNumDynamicShadowCascades, this);

		if (UDirectionalLightComponent* LightComponent = GetDirectionalLightComponent_Mutable())
		{
			LightComponent->SetDynamicShadowCascades(InNumDynamicShadowCascades);
		}
	}

	void directional_light_component::SetCascadeDistributionExponent(const double InCascadeDistributionExponent)
	{
		CascadeDistributionExponent.Init(InCascadeDistributionExponent, this);

		if (UDirectionalLightComponent* LightComponent = GetDirectionalLightComponent_Mutable())
		{
			LightComponent->SetCascadeDistributionExponent(InCascadeDistributionExponent);
		}
	}

	void directional_light_component::SetCascadeTransitionFraction(const double InCascadeTransitionFraction)
	{
		CascadeTransitionFraction.Init(InCascadeTransitionFraction, this);

		if (UDirectionalLightComponent* LightComponent = GetDirectionalLightComponent_Mutable())
		{
			LightComponent->SetCascadeTransitionFraction(InCascadeTransitionFraction);
		}
	}

	void directional_light_component::SetCascadeDistanceFadeoutFraction(const double InCascadeDistanceFadeoutFraction)
	{
		CascadeDistanceFadeoutFraction.Init(InCascadeDistanceFadeoutFraction, this);

		if (UDirectionalLightComponent* LightComponent = GetDirectionalLightComponent_Mutable())
		{
			LightComponent->SetShadowDistanceFadeoutFraction(InCascadeDistanceFadeoutFraction);
		}
	}

	void directional_light_component::SetFarShadowCascadeCount(const int64 InFarShadowCascadeCount)
	{
		FarShadowCascadeCount.Init(InFarShadowCascadeCount, this);

		if (UDirectionalLightComponent* LightComponent = GetDirectionalLightComponent_Mutable())
		{
			LightComponent->FarShadowCascadeCount = InFarShadowCascadeCount;
		}
	}

	void directional_light_component::SetFarShadowDistance(const double InFarShadowDistance)
	{
		FarShadowDistance.Init(InFarShadowDistance, this);

		if (UDirectionalLightComponent* LightComponent = GetDirectionalLightComponent_Mutable())
		{
			LightComponent->FarShadowDistance = InFarShadowDistance;
		}
	}

	void directional_light_component::SetEnableLightShaftOcclusion(const bool bEnableLightShaftOcclusion)
	{
		EnableLightShaftOcclusion.Init(bEnableLightShaftOcclusion, this);

		if (UDirectionalLightComponent* LightComponent = GetDirectionalLightComponent_Mutable())
		{
			LightComponent->SetEnableLightShaftOcclusion(bEnableLightShaftOcclusion);
		}
	}

	void directional_light_component::SetOcclusionMaskDarkness(const double InOcclusionMaskDarkness)
	{
		OcclusionMaskDarkness.Init(InOcclusionMaskDarkness, this);

		if (UDirectionalLightComponent* LightComponent = GetDirectionalLightComponent_Mutable())
		{
			LightComponent->SetOcclusionMaskDarkness(InOcclusionMaskDarkness);
		}
	}

	void directional_light_component::SetOcclusionDepthRange(const double InOcclusionDepthRange)
	{
		OcclusionDepthRange.Init(InOcclusionDepthRange, this);

		if (UDirectionalLightComponent* LightComponent = GetDirectionalLightComponent_Mutable())
		{
			LightComponent->SetOcclusionDepthRange(InOcclusionDepthRange);
		}
	}
#endif // WITH_EDITOR

	// FN1 Internal Extensions END
	/////////////////////////////////////////////////////////////////////////////////
} // namespace verse

// Proxy actor
ADirectionalLightProxyActor::ADirectionalLightProxyActor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer.SetDefaultSubobjectClass(LightComponentName, UDirectionalLightComponent::StaticClass()))
{

}
