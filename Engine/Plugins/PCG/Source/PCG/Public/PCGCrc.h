// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Crc.h"
#include "Templates/TypeHash.h"
#include "UObject/NameTypes.h"

#include "PCGCrc.generated.h"

/** Crc with valid flag and helper functionality. */
USTRUCT()
struct FPCGCrc
{
	GENERATED_BODY()

	/** Creates an invalid Crc. */
	FPCGCrc() = default;

	/** Initializes a valid Crc set to InValue. */
	explicit FPCGCrc(uint32 InValue)
		: Value(InValue)
		, bValid(true)
	{
	}

	bool IsValid() const { return bValid; }

	uint32 GetValue() const { return Value; }

	/** Combines another Crc into this Crc to chain them. */
	void Combine(const FPCGCrc& InOtherCrc)
	{
#if WITH_EDITOR
		ensure(IsValid() && InOtherCrc.IsValid());
#endif

		Value = CombineHash(Value, InOtherCrc.Value);
	}

	/** Combines another Crc value into this Crc to chain them. */
	void Combine(uint32 InOtherCrcValue)
	{
#if WITH_EDITOR
		ensure(IsValid());
#endif

		Value = CombineHash(Value, InOtherCrcValue);
	}

	/** Compares Crc. This and other Crc should be valid (but may not be for old data). */
	bool operator==(const FPCGCrc& InOtherCrc) const
	{
		return IsValid() && InOtherCrc.IsValid() && Value == InOtherCrc.Value;
	}

private:
	// A private, frozen copy of Core's current HashCombineFast (HashMixStep + HashMixFinalize's Murmur3
	// fmix32), kept here because Value/bValid below are plain UPROPERTYs (see UPCGManagedResource::Crc)
	// that serialize with the level and get compared on load to detect stale generated PCG content.
	// Core's HashCombineFast is documented as being for values that "don't leave the running process"
	// and is free to change its mixing at any time (it did, in CL 55267603); calling it directly here
	// would invalidate every saved Crc whenever Core's mixing changes, so we copy its formula by value
	// instead of by reference.
	static constexpr uint32 CombineHash(uint32 A, uint32 B)
	{
		uint32 Hash = A ^ (B + 0x9e3779b9 + (A << 6) + (A >> 2));

		// Murmur3 fmix32, frozen from HashMixFinalize/MurmurFinalize32.
		Hash ^= Hash >> 16;
		Hash *= 0x85ebca6b;
		Hash ^= Hash >> 13;
		Hash *= 0xc2b2ae35;
		Hash ^= Hash >> 16;

		return Hash;
	}

	/** Crc32 value. */
	UPROPERTY(VisibleAnywhere, Category = Crc)
	uint32 Value = 0;

	UPROPERTY(VisibleAnywhere, Category = Crc)
	bool bValid = false;
};
