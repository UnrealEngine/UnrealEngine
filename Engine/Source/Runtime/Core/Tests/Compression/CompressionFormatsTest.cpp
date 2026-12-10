// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "Misc/Compression.h"

#include "Async/ParallelFor.h"
#include "Compression/CompressionUtil.h"
#include "Compression/ZstdDictionary.h"
#include "Containers/Array.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Math/RandomStream.h"
#include "Misc/CString.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "TestHarness.h"
#include "Tests/WarnFilterScope.h"

#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include <atomic>
#include <iterator>

namespace UE::Compression::Tests
{
	TArray<uint8> MakeRandomData(int32 Size, int32 Seed)
	{
		FRandomStream Random(Seed);
		TArray<uint8> Data;
		Data.SetNumUninitialized(Size);
		for (uint8& Byte : Data)
		{
			Byte = static_cast<uint8>(Random.RandRange(0, 255));
		}
		return Data;
	}

	/** Returns text that compresses well, shaped like tagged property serialization. */
	TArray<uint8> MakeCompressibleData(int32 Size, int32 Seed = 17)
	{
		static const ANSICHAR* const Words[] = {"StructProperty", "/Script/CoreUObject", "Vector", "Transform", "Translation", "Rotation",
			"Scale3D", "ActorGuid", "UInt32Property", "NameProperty", "ArrayProperty"};
		FRandomStream Random(Seed);
		TArray<uint8> Data;
		Data.Reserve(Size);
		while (Data.Num() < Size)
		{
			const ANSICHAR* Word = Words[Random.RandRange(0, int32(UE_ARRAY_COUNT(Words)) - 1)];
			Data.Append(reinterpret_cast<const uint8*>(Word), FCStringAnsi::Strlen(Word));
			Data.Add(static_cast<uint8>(Random.RandRange(0, 3)));
		}
		Data.SetNum(Size);
		return Data;
	}

	/** Compresses Data, returning the compressed bytes, or nothing if compression fails. */
	TOptional<TArray<uint8>> Compress(FName Format, TConstArrayView<uint8> Data, ECompressionFlags Flags = COMPRESS_NoFlags,
		uintptr_t CompressionData = 0)
	{
		int64 Bound = 0;
		if (!FCompression::CompressMemoryBound(Format, Bound, Data.Num(), CompressionData))
		{
			return {};
		}
		TArray<uint8> Compressed;
		Compressed.SetNumUninitialized(IntCastChecked<int32>(Bound));
		int64 CompressedSize = Bound;
		if (!FCompression::CompressMemory(Format, Compressed.GetData(), CompressedSize, Data.GetData(), Data.Num(), Flags, CompressionData))
		{
			return {};
		}
		Compressed.SetNum(IntCastChecked<int32>(CompressedSize));
		return Compressed;
	}

	template <typename PointerType>
	concept CCanTakeIdOfTemporary = requires(PointerType Pointer) { UE::Compression::Zstd::GetDictionaryId(MoveTemp(Pointer)); };

	constexpr uint32 TrainedDictionaryId = UE::Compression::Zstd::FirstDictionaryId + 1;
	constexpr uint32 ConflictingDictionaryId = UE::Compression::Zstd::FirstDictionaryId + 2;
	constexpr uint32 ConcurrentDictionaryId = UE::Compression::Zstd::FirstDictionaryId + 3;
	constexpr uint32 UnregisteredDictionaryId = UE::Compression::Zstd::FirstDictionaryId + 12345;

	/** Decompresses into a buffer of UncompressedSize bytes, returning it, or nothing if decompression fails. */
	TOptional<TArray<uint8>> Uncompress(FName Format, TConstArrayView<uint8> Compressed, int32 UncompressedSize)
	{
		TArray<uint8> Uncompressed;
		Uncompressed.SetNumZeroed(UncompressedSize);
		if (!FCompression::UncompressMemory(Format, Uncompressed.GetData(), UncompressedSize, Compressed.GetData(), Compressed.Num()))
		{
			return {};
		}
		return Uncompressed;
	}

	/** Silences the zstd and FCompression logs of calls that the tests expect to fail. */
	[[nodiscard]] FWarnFilterScope FilterZstdLogs()
	{
		return FWarnFilterScope([](const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category)
		{
			return Category == TEXT("LogZstd") || Category == TEXT("LogCompression");
		});
	}
}

