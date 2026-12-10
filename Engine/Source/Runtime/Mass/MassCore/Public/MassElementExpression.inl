// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/UnrealMathUtility.h"
#include "UObject/Class.h"

namespace UE::Mass
{
	// ---------------------------------------------------------------------------
	// TMassExpressionDomain::FExpression
	// ---------------------------------------------------------------------------

	template<typename CompileArguments, typename MatchArguments, CMassExpressionStreamType StreamArguments, typename Instance>
	TMassExpressionDomain<CompileArguments, MatchArguments, StreamArguments, Instance>::FExpression::FExpression(FExpression&& Other)
		: ElementOffsets(MoveTemp(Other.ElementOffsets))
		, Tokens(MoveTemp(Other.Tokens))
		, ScopeTable(MoveTemp(Other.ScopeTable))
		, ElementSlab(Other.ElementSlab)
		, PerInstanceNarrowingMask(Other.PerInstanceNarrowingMask)
		, PureArchetypeScopeMask(Other.PureArchetypeScopeMask)
	{
		Other.ElementSlab = nullptr;
		Other.PerInstanceNarrowingMask = 0;
		Other.PureArchetypeScopeMask = 0;
	}

	template<typename CompileArguments, typename MatchArguments, CMassExpressionStreamType StreamArguments, typename Instance>
	typename TMassExpressionDomain<CompileArguments, MatchArguments, StreamArguments, Instance>::FExpression&
	TMassExpressionDomain<CompileArguments, MatchArguments, StreamArguments, Instance>::FExpression::operator=(FExpression&& Other)
	{
		if (this != &Other)
		{
			DestructElements();
			ElementOffsets = MoveTemp(Other.ElementOffsets);
			Tokens = MoveTemp(Other.Tokens);
			ScopeTable = MoveTemp(Other.ScopeTable);
			ElementSlab = Other.ElementSlab;
			PerInstanceNarrowingMask = Other.PerInstanceNarrowingMask;
			PureArchetypeScopeMask = Other.PureArchetypeScopeMask;
			Other.ElementSlab = nullptr;
			Other.PerInstanceNarrowingMask = 0;
			Other.PureArchetypeScopeMask = 0;
		}
		return *this;
	}

	template<typename CompileArguments, typename MatchArguments, CMassExpressionStreamType StreamArguments, typename Instance>
	TMassExpressionDomain<CompileArguments, MatchArguments, StreamArguments, Instance>::FExpression::FExpression(const FExpression& Other)
		: ElementOffsets(Other.ElementOffsets)
		, Tokens(Other.Tokens)
		, ScopeTable(Other.ScopeTable)
		, ElementSlab(Other.ElementSlab)
		, PerInstanceNarrowingMask(Other.PerInstanceNarrowingMask)
		, PureArchetypeScopeMask(Other.PureArchetypeScopeMask)
	{
		if (ElementSlab)
		{
			(*static_cast<FRefCount*>(ElementSlab))++;
		}
	}

	template<typename CompileArguments, typename MatchArguments, CMassExpressionStreamType StreamArguments, typename Instance>
	typename TMassExpressionDomain<CompileArguments, MatchArguments, StreamArguments, Instance>::FExpression&
	TMassExpressionDomain<CompileArguments, MatchArguments, StreamArguments, Instance>::FExpression::operator=(const FExpression& Other)
	{
		if (this != &Other)
		{
			DestructElements();
			ElementOffsets = Other.ElementOffsets;
			Tokens = Other.Tokens;
			ScopeTable = Other.ScopeTable;
			ElementSlab = Other.ElementSlab;
			PerInstanceNarrowingMask = Other.PerInstanceNarrowingMask;
			PureArchetypeScopeMask = Other.PureArchetypeScopeMask;
			if (ElementSlab)
			{
				(*static_cast<FRefCount*>(ElementSlab))++;
			}
		}
		return *this;
	}

	template<typename CompileArguments, typename MatchArguments, CMassExpressionStreamType StreamArguments, typename Instance>
	TMassExpressionDomain<CompileArguments, MatchArguments, StreamArguments, Instance>::FExpression::~FExpression()
	{
		DestructElements();
	}

	template<typename CompileArguments, typename MatchArguments, CMassExpressionStreamType StreamArguments, typename Instance>
	const typename TMassExpressionDomain<CompileArguments, MatchArguments, StreamArguments, Instance>::FElementBase&
	TMassExpressionDomain<CompileArguments, MatchArguments, StreamArguments, Instance>::FExpression::GetElement(int32 Index) const
	{
		checkf(ElementSlab != nullptr && Index >= 0 && Index < NumElements(),
			TEXT("FExpression::GetElement(%d): slab is %s, NumElements() = %d. "
				 "Call Compile() before accessing elements and ensure the index is within [0, NumElements())."),
			Index, ElementSlab ? TEXT("valid") : TEXT("null"), NumElements());
		return *reinterpret_cast<const FElementBase*>(static_cast<const uint8*>(ElementSlab) + ElementOffsets[Index]);
	}

