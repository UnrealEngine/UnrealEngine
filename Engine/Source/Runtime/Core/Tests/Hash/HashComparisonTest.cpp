// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/StringConv.h"
#include "Containers/UnrealString.h"
#include "Hash/Blake3.h"
#include "Hash/BuzHash.h"
#include "Hash/CityHash.h"
#include "Hash/SipHash.h"
#include "Hash/xxhash.h"
#include "HAL/UnrealMemory.h"
#include "Logging/LogMacros.h"
#include "Math/RandomStream.h"
#include "Misc/Crc.h"
#include "Misc/Fnv.h"
#include "Misc/SecureHash.h"
#include "Misc/StringBuilder.h"
#include "Templates/TypeHash.h"
#include "Tests/Benchmark.h"
#include "Tests/TestHarnessAdapter.h"

// Compares the engine's hash functions on distribution, avalanche and performance, logging tables
// for eyeballing. The Distribution / Avalanche / Int128 tests also carry regression guards on the
// container mixers (GetTypeHash / PointerHash / HashCombineFast) and run by default. The verbose
// Performance benchmark stays hidden ("[.]") because it is slow and purely informational.
//
// Scope notes (so the numbers are not over-read):
//  - TSet/TMap index a bucket as (GetTypeHash(key) & (HashSize-1)): a 32-bit hash, masked to its low
//    bits, with NO extra mixing/folding (see Containers/SparseSet.h, KeyHash & (HashSize-1)). So
//    low-bit quality of the 32-bit hash is exactly what governs bucket spread - which is why these
//    tests look at the low bits only. The guarded container mixers here (GetTypeHash / PointerHash /
//    HashCombineFast) are 32-bit, zero-extended into the uint64 adapter, so masking the adapter's
//    low bits matches the container exactly. The wider reference hashers (XXH64, City64, crypto, ...)
//    are reduced to a uint64 for comparison only - a real container would first run them through
//    GetTypeHash down to 32 bits, so their rows are NOT "what TSet does", just relative quality.
//  - Mean-flip ~0.5 is necessary but not sufficient for good avalanche; MaxBitBias is the stronger
//    signal and is what the avalanche guard asserts on.

DEFINE_LOG_CATEGORY_STATIC(LogHashComparison, Log, All);

