// Copyright Epic Games, Inc. All Rights Reserved.

#include "RectLightEntityComponent.h"
#include "Components/RectLightComponent.h"
#include "LightEntityComponent_Internal.h"
#include "TransformEntityComponent.h"
#include "Engine/Scene.h"

#include "SceneGraph.rect_light_component.gen.ipp"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RectLightEntityComponent)

namespace verse
{
	RECT_LIGHT_COMPONENT_IMPL();

	ALightProxyActor* rect_light_component::CreateProxyLightActor()
	{
		return LightEntityComponentInternal::SpawnDerivedLightProxyActor<ARectLightProxyActor>(GetWorldChecked());
	}

	void rect_light_component::OnAddedToSceneInternal()
	{
		Super::OnAddedToSceneInternal();

		UpdateIntensity();
		UpdateAttenuationRadius();
		UpdateSourceWidth();
		UpdateSourceHeight();
		UpdateBarnDoorAngleDegrees();
		UpdateBarnDoorLength();
		//UpdateSourceTexture();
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
		if (URectLightComponent* RectLightComponent = Cast<URectLightComponent>(GetProxyLightComponent_Mutable()))
		{
			RectLightComponent->SetIntensity(_Intensity.Get());
		}
	}

	// AttenuationRadius

	TOptional<double> rect_light_component::GetAttenuationRadius(Eaccessor)
	{
		return _AttenuationRadius.Get();
	}

	void rect_light_component::SetAttenuationRadius(Eaccessor, TOptional<double> const& InAttenuationRadius)
	{
		_AttenuationRadius.Set(InAttenuationRadius, this);
	}

	void rect_light_component::OnRep__AttenuationRadius()
	{
		UpdateAttenuationRadius();
	}

	void rect_light_component::UpdateAttenuationRadius()
	{
		if (URectLightComponent* RectLightComponent = Cast<URectLightComponent>(GetProxyLightComponent_Mutable()))
		{
			RectLightComponent->SetAttenuationRadius(_AttenuationRadius.Get().Get(10000.0f));
		}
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
		if (URectLightComponent* RectLightComponent = Cast<URectLightComponent>(GetProxyLightComponent_Mutable()))
		{
			RectLightComponent->SetSourceWidth(_SourceWidth.Get());
		}
	}

	// Source Width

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
		if (URectLightComponent* RectLightComponent = Cast<URectLightComponent>(GetProxyLightComponent_Mutable()))
		{
			RectLightComponent->SetSourceHeight(_SourceHeight.Get());
		}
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
		if (URectLightComponent* RectLightComponent = Cast<URectLightComponent>(GetProxyLightComponent_Mutable()))
		{
			RectLightComponent->SetBarnDoorAngle(_BarnDoorAngleDegrees.Get());
		}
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
		if (URectLightComponent* RectLightComponent = Cast<URectLightComponent>(GetProxyLightComponent_Mutable()))
		{
			RectLightComponent->SetBarnDoorLength(_BarnDoorLength.Get());
		}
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
	//
	//void rect_light_component::UpdateSourceTexture()
	//{
	//	if (URectLightComponent* RectLightComponent = Cast<URectLightComponent>(GetProxyLightComponent_Mutable()))
	//	{
	//		if (_SourceTexture.Get().IsSet())
	//		{
	//			const FSoftObjectPath& SoftObjectPath = _SourceTexture.Get().GetValue()->GetSoftObjectPtr().ToSoftObjectPath();
	//			TSoftObjectPtr<UTexture2D> SoftTexturePtr = TSoftObjectPtr<UTexture2D>(SoftObjectPath);
	//
	//			RectLightComponent->SetSourceTexture(SoftTexturePtr.Get());
	//		}
	//		else
	//		{
	//			RectLightComponent->SetSourceTexture(nullptr);
	//		}
	//		
	//	}
	//}

	void rect_light_component::GetBoundedGlobalBox(FBoundedBox& OutBoundedBox) const
	{
		if (TransformComponent.IsValid() && _AttenuationRadius.Get().IsSet())
		{
			const FSphere Sphere(TransformComponent->GetGlobalFTransform().GetTranslation(), _AttenuationRadius.Get().GetValue());
			OutBoundedBox = FBoundedBox::FromFBox(FBox(Sphere));
		}
		else
		{
			OutBoundedBox = FBoundedBox();
		}
	}

	void rect_light_component::GetBoundedLocalBox(FBoundedBox& OutBoundedBox) const
	{
		if (TransformComponent.IsValid() && _AttenuationRadius.Get().IsSet())
		{
			const FSphere Sphere(TransformComponent->GetLocalFTransform().GetTranslation(), _AttenuationRadius.Get().GetValue());
			OutBoundedBox = FBoundedBox::FromFBox(FBox(Sphere));
		}
		else
		{
			OutBoundedBox = FBoundedBox();
		}
	}
}

// Proxy actor
ARectLightProxyActor::ARectLightProxyActor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer.SetDefaultSubobjectClass(LightComponentName, URectLightComponent::StaticClass()))
{
	// Set defaults on the proxy components
	if (URectLightComponent* LightComp = Cast<URectLightComponent>(GetLightComponent_Mutable()))
	{
		LightComp->SetIntensityUnits(ELightUnits::Candelas);
	}
}
