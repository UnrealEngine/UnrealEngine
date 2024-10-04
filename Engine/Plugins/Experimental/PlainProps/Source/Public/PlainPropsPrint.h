// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PlainPropsTypes.h"
#include "Containers/StringView.h"

namespace PlainProps
{

inline FAnsiStringView ToString(ERangeSizeType Width)
{
	static const FAnsiStringView Widths[] = { "Uni", "S8", "U8", "S16", "U16", "S32", "U32", "S64", "U64" };
	return Widths[(uint8)Width];
}

inline FAnsiStringView ToString(FUnpackedLeafType Leaf)
{
	static const FAnsiStringView Leaves[8][4] = {
		{("bool"),		("ERR_b16"),	("ERR_b32"),	("ERR_b64")},
		{("i8"),		("i16"),		("i32"),		("i64")},
		{("u8"),		("u16"),		("u32"),		("u64")},
		{("ERR_fp8"),	("ERR_fp16"),	("float"),		("double")},
		{("hex8"),		("hex16"),		("hex32"),		("hex64")},
		{("enum8"),		("enum16"),		("enum32"),		("enum64")},
		{("utf8"),		("utf16"),		("utf32"),		("ERR_utf64")},
		{("ERR_oob"),	("ERR_oob"),	("ERR_oob"),	("ERR_oob")}};

	return Leaves[(uint8)Leaf.Type][(uint8)Leaf.Width];
}

} // namespace PlainProps