namespace UE::HashComparison
{

// Adapter that reduces every hash function to a single uniform signature: an arbitrary byte
// buffer mapped to 64 bits. Hashes wider than 64 bits are truncated to their first 8 bytes,
// which is sufficient for a relative comparison of hash-table style behaviour.
struct FHasher
{
	const TCHAR* Name;
	bool bCryptographic;
	int32 OutBits;        // natural output width (32 or 64); avalanche is measured over these bits only
	uint64 (*Hash64)(const void* Data, uint64 Size);
};

// Copy the first 8 bytes of a wide hash into a uint64 (canonical order does not matter here,
// we only need a stable reduction for collision and distribution counting).
static uint64 TruncateBytesToU64(const uint8* Bytes)
{
	uint64 Result = 0;
	FMemory::Memcpy(&Result, Bytes, sizeof(Result));
	return Result;
}

static uint64 Hash_Crc32 (const void* Data, uint64 Size) { return FCrc::MemCrc32(Data, static_cast<int32>(Size), 0); }
static uint64 Hash_Fnv32 (const void* Data, uint64 Size) { return FFnv::MemFnv32(Data, static_cast<int32>(Size)); }
static uint64 Hash_Fnv64 (const void* Data, uint64 Size) { return FFnv::MemFnv64(Data, static_cast<int32>(Size)); }
static uint64 Hash_City32(const void* Data, uint64 Size) { return CityHash32(Data, Size); }
static uint64 Hash_City64(const void* Data, uint64 Size) { return CityHash64(Data, Size); }
static uint64 Hash_Xxh64 (const void* Data, uint64 Size) { return FXxHash64::HashBuffer(Data, Size).Hash; }
static uint64 Hash_Xxh128(const void* Data, uint64 Size) { return FXxHash128::HashBuffer(Data, Size).HashLow; }

static constexpr UE::FSipHashKey GSipHashKey{ 0xb7cd8b10664a7743ull, 0xdfd8c0a3cd18fc18ull };
static uint64 Hash_SipHash13(const void* Data, uint64 Size) { return UE::SipHash13(GSipHashKey, Data, Size); }
static uint64 Hash_SipHash24(const void* Data, uint64 Size) { return UE::SipHash24(GSipHashKey, Data, Size); }

static uint64 Hash_Buz(const void* Data, uint64 Size)
{
	FBuzHash Buz;
	Buz.Add(static_cast<const uint8*>(Data), Size);
	return Buz.Get();
}

static uint64 Hash_Blake3(const void* Data, uint64 Size)
{
	return TruncateBytesToU64(FBlake3::HashBuffer(Data, Size).GetBytes());
}

static uint64 Hash_Sha1(const void* Data, uint64 Size)
{
	return TruncateBytesToU64(FSHA1::HashBuffer(Data, Size).Hash);
}

static uint64 Hash_Md5(const void* Data, uint64 Size)
{
	FMD5 Md5;
	Md5.Update(static_cast<const uint8*>(Data), Size);
	uint8 Digest[16];
	Md5.Final(Digest);
	return TruncateBytesToU64(Digest);
}

// GetTypeHash is what TSet/TMap actually use. For the scalar sizes (4 and 8 bytes) this is the
// exact path a TSet<uint32>/TSet<uint64> takes - note GetTypeHash(uint32) is the identity, which
// is why weak integer distributions matter for the engine's containers. Other sizes use the
// engine's GetArrayHash over the bytes.
static uint64 Hash_GetTypeHash(const void* Data, uint64 Size)
{
	if (Size == 4)
	{
		uint32 Value;
		FMemory::Memcpy(&Value, Data, sizeof(Value));
		return GetTypeHash(Value);
	}
	if (Size == 8)
	{
		uint64 Value;
		FMemory::Memcpy(&Value, Data, sizeof(Value));
		return GetTypeHash(Value);
	}
	return GetArrayHash(static_cast<const uint8*>(Data), Size);
}

// PointerHash is what TSet<T*>/TMap<T*, ...> use for pointer keys. The key bytes are interpreted as
// a pointer value (not the address of our buffer), matching how a container hashes a stored pointer.
// Most meaningful on the PointerLike corpus, where it should crush GetTypeHash(uint64)'s clustering.
static uint64 Hash_PointerHash(const void* Data, uint64 Size)
{
	UPTRINT Value = 0;
	const uint64 CopySize = Size < sizeof(Value) ? Size : sizeof(Value);
	FMemory::Memcpy(&Value, Data, CopySize);
	return PointerHash(reinterpret_cast<const void*>(Value));
}

// Disambiguating wrappers: HashCombine/HashCombineFast are variadic templates, so take their
// two-argument form through a plain function pointer.
static uint32 CombineCanonical(uint32 A, uint32 B) { return HashCombine(A, B); }
static uint32 CombineFast(uint32 A, uint32 B)      { return HashCombineFast(A, B); }

// Fold a buffer through a hash-combiner, 32 bits at a time, using the given 2-arg combiner so we can
// compare HashCombine vs HashCombineFast head to head. (Note: the engine's GetArrayHash folds with
// HashMixStep and finalizes once at the end rather than calling a 2-arg combiner per element.)
static uint64 FoldCombine(const void* Data, uint64 Size, uint32 (*Combine)(uint32, uint32))
{
	const uint8* Bytes = static_cast<const uint8*>(Data);
	uint64 Remaining = Size;
	uint32 Hash = 0;
	while (Remaining >= 4)
	{
		uint32 Word;
		FMemory::Memcpy(&Word, Bytes, sizeof(Word));
		Hash = Combine(Hash, Word);
		Bytes += 4;
		Remaining -= 4;
	}
	if (Remaining > 0)
	{
		uint32 Tail = 0;
		FMemory::Memcpy(&Tail, Bytes, Remaining);
		Hash = Combine(Hash, Tail);
	}
	return Hash;
}

static uint64 Hash_HashCombine(const void* Data, uint64 Size)     { return FoldCombine(Data, Size, &CombineCanonical); }
static uint64 Hash_HashCombineFast(const void* Data, uint64 Size) { return FoldCombine(Data, Size, &CombineFast); }

static const FHasher GHashers[] =
{
	{ TEXT("CRC32"),          false, 32, &Hash_Crc32          },
	{ TEXT("FNV1a-32"),       false, 32, &Hash_Fnv32          },
	{ TEXT("FNV1a-64"),       false, 64, &Hash_Fnv64          },
	{ TEXT("CityHash32"),     false, 32, &Hash_City32         },
	{ TEXT("CityHash64"),     false, 64, &Hash_City64         },
	{ TEXT("XXH64"),          false, 64, &Hash_Xxh64          },
	{ TEXT("XXH128"),         false, 64, &Hash_Xxh128         },
	{ TEXT("BuzHash"),        false, 32, &Hash_Buz            },
	{ TEXT("GetTypeHash"),    false, 32, &Hash_GetTypeHash    },
	{ TEXT("PointerHash"),    false, 32, &Hash_PointerHash    },
	{ TEXT("HashCombine"),    false, 32, &Hash_HashCombine    },
	{ TEXT("HashCombineFast"),false, 32, &Hash_HashCombineFast},
	{ TEXT("SipHash-1-3"),    true,  64, &Hash_SipHash13      },
	{ TEXT("SipHash-2-4"),    true,  64, &Hash_SipHash24      },
	{ TEXT("Blake3"),         true,  64, &Hash_Blake3         },
	{ TEXT("SHA1"),           true,  64, &Hash_Sha1           },
	{ TEXT("MD5"),            true,  64, &Hash_Md5            },
};

static constexpr int32 GHasherCount = UE_ARRAY_COUNT(GHashers);
static_assert(GHasherCount > 0, "Expected at least one hasher");

// The hashers that back TSet/TMap container keys. These carry the regression guards: the bugs we
// fixed (weak GetTypeHash64, unfinalized HashCombineFast) lived exactly here.
static bool IsContainerMixer(const FHasher& Hasher)
{
	return Hasher.Hash64 == &Hash_GetTypeHash
		|| Hasher.Hash64 == &Hash_PointerHash
		|| Hasher.Hash64 == &Hash_HashCombineFast;
}

// ------------------------------------------------------------------------------------------
// Corpora. Each corpus is a list of byte buffers (keys). Generation is fully deterministic so
// results are reproducible run to run.
// ------------------------------------------------------------------------------------------

using FKeySet = TArray<TArray<uint8>>;

struct FCorpus
{
	const TCHAR* Name;
	FKeySet Keys;
	// True when each key is identified by its first pointer-sized prefix, so PointerHash (which only
	// reads that prefix) is meaningful. False for variable-length byte buffers (e.g. shared-prefix
	// strings), where PointerHash would collapse and is reported as N/A.
	bool bValueKeys;
};

static void AppendPodKey(FKeySet& Keys, const void* Data, int32 Size)
{
	TArray<uint8>& Key = Keys.AddDefaulted_GetRef();
	Key.Append(static_cast<const uint8*>(Data), Size);
}

// Sequential 32-bit integers. The classic worst case for weak hashes.
static FKeySet MakeSequentialU32(int32 Count)
{
	FKeySet Keys;
	Keys.Reserve(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const uint32 Value = static_cast<uint32>(Index);
		AppendPodKey(Keys, &Value, sizeof(Value));
	}
	return Keys;
}

// Pointer-like 64-bit values: aligned, monotonically increasing, low bits constant.
static FKeySet MakePointerLike(int32 Count)
{
	FKeySet Keys;
	Keys.Reserve(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const uint64 Value = 0x7FF000000000ull + (static_cast<uint64>(Index) << 4);
		AppendPodKey(Keys, &Value, sizeof(Value));
	}
	return Keys;
}

// Fixed-size random buffers.
static FKeySet MakeRandomFixed(int32 Count, int32 KeySize, int32 Seed)
{
	FKeySet Keys;
	Keys.Reserve(Count);
	FRandomStream Rng(Seed);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		TArray<uint8>& Key = Keys.AddDefaulted_GetRef();
		Key.SetNumUninitialized(KeySize);
		for (int32 Byte = 0; Byte < KeySize; ++Byte)
		{
			Key[Byte] = static_cast<uint8>(Rng.RandHelper(256));
		}
	}
	return Keys;
}

