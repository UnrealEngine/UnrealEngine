// Copyright Epic Games, Inc. All Rights Reserved.

#include "Light/MassLightRenderStateHelper.h"

#include "Components/PointLightComponent.h"
#include "Components/RectLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Engine/Scene.h"
#include "Light/MassEngineLightFragments.h"
#include "Light/MassEngineLightUtils.h"
#include "Light/MassLightRenderStateFragment.h"
#include "LightSceneDesc.h"
#include "MassDestroyRenderStateContext.h"
#include "PointLightSceneProxy.h"
#include "RectLightSceneProxy.h"
#include "SceneTypes.h"
#include "SpotLightSceneProxy.h"

//----------------------------------------------------------------------//
// FMassLightRenderStateFragment
//----------------------------------------------------------------------//
void FMassLightRenderStateFragment::ReleaseSceneProxy(FMassDestroyRenderStateContext& InContext)
{
	if (SceneProxy)
	{
		FMassDestroyRenderStateContext::DestroyProxy(&InContext, SceneProxy, InContext.GetScene());
		SceneProxy = nullptr;
	}
}

//----------------------------------------------------------------------//
// FMassLocalLightRenderStateHelper
//----------------------------------------------------------------------//
bool FMassLocalLightRenderStateHelper::RefreshFromFragments(const FMassLightFragment& LightFragment, const FMassLightRadianceFragment& RadianceFragment
	, const FMassLightInfluenceFragment& InfluenceFragment, const FMassLightAssetsFragment* AssetsFragment)
{
	RefreshDesc(LightFragment, RadianceFragment, InfluenceFragment, AssetsFragment);
	return ComputeShouldCreateRenderState(LightFragment, RadianceFragment, InfluenceFragment);
}

bool FMassLocalLightRenderStateHelper::ComputeShouldCreateRenderState(const FMassLightFragment& LightFragment, const FMassLightRadianceFragment& RadianceFragment
	, const FMassLightInfluenceFragment& InfluenceFragment)
{
	// A zero or negative intensity leaves nothing to render, except under EV where zero is a valid stop.
	// ULightComponent applies the same gate and ignores an IES brightness override there, so a Mass light with the same values is culled like a placed one.
	const bool bHasVisibleIntensity = RadianceFragment.Intensity > 0.0f || RadianceFragment.IntensityUnits == ELightUnits::EV;
	return LightFragment.bAffectsWorld && bHasVisibleIntensity && InfluenceFragment.AttenuationRadius > 0.0f;
}

bool FMassLocalLightRenderStateHelper::TryBuildRadianceUpdate(const FMassLightRenderStateFragment& RenderStateFragment, const FMassLightFragment& LightFragment
	, const FMassLightRadianceFragment& RadianceFragment, const FMassLightInfluenceFragment& InfluenceFragment, const FMassLightAssetsFragment* AssetsFragment
	, FLightSceneColorDesc& OutUpdate)
{
	if (!RenderStateFragment.SceneProxy)
	{
		return false;
	}

	FLocalLightSceneProxyDesc& Desc = GetLocalLightSceneProxyDesc();
	const bool bNeedsRebuild = ComputeShouldCreateRenderState(LightFragment, RadianceFragment, InfluenceFragment) != RenderStateFragment.bShouldCreateRenderState
		|| Desc.SpecularScale != RadianceFragment.SpecularScale
		|| Desc.DiffuseScale != RadianceFragment.DiffuseScale;
	if (bNeedsRebuild)
	{
		return false;
	}

	// Mirrors what ULightComponent::UpdateColorAndBrightness pushes, and nothing else, so the desc stays in step with the live proxy.
	const UTextureLightProfile* IESTexture = AssetsFragment ? AssetsFragment->IESTexture.Get() : nullptr;
	OutUpdate.SceneProxy = RenderStateFragment.SceneProxy;
	OutUpdate.ColoredBrightness = UE::MassEngine::Light::ComputeLightBrightness(LightFragment, RadianceFragment, IESTexture);
	OutUpdate.IndirectLightingScale = RadianceFragment.IndirectLightingScale;
	OutUpdate.VolumetricScatteringIntensity = FMath::Max(RadianceFragment.VolumetricScatteringIntensity, 0.0f);

	Desc.Color = OutUpdate.ColoredBrightness;
	Desc.IndirectLightingScale = OutUpdate.IndirectLightingScale;
	Desc.VolumetricScatteringIntensity = OutUpdate.VolumetricScatteringIntensity;
	return true;
}

//----------------------------------------------------------------------//
// TMassLocalLightRenderStateHelper
//----------------------------------------------------------------------//
template <typename TComponent, typename TDesc, typename TProxy, ELightComponentType InLightType>
TMassLocalLightRenderStateHelper<TComponent, TDesc, TProxy, InLightType>::TMassLocalLightRenderStateHelper()
{
	// The class default object has no owner, world or scene, and every BuildSceneProxyDesc overload guards those lookups.
	Desc = TComponent::BuildSceneProxyDesc(*GetDefault<TComponent>());
	checkf(static_cast<ELightComponentType>(Desc.LightType) == InLightType, TEXT("The component class must build the light type this helper drives"));

	// Identity and scene belong to the entity, not to the default object the values were read from.
	Desc.LightComponent = nullptr;
	Desc.LightComponentId = FLightComponentId();
	Desc.SceneInterface = nullptr;
#if ACTOR_HAS_LABELS
	Desc.OwnerNameOrLabel.Reset();
#endif
	Desc.ComponentName = NAME_None;
	Desc.LevelName = NAME_None;
	Desc.bSelected = false;
}

template <typename TComponent, typename TDesc, typename TProxy, ELightComponentType InLightType>
FLightSceneProxy* TMassLocalLightRenderStateHelper<TComponent, TDesc, TProxy, InLightType>::CreateSceneProxy()
{
	checkf(Desc.SceneInterface && Desc.LightComponentId.IsValid(), TEXT("The create pass sets the scene and the light id before constructing a proxy"));
	return new TProxy(Desc);
}

template <typename TComponent, typename TDesc, typename TProxy, ELightComponentType InLightType>
void TMassLocalLightRenderStateHelper<TComponent, TDesc, TProxy, InLightType>::RefreshDesc(const FMassLightFragment& LightFragment
	, const FMassLightRadianceFragment& RadianceFragment, const FMassLightInfluenceFragment& InfluenceFragment, const FMassLightAssetsFragment* AssetsFragment)
{
	UE::MassEngine::Light::ApplyLightFragments(LightFragment, RadianceFragment, InfluenceFragment, AssetsFragment, Desc);
}

template struct TMassLocalLightRenderStateHelper<UPointLightComponent, FPointLightSceneProxyDesc, FPointLightSceneProxy, LightType_Point>;
template struct TMassLocalLightRenderStateHelper<USpotLightComponent, FSpotLightSceneProxyDesc, FSpotLightSceneProxy, LightType_Spot>;
template struct TMassLocalLightRenderStateHelper<URectLightComponent, FRectLightSceneProxyDesc, FRectLightSceneProxy, LightType_Rect>;
