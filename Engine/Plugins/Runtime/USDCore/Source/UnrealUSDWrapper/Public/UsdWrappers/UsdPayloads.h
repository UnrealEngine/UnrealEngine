// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Templates/UniquePtr.h"

#include "UnrealUSDWrapper.h"
#include "UsdWrappers/SdfLayer.h"

#if USE_USD_SDK
#include "USDIncludesStart.h"
#include "pxr/pxr.h"
#include "USDIncludesEnd.h"

PXR_NAMESPACE_OPEN_SCOPE
	class UsdPayloads;
	class UsdPrim;
PXR_NAMESPACE_CLOSE_SCOPE
#endif	  // #if USE_USD_SDK

namespace UE
{
	class FSdfPath;
	class FUsdPrim;

	namespace Internal
	{
		class FUsdPayloadsImpl;
	}

	/**
	 * Minimal pxr::UsdPayloads wrapper for Unreal that can be used from no-rtti modules.
	 */
	class FUsdPayloads
	{
	public:
		UNREALUSDWRAPPER_API FUsdPayloads();
		UNREALUSDWRAPPER_API FUsdPayloads(const FUsdPayloads& Other);
		UNREALUSDWRAPPER_API FUsdPayloads(FUsdPayloads&& Other);

		UNREALUSDWRAPPER_API FUsdPayloads& operator=(const FUsdPayloads& Other);
		UNREALUSDWRAPPER_API FUsdPayloads& operator=(FUsdPayloads&& Other);

		UNREALUSDWRAPPER_API ~FUsdPayloads();

		UNREALUSDWRAPPER_API explicit operator bool() const;

#if USE_USD_SDK
		// Auto conversion from/to pxr::UsdPayloads
		UNREALUSDWRAPPER_API explicit FUsdPayloads(const pxr::UsdPayloads& InUsdPayloads);
		UNREALUSDWRAPPER_API explicit FUsdPayloads(pxr::UsdPayloads&& InUsdPayloads);
		UNREALUSDWRAPPER_API FUsdPayloads& operator=(const pxr::UsdPayloads& InUsdPayloads);
		UNREALUSDWRAPPER_API FUsdPayloads& operator=(pxr::UsdPayloads&& InUsdPayloads);

		UNREALUSDWRAPPER_API operator pxr::UsdPayloads();
		UNREALUSDWRAPPER_API operator const pxr::UsdPayloads() const;

	private:
		// FUsdPayloads instances are only constructable by instances of
		// FUsdPrim.
		// Use FUsdPrim::GetPayloads() to construct an instance.
		explicit FUsdPayloads(const pxr::UsdPrim& InPrim);
#endif	  // #if USE_USD_SDK

		  // Wrapped pxr::UsdPayloads functions, refer to the USD SDK documentation
	public:
		UNREALUSDWRAPPER_API bool AddPayload(const FSdfPayload& Payload, EUsdListPosition Position = EUsdListPosition::BackOfPrependList);

		UNREALUSDWRAPPER_API bool AddPayload(
			const FString& Identifier,
			const FSdfPath& PrimPath,
			const FSdfLayerOffset& LayerOffset = {},
			EUsdListPosition Position = EUsdListPosition::BackOfPrependList
		);

		UNREALUSDWRAPPER_API bool AddPayload(
			const FString& Identifier,
			const FSdfLayerOffset& LayerOffset = {},
			EUsdListPosition Position = EUsdListPosition::BackOfPrependList
		);

		UNREALUSDWRAPPER_API bool AddInternalPayload(
			const FSdfPath& PrimPath,
			const FSdfLayerOffset& LayerOffset = {},
			EUsdListPosition Position = EUsdListPosition::BackOfPrependList
		);

		UNREALUSDWRAPPER_API bool RemovePayload(const FSdfPayload& Payload);

		UNREALUSDWRAPPER_API bool ClearPayloads();

		UNREALUSDWRAPPER_API bool SetPayloads(const TArray<FSdfPayload>& Items);

		UNREALUSDWRAPPER_API FUsdPrim GetPrim() const;

	private:
		TUniquePtr<Internal::FUsdPayloadsImpl> Impl;

		friend class FUsdPrim;
	};
}	 // namespace UE
