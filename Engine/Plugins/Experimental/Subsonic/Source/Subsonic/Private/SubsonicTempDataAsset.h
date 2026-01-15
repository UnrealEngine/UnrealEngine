// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DataAsset.h"

#include "SubsonicTempDataAsset.generated.h"

class USoundBase;

/**
* Dumb placeholder for subsonic event handlers
*/
UCLASS(MinimalAPI, BlueprintType)
class USubsonicTempDataAsset final : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category="Subsonic")
	TMap<FName, TObjectPtr<USoundBase>> EventHandlers;
};