TEST_CASE("Core::Compression::Formats::RoundTrip", "[Core][Compression]")
{
	using namespace UE::Compression::Tests;

	const FName Format = GENERATE(from_range(std::begin(FCompression::BuiltInFormats), std::end(FCompression::BuiltInFormats)));
	const ECompressionFlags Flags = GENERATE(COMPRESS_NoFlags, COMPRESS_BiasSpeed, COMPRESS_BiasSize);
	const int32 Size = GENERATE(1, 64 * 1024 - 1, 1024 * 1024);
	const bool bRandom = GENERATE(false, true);
	INFO(Format.ToString() << " flags " << int32(Flags) << " size " << Size << (bRandom ? " random" : " compressible"));

	const TArray<uint8> Data = bRandom ? MakeRandomData(Size, 1234) : MakeCompressibleData(Size);
	const TOptional<TArray<uint8>> Compressed = Compress(Format, Data, Flags);
	REQUIRE(Compressed.IsSet());
	if (!bRandom && Size > 1024)
	{
		CHECK(Compressed->Num() < Data.Num() / 2);
	}

	const TOptional<TArray<uint8>> Uncompressed = Uncompress(Format, *Compressed, Data.Num());
	REQUIRE(Uncompressed.IsSet());
	CHECK(*Uncompressed == Data);
}

TEST_CASE("Core::Compression::Formats::Concurrent", "[Core][Compression]")
{
	using namespace UE::Compression::Tests;

	const FName Format = GENERATE(NAME_Zlib, NAME_Oodle, NAME_Zstd);
	INFO(Format.ToString());

	constexpr int32 NumTasks = 64;
	TArray<bool> Succeeded;
	Succeeded.SetNumZeroed(NumTasks);
	ParallelFor(NumTasks, [Format, &Succeeded](int32 Index)
	{
		const TArray<uint8> Data = (Index % 2) ? MakeRandomData(32 * 1024 + Index, Index) : MakeCompressibleData(256 * 1024 + Index);
		const ECompressionFlags Flags = (Index % 3 == 0) ? COMPRESS_BiasSize : COMPRESS_BiasSpeed;
		const TOptional<TArray<uint8>> Compressed = Compress(Format, Data, Flags);
		const TOptional<TArray<uint8>> Uncompressed = Compressed ? Uncompress(Format, *Compressed, Data.Num()) : TOptional<TArray<uint8>>();
		Succeeded[Index] = Uncompressed && *Uncompressed == Data;
	});
	CHECK(!Succeeded.Contains(false));
}

