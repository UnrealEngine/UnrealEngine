// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Misc/TVariant.h"
#include "Templates/SharedPointer.h"

/**
 * This set of classes enables building nested TVariant structures using shared pointers to TArrays and TMaps. This can be extended
 * to other core container types or custom types as needed. If this proves useful beyond online use cases, this could move to Core.
 * 
 * This allows for usage such as:
 *
 * using FNestedVariant = TNestedVariant<FString, bool, int64, double, FString>; // The first FString is the TMap key type.
 * FNestedVariant::FMapRef Data = FNestedVariant::FMap::CreateVariant();
 *
 * Data->AddVariant(TEXT("MyString"), FString(TEXT("1234-5678-9000")));
 * Data->AddVariant(TEXT("MyInt"), 42LL);
 * Data->AddVariant(TEXT("MyObject"), FNestedVariant::FMap::CreateVariant())->AddVariant(TEXT("MyNestedObjectDouble"), 1.0);
 * FNestedVariant::FArrayRef& Array = Data->AddVariant(TEXT("MyArray"), FNestedVariant::FArray::CreateVariant());
 *
 * Array->AddVariant(FNestedVariant::FMap::CreateVariant())->AddVariant(TEXT("MyNestedArrayObjectInt"), 100LL);
 * Array->AddVariant(FNestedVariant::FArray::CreateVariant())->AddVariant(1.23);
 * Array->AddVariant(4.0);
 * Array->AddVariant(true);
 *
 * FNestedVariant::FMapPtr NestedMap;
 * if (Array->GetVariant(0, NestedMap))
 * {
 *     // Found nested map in array.
 * }
 *
 * double ArrayDouble;
 * if (Array->GetVariant(2, ArrayDouble)) { ... }
 *
 * int64 MyInt;
 * if (Data->GetVariant(TEXT("MyInt"), MyInt)) { ... }
 *
 * FNestedVariant::FArrayPtr NestedArray;
 * if (Data->GetVariant(TEXT("MyArray"), NestedArray))
 * {
 *     bool Value;
 *     if (NestedArray->GetVariant(3, Value)) { ... }
 * }
 * 
 * OnlineUtils.h has ToLogString() overrides to allow for: ToLogString(Data);
 * Which would output: {MyString:1234-5678-9000, MyInt:42, MyObject:{MyNestedObjectDouble:1.00}, MyArray:[{MyNestedArrayObjectInt:100}, [1.23], 4.00, true]}
 */


/** TArray that holds a TVariant with helper functions for working with variant types. */
template<typename... ValueTypes>
class TVariantArray : public TArray<TVariant<ValueTypes...>>, public TSharedFromThis<TVariantArray<ValueTypes...>>
{
public:
	using VariantType = TVariant<ValueTypes...>;
	using ArrayType = TArray<VariantType>;

	static TSharedRef<TVariantArray<ValueTypes...>> CreateVariant()
	{
		return MakeShared<TVariantArray<ValueTypes...>>();
	}

	template<typename ValueType, typename VariantValueType = std::remove_cv_t<std::remove_reference_t<ValueType>>>
	VariantValueType& AddVariant(ValueType&& Value)
	{
		return ArrayType::Emplace_GetRef(VariantType(TInPlaceType<VariantValueType>(), Forward<ValueType>(Value))).template Get<VariantValueType>();
	}

	template<typename ValueType>
	void AddVariantArray(const TArray<ValueType>& Array)
	{
		for (const ValueType& Value : Array)
		{
			AddVariant(Value);
		}
	}

	template<typename ValueType>
	bool GetVariant(ArrayType::SizeType Index, TSharedPtr<ValueType>& OutValue) const
	{
		if (Index >= 0 && Index < ArrayType::Num())
		{
			if (ArrayType::operator[](Index).template IsType<TSharedRef<ValueType>>())
			{
				OutValue = ArrayType::operator[](Index).template Get<TSharedRef<ValueType>>();
				return true;
			}
		}

		return false;
	}

	template<typename ValueType>
	bool GetVariant(ArrayType::SizeType Index, ValueType& OutValue) const
	{
		if (Index >= 0 && Index < ArrayType::Num())
		{
			if (ArrayType::operator[](Index).template IsType<ValueType>())
			{
				OutValue = ArrayType::operator[](Index).template Get<ValueType>();
				return true;
			}
		}

		return false;
	}

	template<typename ValueType>
	bool GetVariantArray(TArray<ValueType>& OutValue) const
	{
		OutValue.Reserve(ArrayType::Num());
		for (int32 Index = 0; Index < ArrayType::Num(); Index++)
		{
			if (ArrayType::operator[](Index).template IsType<ValueType>())
			{
				OutValue.Add(ArrayType::operator[](Index).template Get<ValueType>());
			}
		}

		return ArrayType::Num() == OutValue.Num();
	}
};

/** TMap that holds a TVariant with helper functions for working with variant types. */
template<typename KeyType, typename... ValueTypes>
class TVariantMap : public TMap<KeyType, TVariant<ValueTypes...>>, public TSharedFromThis<TVariantMap<KeyType, ValueTypes...>>
{
public:
	using VariantType = TVariant<ValueTypes...>;
	using MapType = TMap<KeyType, VariantType>;

