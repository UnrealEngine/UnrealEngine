// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DirectionalLightEntityComponent.h"

#include "Components/DirectionalLightComponent.h"
#include "Misc/NotNull.h"

#include "SceneGraph.directional_light_component.gen.ipp"

namespace verse
{
	DIRECTIONAL_LIGHT_COMPONENT_IMPL();

	void directional_light_component::OnAddedToSceneInternal()
	{
		Super::OnAddedToSceneInternal();

		UpdateIlluminance();
		UpdateSourceAngleDegrees();
		UpdateShadowAndOcclusionSettings();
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
		PushLightChange<UDirectionalLightComponent>(ELightFragmentFlags::None
			, [this](TNotNull<UDirectionalLightComponent*> DirectionalLight)
		{
			DirectionalLight->SetIntensity(static_cast<float>(_Illuminance.Get()));
		});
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
		PushLightChange<UDirectionalLightComponent>(ELightFragmentFlags::None
			, [this](TNotNull<UDirectionalLightComponent*> DirectionalLight)
		{
			DirectionalLight->SetLightSourceAngle(static_cast<float>(_SourceAngleDegrees.Get()));
		});
	}

	void directional_light_component::UpdateShadowAndOcclusionSettings()
	{
		PushLightChange<UDirectionalLightComponent>(ELightFragmentFlags::None
			, [this](TNotNull<UDirectionalLightComponent*> DirectionalLight)
		{
			DirectionalLight->SetDynamicShadowDistanceMovableLight(static_cast<float>(DynamicShadowDistance.Get()));
			DirectionalLight->SetDynamicShadowDistanceStationaryLight(static_cast<float>(DynamicShadowDistance.Get()));
			DirectionalLight->SetDynamicShadowCascades(static_cast<int32>(NumDynamicShadowCascades.Get()));
			DirectionalLight->SetCascadeDistributionExponent(static_cast<float>(CascadeDistributionExponent.Get()));
			DirectionalLight->SetCascadeTransitionFraction(static_cast<float>(CascadeTransitionFraction.Get()));
			DirectionalLight->SetShadowDistanceFadeoutFraction(static_cast<float>(CascadeDistanceFadeoutFraction.Get()));
			DirectionalLight->FarShadowCascadeCount = static_cast<int32>(FarShadowCascadeCount.Get());
			DirectionalLight->FarShadowDistance = static_cast<float>(FarShadowDistance.Get());
			DirectionalLight->SetEnableLightShaftOcclusion(EnableLightShaftOcclusion.Get());
			DirectionalLight->SetOcclusionMaskDarkness(static_cast<float>(OcclusionMaskDarkness.Get()));
			DirectionalLight->SetOcclusionDepthRange(static_cast<float>(OcclusionDepthRange.Get()));
		});
	}

	/////////////////////////////////////////////////////////////////////////////////
	// FN1 Internal Extensions BEGIN

#if WITH_EDITOR
	void directional_light_component::SetDynamicShadowDistance(const double InDynamicShadowDistance)
	{
		DynamicShadowDistance.Init(InDynamicShadowDistance, this);
		PushLightChange<UDirectionalLightComponent>(ELightFragmentFlags::None
			, [InDynamicShadowDistance](TNotNull<UDirectionalLightComponent*> DirectionalLight)
		{
			DirectionalLight->SetDynamicShadowDistanceMovableLight(static_cast<float>(InDynamicShadowDistance));
			DirectionalLight->SetDynamicShadowDistanceStationaryLight(static_cast<float>(InDynamicShadowDistance));
		});
	}

	void directional_light_component::SetNumDynamicShadowCascades(const int64 InNumDynamicShadowCascades)
	{
		NumDynamicShadowCascades.Init(InNumDynamicShadowCascades, this);
		PushLightChange<UDirectionalLightComponent>(ELightFragmentFlags::None
			, [InNumDynamicShadowCascades](TNotNull<UDirectionalLightComponent*> DirectionalLight)
		{
			DirectionalLight->SetDynamicShadowCascades(static_cast<int32>(InNumDynamicShadowCascades));
		});
	}