TEST_CASE("Core::Compression::Zstd", "[Core][Compression][Smoke]")
{
	using namespace UE::Compression::Tests;
	const FWarnFilterScope LogFilter = FilterZstdLogs();

	SECTION("Format queries")
	{
		CHECK(FCompression::IsFormatValid(NAME_Zstd));
		// A different suffix invalidates the cached zstd data.
		CHECK(FCompression::GetCompressorDDCSuffix(NAME_Zstd) == TEXT("Zstd_VER0_"));

		int64 Bound = 0;
		CHECK_FALSE(FCompression::CompressMemoryBound(NAME_Zstd, Bound, MAX_int64));
	}

	SECTION("Serializes its name in one byte")
	{
		TArray<uint8> Bytes;
		FMemoryWriter Writer(Bytes);
		FName Written = NAME_Zstd;
		FCompressionUtil::SerializeCompressorName(Writer, Written);
		CHECK(Bytes.Num() == 1);

		FMemoryReader Reader(Bytes);
		FName Read;
		FCompressionUtil::SerializeCompressorName(Reader, Read);
		CHECK(Read == NAME_Zstd);
	}

	SECTION("Empty input")
	{
		const TOptional<TArray<uint8>> Compressed = Compress(NAME_Zstd, {});
		REQUIRE(Compressed.IsSet());
		CHECK(Compressed->Num() > 0);
		const TOptional<TArray<uint8>> Uncompressed = Uncompress(NAME_Zstd, *Compressed, 0);
		REQUIRE(Uncompressed.IsSet());
		CHECK(Uncompressed->IsEmpty());
	}

	SECTION("Higher levels compress smaller")
	{
		const TArray<uint8> Data = MakeCompressibleData(1024 * 1024);
		const TOptional<TArray<uint8>> Speed = Compress(NAME_Zstd, Data, COMPRESS_BiasSpeed);
		const TOptional<TArray<uint8>> Default = Compress(NAME_Zstd, Data, COMPRESS_NoFlags);
		const TOptional<TArray<uint8>> Size = Compress(NAME_Zstd, Data, COMPRESS_BiasSize);
		REQUIRE((Speed && Default && Size));
		CHECK(Size->Num() <= Default->Num());
		CHECK(Default->Num() <= Speed->Num());
		CHECK(Size->Num() < Speed->Num());

		const TOptional<TArray<uint8>> Packaging = Compress(NAME_Zstd, Data, COMPRESS_ForPackaging);
		REQUIRE(Packaging.IsSet());
		CHECK(*Packaging == *Size);
	}

	SECTION("Decodes a frame from the reference library")
	{
		// zstd 1.5.7 at level 3 with a checksum, of the text below repeated 16 times.
		static const uint8 Frame[] = {0x28, 0xb5, 0x2f, 0xfd, 0x64, 0x70, 0x03, 0x3d, 0x02, 0x00, 0x12, 0xc4, 0x0e, 0x16, 0xa0, 0xa9, 0x0d,
			0x40, 0x96, 0x52, 0x92, 0x84, 0x8f, 0xcb, 0xed, 0x0c, 0xac, 0xeb, 0x61, 0x9b, 0x75, 0x45, 0xad, 0xff, 0x3b, 0x08, 0x26, 0x00,
			0x9a, 0x30, 0xef, 0x5b, 0x98, 0x5a, 0x74, 0x4c, 0x8b, 0x42, 0x1b, 0xe6, 0x7d, 0x2a, 0x62, 0x4f, 0x55, 0x92, 0xe1, 0x50, 0x6f,
			0x70, 0xbe, 0x90, 0xf3, 0x8e, 0x35, 0xb7, 0xae, 0x35, 0xf1, 0x64, 0xfc, 0x0b, 0x02, 0x00, 0x26, 0x28, 0xe1, 0xf3, 0x24, 0x56,
			0xa0, 0x48, 0xc6, 0x90, 0xbb};
		static const ANSICHAR Text[] = "StructProperty /Script/CoreUObject Vector Translation Rotation Scale3D ";
		TArray<uint8> Expected;
		for (int32 Repeat = 0; Repeat < 16; ++Repeat)
		{
			Expected.Append(reinterpret_cast<const uint8*>(Text), int32(UE_ARRAY_COUNT(Text)) - 1);
		}

		const TOptional<TArray<uint8>> Uncompressed = Uncompress(NAME_Zstd, Frame, Expected.Num());
		REQUIRE(Uncompressed.IsSet());
		CHECK(*Uncompressed == Expected);
	}

	SECTION("Rejects bad input")
	{
		const TArray<uint8> Data = MakeCompressibleData(100 * 1024);
		const TOptional<TArray<uint8>> Compressed = Compress(NAME_Zstd, Data);
		REQUIRE(Compressed.IsSet());

		CHECK_FALSE(Uncompress(NAME_Zstd, *Compressed, Data.Num() - 1).IsSet());
		CHECK_FALSE(Uncompress(NAME_Zstd, *Compressed, Data.Num() + 1).IsSet());
		CHECK_FALSE(Uncompress(NAME_Zstd, TConstArrayView<uint8>(*Compressed).LeftChop(1), Data.Num()).IsSet());

		TArray<uint8> Corrupt = *Compressed;
		Corrupt[0] ^= 0xFF;
		CHECK_FALSE(Uncompress(NAME_Zstd, Corrupt, Data.Num()).IsSet());

		const TArray<uint8> Random = MakeRandomData(4096, 99);
		CHECK_FALSE(Uncompress(NAME_Zstd, Random, Data.Num()).IsSet());

		TArray<uint8> TrailingByte = *Compressed;
		TrailingByte.Add(0);
		CHECK_FALSE(Uncompress(NAME_Zstd, TrailingByte, Data.Num()).IsSet());

		TArray<uint8> TwoFrames = *Compressed;
		TwoFrames.Append(*Compressed);
		CHECK_FALSE(Uncompress(NAME_Zstd, TwoFrames, Data.Num() * 2).IsSet());

		// An empty skippable frame
		TArray<uint8> SkippableFrameFirst = {0x50, 0x2a, 0x4d, 0x18, 0x00, 0x00, 0x00, 0x00};
		SkippableFrameFirst.Append(*Compressed);
		CHECK_FALSE(Uncompress(NAME_Zstd, SkippableFrameFirst, Data.Num()).IsSet());

		CHECK_FALSE(Uncompress(NAME_Zstd, {}, 0).IsSet());
	}

	SECTION("Rejects a buffer that is too small")
	{
		const TArray<uint8> Data = MakeRandomData(4096, 5);
		TArray<uint8> Compressed;
		Compressed.SetNumUninitialized(1024);
		int64 CompressedSize = Compressed.Num();
		CHECK_FALSE(FCompression::CompressMemory(NAME_Zstd, Compressed.GetData(), CompressedSize, Data.GetData(), Data.Num()));
	}

	SECTION("Treats compression data outside the dictionary ID range as no dictionary")
	{
		// FArchive passes the zlib bit window to every format. The other two values are the nearest ones outside the dictionary ID range.
		const uintptr_t CompressionData = GENERATE(uintptr_t(DEFAULT_ZLIB_BIT_WINDOW), uintptr_t(UE::Compression::Zstd::FirstDictionaryId) - 1,
			uintptr_t(UE::Compression::Zstd::LastDictionaryId) + 1);
		const TArray<uint8> Data = MakeCompressibleData(1024);
		const TOptional<TArray<uint8>> Compressed = Compress(NAME_Zstd, Data, COMPRESS_NoFlags, CompressionData);
		REQUIRE(Compressed.IsSet());
		const TOptional<TArray<uint8>> Uncompressed = Uncompress(NAME_Zstd, *Compressed, Data.Num());
		REQUIRE(Uncompressed.IsSet());
		CHECK(*Uncompressed == Data);
	}

	SECTION("Archive round trip")
	{
		TArray<uint8> Data = MakeCompressibleData(300 * 1024);
		TArray<uint8> Bytes;
		{
			FMemoryWriter Writer(Bytes, /*bIsPersistent*/ true);
			Writer.SerializeCompressedNew(Data.GetData(), Data.Num(), NAME_Zstd, NAME_Zlib);
			CHECK_FALSE(Writer.IsError());
		}
		TArray<uint8> Loaded;
		Loaded.SetNumZeroed(Data.Num());
		FMemoryReader Reader(Bytes, /*bIsPersistent*/ true);
		Reader.SerializeCompressedNew(Loaded.GetData(), Loaded.Num(), NAME_Zstd, NAME_Zlib);
		CHECK_FALSE(Reader.IsError());
		CHECK(Loaded == Data);
	}

	SECTION("Rejects an unregistered dictionary")
	{
		const TArray<uint8> Data = MakeCompressibleData(1024);
		CHECK_FALSE(Compress(NAME_Zstd, Data, COMPRESS_NoFlags, UnregisteredDictionaryId).IsSet());
	}

	SECTION("Compresses only when worth decompressing")
	{
		const TArray<uint8> Random = MakeRandomData(256 * 1024, 7);
		const TArray<uint8> Text = MakeCompressibleData(256 * 1024);
		for (const TArray<uint8>* Data : {&Random, &Text})
		{
			int64 Bound = 0;
			REQUIRE(FCompression::CompressMemoryBound(NAME_Zstd, Bound, Data->Num()));
			TArray<uint8> Compressed;
			Compressed.SetNumUninitialized(IntCastChecked<int32>(Bound));
			int64 CompressedSize = Bound;
			bool bWasCompressed = false;
			REQUIRE(FCompression::CompressMemoryIfWorthDecompressing(NAME_Zstd, bWasCompressed, 1024, 5, Compressed.GetData(), CompressedSize,
				Data->GetData(), Data->Num()));
			CHECK(bWasCompressed == (Data == &Text));
		}
	}
}

