// Copyright Epic Games, Inc. All Rights Reserved.

#include "Fonts/UnicodeBlockRange.h"

TArrayView<const FUnicodeBlockRange> FUnicodeBlockRange::GetUnicodeBlockRanges()
{
	static const FUnicodeBlockRange UnicodeBlockRanges[] = {
		#define REGISTER_UNICODE_BLOCK_RANGE(LOWERBOUND, UPPERBOUND, SYMBOLNAME, DISPLAYNAME) { EUnicodeBlockRange::SYMBOLNAME, DISPLAYNAME, LOWERBOUND, UPPERBOUND },
		#include "Fonts/UnicodeBlockRange.inl"
		#undef REGISTER_UNICODE_BLOCK_RANGE
	};

	return UnicodeBlockRanges;
}

FUnicodeBlockRange FUnicodeBlockRange::GetUnicodeBlockRange(const EUnicodeBlockRange InBlockIndex)
{
	TArrayView<const FUnicodeBlockRange> UnicodeBlockRanges = GetUnicodeBlockRanges();
	return UnicodeBlockRanges[(int32)InBlockIndex];
}

FUnicodeBlockRange::FUnicodeBlockRange(EUnicodeBlockRange Index_, const FText& DisplayName_, int32 Lower, int32 Upper)
:	Index(Index_)
,	DisplayName(DisplayName_)
,	Range(FInt32Range::BoundsType::Inclusive(Lower), FInt32Range::BoundsType::Inclusive(Upper))
{
}
