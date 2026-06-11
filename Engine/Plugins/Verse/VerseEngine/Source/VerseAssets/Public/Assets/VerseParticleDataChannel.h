// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Assets/AssetTypes.h"
#include "GameFramework/Actor.h"
#include "StructUtils/InstancedStruct.h"

#include "VerseParticleDataChannel.generated.h"

USTRUCT()
struct FParticleDataChannelReplicationPayload
{
	GENERATED_BODY()

	UPROPERTY()
	TObjectPtr<UVerseAssetPtr> DataChannelAsset;

	UPROPERTY()
	FInstancedStruct Payload;
};

UCLASS(MinimalAPI, Transient)
class AParticleDataChannelReplication : public AActor
{
	GENERATED_BODY()

public:
	AParticleDataChannelReplication(const FObjectInitializer& ObjectInitializer);

	UFUNCTION(NetMulticast, Reliable)
	void Client_ReceivePayload(const FParticleDataChannelReplicationPayload& Payload);
};
