// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PointLightSceneProxyDesc.h"
#include "RectLightSceneProxyDesc.h"
#include "SceneTypes.h"
#include "SpotLightSceneProxyDesc.h"
#include "Templates/UniquePtr.h"

class FLightSceneProxy;
class FPointLightSceneProxy;
class FRectLightSceneProxy;
class FSpotLightSceneProxy;
class UPointLightComponent;
class URectLightComponent;
class USpotLightComponent;
enum class EMassLightType : uint8;
struct FLightSceneColorDesc;
struct FMassLightAssetsFragment;
struct FMassLightFragment;
struct FMassLightInfluenceFragment;
struct FMassLightRadianceFragment;

/**
 * Owns the FLocalLightSceneProxyDesc of one local light and turns it into an FLightSceneProxy,
 * with no ULightComponent and no actor anywhere in the chain.
 *
 * Knows nothing about entities: FMassLightRenderStateHelper feeds it the authored fragments and owns the proxy it builds.
 * That split keeps the desc logic a pure function of the fragments, testable without a world (see MassEngineLightTests).
 *
 * The desc is seeded once from the light component class default object,
 * so every field the fragments do not author holds what a placed light would have.
 * Refreshes then write only the authored fields (see UE::MassEngine::Light::ApplyLightFragments).
 */
struct FMassLocalLightProxyBuilder
{
	virtual ~FMassLocalLightProxyBuilder() = default;

	/**
	 * The light type the desc was seeded for.
	 * A fragment authoring another type needs a new builder.
	 */
	virtual ELightComponentType GetLightType() const = 0;

	virtual FLocalLightSceneProxyDesc& GetLocalLightSceneProxyDesc() = 0;
	virtual const FLocalLightSceneProxyDesc& GetLocalLightSceneProxyDesc() const = 0;

	/**
	 * Constructs the concrete proxy over the desc.
	 * The caller sets the desc's SceneInterface and LightComponentId first:
	 * FLightSceneProxy's constructor asserts on both.
	 */
	virtual FLightSceneProxy* CreateSceneProxy() = 0;

	/**
	 * Rewrites the authored fields of the desc from the fragments
	 * and returns the create gate (see ComputeShouldCreateRenderState).
	 * Callers must destroy and recreate the proxy afterwards.
	 * Mutating the desc alone changes nothing, since FLightSceneProxy copied every field it needs at construction.
	 */
	[[nodiscard]] bool RefreshFromFragments(const FMassLightFragment& LightFragment, const FMassLightRadianceFragment& RadianceFragment
		, const FMassLightInfluenceFragment& InfluenceFragment, const FMassLightAssetsFragment* AssetsFragment);

	/**
	 * Applies a radiance-only change to the desc and fills the in-place colour update for the live proxy.
	 * Writes only the three fields the scene updates on a live proxy (Color, IndirectLightingScale and VolumetricScatteringIntensity).
	 * The desc therefore never describes a state the proxy is not in.
	 * Returns false without touching anything when the change needs a rebuild instead: no live proxy,
	 * the create gate flips from bCurrentCreateGate, or the specular or diffuse scale changed.
	 * FLightSceneProxy takes the two scales at construction only.
	 */
	[[nodiscard]] bool TryBuildRadianceUpdate(FLightSceneProxy* LiveSceneProxy, bool bCurrentCreateGate, const FMassLightFragment& LightFragment
		, const FMassLightRadianceFragment& RadianceFragment, const FMassLightInfluenceFragment& InfluenceFragment, const FMassLightAssetsFragment* AssetsFragment
		, FLightSceneColorDesc& OutUpdate);

	/**
	 * The fragment half of the create gate: the light affects the world, has visible intensity and has reach.
	 * The process half, FApp::CanEverRender, is folded in by FMassLightRenderStateHelper.
	 * That keeps this a pure function of the fragments.
	 */
	static bool ComputeShouldCreateRenderState(const FMassLightFragment& LightFragment, const FMassLightRadianceFragment& RadianceFragment
		, const FMassLightInfluenceFragment& InfluenceFragment);

protected:
	/**
	 * Writes the authored fields into the typed desc,
	 * through the UE::MassEngine::Light::ApplyLightFragments overload for it.
	 */
	virtual void RefreshDesc(const FMassLightFragment& LightFragment, const FMassLightRadianceFragment& RadianceFragment
		, const FMassLightInfluenceFragment& InfluenceFragment, const FMassLightAssetsFragment* AssetsFragment) = 0;
};

/**
 * The one concrete builder, instantiated per local light type.
 * The three instantiations differ only in the component class seeding the desc,
 * the desc they own, the proxy they construct and the light type they report.
 * Their out-of-line members live in MassLocalLightProxyBuilder.cpp,
 * the only place the component and proxy classes are complete.
 */
template <typename TComponent, typename TDesc, typename TProxy, ELightComponentType InLightType>
struct TMassLocalLightProxyBuilder final : public FMassLocalLightProxyBuilder
{
	/**
	 * Seeds the desc from the TComponent class default object,
	 * then clears the identity fields that belong to the entity rather than to the default object.
	 */
	TMassLocalLightProxyBuilder();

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

using FMassPointLightProxyBuilder = TMassLocalLightProxyBuilder<UPointLightComponent, FPointLightSceneProxyDesc, FPointLightSceneProxy, LightType_Point>;
using FMassSpotLightProxyBuilder = TMassLocalLightProxyBuilder<USpotLightComponent, FSpotLightSceneProxyDesc, FSpotLightSceneProxy, LightType_Spot>;
using FMassRectLightProxyBuilder = TMassLocalLightProxyBuilder<URectLightComponent, FRectLightSceneProxyDesc, FRectLightSceneProxy, LightType_Rect>;

extern template struct TMassLocalLightProxyBuilder<UPointLightComponent, FPointLightSceneProxyDesc, FPointLightSceneProxy, LightType_Point>;
extern template struct TMassLocalLightProxyBuilder<USpotLightComponent, FSpotLightSceneProxyDesc, FSpotLightSceneProxy, LightType_Spot>;
extern template struct TMassLocalLightProxyBuilder<URectLightComponent, FRectLightSceneProxyDesc, FRectLightSceneProxy, LightType_Rect>;

namespace UE::MassEngine::Light
{
	/**
	 * The builder for a light type, seeded and ready for its first refresh, or null for a type nothing can present.
	 * Game thread only: the seed reads a class default object.
	 */
	TUniquePtr<FMassLocalLightProxyBuilder> CreateLocalLightProxyBuilder(EMassLightType LightType);
}
