// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ProtoCore/ProtoReader.h"

FProtoReader::FProtoReader()
	: Data(nullptr)
	, Size(0)
	, Pos(0)
	, RecursionBudget(UE::Proto::DefaultRecursionLimit)
	, LastTag(0)
	, bError(false)
{
}

FProtoReader::FProtoReader(const uint8* InData, int32 InNum)
	: Data(InData)
	, Size(InNum)
	, Pos(0)
	, RecursionBudget(UE::Proto::DefaultRecursionLimit)
	, LastTag(0)
	, bError(false)
{
}

FProtoReader::FProtoReader(TArrayView<const uint8> InData)
	: Data(InData.GetData())
	, Size(InData.Num())
	, Pos(0)
	, RecursionBudget(UE::Proto::DefaultRecursionLimit)
	, LastTag(0)
	, bError(false)
{
}

bool FProtoReader::IsAtEnd() const
{
	return Pos >= Size;
}

int32 FProtoReader::NumRemaining() const
{
	return Size - Pos;
}

bool FProtoReader::HasError() const
{
	return bError;
}

int32 FProtoReader::GetRecursionBudget() const
{
	return RecursionBudget;
}

bool FProtoReader::ReadTag(uint32& OutTag)
{
	// Clean end-of-buffer: no more tags, not an error.
	if (Pos >= Size)
	{
		return false;
	}
	uint64 Wide;
	if (!ReadVarint64(Wide))
	{
		return false;
	}
	// A tag wider than 32 bits, or field number 0, is malformed (libprotobuf rejects both).
	if (Wide > MAX_uint32 || UE::Proto::TagFieldNumber(static_cast<uint32>(Wide)) == 0)
	{
		bError = true;
		return false;
	}
	OutTag = static_cast<uint32>(Wide);
	LastTag = OutTag;
	return true;
}

bool FProtoReader::ReadVarint64(uint64& OutValue)
{
	uint64 Result = 0;
	int32 Shift = 0;
	while (Shift < 64)
	{
		if (Pos >= Size)
		{
			bError = true;
			return false;
		}
		const uint8 Byte = Data[Pos++];
		Result |= static_cast<uint64>(Byte & 0x7F) << Shift;
		if ((Byte & 0x80) == 0)
		{
			OutValue = Result;
			return true;
		}
		Shift += 7;
	}
	// More than 10 bytes / overflow.
	bError = true;
	return false;
}

bool FProtoReader::ReadVarint32(uint32& OutValue)
{
	uint64 Wide;
	if (!ReadVarint64(Wide))
	{
		return false;
	}
	// Truncate to 32 bits (protobuf permits sign-extended 64-bit varints for int32).
	OutValue = static_cast<uint32>(Wide);
	return true;
}

bool FProtoReader::ReadZigZag32(int32& OutValue)
{
	uint32 Raw;
	if (!ReadVarint32(Raw))
	{
		return false;
	}
	OutValue = UE::Proto::ZigZagDecode32(Raw);
	return true;
}

bool FProtoReader::ReadZigZag64(int64& OutValue)
{
	uint64 Raw;
	if (!ReadVarint64(Raw))
	{
		return false;
	}
	OutValue = UE::Proto::ZigZagDecode64(Raw);
	return true;
}

bool FProtoReader::ReadFixed32(uint32& OutValue)
{
	if (Pos + 4 > Size)
	{
		bError = true;
		return false;
	}
	OutValue =
		(static_cast<uint32>(Data[Pos + 0])) |
		(static_cast<uint32>(Data[Pos + 1]) << 8) |
		(static_cast<uint32>(Data[Pos + 2]) << 16) |
		(static_cast<uint32>(Data[Pos + 3]) << 24);
	Pos += 4;
	return true;
}

bool FProtoReader::ReadFixed64(uint64& OutValue)
{
	if (Pos + 8 > Size)
	{
		bError = true;
		return false;
	}
	uint64 Result = 0;
	for (int32 i = 0; i < 8; ++i)
	{
		Result |= static_cast<uint64>(Data[Pos + i]) << (i * 8);
	}
	Pos += 8;
	OutValue = Result;
	return true;
}

bool FProtoReader::ReadFloat(float& OutValue)
{
	uint32 Bits;
	if (!ReadFixed32(Bits))
	{
		return false;
	}
	FMemory::Memcpy(&OutValue, &Bits, sizeof(OutValue));
	return true;
}

