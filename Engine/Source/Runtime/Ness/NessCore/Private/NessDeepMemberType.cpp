// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NessDeepMemberType.h"
#include "NessBuild.h"

namespace Ness
{

FMemberType& FDeepMemberType::EditInnermostType(FScratchAllocator& Scratch)
{
	if (NumInnerRanges > 1)
	{
		FMemberType* Clone = Scratch.AllocateArray<FMemberType>(NumInnerRanges);
		FMemory::Memcpy(Clone, NestedRangeTypes, NumInnerRanges * sizeof(FMemberType));
		NestedRangeTypes = Clone;
		return Clone[NumInnerRanges - 1];
	}

	return NumInnerRanges == 0 ? Type : InnerRangeType;
}

FDeepMemberType MakeNestedRangeType(FScratchAllocator& Scratch, ESizeType SizeType, FDeepMemberType InnerRangeMember)
{
	check(InnerRangeMember.NumInnerRanges > 0);
	uint16 NumInnerRanges = IntCastChecked<uint16>(1 + InnerRangeMember.NumInnerRanges);
	FMemberType* InnerRangeTypes = Scratch.AllocateArray<FMemberType>(NumInnerRanges);
	InnerRangeTypes[0] = InnerRangeMember.Type;
	FMemory::Memcpy(&InnerRangeTypes[1], InnerRangeMember.GetInnerRangeTypes().GetData(), InnerRangeMember.NumInnerRanges * sizeof(FMemberType));

	return { FMemberType(SizeType), InnerRangeMember.Type, NumInnerRanges, InnerRangeMember.InnermostId, InnerRangeTypes };
}

} // namespace Ness