// Asset-path style strings, hashed as their UTF8 bytes.
static FKeySet MakeAssetPaths(int32 Count)
{
	FKeySet Keys;
	Keys.Reserve(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		TStringBuilder<128> Path;
		Path.Appendf(TEXT("/Game/Content/Pack%02d/Mesh_%04d.Mesh_%04d"), Index & 31, Index, Index);
		FTCHARToUTF8 Utf8(Path.ToString(), Path.Len());
		AppendPodKey(Keys, Utf8.Get(), Utf8.Length());
	}
	return Keys;
}

// Low-entropy keys: 16-byte buffers where the 32 bits of Index are scattered across the field at
// stride 4. Only 32 of the 128 bit positions ever vary and most keys have a low popcount, so the
// input stays sparse - but every key is distinct for any int32 Index, so collision counts reflect
// the hash and not duplicate inputs (the previous generator produced mostly duplicates).
static FKeySet MakeLowEntropy(int32 Count)
{
	FKeySet Keys;
	Keys.Reserve(Count);
	constexpr int32 KeySize = 16;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		TArray<uint8>& Key = Keys.AddDefaulted_GetRef();
		Key.SetNumZeroed(KeySize);
		for (int32 Bit = 0; Bit < 32; ++Bit)
		{
			if ((static_cast<uint32>(Index) >> Bit) & 1u)
			{
				const int32 Pos = Bit * 4; // spread across the 128-bit field, max position 124
				Key[Pos >> 3] |= static_cast<uint8>(1u << (Pos & 7));
			}
		}
	}
	return Keys;
}

// ------------------------------------------------------------------------------------------
// Metrics.
// ------------------------------------------------------------------------------------------

struct FDistributionResult
{
	int32  FullCollisions = 0;        // distinct keys sharing a full 64-bit hash
	int32  MaskedCollisions = 0;      // keys landing in an already-used low-bit slot
	double ExpectedMaskedCollisions = 0.0; // birthday expectation for MaskedCollisions (uniform hash)
	double ChiSquareRatio = 0.0;      // chi-square / degrees-of-freedom; ~1.0 is ideal uniform
};

static FDistributionResult MeasureDistribution(const FHasher& Hasher, const FKeySet& Keys,
	int32 MaskBucketBits, int32 ChiBucketBits)
{
	const int32 KeyCount = Keys.Num();
	const uint64 MaskBuckets = 1ull << MaskBucketBits;
	const uint64 ChiBuckets  = 1ull << ChiBucketBits;

	TSet<uint64> FullHashes;
	FullHashes.Reserve(KeyCount);
	TArray<uint8> MaskOccupied;        // 1 if a masked slot has been seen at least once
	MaskOccupied.SetNumZeroed(static_cast<int32>(MaskBuckets));
	TArray<int32> ChiCounts;
	ChiCounts.SetNumZeroed(static_cast<int32>(ChiBuckets));

	FDistributionResult Result;
	for (const TArray<uint8>& Key : Keys)
	{
		const uint64 Hash = Hasher.Hash64(Key.GetData(), Key.Num());

		bool bAlreadyPresent = false;
		FullHashes.Add(Hash, &bAlreadyPresent);
		if (bAlreadyPresent)
		{
			++Result.FullCollisions;
		}

		const int32 MaskSlot = static_cast<int32>(Hash & (MaskBuckets - 1));
		if (MaskOccupied[MaskSlot] != 0)
		{
			++Result.MaskedCollisions;
		}
		MaskOccupied[MaskSlot] = 1;

		const int32 ChiSlot = static_cast<int32>(Hash & (ChiBuckets - 1));
		++ChiCounts[ChiSlot];
	}

	// Chi-square statistic over the ChiBuckets slots, normalised by degrees of freedom. Choose
	// ChiBuckets so the expected per-bucket count is comfortably >= 5 (validity of the test).
	const double Expected = static_cast<double>(KeyCount) / static_cast<double>(ChiBuckets);
	if (Expected > 0.0)
	{
		double ChiSquare = 0.0;
		for (int32 Count : ChiCounts)
		{
			const double Delta = static_cast<double>(Count) - Expected;
			ChiSquare += (Delta * Delta) / Expected;
		}
		const double DegreesOfFreedom = static_cast<double>(ChiBuckets - 1);
		Result.ChiSquareRatio = ChiSquare / DegreesOfFreedom;
	}

	// Birthday expectation for MaskedCollisions: with N keys in M slots a uniform hash leaves
	// N - M*(1 - e^(-N/M)) keys in already-occupied slots. Only meaningful when M >> N (low load),
	// otherwise the slots saturate and the count is ~N-M regardless of hash quality.
	const double N = static_cast<double>(KeyCount);
	const double M = static_cast<double>(MaskBuckets);
	Result.ExpectedMaskedCollisions = N - M * (1.0 - FMath::Exp(-N / M));
	return Result;
}

