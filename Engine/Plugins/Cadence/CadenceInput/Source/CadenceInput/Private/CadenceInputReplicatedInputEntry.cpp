// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CadenceInputReplicatedInputEntry.h"

#include "CadenceInputReplicatedInputEntryEncoding.h"
#include "Engine/NetSerialization.h"

bool FVerseReplicatedInputEntry::NetSerialize(FArchive& Ar, class UPackageMap* Map, bool& bOutSuccess)
{
	using namespace UE::CadenceInput::Private;

	FVector Value = Ar.IsSaving() ? InputValue : FVector::ZeroVector;
	if (Ar.IsSaving() && Value.ContainsNaN())
	{
		logOrEnsureNanError(TEXT("%s"), TEXT("FVerseReplicatedInputEntry::NetSerialize: InputValue isn't finite. Clearing for safety."));
		Value = FVector::ZeroVector;
	}
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		double Component = Value[Axis];
		uint8 bNonZero = Component != 0.0 ? 1 : 0;
		Ar.SerializeBits(&bNonZero, 1);
		if (bNonZero == 0)
		{
			Value[Axis] = 0.0;
			continue;
		}
		int32 Steps = 0;
		uint8 bOnGrid = (Ar.IsSaving() && GetValueGridSteps(Component, Steps)) ? 1 : 0;
		Ar.SerializeBits(&bOnGrid, 1);
		if (bOnGrid != 0)
		{
			uint32 BiasedSteps = Ar.IsSaving() ? static_cast<uint32>(Steps + ValueGridBias) : 0U;
			Ar.SerializeBits(&BiasedSteps, ValueGridBits);
			Component = GetValueFromGridSteps(static_cast<int32>(BiasedSteps) - ValueGridBias);
		}
		else
		{
			uint8 bFloatExact = IsFloatExact(Component) ? 1 : 0;
			Ar.SerializeBits(&bFloatExact, 1);
			if (bFloatExact != 0)
			{
				float AsFloat = static_cast<float>(Component);
				Ar << AsFloat;
				Component = AsFloat;
			}
			else
			{
				Ar << Component;
			}
		}
		Value[Axis] = Component;
	}
	if (Ar.IsLoading())
	{
		if (Value.ContainsNaN())
		{
			logOrEnsureNanError(TEXT("%s"), TEXT("FVerseReplicatedInputEntry::NetSerialize: received InputValue isn't finite. Clearing for safety."));
			Value = FVector::ZeroVector;
		}
		InputValue = Value;
	}

	float Elapsed = Ar.IsSaving() ? SanitizeElapsedTime(ElapsedTime) : 0.0f;
	uint8 bElapsedNonZero = Elapsed != 0.0f ? 1 : 0;
	Ar.SerializeBits(&bElapsedNonZero, 1);
	if (bElapsedNonZero != 0)
	{
		uint32 ElapsedSteps = 0;
		uint8 bElapsedOnGrid = (Ar.IsSaving() && GetElapsedGridSteps(Elapsed, ElapsedSteps)) ? 1 : 0;
		Ar.SerializeBits(&bElapsedOnGrid, 1);
		if (bElapsedOnGrid != 0)
		{
			Ar.SerializeIntPacked(ElapsedSteps);
			Elapsed = GetElapsedFromGridSteps(ElapsedSteps);
		}
		else
		{
			Ar << Elapsed;
		}
	}
	if (Ar.IsLoading())
	{
		ElapsedTime = bElapsedNonZero != 0 ? SanitizeElapsedTime(Elapsed) : 0.0f;
	}

	uint32 TriggerEventIndex = Ar.IsSaving() ? GetTriggerEventIndex(static_cast<uint8>(TriggerEvent)) : 0U;
	Ar.SerializeBits(&TriggerEventIndex, TriggerEventIndexBits);
	if (TriggerEventIndex == TriggerEventEscapeIndex)
	{
		Ar << TriggerEvent;
	}
	else if (Ar.IsLoading())
	{
		TriggerEvent = static_cast<ETriggerEvent>(GetTriggerEventFromIndex(TriggerEventIndex));
	}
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

	// The archive's own error state counts, without an ensure: a corrupt packet is the peer's fault, not this code's.
	bOutSuccess = !Ar.IsError();
	return bOutSuccess;
}
