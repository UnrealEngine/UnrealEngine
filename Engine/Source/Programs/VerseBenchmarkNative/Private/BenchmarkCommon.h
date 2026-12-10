// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

// Shared helpers for the closed-mode native benchmark workloads.
//
// The workloads deliberately keep their state in C++ objects that outlive each call (like engine
// state owned by actors and components), so that writes made from closed-mode natives must be
// recorded by AutoRTFM. All simulation state is fixed-point integer, so checksums are identical on
// every platform and compiler.
namespace verse::BenchmarkCommon
{
// Marsaglia's xorshift64 generator. Small, fast and fully deterministic.
struct FRandom
{
	uint64 State = 0x9E3779B97F4A7C15ull;

	void Seed(int64 InSeed)
	{
		State = static_cast<uint64>(InSeed) * 0x9E3779B97F4A7C15ull + 0x632BE59BD9B4E019ull;
		if (State == 0)
		{
			State = 1;
		}
	}

	uint64 Next()
	{
		State ^= State << 13;
		State ^= State >> 7;
		State ^= State << 17;
		return State;
	}

	// Returns a value in [0, Bound).
	int32 Range(int32 Bound)
	{
		return static_cast<int32>(Next() % static_cast<uint64>(Bound));
	}

	// Returns a value in [Min, Max].
	int32 Between(int32 Min, int32 Max)
	{
		return Min + Range(Max - Min + 1);
	}
};

// Order-dependent 64-bit hash accumulator (FNV-1a style mixing over 64-bit words).
struct FChecksum
{
	uint64 Value = 0xCBF29CE484222325ull;

	void Add(int64 Word)
	{
		Value ^= static_cast<uint64>(Word);
		Value *= 0x100000001B3ull;
		Value ^= Value >> 29;
	}

	// Verse ints are 64-bit signed; drop the top bit so the result is always non-negative.
	int64 Get() const
	{
		return static_cast<int64>(Value & 0x7FFFFFFFFFFFFFFFull);
	}
};
} // namespace verse::BenchmarkCommon