// Avalanche: flip each input bit of a set of random keys and measure how many output bits
// change. A good hash flips each output bit with ~50% probability (mean fraction ~0.5), with
// low per-output-bit bias.
struct FAvalancheResult
{
	double MeanFlipFraction = 0.0; // average fraction of the hash's output bits (OutBits, 32 or 64) that flip
	double MaxBitBias = 0.0;       // largest deviation of any single output bit from 0.5
};

static FAvalancheResult MeasureAvalanche(const FHasher& Hasher, int32 SampleCount, int32 KeySize, int32 Seed)
{
	// Only measure the hash's natural output width; a 32-bit hash leaves the high bits zero and
	// would otherwise look artificially poor against the 64-bit hashes.
	const int32 OutputBits = Hasher.OutBits;
	const int32 InputBits = KeySize * 8;

	// PerBitFlips[i] = number of trials in which output bit i flipped.
	TArray<int64> PerBitFlips;
	PerBitFlips.SetNumZeroed(OutputBits);
	int64 TotalFlips = 0;
	int64 TotalTrials = 0;

	FRandomStream Rng(Seed);
	TArray<uint8> Key;
	Key.SetNumUninitialized(KeySize);

	for (int32 Sample = 0; Sample < SampleCount; ++Sample)
	{
		for (int32 Byte = 0; Byte < KeySize; ++Byte)
		{
			Key[Byte] = static_cast<uint8>(Rng.RandHelper(256));
		}
		const uint64 BaseHash = Hasher.Hash64(Key.GetData(), KeySize);

		for (int32 Bit = 0; Bit < InputBits; ++Bit)
		{
			Key[Bit >> 3] ^= static_cast<uint8>(1u << (Bit & 7));
			const uint64 FlippedHash = Hasher.Hash64(Key.GetData(), KeySize);
			Key[Bit >> 3] ^= static_cast<uint8>(1u << (Bit & 7)); // restore

			const uint64 Diff = BaseHash ^ FlippedHash;
			TotalFlips += FMath::CountBits64(Diff);
			++TotalTrials;
			for (int32 OutBit = 0; OutBit < OutputBits; ++OutBit)
			{
				PerBitFlips[OutBit] += (Diff >> OutBit) & 1ull;
			}
		}
	}

	FAvalancheResult Result;
	if (TotalTrials > 0)
	{
		Result.MeanFlipFraction = static_cast<double>(TotalFlips) /
			(static_cast<double>(TotalTrials) * static_cast<double>(OutputBits));
		for (int32 OutBit = 0; OutBit < OutputBits; ++OutBit)
		{
			const double Fraction = static_cast<double>(PerBitFlips[OutBit]) / static_cast<double>(TotalTrials);
			Result.MaxBitBias = FMath::Max(Result.MaxBitBias, FMath::Abs(Fraction - 0.5));
		}
	}
	return Result;
}

// ------------------------------------------------------------------------------------------
// Logging helpers.
// ------------------------------------------------------------------------------------------

static FString PadRight(const TCHAR* Text, int32 Width)
{
	FString Out(Text);
	while (Out.Len() < Width)
	{
		Out.AppendChar(TEXT(' '));
	}
	return Out;
}

} // namespace UE::HashComparison

