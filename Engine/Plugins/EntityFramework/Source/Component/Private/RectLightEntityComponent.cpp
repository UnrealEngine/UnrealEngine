// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RectLightEntityComponent.h"

#include "Components/RectLightComponent.h"
#include "Light/MassEngineLightFragments.h"
#include "Misc/NotNull.h"
#include "TransformEntityComponent.h"

#include "SceneGraph.rect_light_component.gen.ipp"

namespace verse
{
	RECT_LIGHT_COMPONENT_IMPL();

	void rect_light_component::PushValuesToLightComponent()
	{
		Super::PushValuesToLightComponent();
		UpdateIntensity();
		UpdateAttenuationRadius();
		UpdateSourceWidth();
		UpdateSourceHeight();
		UpdateBarnDoorAngleDegrees();
		UpdateBarnDoorLength();
	}

	void rect_light_component::FillLightFragments(FMassLightFragment& OutLight, FMassLightRadianceFragment& OutRadiance, FMassLightInfluenceFragment& OutInfluence
		, FMassLightAssetsFragment& OutAssets) const
	{
		Super::FillLightFragments(OutLight, OutRadiance, OutInfluence, OutAssets);

		OutLight.LightType = EMassLightType::Rect;
		OutLight.SourceWidth = static_cast<float>(_SourceWidth.Get());
		OutLight.SourceHeight = static_cast<float>(_SourceHeight.Get());
		OutLight.BarnDoorAngle = static_cast<float>(_BarnDoorAngleDegrees.Get());
		OutLight.BarnDoorLength = static_cast<float>(_BarnDoorLength.Get());
		OutRadiance.Intensity = static_cast<float>(_Intensity.Get());
		OutInfluence.AttenuationRadius = static_cast<float>(_AttenuationRadius.Get().Get(UnsetAttenuationRadius));
	}

	// Intensity

	double rect_light_component::GetIntensity(Eaccessor)
	{
		return _Intensity.Get();
	}

	void rect_light_component::SetIntensity(Eaccessor, double InIntensity)
	{
		_Intensity.Set(InIntensity, this);
		UpdateIntensity();
	}

	void rect_light_component::OnRep__Intensity()
	{
		UpdateIntensity();
	}

	void rect_light_component::UpdateIntensity()
	{
		PushLightChange<URectLightComponent>(ELightFragmentFlags::Radiance, [this](TNotNull<URectLightComponent*> RectLight)
		{
			RectLight->SetIntensity(static_cast<float>(_Intensity.Get()));
		});
	}

	// AttenuationRadius

	TOptional<double> rect_light_component::GetAttenuationRadius(Eaccessor)
	{
		return _AttenuationRadius.Get();
	}

	void rect_light_component::SetAttenuationRadius(Eaccessor, TOptional<double> const& InAttenuationRadius)
	{
		_AttenuationRadius.Set(InAttenuationRadius, this);
		UpdateAttenuationRadius();
	}

	void rect_light_component::OnRep__AttenuationRadius()
	{
		UpdateAttenuationRadius();
	}

	void rect_light_component::UpdateAttenuationRadius()
	{
		PushLightChange<URectLightComponent>(ELightFragmentFlags::Influence, [this](TNotNull<URectLightComponent*> RectLight)
		{
			RectLight->SetAttenuationRadius(static_cast<float>(_AttenuationRadius.Get().Get(UnsetAttenuationRadius)));
		});
	}

	// Source Width

	double rect_light_component::GetSourceWidth(Eaccessor)
	{
		return _SourceWidth.Get();
	}

	void rect_light_component::SetSourceWidth(Eaccessor, double InSourceWidth)
	{
		_SourceWidth.Set(InSourceWidth, this);
		UpdateSourceWidth();
	}

	void rect_light_component::OnRep__SourceWidth()
	{
		UpdateSourceWidth();
	}

