// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PointLightSceneProxyDesc.h"
#include "RectLightSceneProxyDesc.h"
#include "SceneTypes.h"
#include "SpotLightSceneProxyDesc.h"

class FLightSceneProxy;
class FPointLightSceneProxy;
class FRectLightSceneProxy;
class FSpotLightSceneProxy;
class UPointLightComponent;
class URectLightComponent;
class USpotLightComponent;
struct FLightSceneColorDesc;
struct FMassLightAssetsFragment;
struct FMassLightFragment;
struct FMassLightInfluenceFragment;
struct FMassLightRadianceFragment;
struct FMassLightRenderStateFragment;

/**
 * Owns the FLocalLightSceneProxyDesc of one light entity and turns it into an FLightSceneProxy, with no ULightComponent and no actor anywhere in the chain.
 *
 * The state the hot passes read lives on FMassLightRenderStateFragment; this object is touched only when the desc changes.
 *
 * The desc is seeded once from the light component class default object, so every field the fragments do not author holds what a placed light would have.
 * Refreshes then write only the authored fields (see UE::MassEngine::Light::ApplyLightFragments).
 */
struct FMassLocalLightRenderStateHelper
{
	virtual ~FMassLocalLightRenderStateHelper() = default;

	/** The light type the desc was seeded for; a fragment authoring another type needs a new helper. */
	virtual ELightComponentType GetLightType() const = 0;

	virtual FLocalLightSceneProxyDesc& GetLocalLightSceneProxyDesc() = 0;
	virtual const FLocalLightSceneProxyDesc& GetLocalLightSceneProxyDesc() const = 0;

	/**
	 * Constructs the concrete proxy over the desc.
	 * The caller sets the desc's SceneInterface and LightComponentId first: FLightSceneProxy's constructor asserts on both.
	 */
	virtual FLightSceneProxy* CreateSceneProxy() = 0;

	/**
	 * Rewrites the authored fields of the desc from the fragments and returns the create gate (see ComputeShouldCreateRenderState).
	 * Callers must destroy and recreate the proxy afterwards.
	 * Mutating the desc alone changes nothing, since FLightSceneProxy copied every field it needs at construction.
	 */
	[[nodiscard]] bool RefreshFromFragments(const FMassLightFragment& LightFragment, const FMassLightRadianceFragment& RadianceFragment
		, const FMassLightInfluenceFragment& InfluenceFragment, const FMassLightAssetsFragment* AssetsFragment);

	/**
	 * Applies a radiance-only change to the desc and fills the in-place colour update for the live proxy.
	 * Writes only the three fields the scene updates on a live proxy (Color, IndirectLightingScale and VolumetricScatteringIntensity).
	 * The desc therefore never describes a state the proxy is not in.
	 * Returns false without touching anything when the change needs a rebuild instead: no live proxy, the create gate flips, or the specular or diffuse scale changed.
	 * FLightSceneProxy takes the two scales at construction only.
	 */
	[[nodiscard]] bool TryBuildRadianceUpdate(const FMassLightRenderStateFragment& RenderStateFragment, const FMassLightFragment& LightFragment
		, const FMassLightRadianceFragment& RadianceFragment, const FMassLightInfluenceFragment& InfluenceFragment, const FMassLightAssetsFragment* AssetsFragment
		, FLightSceneColorDesc& OutUpdate);

	/**
	 * The fragment half of the create gate: the light affects the world, has visible intensity and has reach.
	 * The process half, FApp::CanEverRender, is folded in by the processors (see FMassLightRenderStateFragment::bShouldCreateRenderState).
	 * That keeps this a pure function of the fragments.
	 */
	static bool ComputeShouldCreateRenderState(const FMassLightFragment& LightFragment, const FMassLightRadianceFragment& RadianceFragment
		, const FMassLightInfluenceFragment& InfluenceFragment);

protected:
	/** Writes the authored fields into the typed desc, through the UE::MassEngine::Light::ApplyLightFragments overload for it. */
	virtual void RefreshDesc(const FMassLightFragment& LightFragment, const FMassLightRadianceFragment& RadianceFragment
		, const FMassLightInfluenceFragment& InfluenceFragment, const FMassLightAssetsFragment* AssetsFragment) = 0;
};

/**
 * The one concrete helper, instantiated per local light type.
 * The three instantiations differ only in the component class seeding the desc, the desc they own, the proxy they construct and the light type they report.
 * Their out-of-line members live in MassLightRenderStateHelper.cpp, the only place the component and proxy classes are complete.
 */
template <typename TComponent, typename TDesc, typename TProxy, ELightComponentType InLightType>
struct TMassLocalLightRenderStateHelper final : public FMassLocalLightRenderStateHelper
{
	/** Seeds the desc from the TComponent class default object, then clears the identity fields that belong to the entity rather than to the default object. */
	TMassLocalLightRenderStateHelper();

	virtual ELightComponentType GetLightType() const override
	{
		return InLightType;
	}

	virtual FLocalLightSceneProxyDesc& GetLocalLightSceneProxyDesc() override
	{
		return Desc;
	}

	virtual const FLocalLightSceneProxyDesc& GetLocalLightSceneProxyDesc() const override
	{
		return Desc;
	}

	virtual FLightSceneProxy* CreateSceneProxy() override;

protected:
	virtual void RefreshDesc(const FMassLightFragment& LightFragment, const FMassLightRadianceFragment& RadianceFragment
		, const FMassLightInfluenceFragment& InfluenceFragment, const FMassLightAssetsFragment* AssetsFragment) override;

private:
	TDesc Desc{};
};

using FMassPointLightRenderStateHelper = TMassLocalLightRenderStateHelper<UPointLightComponent, FPointLightSceneProxyDesc, FPointLightSceneProxy, LightType_Point>;
using FMassSpotLightRenderStateHelper = TMassLocalLightRenderStateHelper<USpotLightComponent, FSpotLightSceneProxyDesc, FSpotLightSceneProxy, LightType_Spot>;
using FMassRectLightRenderStateHelper = TMassLocalLightRenderStateHelper<URectLightComponent, FRectLightSceneProxyDesc, FRectLightSceneProxy, LightType_Rect>;

extern template struct TMassLocalLightRenderStateHelper<UPointLightComponent, FPointLightSceneProxyDesc, FPointLightSceneProxy, LightType_Point>;
extern template struct TMassLocalLightRenderStateHelper<USpotLightComponent, FSpotLightSceneProxyDesc, FSpotLightSceneProxy, LightType_Spot>;
extern template struct TMassLocalLightRenderStateHelper<URectLightComponent, FRectLightSceneProxyDesc, FRectLightSceneProxy, LightType_Rect>;
