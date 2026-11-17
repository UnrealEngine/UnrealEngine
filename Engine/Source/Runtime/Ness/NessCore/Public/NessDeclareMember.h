// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessTypes.h"
#include "Algo/Compare.h"
#include "Containers/ArrayView.h"

#define UE_API NESSCORE_API

namespace Ness
{

class FScratchAllocator;

//////////////////////////////////////////////////////////////////////////

struct FMemberDeclaration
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

inline bool operator==(FMemberDeclaration A, FMemberDeclaration B)
{
	if (FMemory::Memcmp(&A, &B, sizeof(FMemberDeclaration)) == 0)
	{
		return true;
	}

	return A.Type == B.Type && A.InnermostId == B.InnermostId && Algo::Compare(A.GetInnerRangeTypes(), B.GetInnerRangeTypes());
}

//////////////////////////////////////////////////////////////////////////

template<Arithmetic T>
FMemberDeclaration MakeLeafRangeDeclaration(ESizeType MaxSize)
{
	return { FMemberType(MaxSize), ReflectArithmetic<T>.Pack(), 1, NoId, nullptr };
}

template<Arithmetic T, typename SizeType>
FMemberDeclaration MakeLeafRangeDeclaration()
{
	return MakeLeafRangeDeclaration<T>(RangeSizeOf(SizeType{}));
}

template<UnsignedIntegral T>
FMemberDeclaration MakeHexRangeDeclaration(ESizeType MaxSize)
{
	return { FMemberType(MaxSize), FMemberType(ELeafType::Hex, ReflectArithmetic<T>.Width), 1, NoId, nullptr };
}

template<Enumeration T>
FMemberDeclaration MakeEnumRangeDeclaration(FEnumId Id, ESizeType MaxSize)
{
	return { FMemberType(MaxSize), ReflectEnum<T>.Pack(), 1, FInnerId(Id), nullptr };
}

template<Enumeration T, typename SizeType>
FMemberDeclaration MakeEnumRangeDeclaration(FEnumId Id)
{
	return MakeEnumRangeDeclaration<T>(Id, RangeSizeOf(SizeType{}));
}

template<UnsignedIntegral T>
FMemberDeclaration MakeEnumRangeDeclaration(FEnumId Id, ESizeType MaxSize)
{
	return { FMemberType(MaxSize), FMemberType(ELeafType::Enum, ReflectArithmetic<T>.Width), 1, FInnerId(Id), nullptr };
}

inline constexpr FMemberType DefaultStructType =	FMemberType(FStructType{EMemberKind::Struct, /* IsDynamic */ 0, /* IsSuper */ 0});
inline constexpr FMemberType SuperStructType =		FMemberType(FStructType{EMemberKind::Struct, /* IsDynamic */ 0, /* IsSuper */ 1});
inline constexpr FMemberType DynamicStructType =	FMemberType(FStructType{EMemberKind::Struct, /* IsDynamic */ 1, /* IsSuper */ 0});

template<typename T>
inline constexpr FMemberType ReflectInnermostType()
{
	if constexpr (LeafType<T>)
	{
		return ReflectLeaf<T>.Pack();
	}
	else
	{
		return DefaultStructType;
	}
}

inline FMemberDeclaration MakeStructRangeDeclaration(ESizeType SizeType, FStructId Id)
{
	return { FMemberType(SizeType), DefaultStructType, 1, FInnerId(Id), nullptr };
}

inline FMemberDeclaration MakeDynamicStructRangeDeclaration(ESizeType SizeType)
{
	return { FMemberType(SizeType), DynamicStructType, 1, NoId, nullptr };
}

UE_API FMemberDeclaration MakeNestedRangeDeclaration(FScratchAllocator& Scratch, ESizeType SizeType, FMemberDeclaration InnerRangeMember);

} // namespace Ness

#undef UE_API
