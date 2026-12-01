// Copyright Epic Games, Inc. All Rights Reserved.

#include "WaterInputsSubsystem.h"

#include "Inputs/IWaterInput.h"
#include "ProfilingDebugging/ResourceSize.h"
#include "UObject/WeakObjectPtrTemplates.h"

void UWaterInputsSubsystem::GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize)
{
	Super::GetResourceSizeEx(CumulativeResourceSize);
	CumulativeResourceSize.AddDedicatedSystemMemoryBytes(Inputs.GetAllocatedSize() + NotReadyInputs.GetAllocatedSize() + RegistrationIds.GetAllocatedSize());
}

void UWaterInputsSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	bAcceptingRegistrations = true;
}

void UWaterInputsSubsystem::Deinitialize()
{
	bAcceptingRegistrations = false;
	UnregisterAllWaterInputs();
	Super::Deinitialize();
}

void UWaterInputsSubsystem::Tick(float DeltaTime)
{
	check(IsInGameThread());
	for (int32 Index = NotReadyInputs.Num() - 1; Index >= 0; --Index)
	{
		const IWaterInput* Input = Cast<IWaterInput>(NotReadyInputs[Index]);
		if (!Input)
		{
			NotReadyInputs.RemoveAtSwap(Index);
			continue;
		}

		if (Input->IsReady())
		{
			if (ensure(!Inputs.Contains(NotReadyInputs[Index])))
			{
				Inputs.Add(NotReadyInputs[Index]);
			}

			NotReadyInputs.RemoveAtSwap(Index);
		}
	}
}

FWaterInputHandle UWaterInputsSubsystem::RegisterWaterInput(const UObject* InInput)
{
	check(IsInGameThread());
	if (!bAcceptingRegistrations)
	{
		return nullptr;
	}

	const IWaterInput* WaterInput = Cast<IWaterInput>(InInput);
	if (!ensure(WaterInput))
	{
		return nullptr;
	}

	if (WaterInput->IsReady())
	{
		NotReadyInputs.Remove(InInput);

		if (!Inputs.Contains(InInput))
		{
			Inputs.Add(InInput);
		}
	}
	else
	{
		Inputs.Remove(InInput);

		NotReadyInputs.AddUnique(InInput);
	}

	const uint64 RegistrationId = NextRegistrationId++;
	check(RegistrationId != 0);

	const FObjectKey InputKey(InInput);
	RegistrationIds.Add(InputKey, RegistrationId);

	return FWaterInputHandle(new FWaterInputRegistration(FWaterInputRegistration::EReleaseThread::Game, [WeakThis = TWeakObjectPtr<UWaterInputsSubsystem>(this), InputKey, RegistrationId]()
	{
		if (UWaterInputsSubsystem* Subsystem = WeakThis.Get())
		{
			Subsystem->UnregisterWaterInput(InputKey, RegistrationId);
		}
	}));
}

void UWaterInputsSubsystem::UnregisterWaterInput(FObjectKey InputKey, uint64 RegistrationId)
{
	check(IsInGameThread());
	const uint64* CurrentId = RegistrationIds.Find(InputKey);
	if (!CurrentId || *CurrentId != RegistrationId)
	{
		return;
	}

	RegistrationIds.Remove(InputKey);

	const auto MatchesInput = [InputKey](const TObjectPtr<const UObject>& Input) { return !Input || FObjectKey(Input.Get()) == InputKey; };
	NotReadyInputs.RemoveAll(MatchesInput);
	Inputs.RemoveAll(MatchesInput);
}

void UWaterInputsSubsystem::UnregisterAllWaterInputs()
{
	check(IsInGameThread());
	RegistrationIds.Reset();
	NotReadyInputs.Empty();
	Inputs.Empty();
}
