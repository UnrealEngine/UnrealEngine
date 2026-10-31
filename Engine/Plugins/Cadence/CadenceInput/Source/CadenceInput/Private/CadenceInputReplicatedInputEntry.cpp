// Copyright Epic Games, Inc. All Rights Reserved.

#include "CadenceInputReplicatedInputEntry.h"

#include "Engine/NetSerialization.h"

bool FVerseReplicatedInputEntry::NetSerialize(FArchive& Ar, class UPackageMap* Map, bool& bOutSuccess)
{
	bOutSuccess = UE::Net::SerializeQuantizedVector<100>(InputValue, Ar);

	// Whole milliseconds, packed: one byte under 128 ms, two under 16 s. Hold times are short and need the precision.
	uint32 ElapsedMilliseconds = 0;
	if (Ar.IsSaving())
	{
		ElapsedMilliseconds = static_cast<uint32>(FMath::Clamp<int64>(FMath::RoundToInt64(ElapsedTime * 1000.0), 0, MAX_uint32));
	}
	Ar.SerializeIntPacked(ElapsedMilliseconds);
	if (Ar.IsLoading())
	{
		ElapsedTime = static_cast<float>(ElapsedMilliseconds) * 0.001f;
	}

	Ar << TriggerEvent;
	Ar << ServerFrame;

	// The step fraction only travels with a frame.
	if (ServerFrame != INDEX_NONE)
	{
		Ar << ServerFrameFraction;
	}
	else if (Ar.IsLoading())
	{
		ServerFrameFraction = 0;
	}
	Ar.SerializeIntPacked64(SendIndex);

	// Two bits, the flags EVerseForwardedInputFlags has: a client's own sends always carry none.
	uint8 FlagBits = ForwardFlags & ForwardFlagsMask;
	Ar.SerializeBits(&FlagBits, ForwardFlagsBitCount);
	if (Ar.IsLoading())
	{
		ForwardFlags = FlagBits & ForwardFlagsMask;
	}

	ensure(bOutSuccess);
	// The archive's own error state counts too, without an ensure: a corrupt packet is the peer's fault, not this code's.
	bOutSuccess = bOutSuccess && !Ar.IsError();
	return bOutSuccess;
}
