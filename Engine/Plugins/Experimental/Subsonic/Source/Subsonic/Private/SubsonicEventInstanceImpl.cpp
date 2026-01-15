// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicEventInstanceImpl.h"

#include "Components/AudioComponent.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"

FSubsonicEventInstanceImpl::FSubsonicEventInstanceImpl()
{
}

void FSubsonicEventInstanceImpl::PlaySound(const UObject* WorldContextObject, USoundBase* Sound)
{
	AudioComponents.Add(UGameplayStatics::SpawnSound2D(WorldContextObject, Sound));
}

void FSubsonicEventInstanceImpl::Stop()
{
	for (TWeakObjectPtr<UAudioComponent> AudioComponent : AudioComponents)
	{
		if (AudioComponent.IsValid())
		{
			AudioComponent->Stop();
		}
	}
}