// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ASDOnDemandBlob.h"

#include "Containers/StringConv.h"
#include "HAL/UnrealMemory.h"
#include "Misc/Compression.h"

namespace ASDCore
{

static void AppendUInt32(TArray64<uint8>& Out, uint32 Value)
{
	const uint8 Bytes[4] = { uint8(Value), uint8(Value >> 8), uint8(Value >> 16), uint8(Value >> 24) };
	Out.Append(Bytes, sizeof(Bytes));
}

static void AppendUInt64(TArray64<uint8>& Out, uint64 Value)
{
	AppendUInt32(Out, uint32(Value));
	AppendUInt32(Out, uint32(Value >> 32));
}

static bool AppendSizedBytes(TArray64<uint8>& Out, const uint8* Data, int64 Size)
{
	if (Size < 0 || Size > int64(MAX_uint32))
	{
		return false;
	}
	AppendUInt32(Out, uint32(Size));
	Out.Append(Data, Size);
	return true;
}

bool WriteOnDemandBlobPayload(TConstArrayView<FOnDemandBlobEntry> Entries, TArray64<uint8>& OutPayload)
{
	OutPayload.Reset();
	AppendUInt32(OutPayload, uint32(Entries.Num()));
	for (const FOnDemandBlobEntry& Entry : Entries)
	{
		bool bOk = AppendSizedBytes(OutPayload, Entry.GroupKey.GetData(), Entry.GroupKey.Num());
		AppendUInt32(OutPayload, Entry.GroupVersion);
		AppendUInt32(OutPayload, uint32(Entry.Values.Num()));
		for (const FOnDemandBlobValue& Value : Entry.Values)
		{
			bOk &= AppendSizedBytes(OutPayload, Value.ValueKey.GetData(), Value.ValueKey.Num());
			AppendUInt32(OutPayload, Value.Type);
			bOk &= AppendSizedBytes(OutPayload, Value.Value.GetData(), Value.Value.Num());
		}
		if (!bOk)
		{
			OutPayload.Reset();
			return false;
		}
	}
	return true;
}

/** Bounds-checked little-endian reader over a caller-owned buffer. */
struct FOnDemandBlobReader
{
	TConstArrayView64<uint8> Bytes;
	int64 Offset = 0;

	bool ReadUInt32(uint32& OutValue)
	{
		if (Bytes.Num() - Offset < 4)
		{
			return false;
		}
		const uint8* Data = Bytes.GetData() + Offset;
		OutValue = uint32(Data[0]) | (uint32(Data[1]) << 8) | (uint32(Data[2]) << 16) | (uint32(Data[3]) << 24);
		Offset += 4;
		return true;
	}

	bool ReadUInt64(uint64& OutValue)
	{
		uint32 Low = 0;
		uint32 High = 0;
		if (!ReadUInt32(Low) || !ReadUInt32(High))
		{
			return false;
		}
		OutValue = uint64(Low) | (uint64(High) << 32);
		return true;
	}

	bool ReadBytes(uint8* OutData, int64 Size)
	{
		if (Bytes.Num() - Offset < Size)
		{
			return false;
		}
		FMemory::Memcpy(OutData, Bytes.GetData() + Offset, Size);
		Offset += Size;
		return true;
	}

	bool ReadSizedBytes(TArray<uint8>& OutData, uint32 MaxSize = uint32(MAX_int32))
	{
		uint32 Size = 0;
		if (!ReadUInt32(Size) || Size > MaxSize || Bytes.Num() - Offset < int64(Size) || Size > uint32(MAX_int32))
		{
			return false;
		}
		OutData.SetNumUninitialized(int32(Size));
		return ReadBytes(OutData.GetData(), Size);
	}

