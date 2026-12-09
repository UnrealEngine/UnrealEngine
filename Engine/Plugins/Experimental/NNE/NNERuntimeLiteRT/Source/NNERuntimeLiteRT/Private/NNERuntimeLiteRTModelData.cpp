// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NNERuntimeLiteRTModelData.h"

#include "CoreMinimal.h"
#include "Containers/StringConv.h"
#include "Serialization/Archive.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

namespace UE::NNERuntimeLiteRT::Private
{
	namespace ModelDataDetail
	{
		// .tflite FlatBuffer: bytes 4-7 are the "TFL3" file identifier (TF Lite schema v3).
		constexpr int64 IdentifierOffset = 4;
		constexpr int64 IdentifierSize = 4;
		constexpr int64 MinPayloadSize = IdentifierOffset + IdentifierSize;
		constexpr uint8 TFL3Identifier[IdentifierSize] = { 'T', 'F', 'L', '3' };

		bool HasTFL3(TConstArrayView64<uint8> Payload)
		{
			return Payload.Num() >= MinPayloadSize
				&& FGenericPlatformMemory::Memcmp(&Payload[IdentifierOffset], TFL3Identifier, IdentifierSize) == 0;
		}

		void WriteSizedBytes(FMemoryWriter64& Ar, TConstArrayView64<uint8> Bytes)
		{
			int64 Size = Bytes.Num();
			Ar << Size;
			Ar.Serialize(const_cast<uint8*>(Bytes.GetData()), Bytes.Num());
		}

		// OutView aliases Data; the reader is left positioned after the section.
		bool ReadSizedView(FMemoryReaderView& Reader, TConstArrayView64<uint8> Data, TConstArrayView64<uint8>& OutView)
		{
			int64 Size = 0;
			Reader << Size;
			const int64 Offset = Reader.Tell();
			if (Reader.IsError() || Size < 0 || Size > Data.Num() - Offset)
			{
				return false;
			}
			OutView = Data.Slice(Offset, Size);
			Reader.Seek(Offset + Size);
			return true;
		}
	}

	FArchive& operator<<(FArchive& Ar, FAotVariantManifest& Manifest)
	{
		Ar << Manifest.VendorManufacturer;
		Ar << Manifest.SocModel;
		Ar << Manifest.TargetPlatform;
		Ar << Manifest.TargetAbi;
		Ar << Manifest.CompilerVersion;
		Ar << Manifest.CompilerPluginVersion;
		Ar << Manifest.RuntimeCompatibilityVersion;
		Ar << Manifest.SourceTfliteHash;
		Ar << Manifest.CompileOptionsHash;
		Ar << Manifest.PayloadHash;
		return Ar;
	}

	FSHAHash HashModelBytes(TConstArrayView64<uint8> Bytes)
	{
		FSHAHash Hash;
		FSHA1::HashBuffer(Bytes.GetData(), static_cast<uint64>(Bytes.Num()), Hash.Hash);
		return Hash;
	}

	FSHAHash HashCompileOptions(const FString& VendorManufacturer, const FString& CanonicalSocModel)
	{
		// Canonical digest of everything that shapes the compile request; fields are length-prefixed
		// so no two field combinations produce the same byte stream. Today the wrapper compiles with
		// LiteRT default options; when configurable options arrive they must be folded in here, and
		// any change to this encoding requires a FormatVersion bump so cooked data re-cooks instead
		// of mismatching at runtime.
		FSHA1 Sha1;
		const auto HashField = [&Sha1](const FString& Value)
		{
			const auto Utf8 = StringCast<UTF8CHAR>(*Value);
			const uint32 Length = static_cast<uint32>(Utf8.Length());   // little-endian on every supported platform
			Sha1.Update(reinterpret_cast<const uint8*>(&Length), sizeof(Length));
			Sha1.Update(reinterpret_cast<const uint8*>(Utf8.Get()), Length);
		};
		HashField(VendorManufacturer);
		HashField(CanonicalSocModel);
		HashField(TEXT("options=default"));

		Sha1.Final();
		FSHAHash Hash;
		Sha1.GetHash(Hash.Hash);
		return Hash;
	}

	bool FModelData::IsTflite(TConstArrayView64<uint8> Payload)
	{
		return ModelDataDetail::HasTFL3(Payload);
	}

