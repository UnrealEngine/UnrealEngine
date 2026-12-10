// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/UniquePtr.h"
#include "UnrealUSDWrapper.h"

#if USE_USD_SDK
#include "USDIncludesStart.h"
#include "pxr/pxr.h"
#include "USDIncludesEnd.h"

PXR_NAMESPACE_OPEN_SCOPE
	class UsdRelationship;
	class UsdProperty;
PXR_NAMESPACE_CLOSE_SCOPE
#endif	  // #if USE_USD_SDK

namespace UE
{
	namespace Internal
	{
		class FUsdRelationshipImpl;
	}
	class FSdfPath;
	class FVtValue;

	/**
	 * Minimal pxr::UsdRelationship wrapper for Unreal that can be used from no-rtti modules.
	 */
	class FUsdRelationship
	{
	public:
		UNREALUSDWRAPPER_API FUsdRelationship();

		UNREALUSDWRAPPER_API FUsdRelationship(const FUsdRelationship& Other);
		UNREALUSDWRAPPER_API FUsdRelationship(FUsdRelationship&& Other);
		UNREALUSDWRAPPER_API ~FUsdRelationship();

		UNREALUSDWRAPPER_API FUsdRelationship& operator=(const FUsdRelationship& Other);
		UNREALUSDWRAPPER_API FUsdRelationship& operator=(FUsdRelationship&& Other);

		UNREALUSDWRAPPER_API bool operator==(const FUsdRelationship& Other) const;
		UNREALUSDWRAPPER_API bool operator!=(const FUsdRelationship& Other) const;

		UNREALUSDWRAPPER_API explicit operator bool() const;

		// Auto conversion from/to pxr::UsdRelationship
	public:
#if USE_USD_SDK
		UNREALUSDWRAPPER_API explicit FUsdRelationship(const pxr::UsdRelationship& InUsdRelationship);
		UNREALUSDWRAPPER_API explicit FUsdRelationship(pxr::UsdRelationship&& InUsdRelationship);
		UNREALUSDWRAPPER_API FUsdRelationship& operator=(const pxr::UsdRelationship& InUsdRelationship);
		UNREALUSDWRAPPER_API FUsdRelationship& operator=(pxr::UsdRelationship&& InUsdRelationship);

		UNREALUSDWRAPPER_API operator pxr::UsdRelationship&();
		UNREALUSDWRAPPER_API operator const pxr::UsdRelationship&() const;

		// Also define the conversion operators directly to the base class as we can't "forward declare the class
		// inheritance", but it is nice to be able to pass an UE::FUsdRelationship to a function that takes an
		// pxr::UsdProperty directly
		UNREALUSDWRAPPER_API operator pxr::UsdProperty&();
		UNREALUSDWRAPPER_API operator const pxr::UsdProperty&() const;
#endif	  // #if USE_USD_SDK

		  // Wrapped pxr::UsdObject functions, refer to the USD SDK documentation
	public:
		UNREALUSDWRAPPER_API bool GetMetadata(const TCHAR* Key, UE::FVtValue& Value) const;
		UNREALUSDWRAPPER_API bool HasMetadata(const TCHAR* Key) const;
		UNREALUSDWRAPPER_API bool SetMetadata(const TCHAR* Key, const UE::FVtValue& Value) const;
		UNREALUSDWRAPPER_API bool ClearMetadata(const TCHAR* Key) const;

		// Wrapped pxr::UsdRelationship functions, refer to the USD SDK documentation
	public:
		UNREALUSDWRAPPER_API bool SetTargets(const TArray<UE::FSdfPath>& Targets) const;
		UNREALUSDWRAPPER_API bool ClearTargets(bool bRemoveSpec) const;
		UNREALUSDWRAPPER_API bool GetTargets(TArray<UE::FSdfPath>& Targets) const;

	private:
		TUniquePtr<Internal::FUsdRelationshipImpl> Impl;
	};
}	 // namespace UE
