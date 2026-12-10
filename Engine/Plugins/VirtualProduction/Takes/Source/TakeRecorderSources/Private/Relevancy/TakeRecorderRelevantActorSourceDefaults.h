// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Misc/CoreMiscDefines.h"
#include "Relevancy/ITakeRecorderRelevancyMonitor.h"
#include "TakeRecorderRelevantActorEmptyIncludeBehavior.h"
#include "TakeRecorderRelevantSourceDefaults.h"
#include "UObject/ObjectMacros.h"
#include "UObject/SoftObjectPtr.h"

#include "TakeRecorderRelevantActorSourceDefaults.generated.h"

class AActor;

/**
 * Project-wide initial values for new Relevant Actor sources. The values are copied into a source once, when it is added, so
 * later changes here do not affect existing sources and a source can override every value.
 */
UCLASS(MinimalAPI, config = Game, defaultconfig, DisplayName = "Relevant Actors Recorder", Experimental)
class UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") UTakeRecorderRelevantActorSourceDefaults : public UTakeRecorderRelevantSourceDefaults
{
	GENERATED_BODY()

public:
	/** Classes a new source includes. When empty, EmptyIncludeBehavior decides which classes are considered. */
	UPROPERTY(Config, EditAnywhere, Category = "Relevancy")
	TArray<TSoftClassPtr<AActor>> IncludeActorClasses;

	/** What a new source does when it includes no classes. */
	UPROPERTY(Config, EditAnywhere, Category = "Relevancy")
	ETakeRecorderRelevantActorEmptyIncludeBehavior EmptyIncludeBehavior = ETakeRecorderRelevantActorEmptyIncludeBehavior::RecordNothing;

	/** Classes a new source excludes. */
	UPROPERTY(Config, EditAnywhere, Category = "Relevancy")
	TArray<TSoftClassPtr<AActor>> ExcludeActorClasses;

	/** Whether a new source considers spawned actors, existing actors or both. */
	UPROPERTY(Config, EditAnywhere, Category = "Relevancy", meta = (Bitmask, BitmaskEnum = "/Script/TakesCore.ETakeRecorderRelevancyCandidateFlags"))
	uint8 CandidateFlags = static_cast<uint8>(ETakeRecorderRelevancyCandidateFlags::Spawned | ETakeRecorderRelevancyCandidateFlags::Existing);
};
