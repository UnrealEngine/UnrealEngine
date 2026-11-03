// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GameFramework/Actor.h"
#include "StructUtils/InstancedStruct.h"
#include "AnimGenOfflineCharacterPlaybackFixtures.generated.h"

class USkeletalMeshComponent;

UCLASS(Hidden)
class AAnimGenOfflineCharacterTestActor : public AActor
{
	GENERATED_BODY()

public:
	AAnimGenOfflineCharacterTestActor();

	UPROPERTY()
	TObjectPtr<USkeletalMeshComponent> MainBody;

	UPROPERTY(EditAnywhere, Category = "Test")
	FInstancedStruct InstancePayload;

};
