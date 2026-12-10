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
	class UsdSkelRoot;
PXR_NAMESPACE_CLOSE_SCOPE
#endif	  // #if USE_USD_SDK

namespace UE
{
	class FUsdAttribute;

	namespace Internal
	{
		class FUsdSkelRootImpl;
	}

	/**
	 * Minimal pxr::UsdSkelRoot wrapper for Unreal that can be used from no-rtti modules.
	 */
	class FUsdSkelRoot : public FUsdTyped
	{
	public:
		UNREALUSDWRAPPER_API FUsdSkelRoot();
		UNREALUSDWRAPPER_API FUsdSkelRoot(const FUsdSkelRoot& Other);
		UNREALUSDWRAPPER_API FUsdSkelRoot(FUsdSkelRoot&& Other);

		UNREALUSDWRAPPER_API explicit FUsdSkelRoot(const FUsdPrim& Prim);

		UNREALUSDWRAPPER_API FUsdSkelRoot& operator=(const FUsdSkelRoot& Other);
		UNREALUSDWRAPPER_API FUsdSkelRoot& operator=(FUsdSkelRoot&& Other);

		UNREALUSDWRAPPER_API ~FUsdSkelRoot();

		UNREALUSDWRAPPER_API explicit operator bool() const;

		// Auto conversion from/to pxr::UsdSkelRoot
	public:
#if USE_USD_SDK
		UNREALUSDWRAPPER_API explicit FUsdSkelRoot(const pxr::UsdSkelRoot& InUsdSkelRoot);
		UNREALUSDWRAPPER_API explicit FUsdSkelRoot(pxr::UsdSkelRoot&& InUsdSkelRoot);
		UNREALUSDWRAPPER_API explicit FUsdSkelRoot(const pxr::UsdPrim& Prim);

		UNREALUSDWRAPPER_API operator pxr::UsdSkelRoot&();
		UNREALUSDWRAPPER_API operator const pxr::UsdSkelRoot&() const;
#endif	  // #if USE_USD_SDK

		  // Wrapped pxr::UsdSkelRoot functions, refer to the USD SDK documentation
	public:
		static UNREALUSDWRAPPER_API FUsdSkelRoot Find(const UE::FUsdPrim& Prim);

	private:
		TUniquePtr<Internal::FUsdSkelRootImpl> Impl;
	};
}	 // namespace UE