TEST_CASE_NAMED(FHashComparisonDistributionTest, "System::Core::Hash::Comparison::Distribution", "[Core][Hash][EngineFilter]")
{
	using namespace UE::HashComparison;

	constexpr int32 KeyCount     = 1 << 16; // 65536 keys
	constexpr int32 MaskBits     = 20;      // 1,048,576 slots, load factor ~1/16 so MaskColl is birthday-meaningful
	constexpr int32 ChiBits      = 10;      // 1024 buckets, expected count 64 per bucket (>= 5, test is valid)
	constexpr int32 PtrBytes     = static_cast<int32>(sizeof(UPTRINT));

	const FCorpus Corpora[] =
	{
		{ TEXT("SeqU32"),     MakeSequentialU32(KeyCount),          true  },
		{ TEXT("PointerLike"),MakePointerLike(KeyCount),            true  },
		{ TEXT("Random16"),   MakeRandomFixed(KeyCount, 16, 12345), true  },
		{ TEXT("AssetPaths"), MakeAssetPaths(KeyCount),             false },
		{ TEXT("LowEntropy"), MakeLowEntropy(KeyCount),             true  },
	};

	// Reduced chi-square: for df=1023 a uniform hash gives ~1.0 +/- sqrt(2/1023) (~0.044), so 1.3 is
	// ~7 sigma out - tight enough to catch a real degradation, loose enough to never false-fail a
	// good hash (worst observed good value ~1.13). The old regression sat in the hundreds.
	constexpr double ChiSquareGuard = 1.3;

	UE_LOGF(LogHashComparison, Display, "Hash distribution comparison: %d keys, MaskColl into %d slots, chi-square over %d buckets",
		KeyCount, 1 << MaskBits, 1 << ChiBits);
	UE_LOGF(LogHashComparison, Display, "(ChiSqRatio ~1.0 = uniform; MaskColl near its Expected = uniform; lower FullColl is better)");

	for (const FCorpus& Corpus : Corpora)
	{
		const bool bFixedSizeKeys = Corpus.Keys.Num() > 0 && Corpus.Keys[0].Num() <= PtrBytes;

		UE_LOGF(LogHashComparison, Display, "--- Corpus: %ls ---", Corpus.Name);
		UE_LOGF(LogHashComparison, Display, "%ls %ls %ls %ls %ls",
			*PadRight(TEXT("Hasher"), 16), *PadRight(TEXT("Crypto"), 7),
			*PadRight(TEXT("FullColl"), 10), *PadRight(TEXT("MaskColl"), 14), *PadRight(TEXT("ChiSqRatio"), 12));

		for (const FHasher& Hasher : GHashers)
		{
			// PointerHash only reads a pointer-sized prefix, so it is meaningful only when keys are
			// values of at most pointer size. Report N/A elsewhere rather than a misleading row.
			if (Hasher.Hash64 == &Hash_PointerHash && (!Corpus.bValueKeys || !bFixedSizeKeys))
			{
				UE_LOGF(LogHashComparison, Display, "%ls %ls %ls",
					*PadRight(Hasher.Name, 16),
					*PadRight(Hasher.bCryptographic ? TEXT("yes") : TEXT("no"), 7),
					TEXT("N/A (key is not a pointer-sized value)"));
				continue;
			}

			const FDistributionResult Dist = MeasureDistribution(Hasher, Corpus.Keys, MaskBits, ChiBits);
			UE_LOGF(LogHashComparison, Display, "%ls %ls %ls %ls %0.4f",
				*PadRight(Hasher.Name, 16),
				*PadRight(Hasher.bCryptographic ? TEXT("yes") : TEXT("no"), 7),
				*PadRight(*FString::FromInt(Dist.FullCollisions), 10),
				*PadRight(*FString::Printf(TEXT("%d/%d"), Dist.MaskedCollisions, static_cast<int32>(FMath::RoundToInt(Dist.ExpectedMaskedCollisions))), 14),
				Dist.ChiSquareRatio);

			// Regression guards on the container mixers. The old GetTypeHash64 / HashCombineFast
			// weakness clustered these (ChiSq in the hundreds, ~960 on PointerLike). ChiSq is the
			// sensitive guard; MaskColl < 2x its birthday expectation is a coarse backstop.
			if (IsContainerMixer(Hasher))
			{
				CHECK(Dist.ChiSquareRatio < ChiSquareGuard);
				CHECK(static_cast<double>(Dist.MaskedCollisions) < Dist.ExpectedMaskedCollisions * 2.0);
			}
		}
	}
}

TEST_CASE_NAMED(FHashComparisonAvalancheTest, "System::Core::Hash::Comparison::Avalanche", "[Core][Hash][EngineFilter]")
{
	using namespace UE::HashComparison;

	constexpr int32 SampleCount = 512;
	constexpr int32 KeySize     = 8; // 8 bytes so PointerHash (which reads a single pointer) is measured fairly

	UE_LOGF(LogHashComparison, Display, "Hash avalanche comparison: %d samples x %d input bits, measured over each hash's natural width",
		SampleCount, KeySize * 8);
	UE_LOGF(LogHashComparison, Display, "(MeanFlip ~0.5 ideal; MaxBias lower is better)");
	UE_LOGF(LogHashComparison, Display, "%ls %ls %ls %ls %ls",
		*PadRight(TEXT("Hasher"), 16), *PadRight(TEXT("Crypto"), 7), *PadRight(TEXT("OutBits"), 8),
		*PadRight(TEXT("MeanFlip"), 10), *PadRight(TEXT("MaxBias"), 10));

	for (const FHasher& Hasher : GHashers)
	{
		const FAvalancheResult Aval = MeasureAvalanche(Hasher, SampleCount, KeySize, 98765);
		UE_LOGF(LogHashComparison, Display, "%ls %ls %ls %0.4f     %0.4f",
			*PadRight(Hasher.Name, 16),
			*PadRight(Hasher.bCryptographic ? TEXT("yes") : TEXT("no"), 7),
			*PadRight(*FString::FromInt(Hasher.OutBits), 8),
			Aval.MeanFlipFraction, Aval.MaxBitBias);

		// Regression guard: container mixers must avalanche. MeanFlip ~0.5 is necessary but not
		// sufficient (a hash that always flips half the bits and never the rest scores 0.5 too), so
		// MaxBitBias is the stronger assertion: every output bit must flip ~half the time. The old
		// unfinalized HashCombineFast sat at MeanFlip 0.19 / MaxBias 0.42; a good hash is ~0.5 / <0.01.
		if (IsContainerMixer(Hasher))
		{
			CHECK(Aval.MeanFlipFraction > 0.47);
			CHECK(Aval.MeanFlipFraction < 0.53);
			CHECK(Aval.MaxBitBias < 0.05);
		}
	}
}