	void rect_light_component::UpdateSourceWidth()
	{
		PushLightChange<URectLightComponent>(ELightFragmentFlags::Light, [this](TNotNull<URectLightComponent*> RectLight)
		{
			RectLight->SetSourceWidth(static_cast<float>(_SourceWidth.Get()));
		});
	}

	// Source Height

	double rect_light_component::GetSourceHeight(Eaccessor)
	{
		return _SourceHeight.Get();
	}

	void rect_light_component::SetSourceHeight(Eaccessor, double InSourceHeight)
	{
		_SourceHeight.Set(InSourceHeight, this);
		UpdateSourceHeight();
	}

	void rect_light_component::OnRep__SourceHeight()
	{
		UpdateSourceHeight();
	}

	void rect_light_component::UpdateSourceHeight()
	{
		PushLightChange<URectLightComponent>(ELightFragmentFlags::Light, [this](TNotNull<URectLightComponent*> RectLight)
		{
			RectLight->SetSourceHeight(static_cast<float>(_SourceHeight.Get()));
		});
	}

	// Barndoor Angle

	double rect_light_component::GetBarnDoorAngleDegrees(Eaccessor)
	{
		return _BarnDoorAngleDegrees.Get();
	}

	void rect_light_component::SetBarnDoorAngleDegrees(Eaccessor, double InBarnDoorAngleDegrees)
	{
		_BarnDoorAngleDegrees.Set(InBarnDoorAngleDegrees, this);
		UpdateBarnDoorAngleDegrees();
	}

	void rect_light_component::OnRep__BarnDoorAngleDegrees()
	{
		UpdateBarnDoorAngleDegrees();
	}

	void rect_light_component::UpdateBarnDoorAngleDegrees()
	{
		PushLightChange<URectLightComponent>(ELightFragmentFlags::Light, [this](TNotNull<URectLightComponent*> RectLight)
		{
			RectLight->SetBarnDoorAngle(static_cast<float>(_BarnDoorAngleDegrees.Get()));
		});
	}

	// Barndoor Length

	double rect_light_component::GetBarnDoorLength(Eaccessor)
	{
		return _BarnDoorLength.Get();
	}

	void rect_light_component::SetBarnDoorLength(Eaccessor, double InBarnDoorLength)
	{
		_BarnDoorLength.Set(InBarnDoorLength, this);
		UpdateBarnDoorLength();
	}

	void rect_light_component::OnRep__BarnDoorLength()
	{
		UpdateBarnDoorLength();
	}

	void rect_light_component::UpdateBarnDoorLength()
	{
		PushLightChange<URectLightComponent>(ELightFragmentFlags::Light, [this](TNotNull<URectLightComponent*> RectLight)
		{
			RectLight->SetBarnDoorLength(static_cast<float>(_BarnDoorLength.Get()));
		});
	}

	// SourceTexture

	//TOptional<TNonNullPtr<verse::texture>> rect_light_component::GetSourceTexture(Eaccessor)
	//{
	//	return _SourceTexture.Get();
	//}
	//
	//void rect_light_component::SetSourceTexture(Eaccessor, TOptional<TNonNullPtr<verse::texture>> const& InSourceTexture)
	//{
	//	_SourceTexture.Set(InSourceTexture);
	//	UpdateSourceTexture();
	//}
	//
	//void rect_light_component::OnRep__SourceTexture()
	//{
	//	UpdateSourceTexture();
	//}

	void rect_light_component::GetBoundedGlobalBox(FBoundedBox& OutBoundedBox) const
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

	void rect_light_component::GetBoundedLocalBox(FBoundedBox& OutBoundedBox) const
	{
		// In the entity's own space, like the spot light and the mesh components: the local transform places the entity, not its bounds,
		// so it needs no transform component. An unset radius still lights with UnsetAttenuationRadius, so the bounds use it too.
		const FSphere Sphere(FVector::ZeroVector, _AttenuationRadius.Get().Get(UnsetAttenuationRadius));
		OutBoundedBox = FBoundedBox::FromFBox(FBox(Sphere));
	}
}
