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
	class UsdSkelSkeletonQuery;
PXR_NAMESPACE_CLOSE_SCOPE

#endif	  // #if USE_USD_SDK

namespace UE
{
	class FUsdPrim;
	class FUsdSkelAnimQuery;

	namespace Internal
	{
		class FUsdSkelSkeletonQueryImpl;
	}

	/**
	 * Minimal pxr::UsdSkelSkeletonQuery wrapper for Unreal that can be used from no-rtti modules.
	 */
	class FUsdSkelSkeletonQuery
	{
	public:
		// WARNING: Default-constructed objects are permanently invalid!
		// The default constructor is available for technical reasons, but you should create these objects
		// by calling FUsdSkelCache::GetSkelQuery(SkeletonPrim)
		UNREALUSDWRAPPER_API FUsdSkelSkeletonQuery();
		UNREALUSDWRAPPER_API FUsdSkelSkeletonQuery(const FUsdSkelSkeletonQuery& Other);
		UNREALUSDWRAPPER_API FUsdSkelSkeletonQuery(FUsdSkelSkeletonQuery&& Other);
		UNREALUSDWRAPPER_API ~FUsdSkelSkeletonQuery();

		UNREALUSDWRAPPER_API FUsdSkelSkeletonQuery& operator=(const FUsdSkelSkeletonQuery& Other);
		UNREALUSDWRAPPER_API FUsdSkelSkeletonQuery& operator=(FUsdSkelSkeletonQuery&& Other);

		UNREALUSDWRAPPER_API explicit operator bool() const;

		// Auto conversion from/to pxr::UsdSkelSkeletonQuery
	public:
#if USE_USD_SDK
		UNREALUSDWRAPPER_API explicit FUsdSkelSkeletonQuery(const pxr::UsdSkelSkeletonQuery& InUsdSkelSkeletonQuery);
		UNREALUSDWRAPPER_API explicit FUsdSkelSkeletonQuery(pxr::UsdSkelSkeletonQuery&& InUsdSkelSkeletonQuery);

		UNREALUSDWRAPPER_API operator pxr::UsdSkelSkeletonQuery&();
		UNREALUSDWRAPPER_API operator const pxr::UsdSkelSkeletonQuery&() const;
#endif

		// Wrapped pxr::UsdSkelSkeletonQuery functions, refer to the USD SDK documentation
	public:
		UNREALUSDWRAPPER_API bool IsValid() const;

		UNREALUSDWRAPPER_API UE::FUsdPrim GetPrim() const;
		UNREALUSDWRAPPER_API UE::FUsdPrim GetSkeleton() const;
		UNREALUSDWRAPPER_API UE::FUsdSkelAnimQuery GetAnimQuery() const;

		UNREALUSDWRAPPER_API bool ComputeJointLocalTransforms(TArray<FTransform>& UsdSpaceTransforms, double TimeCode, bool bAtRest = false) const;

	private:
		TUniquePtr<Internal::FUsdSkelSkeletonQueryImpl> Impl;
	};
}	 // namespace UE
