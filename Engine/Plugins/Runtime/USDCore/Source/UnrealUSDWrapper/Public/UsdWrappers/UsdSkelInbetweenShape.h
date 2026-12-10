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
	class UsdSkelInbetweenShape;
PXR_NAMESPACE_CLOSE_SCOPE

#endif	  // #if USE_USD_SDK

namespace UE
{
	class FUsdPrim;
	class FUsdAttribute;

	namespace Internal
	{
		class FUsdSkelInbetweenShapeImpl;
	}

	/**
	 * Minimal pxr::UsdSkelInbetweenShape wrapper for Unreal that can be used from no-rtti modules.
	 */
	class FUsdSkelInbetweenShape
	{
	public:
		UNREALUSDWRAPPER_API FUsdSkelInbetweenShape();
		UNREALUSDWRAPPER_API FUsdSkelInbetweenShape(const FUsdSkelInbetweenShape& Other);
		UNREALUSDWRAPPER_API FUsdSkelInbetweenShape(FUsdSkelInbetweenShape&& Other);
		UNREALUSDWRAPPER_API ~FUsdSkelInbetweenShape();

		UNREALUSDWRAPPER_API FUsdSkelInbetweenShape& operator=(const FUsdSkelInbetweenShape& Other);
		UNREALUSDWRAPPER_API FUsdSkelInbetweenShape& operator=(FUsdSkelInbetweenShape&& Other);

		UNREALUSDWRAPPER_API explicit operator bool() const;

		// Auto conversion from/to pxr::UsdSkelInbetweenShape
	public:
#if USE_USD_SDK
		UNREALUSDWRAPPER_API explicit FUsdSkelInbetweenShape(const pxr::UsdSkelInbetweenShape& InUsdSkelInbetweenShape);
		UNREALUSDWRAPPER_API explicit FUsdSkelInbetweenShape(pxr::UsdSkelInbetweenShape&& InUsdSkelInbetweenShape);

		UNREALUSDWRAPPER_API operator pxr::UsdSkelInbetweenShape&();
		UNREALUSDWRAPPER_API operator const pxr::UsdSkelInbetweenShape&() const;
#endif

		// Wrapped pxr::UsdSkelInbetweenShape functions, refer to the USD SDK documentation
	public:
		UNREALUSDWRAPPER_API bool GetWeight(float* OutWeight) const;
		UNREALUSDWRAPPER_API UE::FUsdAttribute GetAttr() const;
		UNREALUSDWRAPPER_API bool IsDefined() const;

	private:
		TUniquePtr<Internal::FUsdSkelInbetweenShapeImpl> Impl;
	};
}	 // namespace UE
