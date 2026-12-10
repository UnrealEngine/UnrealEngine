// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NessReflectLeaf.h"
#include "NessTypes.h"
#include "Algo/Compare.h"
#include "Containers/ArrayView.h"

#define UE_API NESSCORE_API

namespace Ness
{

class FScratchAllocator;

//////////////////////////////////////////////////////////////////////////

struct FDeepMemberType
{
	FMemberType						Type;
	FMemberType						InnerRangeType;
	uint16							NumInnerRanges;
	FOptionalInnerId				InnermostId;
	const FMemberType*				NestedRangeTypes;

	TConstArrayView<FMemberType> GetInnerRangeTypes() const
	{
		return MakeArrayView(NestedRangeTypes ? NestedRangeTypes : &InnerRangeType, NumInnerRanges);
	}

	FMemberType GetInnermostType() const
	{
		return NumInnerRanges ? GetInnerRangeTypes().Last() : Type;
	}

	[[nodiscard]] UE_API FMemberType& EditInnermostType(FScratchAllocator& Scratch);

	void CheckInvariants()
	{
		check(Type.IsRange() == !!NumInnerRanges);
		check(!!NestedRangeTypes == (NumInnerRanges > 1));
	}
};

inline bool operator==(FDeepMemberType A, FDeepMemberType B)
{
	if (FMemory::Memcmp(&A, &B, sizeof(FDeepMemberType)) == 0)
	{
		return true;
	}

	return A.Type == B.Type && A.InnermostId == B.InnermostId && Algo::Compare(A.GetInnerRangeTypes(), B.GetInnerRangeTypes());
}

//////////////////////////////////////////////////////////////////////////

template<Arithmetic T>
FDeepMemberType MakeLeafRangeType(ESizeType MaxSize)
{
	return { FMemberType(MaxSize), ReflectArithmetic<T>.Pack(), 1, NoId, nullptr };
}

template<Arithmetic T, typename SizeType>
FDeepMemberType MakeLeafRangeType()
{
	return MakeLeafRangeType<T>(RangeSizeOf(SizeType{}));
}

template<UnsignedIntegral T>
FDeepMemberType MakeHexRangeType(ESizeType MaxSize)
{
	return { FMemberType(MaxSize), FMemberType(ELeafType::Hex, ReflectArithmetic<T>.Width), 1, NoId, nullptr };
}

template<EnumLeaf T>
FDeepMemberType MakeEnumRangeType(FEnumId Id, ESizeType MaxSize)
{
	return { FMemberType(MaxSize), ReflectEnum<T>.Pack(), 1, FInnerId(Id), nullptr };
}

template<EnumLeaf T, typename SizeType>
FDeepMemberType MakeEnumRangeType(FEnumId Id)
{
	return MakeEnumRangeType<T>(Id, RangeSizeOf(SizeType{}));
}

template<UnsignedIntegral T>
FDeepMemberType MakeEnumRangeType(FEnumId Id, ESizeType MaxSize)
{
	return { FMemberType(MaxSize), FMemberType(ELeafType::Enum, ReflectArithmetic<T>.Width), 1, FInnerId(Id), nullptr };
}

inline FDeepMemberType MakeStructRangeType(ESizeType SizeType, FStructId Id)
{
	return { FMemberType(SizeType), DefaultStructType, 1, FInnerId(Id), nullptr };
}

inline FDeepMemberType MakeDynamicStructRangeType(ESizeType SizeType)
{
	return { FMemberType(SizeType), DynamicStructType, 1, NoId, nullptr };
}

UE_API FDeepMemberType MakeNestedRangeType(FScratchAllocator& Scratch, ESizeType SizeType, FDeepMemberType InnerRangeMember);

} // namespace Ness

#undef UE_API
