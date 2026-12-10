// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Optional.h"
#include "Templates/UniquePtr.h"
#include "Containers/StringView.h"

#if USE_USD_SDK
#include "USDIncludesStart.h"
#include "pxr/pxr.h"
#include "USDIncludesEnd.h"

PXR_NAMESPACE_OPEN_SCOPE
	class UsdAttribute;
	class UsdProperty;
PXR_NAMESPACE_CLOSE_SCOPE
#endif	  // #if USE_USD_SDK

namespace UE
{
	class FSdfPath;
	class FUsdPrim;
	class FVtValue;
	class FUsdResolveInfo;

	namespace Internal
	{
		class FUsdAttributeImpl;
	}

	/**
	 * Minimal pxr::UsdAttribute wrapper for Unreal that can be used from no-rtti modules.
	 */
	class FUsdAttribute
	{
	public:
		UNREALUSDWRAPPER_API FUsdAttribute();

		UNREALUSDWRAPPER_API FUsdAttribute(const FUsdAttribute& Other);
		UNREALUSDWRAPPER_API FUsdAttribute(FUsdAttribute&& Other);
		UNREALUSDWRAPPER_API ~FUsdAttribute();

		UNREALUSDWRAPPER_API FUsdAttribute& operator=(const FUsdAttribute& Other);
		UNREALUSDWRAPPER_API FUsdAttribute& operator=(FUsdAttribute&& Other);

		UNREALUSDWRAPPER_API bool operator==(const FUsdAttribute& Other) const;
		UNREALUSDWRAPPER_API bool operator!=(const FUsdAttribute& Other) const;

		UNREALUSDWRAPPER_API explicit operator bool() const;

		// Auto conversion from/to pxr::UsdAttribute
	public:
#if USE_USD_SDK
		UNREALUSDWRAPPER_API explicit FUsdAttribute(const pxr::UsdAttribute& InUsdAttribute);
		UNREALUSDWRAPPER_API explicit FUsdAttribute(pxr::UsdAttribute&& InUsdAttribute);
		UNREALUSDWRAPPER_API FUsdAttribute& operator=(const pxr::UsdAttribute& InUsdAttribute);
		UNREALUSDWRAPPER_API FUsdAttribute& operator=(pxr::UsdAttribute&& InUsdAttribute);

		UNREALUSDWRAPPER_API operator pxr::UsdAttribute&();
		UNREALUSDWRAPPER_API operator const pxr::UsdAttribute&() const;

		// Also define the conversion operators directly to the base class as we can't "forward declare the class
		// inheritance", but it is nice to be able to pass an UE::FUsdAttribute to a function that takes an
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

		// Wrapped pxr::UsdAttribute functions, refer to the USD SDK documentation
	public:
		UNREALUSDWRAPPER_API FName GetName() const;
		UNREALUSDWRAPPER_API FName GetBaseName() const;
		UNREALUSDWRAPPER_API FName GetTypeName() const;
		UNREALUSDWRAPPER_API FString GetCPPTypeName() const;

		UNREALUSDWRAPPER_API bool GetTimeSamples(TArray<double>& Times) const;
		UNREALUSDWRAPPER_API size_t GetNumTimeSamples() const;

		UNREALUSDWRAPPER_API bool HasValue() const;
		UNREALUSDWRAPPER_API bool HasAuthoredValue() const;
		UNREALUSDWRAPPER_API bool HasFallbackValue() const;

		UNREALUSDWRAPPER_API bool ValueMightBeTimeVarying() const;

		UNREALUSDWRAPPER_API bool Get(UE::FVtValue& Value, TOptional<double> Time = {}) const;

		UNREALUSDWRAPPER_API FUsdResolveInfo GetResolveInfo(double Time) const;

		UNREALUSDWRAPPER_API bool Set(const UE::FVtValue& Value, TOptional<double> Time = {}) const;

		template <typename T>
		UNREALUSDWRAPPER_API bool Get(T& Value, TOptional<double> Time = {}) const;

		UNREALUSDWRAPPER_API bool Clear() const;
		UNREALUSDWRAPPER_API bool ClearAtTime(double Time) const;

		UNREALUSDWRAPPER_API bool ClearConnections() const;

		static UNREALUSDWRAPPER_API bool GetUnionedTimeSamples(const TArray<UE::FUsdAttribute>& Attrs, TArray<double>& OutTimes);

		UNREALUSDWRAPPER_API FSdfPath GetPath() const;
		UNREALUSDWRAPPER_API FUsdPrim GetPrim() const;

	private:
		TUniquePtr<Internal::FUsdAttributeImpl> Impl;
	};
}	 // namespace UE

namespace UsdUtils
{
	// Returns the attribute value for the given prim and attribute name. If the attribute doesn't exist, it returns the default value for the type.
	template<typename ValueType>
	UNREALUSDWRAPPER_API ValueType GetAttributeValue(const UE::FUsdPrim& Prim, FStringView AttributeName, TOptional<double> Time = {});

	// Outputs the authored attribute value for the given prim and attribute name, and returns true.
	// If the attribute doesn't exist, returns false and leaves OutValue unassigned.
	// If the attribute does exist but has no authored opinion, returns false but assigns OutValue with the attribute's fallback value, if possible.
	template<typename ValueType>
	UNREALUSDWRAPPER_API bool GetAuthoredAttributeValue(const UE::FUsdPrim& InPrim, FStringView InAttributeName, ValueType& OutValue, TOptional<double> InTime = {});
}