	template<typename CompileArguments, typename MatchArguments, CMassExpressionStreamType StreamArguments, typename Instance>
	int32 TMassExpressionDomain<CompileArguments, MatchArguments, StreamArguments, Instance>::FExpression::NumElements() const
	{
		// ElementOffsets stores N element offsets + 1 final sentinel, so element count = Num()-1.
		return FMath::Max(0, ElementOffsets.Num() - 1);
	}

	template<typename CompileArguments, typename MatchArguments, CMassExpressionStreamType StreamArguments, typename Instance>
	bool TMassExpressionDomain<CompileArguments, MatchArguments, StreamArguments, Instance>::FExpression::IsEmpty() const
	{
		return NumElements() == 0;
	}

	template<typename CompileArguments, typename MatchArguments, CMassExpressionStreamType StreamArguments, typename Instance>
	int32 TMassExpressionDomain<CompileArguments, MatchArguments, StreamArguments, Instance>::FExpression::GetSize() const
	{
		return ElementOffsets.IsEmpty() ? 0 : static_cast<int32>(ElementOffsets.Last());
	}

	template<typename CompileArguments, typename MatchArguments, CMassExpressionStreamType StreamArguments, typename Instance>
	TConstArrayView<EMassExpressionToken> 
		TMassExpressionDomain<CompileArguments, MatchArguments, StreamArguments, Instance>::FExpression::GetTokens() const
	{
		return Tokens;
	}

	template<typename CompileArguments, typename MatchArguments, CMassExpressionStreamType StreamArguments, typename Instance>
	TConstArrayView<uint16> 
		TMassExpressionDomain<CompileArguments, MatchArguments, StreamArguments, Instance>::FExpression::GetElementOffsets() const
	{
		return ElementOffsets;
	}

	template<typename CompileArguments, typename MatchArguments, CMassExpressionStreamType StreamArguments, typename Instance>
	const uint8* TMassExpressionDomain<CompileArguments, MatchArguments, StreamArguments, Instance>::FExpression::GetSlabBase() const
	{
		return static_cast<const uint8*>(ElementSlab);
	}

	template<typename CompileArguments, typename MatchArguments, CMassExpressionStreamType StreamArguments, typename Instance>
	TConstArrayView<typename TMassExpressionDomain<CompileArguments, MatchArguments, StreamArguments, Instance>::FExpression::FScopeEntry>
	TMassExpressionDomain<CompileArguments, MatchArguments, StreamArguments, Instance>::FExpression::GetScopeTable() const
	{
		return ScopeTable;
	}

	template<typename CompileArguments, typename MatchArguments, CMassExpressionStreamType StreamArguments, typename Instance>
	bool TMassExpressionDomain<CompileArguments, MatchArguments, StreamArguments, Instance>::FExpression::HasPerInstanceNarrowing() const
	{
		return PerInstanceNarrowingMask != 0;
	}

	template<typename CompileArguments, typename MatchArguments, CMassExpressionStreamType StreamArguments, typename Instance>
	uint64 TMassExpressionDomain<CompileArguments, MatchArguments, StreamArguments, Instance>::FExpression::GetPerInstanceNarrowingMask() const
	{
		return PerInstanceNarrowingMask;
	}

	template<typename CompileArguments, typename MatchArguments, CMassExpressionStreamType StreamArguments, typename Instance>
	uint64 TMassExpressionDomain<CompileArguments, MatchArguments, StreamArguments, Instance>::FExpression::GetPureArchetypeScopeMask() const
	{
		return PureArchetypeScopeMask;
	}

	template<typename CompileArguments, typename MatchArguments, CMassExpressionStreamType StreamArguments, typename Instance>
	uint32 TMassExpressionDomain<CompileArguments, MatchArguments, StreamArguments, Instance>::FExpression::GetRefCount() const
	{
		return ElementSlab ? static_cast<const FRefCount*>(ElementSlab)->load() : 0u;
	}

