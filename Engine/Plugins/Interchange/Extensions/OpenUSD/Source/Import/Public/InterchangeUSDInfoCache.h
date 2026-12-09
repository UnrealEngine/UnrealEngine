// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if USE_USD_SDK

#include "CoreMinimal.h"
#include "Templates/PimplPtr.h"

#define UE_API INTERCHANGEOPENUSDIMPORT_API

class UInterchangeUsdContext;
namespace UE
{
	class FSdfPath;
	class FUsdPrim;

	namespace InterchangeUsdInfoCache::Private
	{
		struct FInterchangeUsdInfoCacheImpl;
	}
}

/**
 * Caches information about a specific USD Stage relevant for an Interchange import
 */
class FInterchangeUsdInfoCache
{
public:
	UE_API FInterchangeUsdInfoCache();
	UE_API virtual ~FInterchangeUsdInfoCache();

	// Returns whether we contain any info about prim at 'Path' at all
	UE_API bool ContainsInfoAboutPrim(const UE::FSdfPath& Path) const;

	UE_API void Build(UInterchangeUsdContext& Context);

	UE_API void Clear();
	UE_API bool IsEmpty();

public:
	UE_API bool IsPathCollapsed(const UE::FSdfPath& Path) const;
	UE_API bool DoesPathCollapseChildren(const UE::FSdfPath& Path) const;

	// Returns Path in case it represents an uncollapsed prim, or returns the path to the prim that collapsed it.
	// i.e. this always returns the root of the collapsed subtree that Path is involved in, if any.
	UE_API UE::FSdfPath UnwindToNonCollapsedPath(const UE::FSdfPath& Path) const;

	// Returns the path to the prim that corresponds to Prim within the first instance (in path order) of its prototype, or Prim's own
	// path if it isn't part of an instance. Unlike the prototype prim path, this doesn't change when the stage is reopened
	UE_API UE::FSdfPath GetPrimPathInFirstInstance(const UE::FUsdPrim& Prim) const;

	// Returns whether some Skeleton prim within a SkelRoot has SkelAnimationPrim as its animation source. Bindings
	// authored outside of a SkelRoot don't count, as the SkelBindingAPI has no effect there. Neither do the Skeleton prims
	// outside of the import scope (see UInterchangeUsdContext::IsPrimPathInImportScope), as we don't translate those
	UE_API bool IsSkelAnimationBound(const UE::FUsdPrim& SkelAnimationPrim) const;

private:
	TPimplPtr<UE::InterchangeUsdInfoCache::Private::FInterchangeUsdInfoCacheImpl> Impl;
};

#undef UE_API

#endif // USE_USD_SDK