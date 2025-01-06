// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Containers/ContainersFwd.h"
#include "Containers/StridedView.h"

#include "HAL/PlatformString.h" // for INT64_FMT

/*
* TPCGValueRange is used to represent a list of InNumElements values but those
* values are provided by an underlying TStridedView which can have a different number of values.
*
* Most common use case is where we have N Points, a TPCGValueRange might be used to iterate through all the Point Colors.
* 
* For UPCGPointData, all Points have a memory allocation representing those Colors so the PCGValueRange number of elements will match the underlying TStridedView number of elements
* 
* but if we have another type of Point data which doesn't allocate Colors by default and just uses a single value, We can still use a TPCGValueRange with the same number of elements with
* an underlying TStridedView with a single element.
* 
* This allows us to write processing functions that operate on ranges without knowledge of the underlying memory layout
* 
* The range index will be modulated against the underlying TStridedView num elements.
* 
* ex: 
* 
* Range with 5 Elements & StridedView of 1 Element
* Range Indices [0, 1, 2, 3 ,4] StridedView Indices [0, 0, 0, 0, 0]
* 
* Range with 5 Elements & StridedView of 3 Element(s)
* Range Indices [0, 1, 2, 3, 4] StridedView Indices [0, 1, 2, 0, 1]
* 
* Range with 5 Elements & StridedView of 5 Elements(s) or more
* Range Indices [0, 1, 2, 3, 4] StridedView Indices [0, 1, 2, 3, 4]
*/
template<typename ElementType, typename ViewType = TStridedView<ElementType>>
class TPCGValueRange
{
public:
	using SizeType = ViewType::SizeType;

	TPCGValueRange()
		: ElementView(ViewType()), NumElements(0)
	{
	}

	TPCGValueRange(ViewType InElementView)
		: ElementView(InElementView), NumElements(InElementView.Num())
	{
	}

	TPCGValueRange(ViewType InElementView, SizeType InNumElements)
		: ElementView(InElementView), NumElements(InNumElements)
	{
	}
		
	[[nodiscard]] FORCEINLINE TOptional<ElementType> GetSingleValue() const
	{
		return ViewNum() == 1 ? TOptional<ElementType>(GetElement(0)) : TOptional<ElementType>();
	}

	[[nodiscard]] FORCEINLINE bool IsValidIndex(SizeType Index) const
	{
		return (Index >= 0) && (Index < NumElements);
	}

	[[nodiscard]] FORCEINLINE bool IsEmpty() const
	{
		return NumElements == 0;
	}

	[[nodiscard]] FORCEINLINE SizeType Num() const
	{
		return NumElements;
	}

	[[nodiscard]] FORCEINLINE SizeType ViewNum() const
	{
		return ElementView.Num();
	}

	[[nodiscard]] FORCEINLINE ElementType& operator[](SizeType Index) const
	{
		return GetElement(Index);
	}

	FORCEINLINE void Set(const ElementType& Value)
	{
		// Set all values in underlying view to same value
		for (SizeType i = 0; i < ElementView.Num(); ++i)
		{
			ElementView[i] = Value;
		}
	}

	struct FIterator
	{
		const TPCGValueRange* Owner;
		SizeType Index;

		FORCEINLINE FIterator& operator++()
		{
			++Index;
			return *this;
		}

		FORCEINLINE ElementType& operator*()
		{
			return Owner->GetElementUnsafe(Index);
		}

		[[nodiscard]] FORCEINLINE bool operator==(const FIterator& Other) const
		{
			return Owner == Other.Owner
				&& Index == Other.Index;
		}

		[[nodiscard]] FORCEINLINE bool operator!=(const FIterator& Other) const
		{
			return !(*this == Other);
		}
	};

	[[nodiscard]] FORCEINLINE FIterator begin() const { return FIterator{ this, 0 }; }
	[[nodiscard]] FORCEINLINE FIterator end() const { return FIterator{ this, Num() }; }

private:
	FORCEINLINE void RangeCheck(ViewType::SizeType Index) const
	{
		checkf((Index >= 0) & (Index < NumElements), TEXT("Array index out of bounds: %" INT64_FMT " from an array of size %" INT64_FMT), int64(Index), int64(NumElements))
	}
	
	[[nodiscard]] FORCEINLINE ElementType& GetElementUnsafe(SizeType Index) const
	{
		return ElementView.GetUnsafe(Index % ElementView.Num());
	}

	[[nodiscard]] FORCEINLINE ElementType& GetElement(SizeType Index) const
	{
		RangeCheck(Index);
		return ElementView.GetUnsafe(Index % ElementView.Num());
	}

private:
	ViewType ElementView;
	SizeType NumElements;
};

template<typename ElementType> using TConstPCGValueRange = TPCGValueRange<const ElementType, TConstStridedView<ElementType>>;