// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Notify/UAFAnimNotify.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"
#include "UAFSpawnModifierNotifyState.generated.h"

struct FUAFNotifyPayload;

#define UE_API UAFANIMNODE_API

/** Base for immediate notifies that spawn a modifier node injected at a named site. */
UCLASS(MinimalAPI, Abstract, Blueprintable, Const, hidecategories=Object, collapsecategories)
class UUAFSpawnModifierNotifyState : public UUAFAnimNotifyState
{
	GENERATED_BODY()

public:
	UE_API UUAFSpawnModifierNotifyState(const FObjectInitializer& ObjectInitializer);

	// Builds the modifier node desc spawned for this span.
	// Provided payload should not be captured like any other payload, instead bake any info needed into the desc.
	UE_API virtual TInstancedStruct<UE::UAF::FUAFAnimNodeDesc> MakeModifierNodeDesc(const FUAFNotifyPayload& InPayload) const;

	// Tag of the injection site to add our modifier at.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Injection")
	FGameplayTag SiteTag;
};

#undef UE_API
