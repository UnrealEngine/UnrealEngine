// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "AnalyticsConversion.h"

#include <type_traits>

namespace UE::Analytics
{
	struct FJsonNull
	{
		/**
		 * Defined as a hidden friend so only argument-dependent lookup can find it. Declaring it as a
		 * namespace-scope function would hide the global LexToString overloads (int32, float, etc.)
		 * from unqualified calls made inside UE::Analytics.
		 */
		friend const TCHAR* LexToString(FJsonNull)
		{
			return TEXT("null");
		}
	};
}

using FJsonNull UE_DEPRECATED(6.0, "FJsonNull has been moved into the UE::Analytics namespace. Use UE::Analytics::FJsonNull instead.") = UE::Analytics::FJsonNull;

struct FJsonFragment
{
	/**
	 * Stores a JSON string, which is assumed to be correct JSON. If an empty string is passed, it will become "null" in LexToString.
	 */
	explicit FJsonFragment(FString&& StringRef) : FragmentString(MoveTemp(StringRef)) {}
	FString FragmentString;
};

inline const TCHAR* LexToString(const FJsonFragment& Fragment)
{
	if (Fragment.FragmentString.IsEmpty())
		return LexToString(UE::Analytics::FJsonNull{});
	return *Fragment.FragmentString;
}

inline FString LexToString(FJsonFragment&& Fragment)
{
	if (Fragment.FragmentString.IsEmpty())
		return LexToString(UE::Analytics::FJsonNull{});
	return MoveTemp(Fragment.FragmentString);
}



/**
 * Struct to hold key/value pairs that will be sent as attributes along with analytics events.
 * All values are actually strings, but we provide a convenient constructor that relies on ToStringForAnalytics() to 
 * convert common types. 
 */
struct FAnalyticsEventAttribute
{
	FAnalyticsEventAttribute() = default;
	template <typename ValueType>
	FAnalyticsEventAttribute(FString InName, ValueType&& InValue);

	const FString& GetName() const { return AttrName; }
	const FString& GetValue() const { return AttrValue; }
	bool IsJsonFragment() const { return bIsJsonFragment; }

	/** Allow setting value for any type that supports LexToString */
	template<typename ValueType>
	void SetValue(ValueType&& InValue);

	UE_DEPRECATED(6.0, "Attribute aggregation didn't work correctly in previous engine versions and is no longer supported")
	FAnalyticsEventAttribute& operator+=(const FAnalyticsEventAttribute& RHS) { return *this; }
	UE_DEPRECATED(6.0, "Attribute aggregation didn't work correctly in previous engine versions and is no longer supported")
	FAnalyticsEventAttribute& operator+(const FAnalyticsEventAttribute& RHS) { return *this; }

	static bool IsValidAttributeName(const FString& InName)
	{
		return !InName.IsEmpty() && InName != TEXT("EventName") && InName != TEXT("DateOffset");
	}

private:
	FString AttrName;
	FString AttrValue;
	bool bIsJsonFragment = false;

	template <typename ValueType>
	static consteval bool IsTypeJsonFragment()
	{
		using DecayedType = std::decay_t<ValueType>;
		return std::is_arithmetic_v<DecayedType> || std::is_same_v<DecayedType, UE::Analytics::FJsonNull> || std::is_same_v<DecayedType, FJsonFragment>;
	}
};

template <typename ValueType>
inline FAnalyticsEventAttribute::FAnalyticsEventAttribute(FString InName, ValueType&& InValue)
: AttrName(MoveTemp(InName))
, AttrValue(AnalyticsConversionToString(Forward<ValueType>(InValue)))
, bIsJsonFragment(IsTypeJsonFragment<ValueType>())
{
	// These are reserved names in our environment. Enforce things don't use it.
	check(IsValidAttributeName(AttrName));
}

template<typename ValueType>
inline void FAnalyticsEventAttribute::SetValue(ValueType&& InValue)
{
	AttrValue = AnalyticsConversionToString(Forward<ValueType>(InValue));
	bIsJsonFragment = IsTypeJsonFragment<ValueType>();
}

/** Helper functions for MakeAnalyticsEventAttributeArray. */
namespace ImplMakeAnalyticsEventAttributeArray
{
	// AddElement actually adds an element to the attributes array and is flagged no-inline so the array insert/value conversion
	// code is generated once per type combination.
	template <typename Allocator, typename KeyType, typename ValueType>
	FORCENOINLINE void AddElement(TArray<FAnalyticsEventAttribute, Allocator>& Attrs, const KeyType& Key, const ValueType& Value)
	{
		static_assert(std::is_convertible_v<KeyType, FString>, "Keys must be convertible to `FString`!");
		Attrs.Emplace(FString{Key}, Value);
	}

	template <typename Allocator>
    FORCEINLINE void MakeArray(TArray<FAnalyticsEventAttribute, Allocator>& Attrs)
    {
    }

	// MakeArray is just a helper whose only purpose is to generate a sequence of AddElement calls and is meant to be always inlined.
    template <typename Allocator, typename KeyType, typename ValueType, typename... RemainingArgTypes>
    FORCEINLINE void MakeArray(TArray<FAnalyticsEventAttribute, Allocator>& Attrs, KeyType&& Key, ValueType&& Value, RemainingArgTypes&& ...RemainingArgs)
	{
		static_assert(sizeof...(RemainingArgs) % 2 == 0, "Must pass an even number of arguments.");

		// Decay here to decay string literals into const char*/const TCHAR* (losing the information about their length)
		// to limit the number of unique instantiations of AddElement.
		AddElement<Allocator, std::decay_t<KeyType>, std::decay_t<ValueType>>(Attrs, Forward<KeyType>(Key), Forward<ValueType>(Value));
		MakeArray(Attrs, Forward<RemainingArgTypes>(RemainingArgs)...);
	}
}

/** Helper to create an array of attributes using a single expression. Reserves the necessary space in advance. There must be an even number of arguments, one for each key/value pair. */
template <typename Allocator = FDefaultAllocator, typename...ArgTypes>
inline TArray<FAnalyticsEventAttribute, Allocator> MakeAnalyticsEventAttributeArray(ArgTypes&&...Args)
{
	TArray<FAnalyticsEventAttribute, Allocator> Attrs;
	Attrs.Empty(sizeof...(Args) / 2);
	ImplMakeAnalyticsEventAttributeArray::MakeArray(Attrs, Forward<ArgTypes>(Args)...);
	return Attrs;
}

/** Helper to append to an array of attributes using a single expression. Reserves the necessary space in advance. There must be an even number of arguments, one for each key/value pair. */
template <typename Allocator = FDefaultAllocator, typename...ArgTypes>
inline TArray<FAnalyticsEventAttribute, Allocator>& AppendAnalyticsEventAttributeArray(TArray<FAnalyticsEventAttribute, Allocator>& Attrs, ArgTypes&&...Args)
{
	Attrs.Reserve(Attrs.Num() + (sizeof...(Args) / 2));
	ImplMakeAnalyticsEventAttributeArray::MakeArray(Attrs, Forward<ArgTypes>(Args)...);
	return Attrs;
}
