// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlainPropsPrint.h"
#include "PlainPropsIndex.h"

namespace PlainProps
{

struct FLiterals
{
	FAnsiStringView Ranges[9] = { 
		("Uni"), ("S8"), ("U8"), ("S16"), ("U16"), ("S32"), ("U32"), ("S64"), ("U64") };
	FAnsiStringView Leaves[8][4] = {
		{("bool"),		("ERR_b16"),	("ERR_b32"),	("ERR_b64")},
		{("i8"),		("i16"),		("i32"),		("i64")},
		{("u8"),		("u16"),		("u32"),		("u64")},
		{("ERR_fp8"),	("ERR_fp16"),	("float"),		("double")},
		{("hex8"),		("hex16"),		("hex32"),		("hex64")},
		{("enum8"),		("enum16"),		("enum32"),		("enum64")},
		{("utf8"),		("utf16"),		("utf32"),		("ERR_utf64")},
		{("ERR_oob"),	("ERR_oob"),	("ERR_oob"),	("ERR_oob")}};
};
static const FLiterals GLiterals;

//////////////////////////////////////////////////////////////////////////

FAnsiStringView ToString(ERangeSizeType Width)
{
	return GLiterals.Ranges[(uint8)Width];
}

FAnsiStringView ToString(FUnpackedLeafType Leaf)
{
	return GLiterals.Leaves[(uint8)Leaf.Type][(uint8)Leaf.Width];
}

//////////////////////////////////////////////////////////////////////////

void FIdIndexerBase::InitParameterNames()
{
	for (uint32 T = 0; T < 8; ++T)
	{
		for (uint32 W = 0; W < 4; ++W)
		{
			Leaves[T][W] = InitParameterName(GLiterals.Leaves[T][W].GetData());
		}
	}

	for (uint32 S = 0; S < 9; ++S)
	{
		Ranges[S] = InitParameterName(GLiterals.Ranges[S].GetData());
	}
}

} // namespace PlainProps