	void directional_light_component::SetCascadeDistributionExponent(const double InCascadeDistributionExponent)
	{
		CascadeDistributionExponent.Init(InCascadeDistributionExponent, this);
		PushLightChange<UDirectionalLightComponent>(ELightFragmentFlags::None
			, [InCascadeDistributionExponent](TNotNull<UDirectionalLightComponent*> DirectionalLight)
		{
			DirectionalLight->SetCascadeDistributionExponent(static_cast<float>(InCascadeDistributionExponent));
		});
	}

	void directional_light_component::SetCascadeTransitionFraction(const double InCascadeTransitionFraction)
	{
		CascadeTransitionFraction.Init(InCascadeTransitionFraction, this);
		PushLightChange<UDirectionalLightComponent>(ELightFragmentFlags::None
			, [InCascadeTransitionFraction](TNotNull<UDirectionalLightComponent*> DirectionalLight)
		{
			DirectionalLight->SetCascadeTransitionFraction(static_cast<float>(InCascadeTransitionFraction));
		});
	}

	void directional_light_component::SetCascadeDistanceFadeoutFraction(const double InCascadeDistanceFadeoutFraction)
	{
		CascadeDistanceFadeoutFraction.Init(InCascadeDistanceFadeoutFraction, this);
		PushLightChange<UDirectionalLightComponent>(ELightFragmentFlags::None
			, [InCascadeDistanceFadeoutFraction](TNotNull<UDirectionalLightComponent*> DirectionalLight)
		{
			DirectionalLight->SetShadowDistanceFadeoutFraction(static_cast<float>(InCascadeDistanceFadeoutFraction));
		});
	}

	void directional_light_component::SetFarShadowCascadeCount(const int64 InFarShadowCascadeCount)
	{
		FarShadowCascadeCount.Init(InFarShadowCascadeCount, this);
		PushLightChange<UDirectionalLightComponent>(ELightFragmentFlags::None
			, [InFarShadowCascadeCount](TNotNull<UDirectionalLightComponent*> DirectionalLight)
		{
			DirectionalLight->FarShadowCascadeCount = static_cast<int32>(InFarShadowCascadeCount);
		});
	}

	void directional_light_component::SetFarShadowDistance(const double InFarShadowDistance)
	{
		FarShadowDistance.Init(InFarShadowDistance, this);
		PushLightChange<UDirectionalLightComponent>(ELightFragmentFlags::None
			, [InFarShadowDistance](TNotNull<UDirectionalLightComponent*> DirectionalLight)
		{
			DirectionalLight->FarShadowDistance = static_cast<float>(InFarShadowDistance);
		});
	}

	void directional_light_component::SetEnableLightShaftOcclusion(const bool bEnableLightShaftOcclusion)
	{
		EnableLightShaftOcclusion.Init(bEnableLightShaftOcclusion, this);
		PushLightChange<UDirectionalLightComponent>(ELightFragmentFlags::None
			, [bEnableLightShaftOcclusion](TNotNull<UDirectionalLightComponent*> DirectionalLight)
		{
			DirectionalLight->SetEnableLightShaftOcclusion(bEnableLightShaftOcclusion);
		});
	}

	void directional_light_component::SetOcclusionMaskDarkness(const double InOcclusionMaskDarkness)
	{
		OcclusionMaskDarkness.Init(InOcclusionMaskDarkness, this);
		PushLightChange<UDirectionalLightComponent>(ELightFragmentFlags::None
			, [InOcclusionMaskDarkness](TNotNull<UDirectionalLightComponent*> DirectionalLight)
		{
			DirectionalLight->SetOcclusionMaskDarkness(static_cast<float>(InOcclusionMaskDarkness));
		});
	}

	void directional_light_component::SetOcclusionDepthRange(const double InOcclusionDepthRange)
	{
		OcclusionDepthRange.Init(InOcclusionDepthRange, this);
		PushLightChange<UDirectionalLightComponent>(ELightFragmentFlags::None
			, [InOcclusionDepthRange](TNotNull<UDirectionalLightComponent*> DirectionalLight)
		{
			DirectionalLight->SetOcclusionDepthRange(static_cast<float>(InOcclusionDepthRange));
		});
	}
#endif // WITH_EDITOR

	// FN1 Internal Extensions END
	/////////////////////////////////////////////////////////////////////////////////
} // namespace verse
