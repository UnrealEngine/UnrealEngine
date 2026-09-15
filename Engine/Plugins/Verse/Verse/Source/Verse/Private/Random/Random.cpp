// Copyright Epic Games, Inc. All Rights Reserved.

#include "Random.h"

#include "AutoRTFM.h"
#include "Math/RandomStream.h"
#include "Math/UnrealMathUtility.h"

#include "IPlatformCrypto.h"
#include "PlatformCryptoTypes.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMath.h"
#include "VerseVM/VVMRuntimeError.h"

DEFINE_LOG_CATEGORY(LogVerseRandom);

namespace verse
{
namespace Random
{

	/*
		this file implements a thread-safe cryptographically-secure random scheme as follows:

			1. FSettings::RandomStateSizeBytes is initialized from a
			   hardware entropy source ("GlobalSeed")

			2. each thread's thread-local random state is initialized to
			   ThreadID XOR GlobalSeed

			3. when a thread needs to produce random state, it does so by SHA256'ing its
				 current thread-local random state.

				 see inline source code comments for more details.
	 */

static inline constexpr int GRandomStateSizeBytes = 32;

class FGlobalRandomState final
{
public:
	FGlobalRandomState()
	{
		FEncryptionContext Enc;
		bool bGotSystemEntropy{};
		for (int I = 0; I < 10; ++I) // try this at most 10 times in case the system entropy vendor glitches
		{
			if (EPlatformCryptoResult::Success == Enc.CreateRandomBytes(TArrayView<uint8>{SeedBytes, sizeof(SeedBytes)}))
			{
				bGotSystemEntropy = true;
				break;
			}
		}

		if (!bGotSystemEntropy) // fall back to a lesser entropy source
		{
			UE_LOGF(LogVerseRandom, Warning, "FGlobalRandomState: unable to use hardware entropy; falling back to FRandomStream");

			FRandomStream Stream(FDateTime::Now().GetTicks());
			for (int I = 0; I < sizeof(SeedBytes); ++I)
			{
				SeedBytes[I] = Stream.RandRange(0, 255);
			}
		}
	}

	// fill Bytes with random state suitable for use in a thread-local context
	void GenerateInto(uint8 Bytes[GRandomStateSizeBytes])
	{
		static_assert(GRandomStateSizeBytes % sizeof(uint64) == 0);

		const uint32 ThreadId = FPlatformTLS::GetCurrentThreadId();
		for (int I = 0; I < GRandomStateSizeBytes; I += sizeof(uint64))
		{
			uint64 Temp;
			FMemory::Memmove(&Temp, &SeedBytes[I], sizeof(Temp));
			Temp ^= ThreadId;
			FMemory::Memmove(&Bytes[I], &Temp, sizeof(Temp));
		}
	}

private:
	uint8 SeedBytes[GRandomStateSizeBytes]; // readonly
};

class FThreadRandomState final
{
public:
	explicit FThreadRandomState(FGlobalRandomState& SeedGen)
	{
		SeedGen.GenerateInto(Bytes);
	}

	uint64 ConsumeUInt64() // consume 64 bits of random state
	{
		uint64 Result;
		Advance(sizeof(Result));
		FMemory::Memmove(&Result, &Bytes[CurrentByte], sizeof(Result));
		return Result;
	}

private:
	void Advance(const int Stride)
	{
		CurrentByte += Stride;
		if (CurrentByte <= MaxBytes - Stride)
		{
			return;
		}

		CurrentByte = 0;
		TArray<uint8> Hash;
		if (!Enc.CalcSHA256(TArrayView<uint8>{Bytes, sizeof(Bytes)}, Hash))
		{
			// nb: this failsafe exists in the basically-impossible event where CalcSHA256 fails.
			RAISE_VERSE_RUNTIME_ERROR(::Verse::ERuntimeDiagnostic::ErrRuntime_Internal, "Random: Failed to compute crypto-secure hash.");
		}
		FMemory::Memmove(Bytes, Hash.GetData(), sizeof(Bytes));
	}

	static inline constexpr int MaxBytes = GRandomStateSizeBytes / 2; // only the first half of the random state is exposed
	int CurrentByte = MaxBytes;
	uint8 Bytes[GRandomStateSizeBytes];

	FEncryptionContext Enc;
};

FThreadRandomState& ThreadRandomState()
{
	static FGlobalRandomState GlobalState;
	thread_local FThreadRandomState ThreadState{GlobalState};
	return ThreadState;
}

double GetRandomFloat(double Low, double High)
{
	if (AutoRTFM::IsClosed())
	{
		return AutoRTFM::Open([Low, High]
		{
			return GetRandomFloat(Low, High);
		});
	}

	if (High == Low)
	{
		return Low;
	}

	if (Low > High)
	{
		Swap(Low, High);
	}

	// Generate a uniform t in [0, 1) using 53 bits (double mantissa precision).
	const uint64 Random64 = ThreadRandomState().ConsumeUInt64();
	const double t = static_cast<double>(Random64 >> 11) * (1.0 / static_cast<double>(uint64(1) << 53));

	// Use (1-t)*Low + t*High rather than Low + t*(High-Low) to avoid overflow when High-Low exceeds DBL_MAX (e.g. Low=-DBL_MAX, High=DBL_MAX).
	// Clamp to guarantee the inclusive-range contract: accumulated FP rounding across the three operations can otherwise nudge the result just outside [Low, High].
	return FMath::Clamp((1.0 - t) * Low + t * High, Low, High);
}

int64 GetRandomInt(int64 Low, int64 High)
{
	if (AutoRTFM::IsClosed())
	{
		return AutoRTFM::Open([Low, High]
		{
			return GetRandomInt(Low, High);
		});
	}

	// this particular API doesn't support repeatable sequences (eg. via
	// an input seed), which is why transaction rollbacks are ignored

	static_assert(std::is_same_v<int64, decltype(Low)> &&
								std::is_same_v<decltype(Low), decltype(High)>);

	if (High == Low)
	{
		return Low;
	}

	if (Low > High)
	{
		Swap(Low, High);
	}

	// approach:
	//	 repeatedly sample the first log2(Range) bits of random state until we find
	//	 a number less-than-or-equal-to "Range", then add that to "Low".

	// cast High and Low to uint64_t to avoid signed-integer-overflow UB
	// in the subtraction
	const uint64 Range = uint64(High) - uint64(Low);

	const uint64 CandidateMask = ~0ULL >> FMath::CountLeadingZeros64(Range);

	for (;;)
	{
		// TODO: this is somewhat wasteful because it consumes 64 bits
		//       every time regardless of how many bits are actually
		//       required.

		const uint64 Random64 = ThreadRandomState().ConsumeUInt64();
		const uint64 Candidate = Random64 & CandidateMask;
		if (Candidate <= Range) // "<=" because "Range" is inclusive
		{
			return Low + Candidate;
		}
	}
}

}	 // namespace Random
}	 // namespace verse
