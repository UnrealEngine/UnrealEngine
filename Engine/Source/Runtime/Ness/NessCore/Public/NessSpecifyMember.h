// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NessIndexCpp.h"
#include "NessSpecify.h"
#include "NessSplitTypes.h"
#include <array>

namespace Ness
{

// Tag type to specify a member is a dynamic struct
struct FDynamicStruct {};

// Compile-time member type specification
//
// @param Rs	Max sizes of ranges, outermost first
template<typename InnermostT, ESizeType... Rs>
struct TMemberSpec
{
	using InnermostType = InnermostT;
	static constexpr uint8 NumRanges = sizeof...(Rs);
	static constexpr std::array<ESizeType, sizeof...(Rs)> Ranges = {Rs...};
	static constexpr bool bInnermostDynamicStruct = std::is_same_v<InnermostT, FDynamicStruct>;
	static constexpr bool bInnermostStaticId =  !(Arithmetic<InnermostT> || bInnermostDynamicStruct);
	static constexpr bool bInnermostStaticStruct = !(LeafType<InnermostT> || bInnermostDynamicStruct);
	static constexpr FMemberType ReflectedInnermost = bInnermostDynamicStruct ? DynamicStructType : ReflectInnermostType<InnermostT>();
	static constexpr std::array<FMemberType, sizeof...(Rs) + 1> ReflectedTypes = {(FMemberType(Rs))..., ReflectedInnermost};

	static TConstArrayView<ESizeType> GetRanges()
	{
		return MakeArrayView(Ranges.data(), NumRanges);
	}

	static FMemberSpec Materialize() requires (!bInnermostStaticId)
	{
		return FMemberSpec(GetRanges(), ReflectedInnermost, NoId);
	}

	template<typename Ids>
	static FMemberSpec Materialize(FInnerId& OutId) requires (bInnermostStaticId)
	{
		if constexpr (EnumLeaf<InnermostT>)
		{
			OutId = FInnerId(IndexEnum<Ids, InnermostT>());
			return FMemberSpec(GetRanges(), ReflectedInnermost, OutId);
		}
		else
		{
			FSplitStructId Both = IndexStruct<Ids, InnermostT>();
			OutId = FInnerId(Both.BindId);
			return FMemberSpec(GetRanges(), ReflectedInnermost, FInnerId(Both.DeclId));
		}
	}
};

// A type is range-bound when it has a range binding and no custom binding overridding it
template <typename T, typename Runtime>
concept RangeBound = !std::is_void_v<RangeBind<T>> && std::is_void_v<typename Runtime::template CustomBindings<T>::Type>;

template <typename T, typename Runtime, ESizeType... Rs>
struct TGetMemberSpec
{
	using Type = TMemberSpec<T, Rs...>;
};

template <typename T, typename Runtime, ESizeType... Rs>
requires RangeBound<T, Runtime>
struct TGetMemberSpec<T, Runtime, Rs...>
{
	using Binding = RangeBind<T>;
	using ItemType = typename Binding::ItemType;
	static constexpr ESizeType RangeSize = RangeSizeOf(typename Binding::SizeType{});
	using Type = typename TGetMemberSpec<ItemType, Runtime, Rs..., RangeSize>::Type;
};

template<typename T, typename Runtime>
using GetMemberSpec = typename TGetMemberSpec<T, Runtime>::Type;

} // namespace Ness