TEST_CASE("Core::Compression::Zstd::Dictionaries", "[Core][Compression]")
{
	using namespace UE::Compression::Tests;
	using namespace UE::Compression::Zstd;
	const FWarnFilterScope LogFilter = FilterZstdLogs();

	SECTION("Rejects data that is not a dictionary")
	{
		const TSharedPtr<const FRegisteredDictionary> Registration = RegisterDictionary(MakeRandomData(4096, 8));
		CHECK_FALSE(Registration.IsValid());
		CHECK(GetDictionaryId(Registration) == 0);

		// A temporary pointer's dictionary is unregistered when the expression ends, so its ID can't be taken.
		static_assert(!CCanTakeIdOfTemporary<TSharedPtr<const FRegisteredDictionary>>);
	}

#if WITH_ZSTD_DICTIONARY_TRAINING
	// The same samples and ID train the same dictionary. NumShortSamples adds leading samples of under 8 bytes, which TrainDictionary() skips.
	const auto TrainOn = [](int32 FirstSeed, uint32 Id, int32 NumShortSamples = 0)
	{
		TArray<TArray<uint8>> Samples;
		for (int32 Index = 0; Index < NumShortSamples; ++Index)
		{
			Samples.Add(MakeCompressibleData(Index % 8, Index));
		}
		for (int32 Seed = FirstSeed; Seed < FirstSeed + 300; ++Seed)
		{
			Samples.Add(MakeCompressibleData(512, Seed));
		}
		const TArray<TConstArrayView<uint8>> Views(Samples);
		return TrainDictionary(Views, 4096, Id);
	};

	SECTION("Trained dictionary")
	{
		const TArray<uint8> Dictionary = TrainOn(1000, TrainedDictionaryId);
		REQUIRE(!Dictionary.IsEmpty());
		CHECK(Dictionary.Num() <= 4096);
		const TSharedPtr<const FRegisteredDictionary> Registration = RegisterDictionary(Dictionary);
		REQUIRE(Registration.IsValid());
		CHECK(GetDictionaryId(Registration) == TrainedDictionaryId);
		CHECK(IsDictionaryRegistered(TrainedDictionaryId));

		const TArray<uint8> Data = MakeCompressibleData(512, 5);
		const ECompressionFlags Flags = GENERATE(COMPRESS_BiasSpeed, COMPRESS_NoFlags, COMPRESS_BiasSize);
		const TOptional<TArray<uint8>> Plain = Compress(NAME_Zstd, Data, Flags);
		const TOptional<TArray<uint8>> WithDictionary = Compress(NAME_Zstd, Data, Flags, TrainedDictionaryId);
		REQUIRE((Plain && WithDictionary));
		CHECK(WithDictionary->Num() < Plain->Num());
		const TOptional<TArray<uint8>> Uncompressed = Uncompress(NAME_Zstd, *WithDictionary, Data.Num());
		REQUIRE(Uncompressed.IsSet());
		CHECK(*Uncompressed == Data);

		// A frame compressed with a dictionary ends in a checksum, which the frame header's descriptor byte flags.
		constexpr uint8 ChecksumFlag = 0x04;
		CHECK(((*WithDictionary)[4] & ChecksumFlag) != 0);
		CHECK(((*Plain)[4] & ChecksumFlag) == 0);
		TArray<uint8> WrongChecksum = *WithDictionary;
		WrongChecksum.Last() ^= 0xFF;
		CHECK_FALSE(Uncompress(NAME_Zstd, WrongChecksum, Data.Num()).IsSet());
	}

	SECTION("Unregisters a dictionary with its last registration")
	{
		const TArray<uint8> Dictionary = TrainOn(1000, TrainedDictionaryId);
		TSharedPtr<const FRegisteredDictionary> First = RegisterDictionary(Dictionary);
		TSharedPtr<const FRegisteredDictionary> Second = RegisterDictionary(Dictionary);
		REQUIRE((First.IsValid() && Second.IsValid()));

		const TArray<uint8> Data = MakeCompressibleData(512, 5);
		const TOptional<TArray<uint8>> Compressed = Compress(NAME_Zstd, Data, COMPRESS_BiasSpeed, TrainedDictionaryId);
		REQUIRE(Compressed.IsSet());

		First.Reset();
		CHECK(IsDictionaryRegistered(TrainedDictionaryId));
		CHECK(Uncompress(NAME_Zstd, *Compressed, Data.Num()).IsSet());

		Second.Reset();
		CHECK_FALSE(IsDictionaryRegistered(TrainedDictionaryId));
		CHECK_FALSE(Compress(NAME_Zstd, Data, COMPRESS_BiasSpeed, TrainedDictionaryId).IsSet());
		CHECK_FALSE(Uncompress(NAME_Zstd, *Compressed, Data.Num()).IsSet());

		// Other bytes can now register under the ID, and data that was compressed with the earlier bytes fails to decompress.
		const TSharedPtr<const FRegisteredDictionary> Other = RegisterDictionary(TrainOn(2000, TrainedDictionaryId));
		REQUIRE(Other.IsValid());
		CHECK_FALSE(Uncompress(NAME_Zstd, *Compressed, Data.Num()).IsSet());
	}

	SECTION("Skips samples that are too short to train on")
	{
		// zstd trains on the first three quarters of its samples, which here are the short ones. Skipping them leaves two samples, which are
		// too few to train on.
		const TArray<uint8> Long = MakeCompressibleData(1024, 9);
		const TConstArrayView<uint8> Short = MakeArrayView(Long.GetData(), 1);
		const TConstArrayView<uint8> TooFew[] = {Short, Short, Short, Short, Short, Short, Long, Long};
		CHECK(TrainDictionary(TooFew, 4096, TrainedDictionaryId).IsEmpty());

		const TArray<uint8> Dictionary = TrainOn(1000, TrainedDictionaryId, 16);
		REQUIRE(!Dictionary.IsEmpty());
		CHECK(Dictionary == TrainOn(1000, TrainedDictionaryId));
	}

	SECTION("Reuses the kept context after a failure and after a dictionary")
	{
		const TArray<uint8> Data = MakeCompressibleData(4096, 21);
		const TOptional<TArray<uint8>> Expected = Compress(NAME_Zstd, Data, COMPRESS_BiasSpeed);
		REQUIRE(Expected.IsSet());

		{
			const TSharedPtr<const FRegisteredDictionary> Registration = RegisterDictionary(TrainOn(1000, TrainedDictionaryId));
			REQUIRE(Registration.IsValid());

			// A buffer that is too small makes the compression fail with the dictionary referenced. The next call uses no dictionary.
			TArray<uint8> TooSmall;
			TooSmall.SetNumUninitialized(16);
			int64 CompressedSize = TooSmall.Num();
			CHECK_FALSE(FCompression::CompressMemory(NAME_Zstd, TooSmall.GetData(), CompressedSize, Data.GetData(), Data.Num(), COMPRESS_BiasSpeed,
				TrainedDictionaryId));
			const TOptional<TArray<uint8>> AfterFailure = Compress(NAME_Zstd, Data, COMPRESS_BiasSpeed);
			REQUIRE(AfterFailure.IsSet());
			CHECK(*AfterFailure == *Expected);

			// For an input of this size, zstd copies the dictionary's tables into the context.
			const TArray<uint8> Large = MakeCompressibleData(64 * 1024, 22);
			const TOptional<TArray<uint8>> WithDictionary = Compress(NAME_Zstd, Large, COMPRESS_BiasSpeed, TrainedDictionaryId);
			REQUIRE(WithDictionary.IsSet());
			const TOptional<TArray<uint8>> Uncompressed = Uncompress(NAME_Zstd, *WithDictionary, Large.Num());
			REQUIRE(Uncompressed.IsSet());
			CHECK(*Uncompressed == Large);
		}

		// The dictionary is unregistered. The context that used it last compresses as a new context does.
		REQUIRE(Compress(NAME_Zstd, MakeCompressibleData(1024 * 1024, 23), COMPRESS_BiasSpeed).IsSet());
		const TOptional<TArray<uint8>> Again = Compress(NAME_Zstd, Data, COMPRESS_BiasSpeed);
		REQUIRE(Again.IsSet());
		CHECK(*Again == *Expected);
	}

	SECTION("Rejects dictionaries it can't register")
	{
		CHECK(TrainDictionary({}, 4096, FirstDictionaryId).IsEmpty());
		CHECK(TrainOn(3000, 5).IsEmpty());

		const TArray<uint8> First = TrainOn(4000, ConflictingDictionaryId);
		const TArray<uint8> Second = TrainOn(5000, ConflictingDictionaryId);
		REQUIRE((!First.IsEmpty() && !Second.IsEmpty() && First != Second));
		const TSharedPtr<const FRegisteredDictionary> Registration = RegisterDictionary(First);
		REQUIRE(Registration.IsValid());
		CHECK_FALSE(RegisterDictionary(Second).IsValid());

		// A dictionary's ID follows its 4-byte magic number, low byte first. 5 is one of the IDs zstd reserves.
		TArray<uint8> ReservedId = First;
		ReservedId[4] = 5;
		ReservedId[5] = ReservedId[6] = ReservedId[7] = 0;
		CHECK_FALSE(RegisterDictionary(ReservedId).IsValid());
	}

	SECTION("Derives an ID from the content when given none")
	{
		const TArray<uint8> Dictionary = TrainOn(7000, 0);
		REQUIRE(!Dictionary.IsEmpty());
		const TSharedPtr<const FRegisteredDictionary> Registration = RegisterDictionary(Dictionary);
		REQUIRE(Registration.IsValid());
		CHECK(IsValidDictionaryId(GetDictionaryId(Registration)));
		CHECK(TrainOn(7000, 0) == Dictionary);

		const TArray<uint8> OtherDictionary = TrainOn(8000, 0);
		REQUIRE(!OtherDictionary.IsEmpty());
		const TSharedPtr<const FRegisteredDictionary> OtherRegistration = RegisterDictionary(OtherDictionary);
		REQUIRE(OtherRegistration.IsValid());
		CHECK(GetDictionaryId(OtherRegistration) != GetDictionaryId(Registration));
	}

	SECTION("Trains on several threads")
	{
		const TArray<uint8> Expected = TrainOn(7000, TrainedDictionaryId);
		REQUIRE(!Expected.IsEmpty());

		constexpr int32 NumTasks = 8;
		TArray<bool> Succeeded;
		Succeeded.SetNumZeroed(NumTasks);
		ParallelFor(NumTasks, [&TrainOn, &Expected, &Succeeded](int32 Index)
		{
			Succeeded[Index] = TrainOn(7000, TrainedDictionaryId) == Expected;
		});
		CHECK(!Succeeded.Contains(false));
	}

	SECTION("Compresses with a dictionary on several threads")
	{
		const TSharedPtr<const FRegisteredDictionary> Registration = RegisterDictionary(TrainOn(6000, ConcurrentDictionaryId));
		REQUIRE(Registration.IsValid());

		constexpr int32 NumTasks = 64;
		TArray<bool> Succeeded;
		Succeeded.SetNumZeroed(NumTasks);
		ParallelFor(NumTasks, [&Succeeded](int32 Index)
		{
			const TArray<uint8> Data = MakeCompressibleData(512 + Index, Index);
			const ECompressionFlags Flags = (Index % 2) ? COMPRESS_BiasSpeed : COMPRESS_NoFlags;
			const TOptional<TArray<uint8>> Compressed = Compress(NAME_Zstd, Data, Flags, ConcurrentDictionaryId);
			const TOptional<TArray<uint8>> Uncompressed = Compressed ? Uncompress(NAME_Zstd, *Compressed, Data.Num()) : TOptional<TArray<uint8>>();
			Succeeded[Index] = Uncompressed && *Uncompressed == Data;
		});
		CHECK(!Succeeded.Contains(false));
	}

	SECTION("Registers and unregisters on several threads")
	{
		const TArray<uint8> Dictionary = TrainOn(6000, ConcurrentDictionaryId);
		REQUIRE(!Dictionary.IsEmpty());

		constexpr int32 NumTasks = 64;
		TArray<bool> Succeeded;
		Succeeded.SetNumZeroed(NumTasks);
		ParallelFor(NumTasks, [&Dictionary, &Succeeded](int32 Index)
		{
			// Each task holds a registration for as long as it uses the dictionary.
			const TSharedPtr<const FRegisteredDictionary> Registration = RegisterDictionary(Dictionary);
			const TArray<uint8> Data = MakeCompressibleData(512 + Index, Index);
			const TOptional<TArray<uint8>> Compressed = Registration.IsValid()
				? Compress(NAME_Zstd, Data, COMPRESS_BiasSpeed, ConcurrentDictionaryId) : TOptional<TArray<uint8>>();
			const TOptional<TArray<uint8>> Uncompressed = Compressed ? Uncompress(NAME_Zstd, *Compressed, Data.Num()) : TOptional<TArray<uint8>>();
			Succeeded[Index] = Uncompressed && *Uncompressed == Data;
		});
		CHECK(!Succeeded.Contains(false));
		CHECK_FALSE(IsDictionaryRegistered(ConcurrentDictionaryId));
	}

	SECTION("Unregisters a dictionary that other threads are using")
	{
		TSharedPtr<const FRegisteredDictionary> Registration = RegisterDictionary(TrainOn(6000, ConcurrentDictionaryId));
		REQUIRE(Registration.IsValid());

		// The last task drops the registration once every other task has finished its first round. The other tasks compress until that
		// fails, or for MaxRounds when no task runs beside them.
		constexpr int32 NumTasks = 8;
		constexpr int32 MaxRounds = 2000;
		std::atomic<int32> NumFirstRounds{0};
		std::atomic<int32> NumCompressed{0};
		std::atomic<bool> bCorrupted{false};
		ParallelFor(NumTasks, [&Registration, &NumFirstRounds, &NumCompressed, &bCorrupted](int32 Index)
		{
			if (Index == NumTasks - 1)
			{
				while (NumFirstRounds < NumTasks - 1)
				{
					FPlatformProcess::YieldThread();
				}
				Registration.Reset();
				return;
			}

			const TArray<uint8> Data = MakeCompressibleData(512 + Index, Index);
			for (int32 Round = 0; Round < MaxRounds; ++Round)
			{
				const TOptional<TArray<uint8>> Compressed = Compress(NAME_Zstd, Data, COMPRESS_BiasSpeed, ConcurrentDictionaryId);
				const TOptional<TArray<uint8>> Uncompressed = Compressed ? Uncompress(NAME_Zstd, *Compressed, Data.Num())
					: TOptional<TArray<uint8>>();
				if (Uncompressed && *Uncompressed != Data)
				{
					bCorrupted = true;
				}
				if (Round == 0)
				{
					NumCompressed += Compressed ? 1 : 0;
					++NumFirstRounds;
				}
				if (!Compressed)
				{
					break;
				}
			}
		});
		CHECK(NumCompressed == NumTasks - 1);
		CHECK_FALSE(bCorrupted);
		CHECK_FALSE(IsDictionaryRegistered(ConcurrentDictionaryId));
	}
#endif // WITH_ZSTD_DICTIONARY_TRAINING

	SECTION("Rejects data that needs an unregistered dictionary")
	{
		// The reference library's compression of "StructProperty Vector Rotation NameProperty ArrayProperty" with dictionary 99999.
		static const uint8 Frame[] = {0x28, 0xb5, 0x2f, 0xfd, 0x23, 0x9f, 0x86, 0x01, 0x00, 0x39, 0x65, 0x00, 0x00, 0x00, 0x04, 0x7c, 0x00,
			0x12, 0x88, 0x15, 0x25, 0x8d, 0x9a, 0xc8, 0x07};
		REQUIRE_FALSE(IsDictionaryRegistered(99999));
		CHECK_FALSE(Uncompress(NAME_Zstd, Frame, 57).IsSet());
	}
}