TEST_CASE_NAMED(FHashComparisonPerformanceTest, "System::Core::Hash::Comparison::Performance", "[.][Core][Hash][EngineFilter]")
{
	using namespace UE::HashComparison;

	// Small-key latency: many small fixed-size keys laid out in ONE contiguous buffer (not an array
	// of arrays). This is deliberate - array-of-arrays would make the loop chase a separate heap
	// allocation per key, so cheap hashers would measure pointer-chasing/cache misses, not the hash.
	constexpr int32 SmallKeyCount  = 1 << 20; // ~1M keys
	constexpr int32 SmallKeyStride = 16;
	TArray<uint8> SmallKeyBlock;
	SmallKeyBlock.SetNumUninitialized(SmallKeyCount * SmallKeyStride);
	{
		FRandomStream Rng(555);
		for (int32 Index = 0; Index < SmallKeyBlock.Num(); ++Index)
		{
			SmallKeyBlock[Index] = static_cast<uint8>(Rng.RandHelper(256));
		}
	}

	// Bulk throughput: hash one large contiguous buffer repeatedly.
	constexpr int32 BulkSize = 4 << 20; // 4 MiB
	TArray<uint8> BulkBuffer;
	BulkBuffer.SetNumUninitialized(BulkSize);
	{
		FRandomStream Rng(777);
		for (int32 Index = 0; Index < BulkSize; ++Index)
		{
			BulkBuffer[Index] = static_cast<uint8>(Rng.RandHelper(256));
		}
	}

	UE_LOGF(LogHashComparison, Display, "Hash performance comparison. SmallKey: %d x %dB keys (contiguous). Bulk: %d MiB buffer.",
		SmallKeyCount, SmallKeyStride, BulkSize >> 20);
	UE_LOGF(LogHashComparison, Display, "(min secs is the comparable figure; crypto rows include full-digest cost they then truncate)");

	for (const FHasher& Hasher : GHashers)
	{
		UE_LOGF(LogHashComparison, Display, "=== %ls (small-key, then bulk) ===", Hasher.Name);

		// The hash target is an opaque function pointer the optimizer can't see through, and the
		// volatile Sink forces the reduction to be observed - together these keep the calls from
		// being elided.
		volatile uint64 Sink = 0;

		const FHasher& LocalHasher = Hasher;
		const uint8* SmallKeyData = SmallKeyBlock.GetData();
		const TArray<uint8>& LocalBulk = BulkBuffer;

		UE_BENCHMARK(5, [&LocalHasher, SmallKeyData, &Sink]()
		{
			uint64 Acc = 0;
			for (int32 Index = 0; Index < SmallKeyCount; ++Index)
			{
				Acc ^= LocalHasher.Hash64(SmallKeyData + Index * SmallKeyStride, SmallKeyStride);
			}
			Sink = Sink ^ Acc;
		});

		// PointerHash only reads a pointer-sized prefix, so a bulk-buffer timing is meaningless for it.
		if (Hasher.Hash64 == &Hash_PointerHash)
		{
			UE_LOGF(LogHashComparison, Display, "(bulk N/A - PointerHash reads only a pointer-sized prefix)");
		}
		else
		{
			UE_BENCHMARK(5, [&LocalHasher, &LocalBulk, &Sink]()
			{
				Sink = Sink ^ LocalHasher.Hash64(LocalBulk.GetData(), LocalBulk.Num());
			});
		}
	}

	CHECK(GHasherCount > 0);
}

// Floating-point GetTypeHash correctness. Not hidden ([.] omitted) so it runs in normal suites -
// the signed-zero check is a real container-correctness guard, not just informational.
TEST_CASE_NAMED(FHashTypeHashFloatTest, "System::Core::Hash::FloatZeroSign", "[Core][Hash][SmokeFilter]")
{
	using namespace UE::HashComparison;

	// -0.0 and +0.0 compare equal, so they must hash equally or a TSet/TMap could hold both.
	// Capture the hashes so a failure reports the actual bit patterns rather than "Condition failed":
	// the sign-of-zero normalization in GetTypeHash is the usual suspect, and seeing 0x80000000-vs-0
	// immediately distinguishes "normalization was optimized out" from "the mixer changed".
	const uint32 FloatPosZeroHash  = GetTypeHash(0.0f);
	const uint32 FloatNegZeroHash  = GetTypeHash(-0.0f);
	const uint32 DoublePosZeroHash = GetTypeHash(0.0);
	const uint32 DoubleNegZeroHash = GetTypeHash(-0.0);
	const bool bFloatZeroSignOk  = (FloatPosZeroHash == FloatNegZeroHash);
	const bool bDoubleZeroSignOk = (DoublePosZeroHash == DoubleNegZeroHash);

	CHECK_MESSAGE(FString::Printf(
		TEXT("GetTypeHash(float): +0.0f hashed to 0x%08X but -0.0f hashed to 0x%08X. They compare equal, so a ")
		TEXT("TSet/TMap can now hold both as distinct keys. GetTypeHash normalizes the sign of zero via a ")
		TEXT("float compare-and-assign (Templates/TypeHash.h); that is a no-op under -fno-signed-zeros, which ")
		TEXT("/fp:fast and -ffast-math both imply, so check this target's FPSemantics before the mixer."),
		FloatPosZeroHash, FloatNegZeroHash), bFloatZeroSignOk);

	CHECK_MESSAGE(FString::Printf(
		TEXT("GetTypeHash(double): +0.0 hashed to 0x%08X but -0.0 hashed to 0x%08X. Same signed-zero ")
		TEXT("normalization issue as the float case above, on the 64-bit path."),
		DoublePosZeroHash, DoubleNegZeroHash), bDoubleZeroSignOk);

	// Mixing sanity: sequential small floats must spread. Hash into far more slots than keys (low
	// load) so the collision count is birthday-meaningful, then require it near the uniform
	// expectation. Raw, unmixed float bits collapse to a handful of slots (~65k collisions); a
	// properly mixed hash sits near the expectation. All ints 0..65535 are exact in float32 (distinct).
	constexpr int32 KeyCount = 1 << 16;
	constexpr int32 MaskBits = 20; // 1,048,576 slots, load ~1/16
	constexpr int32 SlotCount = 1 << MaskBits;
	TArray<uint8> Occupied;
	Occupied.SetNumZeroed(SlotCount);
	int32 MaskedCollisions = 0;
	for (int32 Index = 0; Index < KeyCount; ++Index)
	{
		const int32 Slot = static_cast<int32>(GetTypeHash(static_cast<float>(Index)) & (SlotCount - 1));
		MaskedCollisions += Occupied[Slot];
		Occupied[Slot] = 1;
	}
	const double ExpectedColl = KeyCount - SlotCount * (1.0 - FMath::Exp(-static_cast<double>(KeyCount) / SlotCount));
	CHECK_MESSAGE(FString::Printf(
		TEXT("GetTypeHash(float) distribution: %d of %d sequential float keys collided in %d slots, but a ")
		TEXT("uniform hash expects ~%.0f (limit %.0f). Low-bit mixing has regressed - raw unmixed float bits ")
		TEXT("collapse to a handful of slots (~65k collisions), so a result near that end means the mixer is ")
		TEXT("gone entirely rather than merely weakened."),
		MaskedCollisions, KeyCount, SlotCount, ExpectedColl, ExpectedColl * 2.0),
		static_cast<double>(MaskedCollisions) < ExpectedColl * 2.0);

	// Report the signed-zero outcome rather than asserting it: this line used to read "signed-zero ok"
	// unconditionally, so a genuine failure still logged "ok" two lines above the error.
	UE_LOGF(LogHashComparison, Display, "Float GetTypeHash: signed-zero float=%ls double=%ls, masked-collisions=%d (expected ~%d)",
		bFloatZeroSignOk ? TEXT("ok") : TEXT("FAILED"),
		bDoubleZeroSignOk ? TEXT("ok") : TEXT("FAILED"),
		MaskedCollisions, static_cast<int32>(FMath::RoundToInt(ExpectedColl)));
}

