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
	class UsdSkelSkinningQuery;
PXR_NAMESPACE_CLOSE_SCOPE

#endif	  // #if USE_USD_SDK

namespace UE
{
	class FUsdPrim;
	class FUsdRelationship;

	namespace Internal
	{
		class FUsdSkelSkinningQueryImpl;
	}

	/**
	 * Minimal pxr::UsdSkelSkinningQuery wrapper for Unreal that can be used from no-rtti modules.
	 */
	class FUsdSkelSkinningQuery
	{
	public:
		UNREALUSDWRAPPER_API FUsdSkelSkinningQuery();
		UNREALUSDWRAPPER_API FUsdSkelSkinningQuery(const FUsdSkelSkinningQuery& Other);
		UNREALUSDWRAPPER_API FUsdSkelSkinningQuery(FUsdSkelSkinningQuery&& Other);
		UNREALUSDWRAPPER_API ~FUsdSkelSkinningQuery();

		UNREALUSDWRAPPER_API FUsdSkelSkinningQuery& operator=(const FUsdSkelSkinningQuery& Other);
		UNREALUSDWRAPPER_API FUsdSkelSkinningQuery& operator=(FUsdSkelSkinningQuery&& Other);

		UNREALUSDWRAPPER_API explicit operator bool() const;

		// Auto conversion from/to pxr::UsdSkelSkinningQuery
	public:
#if USE_USD_SDK
		UNREALUSDWRAPPER_API explicit FUsdSkelSkinningQuery(const pxr::UsdSkelSkinningQuery& InUsdSkelSkinningQuery);
		UNREALUSDWRAPPER_API explicit FUsdSkelSkinningQuery(pxr::UsdSkelSkinningQuery&& InUsdSkelSkinningQuery);

		UNREALUSDWRAPPER_API operator pxr::UsdSkelSkinningQuery&();
		UNREALUSDWRAPPER_API operator const pxr::UsdSkelSkinningQuery&() const;
#endif

		// Wrapped pxr::UsdSkelSkinningQuery functions, refer to the USD SDK documentation
	public:
		UNREALUSDWRAPPER_API bool IsValid() const;

		UNREALUSDWRAPPER_API UE::FUsdPrim GetPrim() const;

		UNREALUSDWRAPPER_API UE::FUsdRelationship GetBlendShapeTargetsRel() const;

		UNREALUSDWRAPPER_API bool GetBlendShapeOrder(TArray<FString>& BlendShapes) const;

		// Note: This matrix is in USD space, retrieved as-is 
		UNREALUSDWRAPPER_API FMatrix GetGeomBindTransform(double UsdTimeCode) const;

	private:
		TUniquePtr<Internal::FUsdSkelSkinningQueryImpl> Impl;
	};
}	 // namespace UE
