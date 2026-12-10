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
	class UsdPrim;
	class UsdReferences;
PXR_NAMESPACE_CLOSE_SCOPE
#endif	  // #if USE_USD_SDK

namespace UE
{
	class FSdfPath;
	class FUsdPrim;

	namespace Internal
	{
		class FUsdReferencesImpl;
	}

	/**
	 * Minimal pxr::UsdReferences wrapper for Unreal that can be used from no-rtti modules.
	 */
	class FUsdReferences
	{
	public:
		UNREALUSDWRAPPER_API FUsdReferences();
		UNREALUSDWRAPPER_API FUsdReferences(const FUsdReferences& Other);
		UNREALUSDWRAPPER_API FUsdReferences(FUsdReferences&& Other);

		UNREALUSDWRAPPER_API FUsdReferences& operator=(const FUsdReferences& Other);
		UNREALUSDWRAPPER_API FUsdReferences& operator=(FUsdReferences&& Other);

		UNREALUSDWRAPPER_API ~FUsdReferences();

		UNREALUSDWRAPPER_API explicit operator bool() const;

#if USE_USD_SDK
		// Auto conversion from/to pxr::UsdReferences
		UNREALUSDWRAPPER_API explicit FUsdReferences(const pxr::UsdReferences& InUsdReferences);
		UNREALUSDWRAPPER_API explicit FUsdReferences(pxr::UsdReferences&& InUsdReferences);
		UNREALUSDWRAPPER_API FUsdReferences& operator=(const pxr::UsdReferences& InUsdReferences);
		UNREALUSDWRAPPER_API FUsdReferences& operator=(pxr::UsdReferences&& InUsdReferences);

		UNREALUSDWRAPPER_API operator pxr::UsdReferences();
		UNREALUSDWRAPPER_API operator const pxr::UsdReferences() const;

	private:
		// FUsdReferences instances are only constructable by instances of
		// FUsdPrim.
		// Use FUsdPrim::GetReferences() to construct an instance.
		explicit FUsdReferences(const pxr::UsdPrim& InPrim);
#endif	  // #if USE_USD_SDK

		  // Wrapped pxr::UsdReferences functions, refer to the USD SDK documentation
	public:
		UNREALUSDWRAPPER_API bool AddReference(const FSdfReference& Reference, EUsdListPosition Position = EUsdListPosition::BackOfPrependList);

		UNREALUSDWRAPPER_API bool AddReference(
			const FString& Identifier,
			const FSdfPath& PrimPath,
			const FSdfLayerOffset& LayerOffset = {},
			EUsdListPosition Position = EUsdListPosition::BackOfPrependList
		);

		UNREALUSDWRAPPER_API bool AddReference(
			const FString& Identifier,
			const FSdfLayerOffset& LayerOffset = {},
			EUsdListPosition Position = EUsdListPosition::BackOfPrependList
		);

		UNREALUSDWRAPPER_API bool AddInternalReference(
			const FSdfPath& PrimPath,
			const FSdfLayerOffset& LayerOffset = {},
			EUsdListPosition Position = EUsdListPosition::BackOfPrependList
		);

		UNREALUSDWRAPPER_API bool RemoveReference(const FSdfReference& Reference);

		UNREALUSDWRAPPER_API bool ClearReferences();

		UNREALUSDWRAPPER_API bool SetReferences(const TArray<FSdfReference>& Items);

		UNREALUSDWRAPPER_API FUsdPrim GetPrim() const;

	private:
		TUniquePtr<Internal::FUsdReferencesImpl> Impl;

		friend class FUsdPrim;
	};
}	 // namespace UE
