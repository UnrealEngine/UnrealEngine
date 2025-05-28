// Copyright Epic Games, Inc. All Rights Reserved.

#include "SpatialReadinessVolumeComponent.h"
#include "SpatialReadinessSubsystem.h"
#include "Engine/World.h"


void USpatialReadinessVolumeComponent::BeginPlay()
{
	Super::BeginPlay();

	if (UWorld* World = GetWorld())
	{
		if (USpatialReadiness* SpatialReadiness = World->GetSubsystem<USpatialReadiness>())
		{
			ReadinessVolume = SpatialReadiness->AddReadinessVolume(Bounds, Description);

			SetReadiness(bStartReady);
		}
	}
}

void USpatialReadinessVolumeComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	Super::EndPlay(EndPlayReason);

	ReadinessVolume.MarkReady();
}

bool USpatialReadinessVolumeComponent::IsReady() const
{
	return ReadinessVolume.IsReady();
}

void USpatialReadinessVolumeComponent::MarkReady()
{
	ReadinessVolume.MarkReady();
}

void USpatialReadinessVolumeComponent::MarkUnready()
{
	ReadinessVolume.MarkUnready();
}

void USpatialReadinessVolumeComponent::SetReadiness(bool bIsReady)
{
	if (bIsReady)
	{
		MarkReady();
	}
	else
	{
		MarkUnready();
	}
}

void USpatialReadinessVolumeComponent::SetDescription(const FString& InDescription)
{
	ReadinessVolume.SetDescription(InDescription);
}

void USpatialReadinessVolumeComponent::SetBounds(const FBox& InBounds)
{
	ReadinessVolume.SetBounds(InBounds);
}
