// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

inline constexpr uint32 GShaderColumnGroupMagic = 0x4C4F4353;
inline constexpr uint32 GShaderColumnGroupVersion = 3;
inline constexpr uint32 GShaderColumnVarIntMaxShift = 64;

struct FShaderColumnCursor
{
	/** Next byte of the column */
	const uint8* Pos = nullptr;

	/** End of the column */
	const uint8* End = nullptr;

	/** Previous value of a delta column */
	uint64 Last = 0;
};

FORCEINLINE void ShaderColumnWriteVarUInt(TArray<uint8>& Out, uint64 Value)
{
	while (Value >= 0x80)
	{
		Out.Add(static_cast<uint8>(Value | 0x80));
		Value >>= 7;
	}

	Out.Add(static_cast<uint8>(Value));
}

FORCEINLINE bool ShaderColumnReadVarUInt(FShaderColumnCursor& Cursor, uint64& Out)
{
	// One byte is the common case
	if (Cursor.Pos < Cursor.End && !(*Cursor.Pos & 0x80))
	{
		Out = *Cursor.Pos++;
		return true;
	}

	uint64 Value = 0;
	for (uint32 Shift = 0; Shift < GShaderColumnVarIntMaxShift && Cursor.Pos < Cursor.End; Shift += 7)
	{
		const uint8 Byte = *Cursor.Pos++;
		Value |= static_cast<uint64>(Byte & 0x7F) << Shift;
		if (!(Byte & 0x80))
		{
			Out = Value;
			return true;
		}
	}

	return false;
}

FORCEINLINE bool ShaderColumnSkipVarUInt(FShaderColumnCursor& Cursor)
{
	while (Cursor.Pos < Cursor.End)
	{
		if (!(*Cursor.Pos++ & 0x80))
		{
			return true;
		}
	}

	return false;
}

FORCEINLINE bool ShaderColumnReadVarUInt32(FShaderColumnCursor& Cursor, uint32& Out)
{
	uint64 Value;
	if (!ShaderColumnReadVarUInt(Cursor, Value) || Value > MAX_uint32)
	{
		return false;
	}

	Out = static_cast<uint32>(Value);
	return true;
}

FORCEINLINE bool ShaderColumnReadBytes(FShaderColumnCursor& Cursor, uint32 Count, const uint8*& Out)
{
	if (static_cast<uint64>(Cursor.End - Cursor.Pos) < Count)
	{
		return false;
	}

	Out = Cursor.Pos;
	Cursor.Pos += Count;
	return true;
}

FORCEINLINE uint64 ShaderColumnZigZagEncode(int64 Value)
{
	return (static_cast<uint64>(Value) << 1) ^ static_cast<uint64>(Value >> 63);
}

FORCEINLINE int64 ShaderColumnZigZagDecode(uint64 Value)
{
	return static_cast<int64>(Value >> 1) ^ -static_cast<int64>(Value & 1);
}

class IShaderColumnFormatCache
{
public:
	virtual ~IShaderColumnFormatCache() = default;
};

struct FShaderColumnCursorEntry
{
	/** Byte offset per column */
	TArray<uint32> Offsets;
};

struct FShaderColumnDirectory
{
	/** Whether the group header has been parsed */
	bool bParsed = false;

	/** Shaders in the group */
	int32 ShaderCount = 0;

	/** Column keys in payload order */
	TArray<uint64> Keys;

	/** Column start offsets in the payload */
	TArray<uint32> Starts;

	/** Column byte lengths */
	TArray<uint32> Lengths;
};
