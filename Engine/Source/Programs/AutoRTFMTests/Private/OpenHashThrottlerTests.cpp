// Copyright Epic Games, Inc. All Rights Reserved.

#include "AutoRTFM/WriteLog.h"
#include "Catch2Includes.h"
#include "AutoRTFM/OpenHashThrottler.h"

TEST_CASE("OpenHashThrottler")
{
	using FSeconds = AutoRTFM::FOpenHashThrottler::FSeconds;
	
	AutoRTFM::FOpenHashThrottler Throttler{
		/* LogInterval            */ 1e10, // Not testing logging
		/* AdjustThrottleInterval */ 0.1,  // Adjust probabilities every 100ms spent hashing.
		/* TargetFractionHashing  */ 0.1   // At most we want to spent 10% of the time hashing.
	};

	const void* OpenReturnAddressA = reinterpret_cast<const void*>(static_cast<uintptr_t>(0x10000));
	const void* OpenReturnAddressB = reinterpret_cast<const void*>(static_cast<uintptr_t>(0x20000));
	const void* OpenReturnAddressC = reinterpret_cast<const void*>(static_cast<uintptr_t>(0x30000));
	AutoRTFM::FWriteLog WriteLog;

	// The current time for the tests.
	FSeconds Time = 0;

	auto Hash = [&](FSeconds DurationNotHashing, FSeconds DurationHashing, const void* OpenReturnAddress)
	{
		Time += DurationNotHashing;
		Throttler.Update(Time, Time + DurationHashing, OpenReturnAddress, WriteLog);
		Time += DurationHashing;
	};

	SECTION("Initial state")
	{
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressA) == 1.0);
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressB) == 1.0);
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressC) == 1.0);
	}

	SECTION("Before adjustment")
	{
		Hash(/* DurationNotHashing */ 0, /* DurationHashing */ 0.01, OpenReturnAddressA);
		Hash(/* DurationNotHashing */ 0, /* DurationHashing */ 0.01, OpenReturnAddressB);
		Hash(/* DurationNotHashing */ 0, /* DurationHashing */ 0.01, OpenReturnAddressC);
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressA) == 1.0);
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressB) == 1.0);
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressC) == 1.0);
	}

	SECTION("Within TargetFractionHashing limits")
	{
		for (int I = 0; I < 100; I++)
		{
			// 1% of the time spent hashing (less than the 10% threshold to throttle)
			Hash(/* DurationNotHashing */ 0.099, /* DurationHashing */ 0.001, OpenReturnAddressA);
			Hash(/* DurationNotHashing */ 0.099, /* DurationHashing */ 0.001, OpenReturnAddressB);
			Hash(/* DurationNotHashing */ 0.099, /* DurationHashing */ 0.001, OpenReturnAddressC);
		}
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressA) == 1.0);
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressB) == 1.0);
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressC) == 1.0);
	}

	SECTION("Exceeds TargetFractionHashing limits")
	{
		for (int I = 0; I < 100; I++)
		{
			// 20% of the time spent hashing (greater than the 10% threshold to throttle)
			Hash(/* DurationNotHashing */ 0.08, /* DurationHashing */ 0.02, OpenReturnAddressA);
			Hash(/* DurationNotHashing */ 0.08, /* DurationHashing */ 0.02, OpenReturnAddressB);
			Hash(/* DurationNotHashing */ 0.08, /* DurationHashing */ 0.02, OpenReturnAddressC);
		}
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressA) < 1.0);
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressA) > 0.0);
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressB) < 1.0);
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressB) > 0.0);
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressC) < 1.0);
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressC) > 0.0);
	}

	SECTION("Normalize by duration")
	{
		for (int I = 0; I < 100; I++)
		{
			// Time spent hashing ratios:
			// OpenReturnAddressA:OpenReturnAddressB:OpenReturnAddressC - 5:3:1 
			Hash(/* DurationNotHashing */ 0.05, /* DurationHashing */ 0.05, OpenReturnAddressA);
			Hash(/* DurationNotHashing */ 0.05, /* DurationHashing */ 0.03, OpenReturnAddressB);
			Hash(/* DurationNotHashing */ 0.05, /* DurationHashing */ 0.01, OpenReturnAddressC);
		}
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressA) < 1.0);
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressA) > 0.0);
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressB) < 1.0);
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressB) > 0.0);
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressC) < 1.0);
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressC) > 0.0);
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressA) < Throttler.HashProbabilityFor(OpenReturnAddressB));
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressB) < Throttler.HashProbabilityFor(OpenReturnAddressC));
	}

	SECTION("Normalize by frequency")
	{
		for (int I = 0; I < 100; I++)
		{
			// Hash count ratios:
			// OpenReturnAddressA:OpenReturnAddressB:OpenReturnAddressC - 5:3:1 
			Hash(/* DurationNotHashing */ 0.05, /* DurationHashing */ 0.02, OpenReturnAddressA);
			Hash(/* DurationNotHashing */ 0.05, /* DurationHashing */ 0.02, OpenReturnAddressB);
			Hash(/* DurationNotHashing */ 0.05, /* DurationHashing */ 0.02, OpenReturnAddressA);
			Hash(/* DurationNotHashing */ 0.05, /* DurationHashing */ 0.02, OpenReturnAddressC);
			Hash(/* DurationNotHashing */ 0.05, /* DurationHashing */ 0.02, OpenReturnAddressA);
			Hash(/* DurationNotHashing */ 0.05, /* DurationHashing */ 0.02, OpenReturnAddressB);
			Hash(/* DurationNotHashing */ 0.05, /* DurationHashing */ 0.02, OpenReturnAddressA);
			Hash(/* DurationNotHashing */ 0.05, /* DurationHashing */ 0.02, OpenReturnAddressB);
			Hash(/* DurationNotHashing */ 0.05, /* DurationHashing */ 0.02, OpenReturnAddressA);
		}
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressA) < 1.0);
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressA) > 0.0);
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressB) < 1.0);
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressB) > 0.0);
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressC) < 1.0);
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressC) > 0.0);
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressA) < Throttler.HashProbabilityFor(OpenReturnAddressB));
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressB) < Throttler.HashProbabilityFor(OpenReturnAddressC));
	}

	SECTION("Preserve probabilities for old open return addresses")
	{
		// Throttle OpenReturnAddressA
		for (int I = 0; I < 10; I++)
		{
			Hash(/* DurationNotHashing */ 0.05, /* DurationHashing */ 0.02, OpenReturnAddressA);
		}

		const double ProbabilityA = Throttler.HashProbabilityFor(OpenReturnAddressA);
		REQUIRE(ProbabilityA < 1.0);

		// Now throttle OpenReturnAddressB and OpenReturnAddressC
		for (int I = 0; I < 10; I++)
		{
			Hash(/* DurationNotHashing */ 0.05, /* DurationHashing */ 0.01, OpenReturnAddressB);
			Hash(/* DurationNotHashing */ 0.05, /* DurationHashing */ 0.01, OpenReturnAddressC);
		}
		
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressB) < 1.0);
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressC) < 1.0);
		// Even though OpenReturnAddressA wasn't used in the last 100 hashes, its probability remains untouched.
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressA) == ProbabilityA);
	}

	SECTION("Raise probabilities by reduced duration hashing")
	{
		for (int I = 0; I < 100; I++)
		{
			Hash(/* DurationNotHashing */ 0.05, /* DurationHashing */ 0.02, OpenReturnAddressA);
			Hash(/* DurationNotHashing */ 0.05, /* DurationHashing */ 0.02, OpenReturnAddressB);
			Hash(/* DurationNotHashing */ 0.05, /* DurationHashing */ 0.02, OpenReturnAddressC);
		}
		const double ProbabilityA = Throttler.HashProbabilityFor(OpenReturnAddressA);
		const double ProbabilityB = Throttler.HashProbabilityFor(OpenReturnAddressB);
		const double ProbabilityC = Throttler.HashProbabilityFor(OpenReturnAddressC);

		for (int I = 0; I < 100; I++)
		{
			Hash(/* DurationNotHashing */ 0.05, /* DurationHashing */ 0.01, OpenReturnAddressA);
			Hash(/* DurationNotHashing */ 0.05, /* DurationHashing */ 0.01, OpenReturnAddressB);
			Hash(/* DurationNotHashing */ 0.05, /* DurationHashing */ 0.01, OpenReturnAddressC);
		}

		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressA) > ProbabilityA);
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressB) > ProbabilityB);
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressC) > ProbabilityC);
	}
	
	SECTION("Raise probabilities by reduced frequency")
	{
		for (int I = 0; I < 100; I++)
		{
			Hash(/* DurationNotHashing */ 0.01, /* DurationHashing */ 0.01, OpenReturnAddressA);
			Hash(/* DurationNotHashing */ 0.01, /* DurationHashing */ 0.01, OpenReturnAddressB);
			Hash(/* DurationNotHashing */ 0.01, /* DurationHashing */ 0.01, OpenReturnAddressC);
			Hash(/* DurationNotHashing */ 0.01, /* DurationHashing */ 0.01, OpenReturnAddressA);
			Hash(/* DurationNotHashing */ 0.01, /* DurationHashing */ 0.01, OpenReturnAddressB);
			Hash(/* DurationNotHashing */ 0.01, /* DurationHashing */ 0.01, OpenReturnAddressC);
		}
		const double ProbabilityA = Throttler.HashProbabilityFor(OpenReturnAddressA);
		const double ProbabilityB = Throttler.HashProbabilityFor(OpenReturnAddressB);
		const double ProbabilityC = Throttler.HashProbabilityFor(OpenReturnAddressC);

		for (int I = 0; I < 100; I++)
		{
			Hash(/* DurationNotHashing */ 0.02, /* DurationHashing */ 0.01, OpenReturnAddressA);
			Hash(/* DurationNotHashing */ 0.02, /* DurationHashing */ 0.01, OpenReturnAddressB);
			Hash(/* DurationNotHashing */ 0.02, /* DurationHashing */ 0.01, OpenReturnAddressC);
		}

		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressA) > ProbabilityA);
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressB) > ProbabilityB);
		REQUIRE(Throttler.HashProbabilityFor(OpenReturnAddressC) > ProbabilityC);
	}
}