	/** Counts come from the file: bound them by the bytes left so a corrupt count cannot reserve gigabytes. */
	bool ReadCount(uint32 MinBytesPerItem, int32& OutCount)
	{
		uint32 Count = 0;
		if (!ReadUInt32(Count) || Count > uint32(MAX_int32) || int64(Count) * MinBytesPerItem > Bytes.Num() - Offset)
		{
			return false;
		}
		OutCount = int32(Count);
		return true;
	}
};

bool ReadOnDemandBlobPayload(TConstArrayView64<uint8> Payload, TArray<FOnDemandBlobEntry>& OutEntries, FString& OutError)
{
	OutEntries.Reset();
	FOnDemandBlobReader Reader{ Payload };

	int32 NumEntries = 0;
	if (!Reader.ReadCount(12, NumEntries))
	{
		OutError = TEXT("truncated entry count");
		return false;
	}
	OutEntries.Reserve(NumEntries);
	for (int32 EntryIndex = 0; EntryIndex < NumEntries; ++EntryIndex)
	{
		FOnDemandBlobEntry& Entry = OutEntries.AddDefaulted_GetRef();
		int32 NumValues = 0;
		if (!Reader.ReadSizedBytes(Entry.GroupKey) || !Reader.ReadUInt32(Entry.GroupVersion) || !Reader.ReadCount(12, NumValues))
		{
			OutError = FString::Printf(TEXT("truncated entry %d"), EntryIndex);
			return false;
		}
		Entry.Values.Reserve(NumValues);
		for (int32 ValueIndex = 0; ValueIndex < NumValues; ++ValueIndex)
		{
			FOnDemandBlobValue& Value = Entry.Values.AddDefaulted_GetRef();
			if (!Reader.ReadSizedBytes(Value.ValueKey) || !Reader.ReadUInt32(Value.Type) || !Reader.ReadSizedBytes(Value.Value))
			{
				OutError = FString::Printf(TEXT("truncated value %d of entry %d"), ValueIndex, EntryIndex);
				return false;
			}
		}
	}

	if (Reader.Offset != Payload.Num())
	{
		OutError = FString::Printf(TEXT("%lld trailing bytes"), Payload.Num() - Reader.Offset);
		return false;
	}
	return true;
}

bool WriteOnDemandBlob(const FOnDemandBlobHeader& Header, TConstArrayView64<uint8> StoredPayload, TArray64<uint8>& OutBytes)
{
	OutBytes.Reset();
	const FTCHARToUTF8 Family(*Header.AdapterFamily);
	// Magic, Version, HeaderSize, Compression, RawPayloadSize, ABI, dictionary chunk id, family size, family
	const int64 HeaderSize = 4 * sizeof(uint32) + 2 * sizeof(uint64) + sizeof(FIoChunkId) + sizeof(uint32) + Family.Length();
	OutBytes.Reserve(HeaderSize + StoredPayload.Num());

	AppendUInt32(OutBytes, OnDemandBlobMagic);
	AppendUInt32(OutBytes, OnDemandBlobVersion);
	AppendUInt32(OutBytes, uint32(HeaderSize));
	AppendUInt32(OutBytes, uint32(Header.Compression));
	AppendUInt64(OutBytes, Header.RawPayloadSize);
	AppendUInt64(OutBytes, Header.ABI);
	OutBytes.Append(Header.DictionaryChunkId.GetData(), Header.DictionaryChunkId.GetSize());
	if (!AppendSizedBytes(OutBytes, reinterpret_cast<const uint8*>(Family.Get()), Family.Length()) || OutBytes.Num() != HeaderSize)
	{
		OutBytes.Reset();
		return false;
	}
	OutBytes.Append(StoredPayload.GetData(), StoredPayload.Num());
	return true;
}

bool ReadOnDemandBlobHeader(TConstArrayView64<uint8> Bytes, FOnDemandBlobHeader& OutHeader, TConstArrayView64<uint8>& OutStoredPayload, FString& OutError)
{
	OutHeader = FOnDemandBlobHeader();
	OutStoredPayload = TConstArrayView64<uint8>();
	FOnDemandBlobReader Reader{ Bytes };

	uint32 Magic = 0;
	uint32 Version = 0;
	if (!Reader.ReadUInt32(Magic) || Magic != OnDemandBlobMagic)
	{
		OutError = TEXT("not an on-demand PSDB blob (bad magic)");
		return false;
	}
	if (!Reader.ReadUInt32(Version) || Version != OnDemandBlobVersion)
	{
		OutError = FString::Printf(TEXT("unsupported on-demand PSDB blob version %u (expected %u)"), Version, OnDemandBlobVersion);
		return false;
	}

	uint32 HeaderSize = 0;
	uint32 Compression = 0;
	uint8 DictionaryChunkId[sizeof(FIoChunkId)];
	if (!Reader.ReadUInt32(HeaderSize) || !Reader.ReadUInt32(Compression) || !Reader.ReadUInt64(OutHeader.RawPayloadSize) || !Reader.ReadUInt64(OutHeader.ABI)
		|| !Reader.ReadBytes(DictionaryChunkId, sizeof(DictionaryChunkId)))
	{
		OutError = TEXT("truncated header");
		return false;
	}
	if (int64(HeaderSize) < Reader.Offset + int64(sizeof(uint32)) || int64(HeaderSize) > Bytes.Num())
	{
		OutError = TEXT("invalid header size");
		return false;
	}
	// Bound variable-length header fields to HeaderSize so a corrupt length cannot read into the payload
	static constexpr uint32 MaxAdapterFamilyBytes = 256;
	FOnDemandBlobReader HeaderReader{ Bytes.Left(int64(HeaderSize)), Reader.Offset };
	TArray<uint8> Family;
	if (!HeaderReader.ReadSizedBytes(Family, MaxAdapterFamilyBytes))
	{
		OutError = TEXT("truncated or oversized adapter family in header");
		return false;
	}
	if (Compression != uint32(EOnDemandBlobCompression::None) && Compression != uint32(EOnDemandBlobCompression::Zstd))
	{
		OutError = FString::Printf(TEXT("unknown compression %u"), Compression);
		return false;
	}
	OutHeader.Compression = EOnDemandBlobCompression(Compression);
	OutHeader.DictionaryChunkId.Set(DictionaryChunkId, sizeof(DictionaryChunkId));
	if (OutHeader.DictionaryChunkId.IsValid()
		&& (OutHeader.Compression == EOnDemandBlobCompression::None || OutHeader.DictionaryChunkId.GetChunkType() != EIoChunkType::PrecompiledShaderCache))
	{
		OutError = FString::Printf(TEXT("invalid dictionary chunk id %s"), *LexToString(OutHeader.DictionaryChunkId));
		return false;
	}
	OutHeader.AdapterFamily = FString(FUTF8ToTCHAR(reinterpret_cast<const UTF8CHAR*>(Family.GetData()), Family.Num()));
	OutStoredPayload = Bytes.RightChop(HeaderSize);
	return true;
}

/**
 * Content size and dictionary presence a zstd frame header declares (RFC 8878, 3.1.1.1). ASDCore does not link zstd;
 * the frame's own size keeps a corrupt blob header from sizing the allocation, and the dictionary ID check keeps the
 * header's DictionaryChunkId consistent with the frame.
 */
static bool TryParseZstdFrameHeader(TConstArrayView64<uint8> Frame, uint64& OutSize, bool& bOutHasDictionaryId)
{
	static constexpr uint32 ZstdFrameMagic = 0xFD2FB528;
	static constexpr int64 DictionaryIdSizes[] = { 0, 1, 2, 4 };
	static constexpr int64 ContentSizeSizes[] = { 0, 2, 4, 8 };

	if (Frame.Num() < 5)
	{
		return false;
	}
	const uint8* Data = Frame.GetData();
	const uint32 Magic = uint32(Data[0]) | (uint32(Data[1]) << 8) | (uint32(Data[2]) << 16) | (uint32(Data[3]) << 24);
	if (Magic != ZstdFrameMagic)
	{
		return false;
	}
	const uint8 Descriptor = Data[4];
	const uint32 ContentSizeFlag = Descriptor >> 6;
	const bool bSingleSegment = ((Descriptor >> 5) & 1) != 0;
	const int64 DictIdBytes = DictionaryIdSizes[Descriptor & 3];
	const int64 ContentSizeBytes = (ContentSizeFlag == 0 && bSingleSegment) ? 1 : ContentSizeSizes[ContentSizeFlag];
	const int64 DictIdOffset = 5 + (bSingleSegment ? 0 : 1);
	const int64 Offset = DictIdOffset + DictIdBytes;
	if (ContentSizeBytes == 0 || Frame.Num() < Offset + ContentSizeBytes)
	{
		return false;
	}
	uint32 DictId = 0;
	for (int64 Index = 0; Index < DictIdBytes; ++Index)
	{
		DictId |= uint32(Data[DictIdOffset + Index]) << (8 * Index);
	}
	bOutHasDictionaryId = DictId != 0;

	uint64 Size = 0;
	for (int64 Index = 0; Index < ContentSizeBytes; ++Index)
	{
		Size |= uint64(Data[Offset + Index]) << (8 * Index);
	}
	// The two byte field is stored minus 256
	OutSize = ContentSizeBytes == 2 ? Size + 256 : Size;
	return true;
}

bool DecompressOnDemandBlobPayload(const FOnDemandBlobHeader& Header, TConstArrayView64<uint8> StoredPayload, TArray64<uint8>& OutPayload, FString& OutError)
{
	OutPayload.Reset();
	// Sizes come from the file, so they are bounded before anything is allocated
	if (Header.RawPayloadSize > MaxOnDemandBlobPayloadSize || StoredPayload.Num() > int64(MaxOnDemandBlobPayloadSize))
	{
		OutError = FString::Printf(TEXT("payload of %llu bytes (%lld stored) exceeds limit (%llu)"),
			Header.RawPayloadSize, StoredPayload.Num(), MaxOnDemandBlobPayloadSize);
		return false;
	}
	switch (Header.Compression)
	{
	case EOnDemandBlobCompression::None:
		if (uint64(StoredPayload.Num()) != Header.RawPayloadSize)
		{
			OutError = TEXT("stored payload size does not match the header");
			return false;
		}
		OutPayload.Append(StoredPayload.GetData(), StoredPayload.Num());
		return true;
	case EOnDemandBlobCompression::Zstd:
	{
		uint64 FrameContentSize = 0;
		bool bFrameHasDictId = false;
		if (!TryParseZstdFrameHeader(StoredPayload, FrameContentSize, bFrameHasDictId) || FrameContentSize != Header.RawPayloadSize)
		{
			OutError = TEXT("zstd frame does not declare the payload size of the header");
			return false;
		}
		if (bFrameHasDictId != Header.DictionaryChunkId.IsValid())
		{
			OutError = TEXT("zstd frame dictionary presence does not match the blob header");
			return false;
		}
		OutPayload.SetNumUninitialized(int64(Header.RawPayloadSize));
		// zstd finds the dictionary by the ID in the frame
		if (!FCompression::UncompressMemory(NAME_Zstd, OutPayload.GetData(), OutPayload.Num(), StoredPayload.GetData(), StoredPayload.Num()))
		{
			OutPayload.Reset();
			OutError = TEXT("zstd payload does not decompress (dictionary not registered?)");
			return false;
		}
		return true;
	}
	}
	OutError = TEXT("unknown compression");
	return false;
}

static FIoChunkId MakePrecompiledShaderCacheChunkId(const uint8* HashBytes)
{
	uint8 Data[12];
	FMemory::Memcpy(Data, HashBytes, 11);
	Data[11] = uint8(EIoChunkType::PrecompiledShaderCache);
	FIoChunkId ChunkId;
	ChunkId.Set(Data, sizeof(Data));
	return ChunkId;
}

FIoChunkId GetOnDemandBlobChunkId(const FIoChunkId& ShaderGroupChunkId)
{
	return MakePrecompiledShaderCacheChunkId(ShaderGroupChunkId.GetData());
}

FIoChunkId GetOnDemandDictionaryChunkId(const FIoHash& DictionaryHash)
{
	return MakePrecompiledShaderCacheChunkId(DictionaryHash.GetBytes());
}

} // namespace ASDCore