bool FProtoReader::ReadDouble(double& OutValue)
{
	uint64 Bits;
	if (!ReadFixed64(Bits))
	{
		return false;
	}
	FMemory::Memcpy(&OutValue, &Bits, sizeof(OutValue));
	return true;
}

bool FProtoReader::ReadBool(bool& OutValue)
{
	uint64 Raw;
	if (!ReadVarint64(Raw))
	{
		return false;
	}
	OutValue = (Raw != 0);
	return true;
}

bool FProtoReader::ReadLengthDelimited(TArrayView<const uint8>& OutView)
{
	// Read the full 64-bit varint: truncating to 32 bits would turn a length of 2^32 + N into N.
	uint64 Length;
	if (!ReadVarint64(Length))
	{
		return false;
	}
	if (Length > static_cast<uint64>(Size - Pos))
	{
		bError = true;
		return false;
	}
	OutView = TArrayView<const uint8>(Data + Pos, static_cast<int32>(Length));
	Pos += static_cast<int32>(Length);
	return true;
}

bool FProtoReader::ReadString(FString& OutValue)
{
	TArrayView<const uint8> View;
	if (!ReadLengthDelimited(View))
	{
		return false;
	}
	FUTF8ToTCHAR Converter(reinterpret_cast<const ANSICHAR*>(View.GetData()), View.Num());
	OutValue = FString::ConstructFromPtrSize(Converter.Get(), Converter.Length());
	return true;
}

bool FProtoReader::ReadBytes(TArray<uint8>& OutValue)
{
	TArrayView<const uint8> View;
	if (!ReadLengthDelimited(View))
	{
		return false;
	}
	OutValue.Reset(View.Num());
	OutValue.Append(View.GetData(), View.Num());
	return true;
}

bool FProtoReader::ReadMessage(FProtoReader& OutSubReader)
{
	if (RecursionBudget <= 0)
	{
		bError = true;
		return false;
	}
	TArrayView<const uint8> View;
	if (!ReadLengthDelimited(View))
	{
		return false;
	}
	OutSubReader = FProtoReader(View);
	OutSubReader.RecursionBudget = RecursionBudget - 1;
	return true;
}

bool FProtoReader::ReadPackedArray(FProtoReader& OutPackedReader)
{
	// A packed repeated payload is a length-delimited block of scalars: no nesting budget is spent.
	TArrayView<const uint8> View;
	if (!ReadLengthDelimited(View))
	{
		return false;
	}
	OutPackedReader = FProtoReader(View);
	OutPackedReader.RecursionBudget = RecursionBudget;
	return true;
}

bool FProtoReader::SkipField(EProtoWireType WireType)
{
	switch (WireType)
	{
	case EProtoWireType::Varint:
	{
		uint64 Discard;
		return ReadVarint64(Discard);
	}
	case EProtoWireType::Fixed64:
	{
		uint64 Discard;
		return ReadFixed64(Discard);
	}
	case EProtoWireType::Fixed32:
	{
		uint32 Discard;
		return ReadFixed32(Discard);
	}
	case EProtoWireType::LengthDelimited:
	{
		TArrayView<const uint8> Discard;
		return ReadLengthDelimited(Discard);
	}
	case EProtoWireType::StartGroup:
	{
		// Skip until the matching EndGroup tag. Each nested group spends one unit of the recursion
		// budget (shared with sub-messages), so hostile input cannot overflow the stack.
		if (RecursionBudget <= 0)
		{
			bError = true;
			return false;
		}
		const int32 GroupFieldNumber = UE::Proto::TagFieldNumber(LastTag);
		--RecursionBudget;
		bool bOk = false;
		for (;;)
		{
			uint32 Tag;
			if (!ReadTag(Tag))
			{
				// Truncated group / clean EOF without EndGroup is malformed.
				bError = true;
				break;
			}
			const EProtoWireType InnerType = UE::Proto::TagWireType(Tag);
			if (InnerType == EProtoWireType::EndGroup)
			{
				// The EndGroup must close the group that was opened (same field number).
				if (UE::Proto::TagFieldNumber(Tag) != GroupFieldNumber)
				{
					bError = true;
					break;
				}
				bOk = true;
				break;
			}
			if (!SkipField(InnerType))
			{
				break;
			}
		}
		++RecursionBudget;
		return bOk;
	}
	case EProtoWireType::EndGroup:
		// An EndGroup encountered outside SkipField(StartGroup) recursion is malformed.
		bError = true;
		return false;
	default:
		bError = true;
		return false;
	}
}
