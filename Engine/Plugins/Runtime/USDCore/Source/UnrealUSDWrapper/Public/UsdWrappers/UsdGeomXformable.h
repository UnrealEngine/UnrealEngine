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
	class UsdGeomXformable;
PXR_NAMESPACE_CLOSE_SCOPE
#endif	  // #if USE_USD_SDK

namespace UE
{
	class FUsdAttribute;

	namespace Internal
	{
		class FUsdGeomXformableImpl;
	}

	/**
	 * Minimal pxr::UsdGeomXformable wrapper for Unreal that can be used from no-rtti modules.
	 */
	class FUsdGeomXformable : public FUsdTyped
	{
	public:
		UNREALUSDWRAPPER_API FUsdGeomXformable();
		UNREALUSDWRAPPER_API FUsdGeomXformable(const FUsdGeomXformable& Other);
		UNREALUSDWRAPPER_API FUsdGeomXformable(FUsdGeomXformable&& Other);

		UNREALUSDWRAPPER_API explicit FUsdGeomXformable(const FUsdPrim& Prim);

		UNREALUSDWRAPPER_API FUsdGeomXformable& operator=(const FUsdGeomXformable& Other);
		UNREALUSDWRAPPER_API FUsdGeomXformable& operator=(FUsdGeomXformable&& Other);

		UNREALUSDWRAPPER_API ~FUsdGeomXformable();

		UNREALUSDWRAPPER_API explicit operator bool() const;

		// Auto conversion from/to pxr::UsdGeomXformable
	public:
#if USE_USD_SDK
		UNREALUSDWRAPPER_API explicit FUsdGeomXformable(const pxr::UsdGeomXformable& InUsdGeomXformable);
		UNREALUSDWRAPPER_API explicit FUsdGeomXformable(pxr::UsdGeomXformable&& InUsdGeomXformable);
		UNREALUSDWRAPPER_API explicit FUsdGeomXformable(const pxr::UsdPrim& Prim);

		UNREALUSDWRAPPER_API operator pxr::UsdGeomXformable&();
		UNREALUSDWRAPPER_API operator const pxr::UsdGeomXformable&() const;
#endif	  // #if USE_USD_SDK

		  // Wrapped pxr::UsdGeomXformable functions, refer to the USD SDK documentation
	public:
		UNREALUSDWRAPPER_API bool GetResetXformStack() const;

		UNREALUSDWRAPPER_API bool TransformMightBeTimeVarying() const;
		UNREALUSDWRAPPER_API bool GetTimeSamples(TArray<double>* Times) const;

		UNREALUSDWRAPPER_API FUsdAttribute GetXformOpOrderAttr() const;
		UNREALUSDWRAPPER_API bool ClearXformOpOrder() const;

	private:
		TUniquePtr<Internal::FUsdGeomXformableImpl> Impl;
	};
}	 // namespace UE
