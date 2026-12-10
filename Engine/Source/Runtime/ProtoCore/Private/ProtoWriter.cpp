// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ProtoCore/ProtoWriter.h"

FProtoWriter::FProtoWriter(TArray<uint8>& InBuffer)
	: Buffer(InBuffer)
{
}

void FProtoWriter::WriteVarint32(uint32 Value)
{
	while (Value >= 0x80)
	{
		Buffer.Add(static_cast<uint8>((Value & 0x7F) | 0x80));
		Value >>= 7;
	}
	Buffer.Add(static_cast<uint8>(Value));
}

void FProtoWriter::WriteVarint64(uint64 Value)
{
	while (Value >= 0x80)
	{
		Buffer.Add(static_cast<uint8>((Value & 0x7F) | 0x80));
		Value >>= 7;
	}
	Buffer.Add(static_cast<uint8>(Value));
}

void FProtoWriter::WriteZigZag32(int32 Value)
{
	WriteVarint32(UE::Proto::ZigZagEncode32(Value));
}

void FProtoWriter::WriteZigZag64(int64 Value)
{
	WriteVarint64(UE::Proto::ZigZagEncode64(Value));
}

void FProtoWriter::WriteFixed32(uint32 Value)
{
	// Little-endian on the wire regardless of host endianness.
	Buffer.Add(static_cast<uint8>(Value & 0xFF));
	Buffer.Add(static_cast<uint8>((Value >> 8) & 0xFF));
	Buffer.Add(static_cast<uint8>((Value >> 16) & 0xFF));
	Buffer.Add(static_cast<uint8>((Value >> 24) & 0xFF));
}

void FProtoWriter::WriteFixed64(uint64 Value)
{
	for (int32 Shift = 0; Shift < 64; Shift += 8)
	{
		Buffer.Add(static_cast<uint8>((Value >> Shift) & 0xFF));
	}
}

void FProtoWriter::WriteFloat(float Value)
{
	uint32 Bits;
	FMemory::Memcpy(&Bits, &Value, sizeof(Bits));
	WriteFixed32(Bits);
}

void FProtoWriter::WriteDouble(double Value)
{
	uint64 Bits;
	FMemory::Memcpy(&Bits, &Value, sizeof(Bits));
	WriteFixed64(Bits);
}

void FProtoWriter::WriteBool(bool Value)
{
	Buffer.Add(Value ? 1 : 0);
}

void FProtoWriter::WriteRawBytes(const uint8* Data, int32 Num)
{
	if (Num > 0 && Data != nullptr)
	{
		Buffer.Append(Data, Num);
	}
}

void FProtoWriter::WriteLengthDelimited(const uint8* Data, int32 Num)
{
	WriteVarint32(static_cast<uint32>(Num));
	WriteRawBytes(Data, Num);
}

void FProtoWriter::WriteString(const FString& Value)
{
	FTCHARToUTF8 Utf8(*Value);
	WriteLengthDelimited(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
}

void FProtoWriter::WriteBytes(TArrayView<const uint8> Value)
{
	WriteLengthDelimited(Value.GetData(), Value.Num());
}

void FProtoWriter::WriteTag(int32 FieldNumber, EProtoWireType WireType)
{
	WriteVarint32(UE::Proto::MakeTag(FieldNumber, WireType));
}

void FProtoWriter::WriteInt32Field(int32 FieldNumber, int32 Value)
{
	WriteTag(FieldNumber, EProtoWireType::Varint);
	// Negative int32 sign-extends to 64-bit varint (10 bytes), matching canonical protobuf.
	WriteVarint64(static_cast<uint64>(static_cast<int64>(Value)));
}

void FProtoWriter::WriteInt64Field(int32 FieldNumber, int64 Value)
{
	WriteTag(FieldNumber, EProtoWireType::Varint);
	WriteVarint64(static_cast<uint64>(Value));
}

void FProtoWriter::WriteUInt32Field(int32 FieldNumber, uint32 Value)
{
	WriteTag(FieldNumber, EProtoWireType::Varint);
	WriteVarint32(Value);
}

void FProtoWriter::WriteUInt64Field(int32 FieldNumber, uint64 Value)
{
	WriteTag(FieldNumber, EProtoWireType::Varint);
	WriteVarint64(Value);
}

void FProtoWriter::WriteSInt32Field(int32 FieldNumber, int32 Value)
{
	WriteTag(FieldNumber, EProtoWireType::Varint);
	WriteZigZag32(Value);
}

void FProtoWriter::WriteSInt64Field(int32 FieldNumber, int64 Value)
{
	WriteTag(FieldNumber, EProtoWireType::Varint);
	WriteZigZag64(Value);
}

void FProtoWriter::WriteFixed32Field(int32 FieldNumber, uint32 Value)
{
	WriteTag(FieldNumber, EProtoWireType::Fixed32);
	WriteFixed32(Value);
}

void FProtoWriter::WriteFixed64Field(int32 FieldNumber, uint64 Value)
{
	WriteTag(FieldNumber, EProtoWireType::Fixed64);
	WriteFixed64(Value);
}

void FProtoWriter::WriteSFixed32Field(int32 FieldNumber, int32 Value)
{
	WriteTag(FieldNumber, EProtoWireType::Fixed32);
	WriteFixed32(static_cast<uint32>(Value));
}

void FProtoWriter::WriteSFixed64Field(int32 FieldNumber, int64 Value)
{
	WriteTag(FieldNumber, EProtoWireType::Fixed64);
	WriteFixed64(static_cast<uint64>(Value));
}

void FProtoWriter::WriteFloatField(int32 FieldNumber, float Value)
{
	WriteTag(FieldNumber, EProtoWireType::Fixed32);
	WriteFloat(Value);
}

void FProtoWriter::WriteDoubleField(int32 FieldNumber, double Value)
{
	WriteTag(FieldNumber, EProtoWireType::Fixed64);
	WriteDouble(Value);
}

void FProtoWriter::WriteBoolField(int32 FieldNumber, bool Value)
{
	WriteTag(FieldNumber, EProtoWireType::Varint);
	WriteBool(Value);
}

void FProtoWriter::WriteEnumField(int32 FieldNumber, int32 Value)
{
	WriteTag(FieldNumber, EProtoWireType::Varint);
	// Enums encode as int32 -> sign-extended 64-bit varint (canonical protobuf).
	WriteVarint64(static_cast<uint64>(static_cast<int64>(Value)));
}

void FProtoWriter::WriteStringField(int32 FieldNumber, const FString& Value)
{
	WriteTag(FieldNumber, EProtoWireType::LengthDelimited);
	WriteString(Value);
}

void FProtoWriter::WriteBytesField(int32 FieldNumber, TArrayView<const uint8> Value)
{
	WriteTag(FieldNumber, EProtoWireType::LengthDelimited);
	WriteBytes(Value);
}

int32 FProtoWriter::Num() const
{
	return Buffer.Num();
}

TArray<uint8>& FProtoWriter::GetBuffer()
{
	return Buffer;
}
