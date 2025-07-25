// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaDataLinkActor.h"
#include "AvaDataLinkInstance.h"

void AAvaDataLinkActor::ExecuteDataLinkInstances()
{
	for (UAvaDataLinkInstance* DataLinkInstance: DataLinkInstances)
	{
		if (DataLinkInstance)
		{
			DataLinkInstance->Execute();
		}
	}
}

void AAvaDataLinkActor::StopDataLinkInstances()
{
	for (UAvaDataLinkInstance* DataLinkInstance: DataLinkInstances)
	{
		if (DataLinkInstance)
		{
			DataLinkInstance->Stop();
		}
	}
}

void AAvaDataLinkActor::BeginPlay()
{
	Super::BeginPlay();

	if (bExecuteOnBeginPlay)
	{
		ExecuteDataLinkInstances();
	}
}

#if WITH_EDITOR
FString AAvaDataLinkActor::GetDefaultActorLabel() const
{
	return TEXT("Motion Design Data Link Actor");
}
#endif