TEST_CASE("Core::Compression::Zstd::LargeMemory", "[.][Core][Compression][LargeMemory][Slow]")
{
	using namespace UE::Compression::Tests;

	// Larger than any 32-bit size. The test holds three buffers of about this size, 12 GiB in all.
	const int64 Size = (int64(1) << 32) + 4096;
	TArray64<uint8> Data;
	Data.SetNumZeroed(Size);
	for (int64 Index = 0; Index < Size; Index += 4093)
	{
		Data[Index] = static_cast<uint8>(Index);
	}

	int64 Bound = 0;
	REQUIRE(FCompression::CompressMemoryBound(NAME_Zstd, Bound, Size));
	TArray64<uint8> Compressed;
	Compressed.SetNumUninitialized(Bound);
	int64 CompressedSize = Bound;
	REQUIRE(FCompression::CompressMemory(NAME_Zstd, Compressed.GetData(), CompressedSize, Data.GetData(), Size, COMPRESS_BiasSpeed));

	TArray64<uint8> Uncompressed;
	Uncompressed.SetNumUninitialized(Size);
	REQUIRE(FCompression::UncompressMemory(NAME_Zstd, Uncompressed.GetData(), Size, Compressed.GetData(), CompressedSize));
	CHECK(Uncompressed == Data);
}

