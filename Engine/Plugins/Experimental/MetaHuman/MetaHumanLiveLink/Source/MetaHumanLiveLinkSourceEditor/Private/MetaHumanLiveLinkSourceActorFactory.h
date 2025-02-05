// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ActorFactories/ActorFactory.h"

#include "MetaHumanLiveLinkSourceActorFactory.generated.h"



UCLASS(MinimalAPI, config = Editor)
class UMetaHumanLiveLinkSourceActorFactory : public UActorFactory
{
	GENERATED_UCLASS_BODY()

	virtual void PostSpawnActor(UObject* InAsset, AActor* InNewActor) override;
};
