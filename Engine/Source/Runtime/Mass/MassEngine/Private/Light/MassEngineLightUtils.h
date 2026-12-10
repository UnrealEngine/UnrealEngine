// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/Color.h"
#include "SceneTypes.h"

class UTextureLightProfile;
enum class EMassLightType : uint8;
struct FLocalLightSceneProxyDesc;
struct FMassLightAssetsFragment;
struct FMassLightFragment;
struct FMassLightInfluenceFragment;
struct FMassLightRadianceFragment;
struct FPointLightSceneProxyDesc;
struct FRectLightSceneProxyDesc;
struct FSpotLightSceneProxyDesc;

namespace UE::MassEngine::Light
{
	/** Maps a Mass light type onto the engine's unreflected ELightComponentType, as FLightSceneProxyDesc stores it; false for a value outside the enum. */
	bool TryGetLightComponentType(EMassLightType LightType, ELightComponentType& OutLightComponentType);

	/** The asserting form of TryGetLightComponentType, for callers that already validated the light type. */
	ELightComponentType ToLightComponentType(EMassLightType LightType);

	/**
	 * Converts authored intensity into the linear colour FLightSceneProxyDesc::Color expects.
	 * Runs the UE::Lights conversions (ApplyIESBrightness, the per-type IntensityToBrightness conversion, ComputeColoredLightBrightness) over the fragments.
	 * A Mass light and a placed light with the same values therefore get the same colour.
	 * @param IESTexture the entity's IES profile, or null without one.
	 */
	FLinearColor ComputeLightBrightness(const FMassLightFragment& LightFragment, const FMassLightRadianceFragment& RadianceFragment
		, const UTextureLightProfile* IESTexture);

	/**
	 * Writes the authored fields shared by every local light type into a desc.
	 * Touches only what the fragments author plus the mobility block a Mass light derives; everything else keeps what the desc already holds.
	 * The typed overloads below add the shape fields of their light type on top.
	 * @param AssetsFragment the entity's optional assets; null clears the asset fields.
	 */
	void ApplyLightFragments(const FMassLightFragment& LightFragment, const FMassLightRadianceFragment& RadianceFragment
		, const FMassLightInfluenceFragment& InfluenceFragment, const FMassLightAssetsFragment* AssetsFragment, FLocalLightSceneProxyDesc& InOutDesc);

	/** The shared fields plus the point-light shape fields. */
	void ApplyLightFragments(const FMassLightFragment& LightFragment, const FMassLightRadianceFragment& RadianceFragment
		, const FMassLightInfluenceFragment& InfluenceFragment, const FMassLightAssetsFragment* AssetsFragment, FPointLightSceneProxyDesc& InOutDesc);

	/** The point-light fields plus the cone angles. */
	void ApplyLightFragments(const FMassLightFragment& LightFragment, const FMassLightRadianceFragment& RadianceFragment
		, const FMassLightInfluenceFragment& InfluenceFragment, const FMassLightAssetsFragment* AssetsFragment, FSpotLightSceneProxyDesc& InOutDesc);

	/** The shared fields plus the source rectangle, barn doors and source texture. */
	void ApplyLightFragments(const FMassLightFragment& LightFragment, const FMassLightRadianceFragment& RadianceFragment
		, const FMassLightInfluenceFragment& InfluenceFragment, const FMassLightAssetsFragment* AssetsFragment, FRectLightSceneProxyDesc& InOutDesc);
}