	static TSharedRef<TVariantMap<KeyType, ValueTypes...>> CreateVariant()
	{
		return MakeShared<TVariantMap<KeyType, ValueTypes...>>();
	}

	template<typename ValueType, typename AddKeyType, typename VariantValueType = std::remove_cv_t<std::remove_reference_t<ValueType>>>
	VariantValueType& AddVariant(AddKeyType&& Key, ValueType&& Value)
	{
		return MapType::Emplace(Forward<AddKeyType>(Key), VariantType(TInPlaceType<VariantValueType>(), Forward<ValueType>(Value))).template Get<VariantValueType>();
	}

	template<typename ValueType>
	void AddVariantMap(const TMap<KeyType, ValueType>& Map)
	{
		for (const TPair<KeyType, ValueType>& Pair : Map)
		{
			AddVariant(Pair.Key, Pair.Value);
		}
	}

	template<typename ValueType, typename GetKeyType>
	bool GetVariant(const GetKeyType& Key, TSharedPtr<ValueType>& OutValue) const
	{
		if (const VariantType* Attribute = MapType::Find(Key))
		{
			if (Attribute->template IsType<TSharedRef<ValueType>>())
			{
				OutValue = Attribute->template Get<TSharedRef<ValueType>>();
				return true;
			}
		}

		return false;
	}

	template<typename ValueType, typename GetKeyType>
	bool GetVariant(const GetKeyType& Key, ValueType& OutValue) const
	{
		if (const VariantType* Attribute = MapType::Find(Key))
		{
			if (Attribute->template IsType<ValueType>())
			{
				OutValue = Attribute->template Get<ValueType>();
				return true;
			}
		}

		return false;
	}

	template<typename ValueType>
	bool GetVariantMap(TMap<KeyType, ValueType>& OutValue) const
	{
		OutValue.Reserve(MapType::Num());
		for (const TPair<KeyType, VariantType>& Pair : MapType::Pairs)
		{
			if (Pair.Value.template IsType<ValueType>())
			{
				OutValue.Add(Pair.Key, Pair.Value.template Get<ValueType>());
			}
		}

		return MapType::Num() == OutValue.Num();
	}
};

// Classes for working with nested TVariants that also have TArray and TMap references holding TVariants of the same types.
// This is just one possible nesting structure. Other custom structures can be built for various use cases (no arrays, arrays with fixed types, etc).
// First declare types to allow for nesting.

template<typename KeyType, typename... ValueTypes> class TNestedVariantArray;
template<typename KeyType, typename... ValueTypes> using TNestedVariantArrayRef = TSharedRef<TNestedVariantArray<KeyType, ValueTypes...>>;
template<typename KeyType, typename... ValueTypes> using TNestedVariantArrayPtr = TSharedPtr<TNestedVariantArray<KeyType, ValueTypes...>>;

template<typename KeyType, typename... ValueTypes> class TNestedVariantMap;
template<typename KeyType, typename... ValueTypes> using TNestedVariantMapRef = TSharedRef<TNestedVariantMap<KeyType, ValueTypes...>>;
template<typename KeyType, typename... ValueTypes> using TNestedVariantMapPtr = TSharedPtr<TNestedVariantMap<KeyType, ValueTypes...>>;

template<typename KeyType, typename... ValueTypes> using FNestedVariantValue = TVariant<ValueTypes..., TNestedVariantArrayRef<KeyType, ValueTypes...>, TNestedVariantMapRef<KeyType, ValueTypes...>>;

/** Nested TVariantArray that can hold all provided types plus nested array and map references. */
template<typename KeyType, typename... ValueTypes>
class TNestedVariantArray : public TVariantArray<ValueTypes..., TNestedVariantArrayRef<KeyType, ValueTypes...>, TNestedVariantMapRef<KeyType, ValueTypes...>>
{
public:
	static TNestedVariantArrayRef<KeyType, ValueTypes...> CreateVariant() {
		return MakeShared<TNestedVariantArray<KeyType, ValueTypes...>>();
	}
};

/** Nested TVariantMap that can hold all provided types plus nested array and map references. */
template<typename KeyType, typename... ValueTypes>
class TNestedVariantMap : public TVariantMap<KeyType, ValueTypes..., TNestedVariantArrayRef<KeyType, ValueTypes...>, TNestedVariantMapRef<KeyType, ValueTypes...>>
{
public:
	static TNestedVariantMapRef<KeyType, ValueTypes...> CreateVariant() {
		return MakeShared<TNestedVariantMap<KeyType, ValueTypes...>>();
	}
};

/** Convenience class to declare all nested types at once. */
template<typename KeyType, typename... ValueTypes>
class TNestedVariant
{
public:
	using FArray = TNestedVariantArray<KeyType, ValueTypes...>;
	using FArrayRef = TNestedVariantArrayRef<KeyType, ValueTypes...>;
	using FArrayPtr = TNestedVariantArrayPtr<KeyType, ValueTypes...>;

	using FMap = TNestedVariantMap<KeyType, ValueTypes...>;
	using FMapRef = TNestedVariantMapRef<KeyType, ValueTypes...>;
	using FMapPtr = TNestedVariantMapPtr<KeyType, ValueTypes...>;

	using FValue = FNestedVariantValue<KeyType, ValueTypes...>;
};
