// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Templates/UniquePtr.h"

#if USE_USD_SDK

#include "USDIncludesStart.h"
#include "pxr/pxr.h"
#include "USDIncludesEnd.h"

PXR_NAMESPACE_OPEN_SCOPE
	class UsdPrim;
	class UsdSkelCache;
PXR_NAMESPACE_CLOSE_SCOPE

#endif	  // #if USE_USD_SDK

namespace UE
{
	class FUsdPrim;
	class FUsdSkelSkeletonQuery;
	class FUsdSkelAnimQuery;
	class FUsdSkelSkinningQuery;
	class FUsdSkelBinding;

	namespace Internal
	{
		class FUsdSkelCacheImpl;
	}

	/**
	 * Minimal pxr::UsdSkelCache wrapper for Unreal that can be used from no-rtti modules.
	 */
	class FUsdSkelCache
	{
	public:
		UNREALUSDWRAPPER_API FUsdSkelCache();
		UNREALUSDWRAPPER_API FUsdSkelCache(const FUsdSkelCache& Other);
		UNREALUSDWRAPPER_API FUsdSkelCache(FUsdSkelCache&& Other);
		UNREALUSDWRAPPER_API ~FUsdSkelCache();

		UNREALUSDWRAPPER_API FUsdSkelCache& operator=(const FUsdSkelCache& Other);
		UNREALUSDWRAPPER_API FUsdSkelCache& operator=(FUsdSkelCache&& Other);

		// Auto conversion from/to pxr::UsdSkelCache
	public:
#if USE_USD_SDK
		UNREALUSDWRAPPER_API explicit FUsdSkelCache(const pxr::UsdSkelCache& InUsdSkelCache);
		UNREALUSDWRAPPER_API explicit FUsdSkelCache(pxr::UsdSkelCache&& InUsdSkelCache);

		UNREALUSDWRAPPER_API operator pxr::UsdSkelCache&();
		UNREALUSDWRAPPER_API operator const pxr::UsdSkelCache&() const;
#endif

		// Wrapped pxr::UsdSkelCache functions, refer to the USD SDK documentation
	public:
		UNREALUSDWRAPPER_API void Clear();

		UNREALUSDWRAPPER_API bool Populate(const UE::FUsdPrim& SkelRootPrim, bool bTraverseInstanceProxies);

		UNREALUSDWRAPPER_API UE::FUsdSkelSkeletonQuery GetSkelQuery(const UE::FUsdPrim& SkeletonPrim) const;

		UNREALUSDWRAPPER_API UE::FUsdSkelAnimQuery GetAnimQuery(const UE::FUsdPrim& SkelAnimationPrim) const;

		UNREALUSDWRAPPER_API UE::FUsdSkelSkinningQuery GetSkinningQuery(const UE::FUsdPrim& SkinnedPrim) const;

		UNREALUSDWRAPPER_API bool ComputeSkelBindings(const UE::FUsdPrim& InSkelRootPrim, TArray<UE::FUsdSkelBinding>& OutBindings, bool bTraverseInstanceProxies) const;

		UNREALUSDWRAPPER_API bool ComputeSkelBinding(
			const UE::FUsdPrim& InSkelRootPrim,
			const UE::FUsdPrim& InSkeletonPrim,
			UE::FUsdSkelBinding& OutBinding,
			bool bTraverseInstanceProxies
		) const;

	private:
		TUniquePtr<Internal::FUsdSkelCacheImpl> Impl;
	};
}	 // namespace UE
