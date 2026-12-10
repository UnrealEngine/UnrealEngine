// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/UniquePtr.h"
#include "UsdWrappers/UsdAttribute.h"

#if USE_USD_SDK
PXR_NAMESPACE_OPEN_SCOPE
	class UsdGeomSubset;
PXR_NAMESPACE_CLOSE_SCOPE
#endif	  // #if USE_USD_SDK

namespace UE
{
	class FUsdPrim;

	namespace Internal
	{
		class FUsdGeomSubsetImpl;
	}

	/**
	 * Minimal pxr::UsdGeomSubset wrapper for Unreal that can be used from no-rtti modules.
	 */
	class FUsdGeomSubset
	{
	public:
		UNREALUSDWRAPPER_API FUsdGeomSubset();
		UNREALUSDWRAPPER_API FUsdGeomSubset(const FUsdPrim& UsdPrim);

		UNREALUSDWRAPPER_API FUsdGeomSubset(const FUsdGeomSubset& Other);
		UNREALUSDWRAPPER_API FUsdGeomSubset(FUsdGeomSubset&& Other);
		UNREALUSDWRAPPER_API ~FUsdGeomSubset();

		UNREALUSDWRAPPER_API FUsdGeomSubset& operator=(const FUsdGeomSubset& Other);
		UNREALUSDWRAPPER_API FUsdGeomSubset& operator=(FUsdGeomSubset&& Other);

		UNREALUSDWRAPPER_API explicit operator bool() const;

		// Auto conversion from/to pxr::FUsdGeomSubset
	public:
#if USE_USD_SDK
		UNREALUSDWRAPPER_API explicit FUsdGeomSubset(const pxr::UsdGeomSubset& InUsdGeomSubset);
		UNREALUSDWRAPPER_API explicit FUsdGeomSubset(pxr::UsdGeomSubset&& InUsdGeomSubset);
		UNREALUSDWRAPPER_API FUsdGeomSubset& operator=(const pxr::UsdGeomSubset& InUsdGeomSubset);
		UNREALUSDWRAPPER_API FUsdGeomSubset& operator=(pxr::UsdGeomSubset&& InUsdGeomSubset);

		UNREALUSDWRAPPER_API operator pxr::UsdGeomSubset&();
		UNREALUSDWRAPPER_API operator const pxr::UsdGeomSubset&() const;
#endif	  // #if USE_USD_SDK

		// Wrapped pxr::UsdGeomSubset functions, refer to the USD SDK documentation
	public:
		UNREALUSDWRAPPER_API FUsdPrim GetPrim() const;

		UNREALUSDWRAPPER_API FUsdAttribute GetElementTypeAttr() const;

		UNREALUSDWRAPPER_API FUsdAttribute GetFamilyNameAttr() const;

		UNREALUSDWRAPPER_API FUsdAttribute GetIndicesAttr() const;

	private:
		TUniquePtr<Internal::FUsdGeomSubsetImpl> Impl;
	};
}	 // namespace UE