	bool FModelData::Store(TArray64<uint8>& OutData) const
	{
		using namespace ModelDataDetail;

		if (!HasTFL3(FileData) || static_cast<uint32>(AotVariants.Num()) > MaxAotVariants)
		{
			return false;
		}

		for (int32 Index = 0; Index < AotVariants.Num(); ++Index)
		{
			const FAotVariantManifest& Manifest = AotVariants[Index].Manifest;
			if (!HasTFL3(AotVariants[Index].Bytes))
			{
				return false;
			}
			for (int32 Earlier = 0; Earlier < Index; ++Earlier)
			{
				if (AotVariants[Earlier].Manifest.SocModel.Equals(Manifest.SocModel, ESearchCase::CaseSensitive))
				{
					return false;
				}
			}
		}

		TArray64<uint8> Scratch;
		FMemoryWriter64 Writer(Scratch, /*bIsPersistent =*/ true);

		uint32 Magic = FormatMagic;
		int32 Version = FormatVersion;
		Writer << Magic;
		Writer << Version;

		bool RequireAot = bRequireAot;
		Writer << RequireAot;

		WriteSizedBytes(Writer, FileData);

		uint32 NumVariants = static_cast<uint32>(AotVariants.Num());
		Writer << NumVariants;
		for (const FAotVariant& Variant : AotVariants)
		{
			FAotVariantManifest Manifest = Variant.Manifest;   // FArchive operators take non-const references
			Writer << Manifest;
			WriteSizedBytes(Writer, Variant.Bytes);
		}

		if (Writer.IsError())
		{
			return false;
		}
		OutData = MoveTemp(Scratch);
		return true;
	}

	bool FModelData::Load(TConstArrayView64<uint8> Data)
	{
		using namespace ModelDataDetail;

		FileData = TConstArrayView64<uint8>();
		AotVariants.Reset();
		bRequireAot = false;

		FMemoryReaderView Reader(Data, /*bIsPersistent =*/ true);
		uint32 Magic = 0;
		int32 Version = 0;
		Reader << Magic;
		Reader << Version;
		if (Reader.IsError() || Magic != FormatMagic || Version != FormatVersion)
		{
			return false;
		}

		bool ParsedRequireAot = false;
		Reader << ParsedRequireAot;
		if (Reader.IsError())
		{
			return false;
		}

		// Body: [i64 plainSize][plain][u32 numVariants]{ [manifest][i64 aotSize][aot] }.
		TConstArrayView64<uint8> ParsedFileData;
		if (!ReadSizedView(Reader, Data, ParsedFileData) || !HasTFL3(ParsedFileData))
		{
			return false;
		}

		uint32 NumVariants = 0;
		Reader << NumVariants;
		if (Reader.IsError() || NumVariants > MaxAotVariants)
		{
			return false;
		}

		TArray<FAotVariant> ParsedVariants;
		ParsedVariants.Reserve(NumVariants);
		for (uint32 i = 0; i < NumVariants; ++i)
		{
			// The manifest's SocModel is the variant's match key.
			FAotVariantManifest Manifest;
			Reader << Manifest;
			if (Reader.IsError())
			{
				return false;
			}

			TConstArrayView64<uint8> AotBytes;
			if (!ReadSizedView(Reader, Data, AotBytes) || !HasTFL3(AotBytes))
			{
				return false;
			}
			ParsedVariants.Add(FAotVariant{ MoveTemp(Manifest), AotBytes });
		}

		// The exact blob and nothing more: trailing bytes are not a valid encoding.
		if (Reader.IsError() || Reader.Tell() != Data.Num())
		{
			return false;
		}

		FileData = ParsedFileData;
		AotVariants = MoveTemp(ParsedVariants);
		bRequireAot = ParsedRequireAot;
		return true;
	}

	bool FModelData::IsCompatible(TConstArrayView64<uint8> Data)
	{
		using namespace ModelDataDetail;

		FMemoryReaderView Reader(Data, /*bIsPersistent =*/ true);
		uint32 Magic = 0;
		int32 Version = 0;
		Reader << Magic;
		Reader << Version;
		if (Reader.IsError() || Magic != FormatMagic || Version != FormatVersion)
		{
			return false;
		}

		bool RequireAot = false;
		Reader << RequireAot;
		if (Reader.IsError())
		{
			return false;
		}

		// Validate the plain payload's TFL3 (cheap; full parse happens in Load).
		TConstArrayView64<uint8> PlainData;
		return ReadSizedView(Reader, Data, PlainData) && HasTFL3(PlainData);
	}
}