// Guards HashMixStep() properties directly: bijectivity in both arguments (no single-element
// collisions in GetArrayHash / chained HashMixStep), 2D integer grid spread (the old Boost step
// collided on ~75% of 256x256 integer pairs), and resistance to MSB differential cancellation
// (which single-multiply steps fail 100% of the time).
TEST_CASE_NAMED(FHashComparisonMixStepTest, "System::Core::Hash::Comparison::MixStep", "[Core][Hash][EngineFilter]")
{
	using namespace UE::HashComparison;

	// 1. Bijectivity in both arguments + chained single-element delta (PropertyPathName pattern).
	// The old Boost step failed Step(A, B) == Step(A + 1, B) whenever (A & 0x7f) == 0x3f and the
	// inner sum ended in 0x1f (~1 in 12k randomly, or ~1 in 128 on the targeted pattern below).
	int32 AdjACollisions = 0;
	int32 AdjBCollisions = 0;
	int32 ChainDeltaCollisions = 0;
	int32 MsbDiffCollisions = 0;
	for (uint32 Index = 0; Index < 65536u; ++Index)
	{
		const uint32 A = (Index << 7) | 0x3fu;
		const uint32 B = UE::MurmurFinalize32(Index ^ 0x5bd1e995u);
		if (HashMixStep(A, B) == HashMixStep(A + 1u, B))
		{
			++AdjACollisions;
		}
		if (HashMixStep(A, B) == HashMixStep(A, B + 1u))
		{
			++AdjBCollisions;
		}

		// Chained 3-element GetArrayHash differing only in the middle element (7 vs 8).
		const uint32 Key7[3] = { B, 7u, A };
		const uint32 Key8[3] = { B, 8u, A };
		if (GetArrayHash(Key7, 3) == GetArrayHash(Key8, 3))
		{
			++ChainDeltaCollisions;
		}

		// Flipping bit 31 of both inputs must not cancel out (a single odd multiply on B without
		// a rotation fails this 100% of the time because (B ^ 0x80000000) * C == (B * C) ^ 0x80000000).
		if (HashCombineFast(A, B) == HashCombineFast(A ^ 0x80000000u, B ^ 0x80000000u))
		{
			++MsbDiffCollisions;
		}
	}
	CHECK(AdjACollisions == 0);
	CHECK(AdjBCollisions == 0);
	CHECK(ChainDeltaCollisions == 0);
	CHECK(MsbDiffCollisions == 0);

	// 2. Zero-length and all-zero arrays must stay distinct (guards against Step(0, 0) == 0).
	const uint32 Zeros[3] = { 0u, 0u, 0u };
	const uint32 H0 = GetArrayHash(Zeros, 0);
	const uint32 H1 = GetArrayHash(Zeros, 1);
	const uint32 H2 = GetArrayHash(Zeros, 2);
	const uint32 H3 = GetArrayHash(Zeros, 3);
	CHECK(H0 == 0u);
	CHECK(H0 != H1);
	CHECK(H0 != H2);
	CHECK(H0 != H3);
	CHECK(H1 != H2);
	CHECK(H1 != H3);
	CHECK(H2 != H3);

	// 3. Non-commutativity on small pairs.
	int32 CommutativeCollisions = 0;
	for (uint32 X = 0; X < 128u; ++X)
	{
		for (uint32 Y = X + 1u; Y < 128u; ++Y)
		{
			if (HashCombineFast(X, Y) == HashCombineFast(Y, X))
			{
				++CommutativeCollisions;
			}
		}
	}
	CHECK(CommutativeCollisions == 0);

	// 4. 2D integer grids (low-bit and high-bit pairs): the old Boost step produced ~49k/65k full
	// collisions on {x, y} and ~64.5k/65k on {x << 24, y << 24}. Birthday expectation for 65,536
	// uniform 32-bit hashes is ~0.5 full collisions.
	auto CheckGrid2D = [](const TCHAR* Label, uint32 Shift)
	{
		constexpr int32 Side = 256;
		constexpr int32 KeyCount = Side * Side;
		constexpr int32 ChiBuckets = 1024;
		TSet<uint32> Seen;
		Seen.Reserve(KeyCount);
		TArray<int32> ChiCounts;
		ChiCounts.SetNumZeroed(ChiBuckets);

		int32 FullCollisions = 0;
		for (uint32 X = 0; X < static_cast<uint32>(Side); ++X)
		{
			for (uint32 Y = 0; Y < static_cast<uint32>(Side); ++Y)
			{
				const uint32 Pair[2] = { X << Shift, Y << Shift };
				const uint32 Hash = GetArrayHash(Pair, 2);
				bool bAlreadyPresent = false;
				Seen.Add(Hash, &bAlreadyPresent);
				if (bAlreadyPresent)
				{
					++FullCollisions;
				}
				++ChiCounts[Hash & (ChiBuckets - 1)];
			}
		}

		const double Expected = static_cast<double>(KeyCount) / static_cast<double>(ChiBuckets);
		double ChiSquare = 0.0;
		for (int32 Count : ChiCounts)
		{
			const double Delta = static_cast<double>(Count) - Expected;
			ChiSquare += (Delta * Delta) / Expected;
		}
		const double ChiSquareRatio = ChiSquare / static_cast<double>(ChiBuckets - 1);

		UE_LOGF(LogHashComparison, Display, "HashMixStep Grid2D (%ls): FullColl=%d, ChiSqRatio=%.4f",
			Label, FullCollisions, ChiSquareRatio);

		CHECK(FullCollisions <= 4);
		CHECK(ChiSquareRatio < 1.3);
	};

	CheckGrid2D(TEXT("low-bits"), 0);
	CheckGrid2D(TEXT("high-bits"), 24);
}

