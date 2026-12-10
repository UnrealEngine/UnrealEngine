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
	class UsdSkelBinding;
PXR_NAMESPACE_CLOSE_SCOPE

#endif	  // #if USE_USD_SDK

namespace UE
{
	class FUsdPrim;
	class FUsdSkelSkinningQuery;

	namespace Internal
	{
		class FUsdSkelBindingImpl;
	}

	/**
	 * Minimal pxr::UsdSkelBinding wrapper for Unreal that can be used from no-rtti modules.
	 */
	class FUsdSkelBinding
	{
	public:
		UNREALUSDWRAPPER_API FUsdSkelBinding();
		UNREALUSDWRAPPER_API FUsdSkelBinding(const FUsdSkelBinding& Other);
		UNREALUSDWRAPPER_API FUsdSkelBinding(FUsdSkelBinding&& Other);
		UNREALUSDWRAPPER_API ~FUsdSkelBinding();

		UNREALUSDWRAPPER_API FUsdSkelBinding& operator=(const FUsdSkelBinding& Other);
		UNREALUSDWRAPPER_API FUsdSkelBinding& operator=(FUsdSkelBinding&& Other);

		// Auto conversion from/to pxr::UsdSkelBinding
	public:
#if USE_USD_SDK
		UNREALUSDWRAPPER_API explicit FUsdSkelBinding(const pxr::UsdSkelBinding& InUsdSkelBinding);
		UNREALUSDWRAPPER_API explicit FUsdSkelBinding(pxr::UsdSkelBinding&& InUsdSkelBinding);

		UNREALUSDWRAPPER_API operator pxr::UsdSkelBinding&();
		UNREALUSDWRAPPER_API operator const pxr::UsdSkelBinding&() const;
#endif

		// Wrapped pxr::UsdSkelBinding functions, refer to the USD SDK documentation
	public:
		UNREALUSDWRAPPER_API UE::FUsdPrim GetSkeleton() const;

		UNREALUSDWRAPPER_API TArray<UE::FUsdSkelSkinningQuery> GetSkinningTargets() const;

	private:
		TUniquePtr<Internal::FUsdSkelBindingImpl> Impl;
	};
}	 // namespace UE
