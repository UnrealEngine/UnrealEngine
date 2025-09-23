// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ContainerAllocationPolicies.h"

#include "Containers/SparseSet.h"

#if UE_USE_COMPACT_SET_AS_DEFAULT
#include "Containers/CompactSet.h"
#include "Containers/ScriptCompactSet.h"

using FScriptSetLayout = FScriptCompactSetLayout;

template<typename Allocator>
using TScriptSet = TScriptCompactSet<Allocator>;

using TSetPrivateFriend = TCompactSetPrivateFriend;

template <typename InElementType, typename KeyFuncs, typename Allocator>
using TSetBase = TCompactSet<InElementType, KeyFuncs, Allocator>;

#else

#include "Containers/ScriptSparseSet.h"

using FScriptSetLayout = FScriptSparseSetLayout;

template<typename Allocator>
using TScriptSet = TScriptSparseSet<Allocator>;

using TSetPrivateFriend = TSparseSetPrivateFriend;

template <typename InElementType, typename KeyFuncs, typename Allocator>
using TSetBase = TSparseSet<InElementType, KeyFuncs, Allocator>;

#endif

using FScriptSet = TScriptSet<FDefaultSetAllocator>;

template<typename InElementType, typename KeyFuncs, typename Allocator>
class TSet : public TSetBase<InElementType, KeyFuncs, Allocator>
{
public:
	using SetBase = TSetBase<InElementType, KeyFuncs, Allocator>;

	[[nodiscard]] UE_FORCEINLINE_HINT TSet() = default;

	[[nodiscard]] UE_FORCEINLINE_HINT consteval TSet(EConstEval)
		: SetBase(ConstEval)
	{
	}

	[[nodiscard]] UE_FORCEINLINE_HINT TSet(const SetBase& Copy)
	{
		*this = Copy;
	}
	[[nodiscard]] UE_FORCEINLINE_HINT TSet(SetBase&& Other)
	{
		*this = MoveTemp(Other);
	}

	[[nodiscard]] UE_FORCEINLINE_HINT explicit TSet(TArrayView<const InElementType> InArrayView)
	{
		this->Append(InArrayView);
	}

	[[nodiscard]] UE_FORCEINLINE_HINT explicit TSet(TArray<InElementType>&& InArray)
	{
		this->Append(MoveTemp(InArray));
	}

	[[nodiscard]] UE_FORCEINLINE_HINT TSet(std::initializer_list<InElementType> InitList)
	{
		this->Append(InitList);
	}

	template<typename OtherAllocator>
	[[nodiscard]] UE_FORCEINLINE_HINT TSet(TSetBase<InElementType, KeyFuncs, OtherAllocator>&& Other)
	{
		this->Append(MoveTemp(Other));
	}

	template<typename OtherAllocator>
	[[nodiscard]] UE_FORCEINLINE_HINT TSet(const TSetBase<InElementType, KeyFuncs, OtherAllocator>& Other)
	{
		this->Append(Other);
	}

	TSet& operator=(const SetBase& Copy)
	{
		SetBase::operator=(Copy);
		return *this;
	}

	/** Move assignment operator. */
	TSet& operator=(SetBase&& Other)
	{
		SetBase::operator=(MoveTemp(Other));
		return *this;
	}

	/** Assignment operator for moving elements from a TSparseSet with a different SetAllocator */
	template<typename OtherAllocator>
	TSet& operator=(TSetBase<InElementType, KeyFuncs, OtherAllocator>&& Other)
	{
		this->Reset();
		this->Append(MoveTemp(Other));
		return *this;
	}

	/** Assignment operator for copying elements from a TSparseSet with a different SetAllocator */
	template<typename OtherAllocator>
	TSet& operator=(const TSetBase<InElementType, KeyFuncs, OtherAllocator>& Other)
	{
		this->Reset();
		this->Append(Other);
		return *this;
	}

	/** Initializer list assignment operator */
	TSet& operator=(std::initializer_list<InElementType> InitList)
	{
		this->Reset();
		this->Append(InitList);
		return *this;
	}

	/**
	 * Move assignment operator.
	 * Compatible element type version.
	 *
	 * @param Other Set to assign and move from.
	 */
	template <
	typename OtherKeyFuncs,
	typename AliasElementType = InElementType
	UE_REQUIRES(TIsContainerElementTypeCopyable_V<AliasElementType>)
	>
	TSet& operator=(TSetBase<typename TContainerElementTypeCompatibility<InElementType>::CopyFromOtherType, OtherKeyFuncs, Allocator>&& Other)
	{
		TContainerElementTypeCompatibility<InElementType>::CopyingFromOtherType();
		this->Reset();
		this->Append(MoveTemp(Other));
		return *this;
	}

	/**
	 * Assignment operator. First deletes all currently contained elements
	 * and then copies from other set.
	 * Compatible element type version.
	 *
	 * @param Other The source set to assign from.
	 */
	template <
	typename OtherKeyFuncs,
	typename OtherAllocator,
	typename AliasElementType = InElementType
	UE_REQUIRES(TIsContainerElementTypeCopyable_V<AliasElementType>)
	>
	TSet& operator=(const TSetBase<typename TContainerElementTypeCompatibility<InElementType>::CopyFromOtherType, OtherKeyFuncs, OtherAllocator>& Other)
	{
		TContainerElementTypeCompatibility<InElementType>::CopyingFromOtherType();
		this->Reset();
		this->Append(Other);
		return *this;
	}

	/////////////////////////////////////////////
	// Start - intrusive TOptional<TSet> state //
	/////////////////////////////////////////////
	constexpr static bool bHasIntrusiveUnsetOptionalState = true;
	using IntrusiveUnsetOptionalStateType = TSet;

	[[nodiscard]] explicit TSet(FIntrusiveUnsetOptionalState Tag)
	: SetBase(Tag)
	{
	}

	///////////////////////////////////////////
	// End - intrusive TOptional<TSet> state //
	///////////////////////////////////////////
};

template <typename RangeType>
TSet(RangeType&&) -> TSet<TElementType_T<RangeType>>;

/**
 * Traits class which determines whether or not a type is a TSet.
 */
template <typename T> struct TIsTSet { enum { Value = false }; };

template <typename ElementType, typename KeyFuncs, typename Allocator> struct TIsTSet<               TSet<ElementType, KeyFuncs, Allocator>> { enum { Value = true }; };
template <typename ElementType, typename KeyFuncs, typename Allocator> struct TIsTSet<const          TSet<ElementType, KeyFuncs, Allocator>> { enum { Value = true }; };
template <typename ElementType, typename KeyFuncs, typename Allocator> struct TIsTSet<      volatile TSet<ElementType, KeyFuncs, Allocator>> { enum { Value = true }; };
template <typename ElementType, typename KeyFuncs, typename Allocator> struct TIsTSet<const volatile TSet<ElementType, KeyFuncs, Allocator>> { enum { Value = true }; };


#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_5_4
#include "Templates/Decay.h"
#endif
