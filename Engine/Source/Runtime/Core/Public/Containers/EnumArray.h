// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Concepts/Const.h"
#include "Concepts/NotCVRefTo.h"
#include "Concepts/SameAs.h"
#include "Concepts/ScopedEnum.h"
#include "Concepts/StrictlyDerivedFrom.h"
#include "CoreTypes.h"
#include "Misc/AssertionMacros.h"
#include "Misc/GeneratedEnumeratorCount.h"
#include "Misc/ReverseIterate.h"
#include "Templates/TypeHash.h"
#include "Templates/UnrealTemplate.h"
#include "Traits/IsContiguousContainer.h"
#include <type_traits>

class FArchive;

namespace UE::Private::EnumArray
{
	struct FUnconvertibleEmptyType
	{
		FUnconvertibleEmptyType() = default;

		template <UE::CNotCVRefTo<FUnconvertibleEmptyType> ArgType>
		FUnconvertibleEmptyType(ArgType&&) = delete;

		[[nodiscard]] bool operator==(const FUnconvertibleEmptyType&) const = default;
	};
}

namespace UE
{
	// TEnumArray
	//
	// Like a TStaticArray but indexed by a regular enum class:
	//
	// enum class ECategory
	// {
	//     Cat1,
	//     Cat2,
	//     Cat3
	// };
	//
	// TEnumArray<int32, ECategory> Arr = { 1, 2, 3 };
	//
	// Arr[ECategory::Cat1] += 5; // { 6, 2, 3 }
	// Arr[ECategory::Cat3] *= 5; // { 6, 2, 15 }
	// Arr[(ECategory)4] *= 5; // runtime error - array is only 3 elements
	//
	// The NumElements parameter is generally expected to default to the number of enumerators in E, so that edits
	// to E cause automatic resizing of the array, but can be overridden if necessary.
	//
	// The enum's enumerator values must start at zero and be contiguous.
	//
	// Due to Clang implementation issues, the following limitations are also present:
	//
	// - Enums must be scoped, i.e. enum class.
	//
	// - The element count will be deduced as zero for enums which are members of templates, e.g.: TEnumArray<int32, TOuter<T>::EInner>.
	//   In this case, you will need to use the NumElements override and maintain it as the enum changes.
	// 
	template <typename InElementType, UE::CScopedEnum EnumType, uint32 NumElements = UE::GeneratedEnumeratorCount<EnumType>>
	struct TEnumArray
	{
	private:
		// An empty, unconvertible type is used when NumElements is zero.
		// The empty type allows the array to have no size, the unconvertibility makes `TEnumArray<int32, EEmpty> Arr = { 5 };` fail to compile.
		using ArrayType = std::conditional_t<(NumElements > 0), InElementType[NumElements], UE::Private::EnumArray::FUnconvertibleEmptyType>;
	
	public:
		using ElementType = InElementType;
	
		UE_NO_UNIQUE_ADDRESS ArrayType Elements;
	
		// Accessors.
		[[nodiscard]] UE_REWRITE constexpr InElementType& operator[](EnumType Index)
		{
			checkSlow((uint32)Index < NumElements);
			return GetData()[(uint32)Index];
		}
		[[nodiscard]] UE_REWRITE constexpr const InElementType& operator[](EnumType Index) const
		{
			return (*const_cast<TEnumArray*>(this))[Index];
		}
	
		[[nodiscard]] bool operator==(const TEnumArray&) const = default;
	
		/** True if the array contains no elements. */
		[[nodiscard]] UE_REWRITE constexpr bool IsEmpty() const
		{
			return NumElements == 0;
		}
	
		/** The number of elements in the array. */
		[[nodiscard]] UE_REWRITE constexpr int32 Num() const
		{
			return NumElements;
		}
	
		/** A pointer to the first element of the array */
		[[nodiscard]] UE_REWRITE constexpr InElementType* GetData()
		{
			if constexpr (NumElements > 0)
			{
				return Elements;
			}
			else
			{
				return nullptr;
			}
		}
	
		[[nodiscard]] UE_REWRITE constexpr const InElementType* GetData() const
		{
			return const_cast<TEnumArray*>(this)->GetData();
		}
	
		[[nodiscard]] UE_REWRITE constexpr InElementType*                                   begin ()       { return GetData(); }
		[[nodiscard]] UE_REWRITE constexpr const InElementType*                             begin () const { return GetData(); }
		[[nodiscard]] UE_REWRITE constexpr InElementType*                                   end   ()       { return GetData() + NumElements; }
		[[nodiscard]] UE_REWRITE constexpr const InElementType*                             end   () const { return GetData() + NumElements; }
		[[nodiscard]] UE_REWRITE constexpr UE::TReversePointerIterator<InElementType>       rbegin()       { return UE::TReversePointerIterator<      InElementType>(GetData() + NumElements); }
		[[nodiscard]] UE_REWRITE constexpr UE::TReversePointerIterator<const InElementType> rbegin() const { return UE::TReversePointerIterator<const InElementType>(GetData() + NumElements); }
		[[nodiscard]] UE_REWRITE constexpr UE::TReversePointerIterator<InElementType>       rend  ()       { return UE::TReversePointerIterator<      InElementType>(GetData()); }
		[[nodiscard]] UE_REWRITE constexpr UE::TReversePointerIterator<const InElementType> rend  () const { return UE::TReversePointerIterator<const InElementType>(GetData()); }

		[[nodiscard]] UE_REWRITE friend uint32 GetTypeHash(const TEnumArray& EnumArray)
		{
			return GetArrayHash(EnumArray.GetData(), NumElements);
		}
	};
	
	template <UE::CSameAs<FArchive> ArchiveType, typename ElementType, UE::CScopedEnum EnumType, uint32 NumElements>
	ArchiveType& operator<<(ArchiveType& Ar, TEnumArray<ElementType, EnumType, NumElements>& EnumArray)
	{
		for (auto& Value : EnumArray)
		{
			Ar << Value;
		}
	
		return Ar;
	}
	template <UE::CStrictlyDerivedFrom<FArchive> ArchiveType, typename ElementType, UE::CScopedEnum EnumType, uint32 NumElements>
		requires (!UE::CConst<ArchiveType>)
	UE_REWRITE ArchiveType& operator<<(ArchiveType& Ar, TEnumArray<ElementType, EnumType, NumElements>& EnumArray)
	{
		static_cast<FArchive&>(Ar) << EnumArray;
		return Ar;
	}
}

template <typename ElementType, UE::CScopedEnum EnumType, uint32 NumElements>
struct TIsContiguousContainer<UE::TEnumArray<ElementType, EnumType, NumElements>>
{
	static inline constexpr bool Value = true;
};
