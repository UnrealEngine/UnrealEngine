// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseInputReplicatedInputEntry.h"

#include "Engine/NetSerialization.h"

bool FVerseReplicatedInputEntry::NetSerialize(FArchive& Ar, class UPackageMap* Map, bool& bOutSuccess)
{
	bOutSuccess &= UE::Net::SerializeQuantizedVector<100>(InputValue, Ar);

	// Whole milliseconds, packed: one byte under 128 ms, two under 16 s. Hold times are short and need the precision.
	uint32 ElapsedMilliseconds = 0;
	if (Ar.IsSaving())
	{
		ElapsedMilliseconds = static_cast<uint32>(FMath::Clamp<int64>(FMath::RoundToInt64(ElapsedTime * 1000.0), 0, MAX_uint32));
	}
	Ar.SerializeIntPacked(ElapsedMilliseconds);
	if (Ar.IsLoading())
	{
		ElapsedTime = ElapsedMilliseconds * 0.001f;
	}

	Ar << TriggerEvent;
	Ar << ServerFrame;
	Ar.SerializeIntPacked64(SendIndex);

	// Two bits, the flags EVerseForwardedInputFlags has: a client's own sends always carry none.
	uint8 FlagBits = ForwardFlags & ForwardFlagsMask;
	Ar.SerializeBits(&FlagBits, ForwardFlagsBitCount);
	if (Ar.IsLoading())
	{
		ForwardFlags = FlagBits & ForwardFlagsMask;
	}

	ensure(bOutSuccess);
	return bOutSuccess;
}
