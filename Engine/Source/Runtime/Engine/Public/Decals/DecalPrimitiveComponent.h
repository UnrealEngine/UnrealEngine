// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/ComponentInterfaces.h"

/**
 * The IPrimitiveComponent answers that hold for every projected decal primitive, whoever owns it: the primitive is
 * movable, has no LOD parent, no hit proxies, and leaves its streamable assets to FDecalSceneProxy. Base of the
 * IPrimitiveComponent of each decal owner (UDecalComponent, and the owners of an FDecalPrimitive).
 */
class FDecalPrimitiveComponentBase : public IPrimitiveComponent
{
public:
	virtual bool IsStaticMobility() const override
	{
		// The decal primitive is always movable, its transform updates in place.
		return false;
	}

	virtual bool IsMipStreamingForced() const override
	{
		return false;
	}

	virtual void GetPrimitiveStats(FPrimitiveStats& PrimitiveStats) const override
	{
	}

	virtual IPrimitiveComponent* GetLODParentPrimitive() const override
	{
		return nullptr;
	}

	virtual float GetMinDrawDistance() const override
	{
		return 0.0f;
	}

	virtual float GetStreamingScale() const override
	{
		return 1.0f;
	}

	virtual void OnRenderAssetFirstLodChange(const UStreamableRenderAsset* RenderAsset, int32 FirstLodIndex) override
	{
	}

	virtual UStreamableRenderAsset* GetStreamableNaniteAsset() const override
	{
		return nullptr;
	}

	virtual void GetStreamingRenderAssetInfo(FStreamingTextureLevelContext& LevelContext, TArray<FStreamingRenderAssetPrimitiveInfo>& OutStreamingRenderAssets) const override
	{
		// The decal proxy gathers its streamable assets itself (FDecalSceneProxy::GetStreamableRenderAssetInfo).
	}

#if WITH_EDITOR
	virtual HHitProxy* CreateMeshHitProxy(int32 SectionIndex, int32 MaterialIndex) override
	{
		return nullptr;
	}
#endif

	virtual HHitProxy* CreatePrimitiveHitProxies(TArray<TRefCountPtr<HHitProxy>>& OutHitProxies) override
	{
		// The projection box is not clickable, decals are picked through their owner (component visualizer, billboard).
		return nullptr;
	}
};
