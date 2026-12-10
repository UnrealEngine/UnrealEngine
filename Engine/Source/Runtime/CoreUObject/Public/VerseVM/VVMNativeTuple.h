// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/UnrealTemplate.h" // Forward

#include <cstddef>
#include <type_traits>
#include <utility>

namespace Verse
{

/* Verse tuple struct template used for accessing native C++ tuples

Usage examples:

Verse::TNativeTuple<int64, double> MultiResultVTuple()
{
	Verse::TNativeTuple<int64, double> TupID = {123, 42.0}; // Create using initializer list
	int64   Elem0 = TupID.Get<0>();          // Copy value
	double& Elem1 = TupID.Get<1>();          // Reference value

	TupID.Get<0>() = 4321;  // In-place element assignment
	Elem1 = 5678.0;        // Alter referenced element

	return {42, 123.0};    // return using initializer list
}

Layout:

The tuple has the layout of a flat structure of its elements, in order: each element is at the next offset aligned to the
element's alignment.  This is the layout of the tuple structures the VerseVM and the BPVM create (VTupleType::CreateUStruct and
FSolClassGenerator), the layout UHT generates for tuples (a flat mirror structure, checked against this type), and the layout
VNI uses for tuples in BPVM coroutine frames.

Like libc++'s std::tuple, each element is held by its own base class (a leaf), and the leaves are inherited in order, so they
are laid out in declaration order at their natural alignment.  Each leaf holds its element as a data member rather than
inheriting from it, so the size of a leaf's data is the size of the element and no other element can be placed in its tail
padding.  Nesting the remaining elements in a member (or a base class), as std::tuple does in MSVC and libstdc++, doesn't give
this layout since the nested tuple is aligned to the strictest alignment of its elements and padded to it.
*/

namespace Private
{
	/** Tag selecting the element constructors of the native tuple leaves and storage */
	enum class ENativeTupleConstruct { Elements };

	/** Tag selecting the converting constructors of the native tuple storage */
	enum class ENativeTupleConvert { Tuple };

	/** Holds the element at Index of a native tuple */
	template <size_t Index, typename Type>
	struct TNativeTupleLeaf
	{
		Type Value;

		TNativeTupleLeaf() = default;

		template <typename ArgType>
		TNativeTupleLeaf(ENativeTupleConstruct, ArgType&& Arg)
			: Value(Forward<ArgType>(Arg))
		{
		}
	};

	/** Return the element held by a leaf, deducing the type of the element from the leaf the tuple inherits */
	template <size_t Index, typename Type>
	constexpr Type& GetLeafValue(TNativeTupleLeaf<Index, Type>& Leaf)
	{
		return Leaf.Value;
	}

	template <size_t Index, typename Type>
	constexpr const Type& GetLeafValue(const TNativeTupleLeaf<Index, Type>& Leaf)
	{
		return Leaf.Value;
	}

	template <typename Indices, typename... Types>
	struct TNativeTupleStorage;

	/** Inherits the leaves of the elements in order */
	template <size_t... Indices, typename... Types>
	struct TNativeTupleStorage<std::index_sequence<Indices...>, Types...> : TNativeTupleLeaf<Indices, Types>...
	{
		TNativeTupleStorage() = default;

		template <typename... ArgTypes>
		TNativeTupleStorage(ENativeTupleConstruct, ArgTypes&&... Args)
			: TNativeTupleLeaf<Indices, Types>(ENativeTupleConstruct::Elements, Forward<ArgTypes>(Args))...
		{
		}

		template <typename OtherTupleType>
		TNativeTupleStorage(ENativeTupleConvert, const OtherTupleType& Other)
			: TNativeTupleLeaf<Indices, Types>(ENativeTupleConstruct::Elements, Other.template Get<Indices>())...
		{
		}

		template <typename OtherStorageType>
		bool AreElementsEqual(const OtherStorageType& Other) const
		{
			return ((GetLeafValue<Indices>(*this) == GetLeafValue<Indices>(Other)) && ...);
		}
	};
} // namespace Private

//-------------------------------------------------------------------------------------------------
// Verse native tuple struct
template <typename... Types>
struct TNativeTuple : Private::TNativeTupleStorage<std::index_sequence_for<Types...>, Types...>
{
private:
	using StorageType = Private::TNativeTupleStorage<std::index_sequence_for<Types...>, Types...>;

public:
	TNativeTuple() = default;

	TNativeTuple(const Types&... Args)
		: StorageType(Private::ENativeTupleConstruct::Elements, Args...)
	{
	}

	template <typename... ArgTypes, typename = std::enable_if_t<sizeof...(ArgTypes) == sizeof...(Types) && (std::is_constructible_v<Types, ArgTypes&&> && ...)>>
	TNativeTuple(ArgTypes&&... Args)
		: StorageType(Private::ENativeTupleConstruct::Elements, Forward<ArgTypes>(Args)...)
	{
	}

	template <typename... OtherTypes, typename = std::enable_if_t<sizeof...(OtherTypes) == sizeof...(Types)>>
	TNativeTuple(const TNativeTuple<OtherTypes...>& Other)
		: StorageType(Private::ENativeTupleConvert::Tuple, Other)
	{
	}

	// Get reference to element 0 .. N - can also be used for assignment
	// Value = MyTuple.Get<0>; MyTuple.Get<3> = NewValue;
	template <size_t Idx>
	constexpr auto& Get()
	{
		static_assert(Idx < sizeof...(Types), "Verse::TNativeTuple element index is out of range");
		return Private::GetLeafValue<Idx>(*this);
	}

	// Get const reference to element 0 .. N
	// Value = MyTuple.Get<3>;
	template <size_t Idx>
	constexpr const auto& Get() const
	{
		static_assert(Idx < sizeof...(Types), "Verse::TNativeTuple element index is out of range");
		return Private::GetLeafValue<Idx>(*this);
	}

	friend bool operator==(const TNativeTuple& Lhs, const TNativeTuple& Rhs)
	{
		return Lhs.AreElementsEqual(Rhs);
	}
	friend bool operator!=(const TNativeTuple& Lhs, const TNativeTuple& Rhs)
	{
		return !(Lhs == Rhs);
	}
};

//-------------------------------------------------------------------------------------------------
// Verse native tuple - empty specialization
template <>
struct TNativeTuple<>
{
	friend bool operator==(const TNativeTuple<>&, const TNativeTuple<>&)
	{
		return true;
	}
	friend bool operator!=(const TNativeTuple<>&, const TNativeTuple<>&)
	{
		return false;
	}
};

//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// Helper for tuple element accessor
template <size_t Idx, typename Type>
struct TGetTupleElem
{
	constexpr static decltype(auto) Get(Type& Data)
	{
		return Data.template Get<Idx>();
	}

	constexpr static decltype(auto) Get(const Type& Data)
	{
		return Data.template Get<Idx>();
	}
};

} // namespace Verse
