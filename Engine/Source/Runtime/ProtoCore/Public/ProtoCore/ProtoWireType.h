// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

// Protobuf wire types (3-bit tag low bits). Values are normative (protobuf spec).
enum class EProtoWireType : uint8
{
	Varint          = 0, // int32/64, uint32/64, sint32/64, bool, enum
	Fixed64         = 1, // fixed64, sfixed64, double
	LengthDelimited = 2, // string, bytes, embedded msg, packed repeated
	StartGroup      = 3, // deprecated (skip-only)
	EndGroup        = 4, // deprecated (skip-only)
	Fixed32         = 5, // fixed32, sfixed32, float
};

// Tag helpers (constexpr, header-inline).
namespace UE::Proto
{
	static constexpr uint32 MaxVarintBytes32 = 5;
	static constexpr uint32 MaxVarintBytes64 = 10;

	FORCEINLINE constexpr uint32 MakeTag(int32 FieldNumber, EProtoWireType WireType)
	{
		return (static_cast<uint32>(FieldNumber) << 3) | static_cast<uint32>(WireType);
	}

	FORCEINLINE constexpr int32 TagFieldNumber(uint32 Tag) { return static_cast<int32>(Tag >> 3); }
	FORCEINLINE constexpr EProtoWireType TagWireType(uint32 Tag) { return static_cast<EProtoWireType>(Tag & 0x7); }

	// ZigZag for sint32/sint64.
	FORCEINLINE constexpr uint32 ZigZagEncode32(int32 V) { return (static_cast<uint32>(V) << 1) ^ static_cast<uint32>(V >> 31); }
	FORCEINLINE constexpr int32  ZigZagDecode32(uint32 V) { return static_cast<int32>(V >> 1) ^ -static_cast<int32>(V & 1); }
	FORCEINLINE constexpr uint64 ZigZagEncode64(int64 V) { return (static_cast<uint64>(V) << 1) ^ static_cast<uint64>(V >> 63); }
	FORCEINLINE constexpr int64  ZigZagDecode64(uint64 V) { return static_cast<int64>(V >> 1) ^ -static_cast<int64>(V & 1); }

	// Encoded byte size of a varint.
	PROTOCORE_API int32 VarintSize(uint64 Value);
	FORCEINLINE int32 TagSize(int32 FieldNumber) { return VarintSize(MakeTag(FieldNumber, EProtoWireType::Varint)); }
}
