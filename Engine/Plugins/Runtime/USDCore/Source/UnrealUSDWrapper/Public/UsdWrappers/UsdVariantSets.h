// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Templates/UniquePtr.h"

#include "UnrealUSDWrapper.h"

#if USE_USD_SDK
#include "USDIncludesStart.h"
#include "pxr/pxr.h"
#include "USDIncludesEnd.h"

#include <string>

PXR_NAMESPACE_OPEN_SCOPE
	class UsdPrim;
	class UsdVariantSet;
	class UsdVariantSets;
PXR_NAMESPACE_CLOSE_SCOPE
#endif	  // #if USE_USD_SDK

namespace UE
{
	class FUsdPrim;

	namespace Internal
	{
		class FUsdVariantSetImpl;
		class FUsdVariantSetsImpl;
	}

	/**
	 * Minimal pxr::UsdVariantSet wrapper for Unreal that can be used from no-rtti modules.
	 */
	class FUsdVariantSet
	{
	public:
		UNREALUSDWRAPPER_API FUsdVariantSet();
		UNREALUSDWRAPPER_API FUsdVariantSet(const FUsdVariantSet& Other);
		UNREALUSDWRAPPER_API FUsdVariantSet(FUsdVariantSet&& Other);

		UNREALUSDWRAPPER_API FUsdVariantSet& operator=(const FUsdVariantSet& Other);
		UNREALUSDWRAPPER_API FUsdVariantSet& operator=(FUsdVariantSet&& Other);

		UNREALUSDWRAPPER_API ~FUsdVariantSet();

		UNREALUSDWRAPPER_API explicit operator bool() const;

#if USE_USD_SDK
		// Auto conversion from/to pxr::UsdVariantSet
		UNREALUSDWRAPPER_API explicit FUsdVariantSet(const pxr::UsdVariantSet& InUsdVariantSet);
		UNREALUSDWRAPPER_API explicit FUsdVariantSet(pxr::UsdVariantSet&& InUsdVariantSet);
		UNREALUSDWRAPPER_API FUsdVariantSet& operator=(const pxr::UsdVariantSet& InUsdVariantSet);
		UNREALUSDWRAPPER_API FUsdVariantSet& operator=(pxr::UsdVariantSet&& InUsdVariantSet);

		UNREALUSDWRAPPER_API operator pxr::UsdVariantSet();
		UNREALUSDWRAPPER_API operator const pxr::UsdVariantSet() const;

	private:
		// FUsdVariantSet instances are only constructable by instances of
		// FUsdPrim or FUsdVariantSets.
		// Use FUsdPrim::GetVariantSet() or FUsdVariantSets::GetVariantSet()
		// to construct an instance.
		explicit FUsdVariantSet(const pxr::UsdPrim& InPrim, const std::string& InVariantSetName);
#endif	  // #if USE_USD_SDK

		  // Wrapped pxr::UsdVariantSet functions, refer to the USD SDK documentation
	public:
		UNREALUSDWRAPPER_API bool AddVariant(const FString& VariantName, EUsdListPosition Position = EUsdListPosition::BackOfPrependList);

		UNREALUSDWRAPPER_API TArray<FString> GetVariantNames() const;

		UNREALUSDWRAPPER_API bool HasAuthoredVariant(const FString& VariantName) const;

		UNREALUSDWRAPPER_API FString GetVariantSelection() const;

		UNREALUSDWRAPPER_API bool HasAuthoredVariantSelection(FString* Value = nullptr) const;

		UNREALUSDWRAPPER_API bool SetVariantSelection(const FString& VariantName);

		UNREALUSDWRAPPER_API bool ClearVariantSelection();

		UNREALUSDWRAPPER_API bool BlockVariantSelection();

		// No support currently for accessing the edit target/context for
		// an FUsdVariantSet.

		UNREALUSDWRAPPER_API FUsdPrim GetPrim() const;

		UNREALUSDWRAPPER_API FString GetName() const;

		UNREALUSDWRAPPER_API bool IsValid() const;

	private:
		TUniquePtr<Internal::FUsdVariantSetImpl> Impl;

		friend class FUsdPrim;
		friend class FUsdVariantSets;
	};

	/**
	 * Minimal pxr::UsdVariantSets wrapper for Unreal that can be used from no-rtti modules.
	 */
	class FUsdVariantSets
	{
	public:
		UNREALUSDWRAPPER_API FUsdVariantSets();
		UNREALUSDWRAPPER_API FUsdVariantSets(const FUsdVariantSets& Other);
		UNREALUSDWRAPPER_API FUsdVariantSets(FUsdVariantSets&& Other);

		UNREALUSDWRAPPER_API FUsdVariantSets& operator=(const FUsdVariantSets& Other);
		UNREALUSDWRAPPER_API FUsdVariantSets& operator=(FUsdVariantSets&& Other);

		UNREALUSDWRAPPER_API ~FUsdVariantSets();

		UNREALUSDWRAPPER_API explicit operator bool() const;

#if USE_USD_SDK
		// The pxr::UsdPrim is not accessible from an instance of
		// pxr::UsdVariantSets, so there are no facilities for
		// constructing or assigning to an FUsdVariantSets from
		// the USD native type.

		// Auto conversion to pxr::UsdVariantSets
		UNREALUSDWRAPPER_API operator pxr::UsdVariantSets();
		UNREALUSDWRAPPER_API operator const pxr::UsdVariantSets() const;

	private:
		// FUsdVariantSets instances are only constructable by instances of
		// FUsdPrim.
		// Use FUsdPrim::GetVariantSets() to construct an instance.
		explicit FUsdVariantSets(const pxr::UsdPrim& InPrim);
#endif	  // #if USE_USD_SDK

		  // Wrapped pxr::UsdVariantSets functions, refer to the USD SDK documentation
	public:
		UNREALUSDWRAPPER_API FUsdVariantSet AddVariantSet(const FString& VariantSetName, EUsdListPosition Position = EUsdListPosition::BackOfPrependList);

		UNREALUSDWRAPPER_API TArray<FString> GetNames() const;

		FUsdVariantSet operator[](const FString& VariantSetName) const
		{
			return GetVariantSet(VariantSetName);
		}

		UNREALUSDWRAPPER_API FUsdVariantSet GetVariantSet(const FString& VariantSetName) const;

		UNREALUSDWRAPPER_API bool HasVariantSet(const FString& VariantSetName) const;

		UNREALUSDWRAPPER_API FString GetVariantSelection(const FString& VariantSetName) const;

		UNREALUSDWRAPPER_API bool SetSelection(const FString& VariantSetName, const FString& VariantName);

		UNREALUSDWRAPPER_API TMap<FString, FString> GetAllVariantSelections() const;

	private:
		TUniquePtr<Internal::FUsdVariantSetsImpl> Impl;

		friend class FUsdPrim;
	};
}	 // namespace UE
