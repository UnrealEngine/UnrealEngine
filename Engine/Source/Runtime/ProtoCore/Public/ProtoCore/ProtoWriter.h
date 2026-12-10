// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "ProtoCore/ProtoWireType.h"

// Append-only protobuf wire writer over a TArray<uint8> the caller owns.
// All values written per protobuf wire format (fixed fields little-endian on wire).
class FProtoWriter
{
public:
	explicit PROTOCORE_API FProtoWriter(TArray<uint8>& InBuffer);

	// --- primitives (no tag) ---
	PROTOCORE_API void WriteVarint32(uint32 Value);
	PROTOCORE_API void WriteVarint64(uint64 Value);
	PROTOCORE_API void WriteZigZag32(int32 Value);
	PROTOCORE_API void WriteZigZag64(int64 Value);
	PROTOCORE_API void WriteFixed32(uint32 Value);   // little-endian 4 bytes
	PROTOCORE_API void WriteFixed64(uint64 Value);   // little-endian 8 bytes
	PROTOCORE_API void WriteFloat(float Value);
	PROTOCORE_API void WriteDouble(double Value);
	PROTOCORE_API void WriteBool(bool Value);
	PROTOCORE_API void WriteRawBytes(const uint8* Data, int32 Num);

	// --- length-delimited payloads (no tag) ---
	PROTOCORE_API void WriteString(const FString& Value);          // UTF-8 encoded, length-prefixed
	PROTOCORE_API void WriteBytes(TArrayView<const uint8> Value);  // length-prefixed
	PROTOCORE_API void WriteLengthDelimited(const uint8* Data, int32 Num);

	// --- tag emission ---
	PROTOCORE_API void WriteTag(int32 FieldNumber, EProtoWireType WireType);

	// --- tagged scalar field helpers (emit tag + value); default-value omission is the GENERATED code's job ---
	PROTOCORE_API void WriteInt32Field(int32 FieldNumber, int32 Value);
	PROTOCORE_API void WriteInt64Field(int32 FieldNumber, int64 Value);
	PROTOCORE_API void WriteUInt32Field(int32 FieldNumber, uint32 Value);
	PROTOCORE_API void WriteUInt64Field(int32 FieldNumber, uint64 Value);
	PROTOCORE_API void WriteSInt32Field(int32 FieldNumber, int32 Value);
	PROTOCORE_API void WriteSInt64Field(int32 FieldNumber, int64 Value);
	PROTOCORE_API void WriteFixed32Field(int32 FieldNumber, uint32 Value);
	PROTOCORE_API void WriteFixed64Field(int32 FieldNumber, uint64 Value);
	PROTOCORE_API void WriteSFixed32Field(int32 FieldNumber, int32 Value);
	PROTOCORE_API void WriteSFixed64Field(int32 FieldNumber, int64 Value);
	PROTOCORE_API void WriteFloatField(int32 FieldNumber, float Value);
	PROTOCORE_API void WriteDoubleField(int32 FieldNumber, double Value);
	PROTOCORE_API void WriteBoolField(int32 FieldNumber, bool Value);
	PROTOCORE_API void WriteEnumField(int32 FieldNumber, int32 Value);
	PROTOCORE_API void WriteStringField(int32 FieldNumber, const FString& Value);
	PROTOCORE_API void WriteBytesField(int32 FieldNumber, TArrayView<const uint8> Value);

	// --- sub-message: writes tag + length prefix + nested payload ---
	// Caller writes the message body inside the lambda using the SAME writer; we back-patch the length.
	template <typename FuncType>
	void WriteMessageField(int32 FieldNumber, FuncType&& WriteBody);

	PROTOCORE_API int32 Num() const;            // bytes written so far into the buffer
	PROTOCORE_API TArray<uint8>& GetBuffer();

private:
	TArray<uint8>& Buffer;
};

template <typename FuncType>
void FProtoWriter::WriteMessageField(int32 FieldNumber, FuncType&& WriteBody)
{
	WriteTag(FieldNumber, EProtoWireType::LengthDelimited);

	// Reserve a single placeholder byte for the length prefix, write the body,
	// then measure the body size and back-patch (widening the prefix if needed).
	const int32 LengthPos = Buffer.Num();
	Buffer.Add(0);
	const int32 BodyStart = Buffer.Num();

	WriteBody();

	const int32 BodySize = Buffer.Num() - BodyStart;
	const int32 PrefixBytes = UE::Proto::VarintSize(static_cast<uint64>(BodySize));
	if (PrefixBytes != 1)
	{
		// Make room for the wider varint length prefix by inserting (PrefixBytes - 1) bytes.
		Buffer.InsertZeroed(BodyStart, PrefixBytes - 1);
	}

	// Encode the length varint in-place at LengthPos.
	uint64 Value = static_cast<uint64>(BodySize);
	int32 WritePos = LengthPos;
	while (Value >= 0x80)
	{
		Buffer[WritePos++] = static_cast<uint8>((Value & 0x7F) | 0x80);
		Value >>= 7;
	}
	Buffer[WritePos] = static_cast<uint8>(Value);
}
