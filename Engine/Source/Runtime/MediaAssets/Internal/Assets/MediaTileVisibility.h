// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Assets/MediaTileSelection.h"
#include "Containers/Map.h"

struct FMediaSequenceInfo;

/**
 * Per-frame tile-visibility output produced by a single visibility provider.
 * Multiple requests are merged (bitwise-OR'd) by a per-loader resolver before
 * being handed to the underlying media reader.
 *
 * Note: Engine-internal. See MediaSequenceInfo.h for the visibility rationale.
 */
struct FMediaTileVisibilityRequest
{
	/** Visible tiles per mip level. */
	TMap<int32, FMediaTileSelection> VisibleTiles;

	/** Minimum mip level to upscale into lower-quality mips, or -1 if disabled. */
	int32 MipLevelToUpscale = -1;

	/** Reset to an empty state, preserving allocated capacity. */
	MEDIAASSETS_API void Reset();

	/** Merge another request into this one (OR tiles, min non-negative upscale level). */
	MEDIAASSETS_API void Merge(const FMediaTileVisibilityRequest& InOther);
};

/**
 * Interface implemented by anything that wants to influence which tiles
 * a tiled / mipped media sequence loads (mesh-on-plane, sphere, 2D preview
 * viewport, UMG widget, etc.).
 *
 * Providers are owned by their consumer. The visibility resolver holds them
 * by TWeakPtr and prunes when IsAlive() returns false.
 */
class IMediaTileVisibilityProvider
{
public:
	virtual ~IMediaTileVisibilityProvider() = default;

	/**
	 * Append this provider's visible tiles for the given sequence.
	 *
	 * Threading contract: invoked by the resolver without any resolver lock held,
	 * potentially from worker threads, potentially concurrently with other providers.
	 * Implementations MUST NOT call back into the owning resolver synchronously
	 * (RegisterProvider / UnregisterProvider / InvalidateSnapshot / GetSnapshot)
	 * and MUST be safe to call concurrently with other invocations on the same instance.
	 *
	 * @param InSequenceInfo  Description of the sequence (size, mips, tiling).
	 * @param OutRequest      Output - tiles are merged into this; do not clear.
	 */
	virtual void GatherVisibleTiles(const FMediaSequenceInfo& InSequenceInfo,
		FMediaTileVisibilityRequest& OutRequest) const = 0;

	/** Returns true if the underlying consumer is still alive (mesh not garbage-collected, etc). */
	virtual bool IsAlive() const = 0;
};
