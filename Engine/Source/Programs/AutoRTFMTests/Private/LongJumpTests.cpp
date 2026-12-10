// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// These tests rely on us reaching into AutoRTFM using private
// header includes which is sometimes not so fine.
#if !defined(AUTORTFMTESTS_NO_PEEKING_AT_PRIVATES)

#include "LongJump.h"
#include "Catch2Includes.h"

TEST_CASE("LongJump")
{
	struct FSetOnDestruct
	{
		bool& bDestructed;
		FSetOnDestruct(bool& bDestructed) : bDestructed{bDestructed} {}
		~FSetOnDestruct() { bDestructed = true; }
	};
	SECTION("NoThrow")
	{
		bool bTryCalled = false;
		bool bCatchCalled = false;

		AutoRTFM::FLongJump LongJump;
		LongJump.TryCatch(
		/* Try */ [&]
		{
			bTryCalled = true;
		},
		/* Catch */ [&]
		{
			bCatchCalled = true;
		});
		
		REQUIRE(bTryCalled);
		REQUIRE(!bCatchCalled);
	}
	SECTION("Throw")
	{
		bool bPostThrow = false;
		bool bCatchCalled = false;

		AutoRTFM::FLongJump LongJump;
		LongJump.TryCatch(
		/* Try */ [&]
		{
			LongJump.Throw();
			PRAGMA_DISABLE_UNREACHABLE_CODE_WARNINGS
			bPostThrow = true;
			PRAGMA_RESTORE_UNREACHABLE_CODE_WARNINGS
		},
		/* Catch */ [&]
		{
			bCatchCalled = true;
		});
		
		REQUIRE(!bPostThrow);
		REQUIRE(bCatchCalled);
	}
	SECTION("NoUnwind")
	{
		SECTION("Direct")
		{
			bool bDtorCalled = false;

			AutoRTFM::FLongJump LongJump;
			LongJump.TryCatch(
			/* Try */ [&]
			{
				FSetOnDestruct SetOnDestruct{bDtorCalled};
				LongJump.Throw();
			},
			/* Catch */ [&]
			{});
			
			REQUIRE(!bDtorCalled);
		}
		SECTION("Nested")
		{
			bool bDtorCalled = false;

			AutoRTFM::FLongJump LongJump;
			LongJump.TryCatch(
			/* Try */ [&]
			{
				struct FNestedCalls
				{
					UE_AUTORTFM_FORCENOINLINE void F3(AutoRTFM::FLongJump& LongJump)
					{
						LongJump.Throw();
					}
					UE_AUTORTFM_FORCENOINLINE void F2(AutoRTFM::FLongJump& LongJump)
					{
						F3(LongJump);
					}
					UE_AUTORTFM_FORCENOINLINE void F1(AutoRTFM::FLongJump& LongJump)
					{
						F2(LongJump);
					}
				};
				FSetOnDestruct SetOnDestruct{bDtorCalled};
				FNestedCalls{}.F1(LongJump);
			},
			/* Catch */ [&]
			{
			});
			
			REQUIRE(!bDtorCalled);
		}
	}
}

namespace
{
	// Reading the volatile array after the recursive call prevents tail-call
	// optimization and keeps a stack frame at each level.
	AUTORTFM_DISABLE UE_AUTORTFM_FORCENOINLINE uint64_t LongJumpRecurseAndThrow(AutoRTFM::FLongJump& LongJump, int Depth, uint64_t Seed)
	{
		volatile uint64_t Frame[16];
		for (int I = 0; I < 16; I++)
		{
			Frame[I] = Seed * (I + 1);
		}
		if (Depth == 0)
		{
			LongJump.Throw();
		}
		uint64_t Sum = LongJumpRecurseAndThrow(LongJump, Depth - 1, Seed + 1);
		for (int I = 0; I < 16; I++)
		{
			Sum += Frame[I];
		}
		return Sum;
	}
}

TEST_CASE("LongJump.PreservesCallerState")
{
	// Compare a checksum of caller values before and after each jump while varying the recursion depth.
	uint64_t A = 0x0123456789ABCDEFull;
	uint64_t B = 0xFEDCBA9876543210ull;
	uint64_t C = 42;
	uint64_t D = 7;
	uint64_t E = 99;
	uint64_t F = 1234;
	uint64_t Checksum = 0;
	for (int Iteration = 0; Iteration < 100000; Iteration++)
	{
		const uint64_t Before = A ^ (B + C) ^ (D * E) ^ F ^ static_cast<uint64_t>(Iteration);
		bool bCatchCalled = false;
		AutoRTFM::FLongJump LongJump;
		LongJump.TryCatch(
		/* Try */ [&]
		{
			Checksum += LongJumpRecurseAndThrow(LongJump, Iteration % 32, Iteration);
		},
		/* Catch */ [&]
		{
			bCatchCalled = true;
		});
		const uint64_t After = A ^ (B + C) ^ (D * E) ^ F ^ static_cast<uint64_t>(Iteration);
		REQUIRE(bCatchCalled);
		REQUIRE(Before == After);
		A = A * 6364136223846793005ull + 1442695040888963407ull;
		B ^= A >> 7;
		C += 3;
		D += 5;
		E ^= C;
		F += D;
	}
	REQUIRE(Checksum == 0);
}

TEST_CASE("LongJump.Benchmarks")
{
	BENCHMARK("NoThrow", InputValue)
	{
		int DoNotOptimizeAway = 0;
		for (int I = 0; I < 1024; I++)
		{
			AutoRTFM::FLongJump LongJump;
			LongJump.TryCatch(
			/* Try */ [&]
			{
				DoNotOptimizeAway += InputValue;
			},
			/* Catch */ [&]
			{
			});
		}
		return DoNotOptimizeAway;
	};

	BENCHMARK("Throw", InputValue)
	{
		int DoNotOptimizeAway = 0;
		for (int I = 0; I < 1024; I++)
		{
			AutoRTFM::FLongJump LongJump;
			LongJump.TryCatch(
			/* Try */ [&]
			{
				LongJump.Throw();
			},
			/* Catch */ [&]
			{
				DoNotOptimizeAway += InputValue;
			});
		}
		return DoNotOptimizeAway;
	};
}

#endif // !defined(AUTORTFMTESTS_NO_PEEKING_AT_PRIVATES)
