// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassSignalTypes.h"
#include "Mass/EntityManager.h"

uint64 FMassSignalNameLookup::GetOrAddSignalName(const FName SignalName)
{
	int32 Index = SignalNames.Find(SignalName);
	if (Index == INDEX_NONE)
	{
		if (SignalNames.Num() >= MaxSignalNames)
		{
			return 0;
		}
		Index = SignalNames.Add(SignalName);
	}
	return 1ULL << Index;
}

void FMassSignalNameLookup::AddSignalToEntity(const FMassEntityHandle Entity, const uint64 SignalFlag)
{
	uint64& Signals = EntitySignals.FindOrAdd(Entity, 0);
	Signals |= SignalFlag;
}

void FMassSignalNameLookup::GetSignalsForEntity(const FMassEntityHandle Entity, TArray<FName>& OutSignals) const
{
	OutSignals.Reset();
	if (const uint64* Signals = EntitySignals.Find(Entity))
	{
		const uint64 Start = FMath::CountTrailingZeros64(*Signals);
		const uint64 End = FMath::CountLeadingZeros64(*Signals);
		for (uint64 i = Start; i < 64 - End; i++)
		{
			const uint64 SignalFlag = 1ULL << i;
			if ((*Signals) & SignalFlag)
			{
				OutSignals.Add(SignalNames[(uint32)i]);
			}
		}
	}
}

uint64 FMassSignalNameLookup::FindSignalFlag(const FName SignalName) const
{
	const int32 Index = SignalNames.Find(SignalName);
	return Index != INDEX_NONE ? 1ULL << Index : 0;
}

uint64 FMassSignalNameLookup::GetSignalFlagsForEntity(const FMassEntityHandle Entity) const
{
	const uint64* Signals = EntitySignals.Find(Entity);
	return Signals ? *Signals : 0;
}

uint64 FMassSignalNameLookup::GetRegisteredSignalFlags() const
{
	const int32 NumNames = SignalNames.Num();
	return NumNames >= MaxSignalNames ? ~0ULL : (1ULL << NumNames) - 1;
}

void FMassSignalNameLookup::Reset()
{
	SignalNames.Reset();
	EntitySignals.Reset();
}