// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Iris/Serialization/NetSerializer.h"
#include "GameplayEffectTypes.h"
#include "Iris/ReplicationState/PropertyReplicationState.h"
#include "Iris/ReplicationSystem/ReplicationFragment.h"

#include "CoreMinimal.h"
#include "Engine/HitResult.h"
#include "UObject/ObjectMacros.h"
#include "UObject/Class.h"
#include "Engine/NetSerialization.h"
#include "Engine/EngineTypes.h"
#include "GameFramework/Actor.h"

#include "GameplayTagCountContainerNetSerializer.generated.h"

USTRUCT()
struct FGameplayTagCountContainerNetSerializerConfig : public FNetSerializerConfig
{
GENERATED_BODY()
};

USTRUCT()
struct FNetGameplayTagCountContainerStateForNetSerialize
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FGameplayTagCountItem> TagStates;

	void CopyFromTagCountContainer(const FGameplayTagCountContainer& Container);

	bool operator== (const FNetGameplayTagCountContainerStateForNetSerialize& Other) const
	{
		return TagStates == Other.TagStates;
	}
};

namespace UE::Net
{

UE_NET_DECLARE_SERIALIZER(FGameplayTagCountContainerNetSerializer, GAMEPLAYABILITIES_API);

}
