// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Templates/SharedPointer.h"

#define UE_API RENDERASSETS_API

class UMaterialInterface;
struct FMaterialCachedTexturesSamplingInfo;

/**
 * Refresh of stale material texture sampling caches (UMaterialInterface::CacheTexturesSamplingInfo).
 *
 * The cache used by FSimpleStreamableAssetManager is built once (PostLoad / UpdateCachedData). In the editor it can be
 * built while the material shader map or some of its textures are still compiling: GetUsedTextures then returns an empty
 * or partial list and compiling textures fail RenderResourceSupportsStreaming(), so those textures are never registered
 * with SSAM (they show as UnkownRef in InvestigateTexture). Nothing rebuilt the cache after compilation finished.
 *
 * In uncooked runs, ComputeCachedTexturesSamplingInfo records materials whose cache was built from incomplete inputs ("stale").
 * When s.StreamableAssets.SimpleStreamableAssetManager.RefreshStaleMaterialSamplingCache is enabled (default 1, uncooked runs only):
 * - Compilation callbacks rebuild the stale caches of the affected materials before their primitives are re-registered.
 * - GetCachedTexturesSamplingInfo lazily rebuilds a stale cache on the game thread if inputs changed since it was built.
 */
namespace UE::MaterialInterface::Private
{
	/** True when the stale cache refresh is enabled. */
	UE_API bool IsTexturesSamplingCacheRefreshEnabled();

	/** True when at least one material cache is currently tracked as stale. Cheap, any thread. */
	UE_API bool HasStaleTexturesSamplingCaches();

	/**
	 * Notify that inputs of the texture sampling caches changed (shader maps or textures finished compiling).
	 * Rebuilds, on the game thread, the cache of every material in InMaterials that is tracked as stale.
	 * Other stale caches are rebuilt lazily the next time they are requested on the game thread.
	 */
	UE_API void OnTexturesSamplingCacheInputsChanged(TArrayView<UMaterialInterface* const> InMaterials);

	/**
	 * Only bump the inputs generation, so stale caches are rebuilt lazily the next time they are requested on the game thread.
	 * Cheap, any thread. Used where a shader map becomes available outside the shader compiling manager (e.g. async DDC load).
	 */
	UE_API void BumpTexturesSamplingCacheInputsGeneration();

	/** Whether a published cache is tracked as stale, and the inputs generation it was built at. */
	struct FTexturesSamplingCacheStaleState
	{
		bool bStale = false;
		uint32 InputsGeneration = 0;
	};

	/**
	 * The published cache of Material together with its stale state, read consistently (the cache is not republished between
	 * the two). Used by dynamic material instances, which publish a copy of their parent's cache: a copy of a stale cache must
	 * be tracked as stale too, so it is rebuilt (by the instance's own computation) once the inputs change.
	 */
	UE_API TSharedPtr<const FMaterialCachedTexturesSamplingInfo> GetCachedTexturesSamplingInfoWithStaleState(const UMaterialInterface* Material, FTexturesSamplingCacheStaleState& OutStaleState);

	/** Records the stale state of a cache Destination published as a copy. Call with the cache write lock of Destination held. */
	UE_API void SetCopiedTexturesSamplingCacheStaleState(const UMaterialInterface* Destination, const FTexturesSamplingCacheStaleState& StaleState);
}

#undef UE_API