TEST_CASE("Core::Compression::Formats::Benchmark", "[.][Core][Compression][Perf][Slow]")
{
	using namespace UE::Compression::Tests;

	const TArray<uint8> Data = MakeCompressibleData(64 * 1024 * 1024);
	for (FName Format : {NAME_Zlib, NAME_LZ4, NAME_Oodle, NAME_Zstd})
	{
		for (ECompressionFlags Flags : {COMPRESS_BiasSpeed, COMPRESS_NoFlags})
		{
			const double CompressStart = FPlatformTime::Seconds();
			const TOptional<TArray<uint8>> Compressed = Compress(Format, Data, Flags);
			const double CompressSeconds = FPlatformTime::Seconds() - CompressStart;
			REQUIRE(Compressed.IsSet());

			const double UncompressStart = FPlatformTime::Seconds();
			const TOptional<TArray<uint8>> Uncompressed = Uncompress(Format, *Compressed, Data.Num());
			const double UncompressSeconds = FPlatformTime::Seconds() - UncompressStart;
			REQUIRE(Uncompressed.IsSet());

			const double MegaBytes = Data.Num() / (1024.0 * 1024.0);
			WARN(Format.ToString() << (Flags == COMPRESS_BiasSpeed ? " speed" : " default") << ": ratio "
				<< double(Data.Num()) / Compressed->Num() << ", compress " << MegaBytes / CompressSeconds << " MiB/s, decompress "
				<< MegaBytes / UncompressSeconds << " MiB/s");
		}
	}
}

#endif // WITH_LOW_LEVEL_TESTS
