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
	class UsdSkelBlendShapeQuery;
PXR_NAMESPACE_CLOSE_SCOPE

#endif	  // #if USE_USD_SDK

namespace UE
{
	class FUsdPrim;
	class FUsdSkelBlendShape;

	namespace Internal
	{
		class FUsdSkelBlendShapeQueryImpl;
	}

	/**
	 * Minimal pxr::UsdSkelBlendShapeQuery wrapper for Unreal that can be used from no-rtti modules.
	 */
	class FUsdSkelBlendShapeQuery
	{
	public:
		UNREALUSDWRAPPER_API FUsdSkelBlendShapeQuery();
		UNREALUSDWRAPPER_API FUsdSkelBlendShapeQuery(const UE::FUsdPrim& SkelBindingAPIPrim);
		UNREALUSDWRAPPER_API FUsdSkelBlendShapeQuery(const FUsdSkelBlendShapeQuery& Other);
		UNREALUSDWRAPPER_API FUsdSkelBlendShapeQuery(FUsdSkelBlendShapeQuery&& Other);
		UNREALUSDWRAPPER_API ~FUsdSkelBlendShapeQuery();

		UNREALUSDWRAPPER_API FUsdSkelBlendShapeQuery& operator=(const FUsdSkelBlendShapeQuery& Other);
		UNREALUSDWRAPPER_API FUsdSkelBlendShapeQuery& operator=(FUsdSkelBlendShapeQuery&& Other);

		UNREALUSDWRAPPER_API explicit operator bool() const;

		// Auto conversion from/to pxr::UsdSkelBlendShapeQuery
	public:
#if USE_USD_SDK
		UNREALUSDWRAPPER_API explicit FUsdSkelBlendShapeQuery(const pxr::UsdSkelBlendShapeQuery& InUsdSkelBlendShapeQuery);
		UNREALUSDWRAPPER_API explicit FUsdSkelBlendShapeQuery(pxr::UsdSkelBlendShapeQuery&& InUsdSkelBlendShapeQuery);

		UNREALUSDWRAPPER_API operator pxr::UsdSkelBlendShapeQuery&();
		UNREALUSDWRAPPER_API operator const pxr::UsdSkelBlendShapeQuery&() const;
#endif

		// Wrapped pxr::UsdSkelBlendShapeQuery functions, refer to the USD SDK documentation
	public:
		UNREALUSDWRAPPER_API bool IsValid() const;

		UNREALUSDWRAPPER_API UE::FUsdPrim GetPrim() const;

		UNREALUSDWRAPPER_API size_t GetNumBlendShapes() const;

		UNREALUSDWRAPPER_API UE::FUsdSkelBlendShape GetBlendShape(size_t BlendShapeIndex) const;

	private:
		TUniquePtr<Internal::FUsdSkelBlendShapeQueryImpl> Impl;
	};
}	 // namespace UE
