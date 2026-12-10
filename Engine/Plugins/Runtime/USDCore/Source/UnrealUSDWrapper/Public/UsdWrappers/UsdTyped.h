// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#if USE_USD_SDK
#include "USDIncludesStart.h"
#include "pxr/pxr.h"
#include "USDIncludesEnd.h"

PXR_NAMESPACE_OPEN_SCOPE
	class UsdPrim;
	class UsdSchemaBase;
	class UsdTyped;
PXR_NAMESPACE_CLOSE_SCOPE
#endif	  // #if USE_USD_SDK

namespace UE
{
	class FSdfPath;
	class FUsdPrim;

	namespace Internal
	{
		class FUsdTypedImpl;
	}

	/**
	 * Minimal pxr::UsdTyped wrapper for Unreal that can be used from no-rtti modules.
	 */
	class FUsdTyped
	{
	public:
		UNREALUSDWRAPPER_API FUsdTyped();
		UNREALUSDWRAPPER_API FUsdTyped(const FUsdTyped& Other);
		UNREALUSDWRAPPER_API FUsdTyped(FUsdTyped&& Other);

		UNREALUSDWRAPPER_API explicit FUsdTyped(const FUsdPrim& Prim);

		UNREALUSDWRAPPER_API FUsdTyped& operator=(const FUsdTyped& Other);
		UNREALUSDWRAPPER_API FUsdTyped& operator=(FUsdTyped&& Other);

		UNREALUSDWRAPPER_API ~FUsdTyped();

		UNREALUSDWRAPPER_API explicit operator bool() const;

		// Auto conversion from/to pxr::UsdTyped
	public:
#if USE_USD_SDK
		UNREALUSDWRAPPER_API explicit FUsdTyped(const pxr::UsdTyped& InUsdTyped);
		UNREALUSDWRAPPER_API explicit FUsdTyped(pxr::UsdTyped&& InUsdTyped);
		UNREALUSDWRAPPER_API explicit FUsdTyped(const pxr::UsdPrim& Prim);

		UNREALUSDWRAPPER_API operator pxr::UsdTyped&();
		UNREALUSDWRAPPER_API operator const pxr::UsdTyped&() const;
#endif	  // #if USE_USD_SDK

		  // Wrapped pxr::UsdTyped functions, refer to the USD SDK documentation
	public:
		UNREALUSDWRAPPER_API FSdfPath GetPath() const;
		UNREALUSDWRAPPER_API FUsdPrim GetPrim() const;

	private:
		TUniquePtr<Internal::FUsdTypedImpl> Impl;
	};
}	 // namespace UE
