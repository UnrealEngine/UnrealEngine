// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "StructUtils/InstancedStruct.h"

#include "SubsonicEventHandler.generated.h"


USTRUCT(MinimalAPI, BlueprintType, meta = (Hidden))
struct FSubsonicEventActionBase
{
	GENERATED_BODY()

	virtual ~FSubsonicEventActionBase() = default;

	virtual void Execute() const { }
};


USTRUCT(MinimalAPI, BlueprintType)
struct FSubsonicEventActionData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Subsonic")
	TInstancedStruct<FSubsonicEventActionBase> Action;
};


USTRUCT(MinimalAPI, BlueprintType)
struct FSubsonicEventDefinition
{
	GENERATED_BODY()

	virtual ~FSubsonicEventDefinition() = default;

	void Execute() const;

	UPROPERTY(EditAnywhere, Category = "Subsonic")
	TArray<FSubsonicEventActionData> Actions;
};

USTRUCT(MinimalAPI, BlueprintType)
struct FSubsonicEventData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Subsonic")
	TInstancedStruct<FSubsonicEventDefinition> Event;
};

/**
* Dumb placeholder for subsonic event handlers
*/
UCLASS(MinimalAPI, BlueprintType)
class USubsonicEventHandler final : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Subsonic")
	TMap<FName, FSubsonicEventData> EventHandlers;
};
