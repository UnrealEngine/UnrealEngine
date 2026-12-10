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
	class UsdResolveInfo;
PXR_NAMESPACE_CLOSE_SCOPE

#endif	  // #if USE_USD_SDK

namespace UE
{
	class FPcpNodeRef;
	namespace Internal
	{
		class FUsdResolveInfoImpl;
	}

	/**
	 * Minimal pxr::UsdResolveInfo wrapper for Unreal that can be used from no-rtti modules.
	 */
	class FUsdResolveInfo
	{
	public:
		UNREALUSDWRAPPER_API FUsdResolveInfo();
		UNREALUSDWRAPPER_API FUsdResolveInfo(const FUsdResolveInfo& Other);
		UNREALUSDWRAPPER_API FUsdResolveInfo(FUsdResolveInfo&& Other);

		UNREALUSDWRAPPER_API ~FUsdResolveInfo();

		// Auto conversion from/to pxr::UsdResolveInfo
	public:
#if USE_USD_SDK
		UNREALUSDWRAPPER_API explicit FUsdResolveInfo(const pxr::UsdResolveInfo& InResolveInfo);
		UNREALUSDWRAPPER_API explicit FUsdResolveInfo(pxr::UsdResolveInfo&& InResolveInfo);

		UNREALUSDWRAPPER_API operator pxr::UsdResolveInfo&();
		UNREALUSDWRAPPER_API operator const pxr::UsdResolveInfo&() const;
#endif	  // #if USE_USD_SDK

		  // Wrapped pxr::UsdResolveInfo functions, refer to the USD SDK documentation
	public:
		UNREALUSDWRAPPER_API FPcpNodeRef GetNode() const;

	private:
		TUniquePtr<Internal::FUsdResolveInfoImpl> Impl;
	};
}	 // namespace UE
