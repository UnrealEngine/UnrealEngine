// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#define UE_API RENDERSCENE_API

/**
 * Encapsulates a hit proxy ID.
 */
class FHitProxyId
{
	// The hit proxy (Engine) assigns the index.
	friend class HHitProxy;
public:

	/** A special hit proxy ID that can be used to omit rendering a primitive to the hit proxy buffer entirely.  This is useful when
	    rendering translucent primitives that you never want to obscure selection of objects behind them*/
	UE_API static const FHitProxyId InvisibleHitProxyId;

	/** Default constructor. */
	FHitProxyId(): Index(INDEX_NONE) {}

	/** Color conversion constructor. */
	UE_API FHitProxyId(FColor Color);

	/**
	 * Maps the ID to a color which can be used to represent the ID.
	 */
	UE_API FColor GetColor() const;

	/** True unless this is the default (none) or the invisible ID. */
	bool IsValid() const
	{
		return Index != INDEX_NONE && Index != InvisibleIndex;
	}

	/**
	 * Whether the hit proxy *always* allows translucent primitives to be associated with it, regardless of any other
	 * engine/editor setting. Fixed when the hit proxy is constructed, so it can be read without the hit proxy object.
	 * Carried beside the index, not in the color: the color bits pass through to the GPU untouched, and the editor
	 * selection pass routes overlay colors through this type.
	 */
	bool AlwaysAllowsTranslucentPrimitives() const
	{
		return IsValid() && bAlwaysAllowsTranslucentPrimitives;
	}

	friend bool operator==(FHitProxyId X, FHitProxyId Y)
	{
		return X.Index == Y.Index;
	}

	friend bool operator!=(FHitProxyId X, FHitProxyId Y)
	{
		return X.Index != Y.Index;
	}

private:
	static constexpr int32 InvisibleIndex = INDEX_NONE - 1;

	/** The 24 bits of the index that reach the hit proxy buffer; the alpha byte of a read-back color is ignored. */
	static constexpr int32 RenderedIndexMask = 0x00FFFFFF;

	/** Initialization constructor. */
	FHitProxyId(int32 InIndex, bool bInAlwaysAllowsTranslucentPrimitives = false)
		: Index(InIndex)
		, bAlwaysAllowsTranslucentPrimitives(bInAlwaysAllowsTranslucentPrimitives)
	{
	}

	/** A uniquely identifying index for the hit proxy. */
	int32 Index;

	bool bAlwaysAllowsTranslucentPrimitives = false;
};

#undef UE_API
