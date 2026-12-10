// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "UsdTyped.h"

#if USE_USD_SDK
#include "USDIncludesStart.h"
#include "pxr/pxr.h"
#include "USDIncludesEnd.h"

PXR_NAMESPACE_OPEN_SCOPE
	class UsdPrim;
	class UsdSkelBlendShape;
PXR_NAMESPACE_CLOSE_SCOPE
#endif	  // #if USE_USD_SDK

namespace UE
{
	class FUsdSkelInbetweenShape;

	namespace Internal
	{
		class FUsdSkelBlendShapeImpl;
	}

	/**
	 * Minimal pxr::UsdSkelBlendShape wrapper for Unreal that can be used from no-rtti modules.
	 */
	class FUsdSkelBlendShape : public FUsdTyped
	{
	public:
		UNREALUSDWRAPPER_API FUsdSkelBlendShape();
		UNREALUSDWRAPPER_API FUsdSkelBlendShape(const FUsdPrim& Prim);
		UNREALUSDWRAPPER_API FUsdSkelBlendShape(const FUsdSkelBlendShape& Other);
		UNREALUSDWRAPPER_API FUsdSkelBlendShape(FUsdSkelBlendShape&& Other);
		UNREALUSDWRAPPER_API ~FUsdSkelBlendShape();

		UNREALUSDWRAPPER_API FUsdSkelBlendShape& operator=(const FUsdSkelBlendShape& Other);
		UNREALUSDWRAPPER_API FUsdSkelBlendShape& operator=(FUsdSkelBlendShape&& Other);

		UNREALUSDWRAPPER_API explicit operator bool() const;

		// Auto conversion from/to pxr::UsdSkelBlendShape
	public:
#if USE_USD_SDK
		UNREALUSDWRAPPER_API explicit FUsdSkelBlendShape(const pxr::UsdSkelBlendShape& InUsdSkelBlendShape);
		UNREALUSDWRAPPER_API explicit FUsdSkelBlendShape(pxr::UsdSkelBlendShape&& InUsdSkelBlendShape);
		UNREALUSDWRAPPER_API explicit FUsdSkelBlendShape(const pxr::UsdPrim& Prim);

		UNREALUSDWRAPPER_API operator pxr::UsdSkelBlendShape&();
		UNREALUSDWRAPPER_API operator const pxr::UsdSkelBlendShape&() const;
#endif

		// Wrapped pxr::UsdSkelBlendShape functions, refer to the USD SDK documentation
	public:
		UNREALUSDWRAPPER_API FUsdSkelInbetweenShape GetInbetween(const FString& Name) const;
		UNREALUSDWRAPPER_API TArray<FUsdSkelInbetweenShape> GetInbetweens() const;

	private:
		TUniquePtr<Internal::FUsdSkelBlendShapeImpl> Impl;
	};
}	 // namespace UE