	template<typename CompileArguments, typename MatchArguments, CMassExpressionStreamType StreamArguments, typename Instance>
	void TMassExpressionDomain<CompileArguments, MatchArguments, StreamArguments, Instance>::FExpression::DestructElements()
	{
		if (ElementSlab)
		{
			if (--(*static_cast<FRefCount*>(ElementSlab)) == 0)
			{
				const int32 Count = NumElements();
				for (int32 Index = 0; Index < Count; ++Index)
				{
					reinterpret_cast<FElementBase*>(static_cast<uint8*>(ElementSlab) + ElementOffsets[Index])->~FElementBase();
				}
				FMemory::Free(ElementSlab);
			}
			ElementSlab = nullptr;
		}
	}

	// ---------------------------------------------------------------------------
	// TMassExpressionDomain::FElement
	// ---------------------------------------------------------------------------

	template<typename CompileArguments, typename MatchArguments, CMassExpressionStreamType StreamArguments, typename Instance>
	TMassExpressionDomain<CompileArguments, MatchArguments, StreamArguments, Instance>::FElement::FElement(uint32 InSize, uint32 InAlignment,
		FElement::EPerInstanceNarrowing InNarrowing, TFunction<void(void* Address, const CompileArguments&)> InConstructor)
		: InlineHandlerConstructor(MoveTemp(InConstructor))
		, HandlerSize(InSize)
		, HandlerAlignment(InAlignment)
		, PerInstanceNarrowing(InNarrowing)
	{
	}

	// FCollector implementations live in the header — see class-level note on MSVC C3864.

	// FMassTypedElement and FMassRuntimeElement implementations live in MassElementExpression.cpp.

	// ---------------------------------------------------------------------------
	// TMassExpressionDomain::FElementBase
	// ---------------------------------------------------------------------------

	template<typename CompileArguments, typename MatchArguments, CMassExpressionStreamType StreamArguments, typename Instance>
	template<typename TAllocator>
	FORCEINLINE bool TMassExpressionDomain<CompileArguments, MatchArguments, StreamArguments, Instance>::FElementBase::IsBitSet(
		const TBitArray<TAllocator>& MaskData, int32 Index)
	{
		static_assert(NumBitsPerDWORD == 32, "IsBitSet assumes 32-bit words; update the shift and mask if this changes.");
		return (MaskData.GetData()[Index >> 5] & (1u << (Index & 31))) != 0;
	}

	template<typename CompileArguments, typename MatchArguments, CMassExpressionStreamType StreamArguments, typename Instance>
	bool TMassExpressionDomain<CompileArguments, MatchArguments, StreamArguments, Instance>::FElementBase::MatchInstance(
		MatchArguments& Context, const Instance& /*Handle*/) const
	{
		return Match(Context);
	}

	template<typename CompileArguments, typename MatchArguments, CMassExpressionStreamType StreamArguments, typename Instance>
	void TMassExpressionDomain<CompileArguments, MatchArguments, StreamArguments, Instance>::FElementBase::BatchEvaluate(
		FMassExpressionFrameMask& ElemResult, const FMassExpressionFrameMask& WorkMask,
		MatchArguments& Context, TConstArrayView<Instance> Instances) const
	{
		const int32 NumInstances = Instances.Num();
		const Instance* InstanceIt = Instances.GetData();
		for (int32 Index = 0; Index < NumInstances; ++Index, ++InstanceIt)
		{
			if (IsBitSet(WorkMask, Index))
			{
				ElemResult[Index] = MatchInstance(Context, *InstanceIt);
			}
		}
	}

	// ---------------------------------------------------------------------------
	// TMassElement builder constructors
	// ---------------------------------------------------------------------------

	template<typename T>
	TMassElement<T>::TMassElement()
		: TMassDefaultExpressionDomain::FElement(sizeof(FMassTypedElement), alignof(FMassTypedElement), EPerInstanceNarrowing::Disabled,
			[](void* Address, const FMassNoCompileArguments&)
			{
				new(Address) FMassTypedElement(T::StaticStruct());
			})
	{
		static_assert(sizeof(FMassTypedElement) <= TMassDefaultExpressionDomain::MaxElementSize,
			"FMassTypedElement exceeds per-element size budget; widen ElementOffsets from uint16.");
	}

	template<typename T>
	TMassElement<T>::TMassElement(const UScriptStruct* Type)
		: TMassDefaultExpressionDomain::FElement(sizeof(FMassTypedElement), alignof(FMassTypedElement), EPerInstanceNarrowing::Disabled,
			[Type](void* Address, const FMassNoCompileArguments&)
			{
				new(Address) FMassTypedElement(Type);
			})
	{
		static_assert(sizeof(FMassTypedElement) <= TMassDefaultExpressionDomain::MaxElementSize,
			"FMassTypedElement exceeds per-element size budget; widen ElementOffsets from uint16.");
	}
} // namespace UE::Mass