// GetTypeHash(__int128) is only viable where the STL treats unsigned __int128 as an integral scalar.
// That needs a native 128-bit int (__SIZEOF_INT128__) AND a libstdc++/libc++ STL - NOT MSVC's STL,
// which clang-cl uses on Windows (it defines __SIZEOF_INT128__ and _MSC_VER but does not classify
// __int128 as scalar/integral, so GetTypeHash has no viable overload). Excluding _MSC_VER keeps this
// to Linux/Mac/console clang (libc++), where it compiles, and compiles out on MSVC cl.exe and clang-cl.
#if defined(__SIZEOF_INT128__) && !defined(_MSC_VER)
// The branch used to XOR the two 64-bit halves, which is commutative - so a key and its half-swapped
// counterpart always collided. This guards that exact regression.
TEST_CASE_NAMED(FHashComparisonInt128Test, "System::Core::Hash::Comparison::Int128", "[Core][Hash][EngineFilter]")
{
	using namespace UE::HashComparison;
	using FUInt128 = unsigned __int128;

	const auto Make = [](uint64 High, uint64 Low) -> FUInt128
	{
		return (static_cast<FUInt128>(High) << 64) | Low;
	};

	// Swapping the halves must change the hash. The old XOR made these identical for every pair.
	int32 SwapCollisions = 0;
	for (int32 Index = 1; Index <= 4096; ++Index)
	{
		const uint64 P = static_cast<uint64>(Index);
		const uint64 Q = static_cast<uint64>(Index) * 2654435761ull;
		if (P != Q && GetTypeHash(Make(P, Q)) == GetTypeHash(Make(Q, P)))
		{
			++SwapCollisions;
		}
	}
	CHECK(SwapCollisions == 0);

	// Distribution sanity: structured 128-bit keys must spread. Low load (many more slots than keys)
	// so the collision count is birthday-meaningful, then require it near the uniform expectation.
	constexpr int32 KeyCount = 1 << 16;
	constexpr int32 MaskBits = 20; // 1,048,576 slots, load ~1/16
	constexpr int32 SlotCount = 1 << MaskBits;
	TArray<uint8> Occupied;
	Occupied.SetNumZeroed(SlotCount);
	int32 MaskedCollisions = 0;
	for (int32 Index = 0; Index < KeyCount; ++Index)
	{
		const FUInt128 Key = Make(static_cast<uint64>(Index) << 20, static_cast<uint64>(Index) << 4);
		const int32 Slot = static_cast<int32>(GetTypeHash(Key) & (SlotCount - 1));
		MaskedCollisions += Occupied[Slot];
		Occupied[Slot] = 1;
	}
	const double ExpectedColl = KeyCount - SlotCount * (1.0 - FMath::Exp(-static_cast<double>(KeyCount) / SlotCount));
	CHECK(static_cast<double>(MaskedCollisions) < ExpectedColl * 2.0);

	UE_LOGF(LogHashComparison, Display, "Int128 GetTypeHash: swap-collisions=%d, masked-collisions=%d (expected ~%d)",
		SwapCollisions, MaskedCollisions, static_cast<int32>(FMath::RoundToInt(ExpectedColl)));
}
#endif // __SIZEOF_INT128__ && !_MSC_VER

#endif // WITH_TESTS
