// Copyright Epic Games, Inc. All Rights Reserved.

#include "FFTOceanPatchSubsystem.h"
#include "ShallowWaterRiverSettings.h"
#include "Engine/World.h"

UFFTOceanPatchSubsystem::UFFTOceanPatchSubsystem()
{
}

bool UFFTOceanPatchSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	TObjectPtr<UShallowWaterRiverSettings> TmpSettings = GetMutableDefault<UShallowWaterRiverSettings>();
	if (TmpSettings && !TmpSettings->UseFFTPatch)
	{
		return false;
	}

		if (!FApp::CanEverRender() || IsRunningDedicatedServer())
	{
		return false;
	}

	// IsRunningDedicatedServer() is a static check and doesn't work in PIE "As Client' mode where both a server and a client are run
	if (UWorld* World = Cast<UWorld>(Outer))
	{
		if (World->IsNetMode(NM_DedicatedServer))
		{
			return false;
		}
	}
	
	return Super::ShouldCreateSubsystem(Outer);	
}

void UFFTOceanPatchSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	FFTOceanPatchActor = nullptr;
}

TStatId UFFTOceanPatchSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UFFTOceanPatchSubsystem, STATGROUP_Tickables);
}

TObjectPtr<AFFTOceanPatchActor> UFFTOceanPatchSubsystem::GetFFTOceanPatchActor(UWorld *InWorld)
{
	if (FFTOceanPatchActor == nullptr)
	{
		FFTOceanPatchActor = NewObject<AFFTOceanPatchActor>((UObject*) InWorld, NAME_None, RF_Transient);

		if (FFTOceanPatchActor != nullptr)
		{
			FFTOceanPatchActor->PostLoad();
			FFTOceanPatchActor->Initialize(InWorld);

			if (!FFTOceanPatchActor->IsInitialized())
			{
				FFTOceanPatchActor = nullptr;

				return nullptr;
			}
		}
		else
		{
			return nullptr;
		}		
	}

	return FFTOceanPatchActor;
}
