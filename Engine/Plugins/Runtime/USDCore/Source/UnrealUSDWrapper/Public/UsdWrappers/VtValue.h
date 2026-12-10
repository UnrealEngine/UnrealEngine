// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#if USE_USD_SDK
#include "USDIncludesStart.h"
#include "pxr/pxr.h"
#include "USDIncludesEnd.h"

PXR_NAMESPACE_OPEN_SCOPE
	class VtValue;
PXR_NAMESPACE_CLOSE_SCOPE
#endif	  // #if USE_USD_SDK

namespace UE
{
	namespace Internal
	{
		class FVtValueImpl;
	}

	/**
	 * Minimal pxr::VtValue wrapper for Unreal that can be used from no-rtti modules.
	 */
	class FVtValue
	{
	public:
		UNREALUSDWRAPPER_API FVtValue();

		UNREALUSDWRAPPER_API FVtValue(const FVtValue& Other);
		UNREALUSDWRAPPER_API FVtValue(FVtValue&& Other);

		UNREALUSDWRAPPER_API FVtValue& operator=(const FVtValue& Other);
		UNREALUSDWRAPPER_API FVtValue& operator=(FVtValue&& Other);

		UNREALUSDWRAPPER_API ~FVtValue();

		UNREALUSDWRAPPER_API bool operator==(const FVtValue& Other) const;
		UNREALUSDWRAPPER_API bool operator!=(const FVtValue& Other) const;

		// Auto conversion from/to pxr::VtValue
		// We define a GetUsdValue() instead of `operator pxr::VtValue&` because pxr::VtValue itself has lower
		// precedence, implicit generic conversions and operators that can conflict/generate hidden bugs if we try using them
		// without having this header included (e.g. we could end up with a pxr::VtValue containing an UE::FVtValue instead)
	public:
#if USE_USD_SDK
		UNREALUSDWRAPPER_API explicit FVtValue(const pxr::VtValue& InVtValue);
		UNREALUSDWRAPPER_API explicit FVtValue(pxr::VtValue&& InVtValue);
		UNREALUSDWRAPPER_API FVtValue& operator=(const pxr::VtValue& InVtValue);
		UNREALUSDWRAPPER_API FVtValue& operator=(pxr::VtValue&& InVtValue);

		UNREALUSDWRAPPER_API pxr::VtValue& GetUsdValue();
		UNREALUSDWRAPPER_API const pxr::VtValue& GetUsdValue() const;
#endif	  // #if USE_USD_SDK

		  // Wrapped pxr::VtValue functions, refer to the USD SDK documentation
	public:
		UNREALUSDWRAPPER_API FString GetTypeName() const;
		UNREALUSDWRAPPER_API bool IsArrayValued() const;

		/** Returns UE types (FQuat, TArray<FFloat16>, etc.), performing USD to Unreal conversions when needed */
		template <typename T>
		UNREALUSDWRAPPER_API T Get() const;

		/**
		 * Receives UE types (FQuat, TArray<FFloat16>, etc.), performing Unreal to USD conversions when needed.
		 *
		 * pxr::VtValue provides assignment operators/constructors as the main "setters", but we provide this explicit setter instead,
		 * given that an assignment operator for the UE::FVtValue wrapper class may provide ambiguous/unclear behavior in edge cases
		 * (e.g. assigning another pxr::VtValue or assigning an UE::FVtValue)
		 */
		template <typename T>
		UNREALUSDWRAPPER_API void Set(const T& Value);

		UNREALUSDWRAPPER_API bool IsEmpty() const;

	private:
		TUniquePtr<Internal::FVtValueImpl> Impl;
	};
}	 // namespace UE
