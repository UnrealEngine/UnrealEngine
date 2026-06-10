// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "SolarisSettings.generated.h"

class UBlueprintFunctionLibrary;

UCLASS(config = Game, defaultconfig)
class USolarisGameSettings : public UObject
{
	GENERATED_BODY()

public:
	USolarisGameSettings();

	/// Names of classes or methods whose use we want to disallow
	UPROPERTY(config)
	TArray<FString> Blacklist;

	/// The maximum byte code length we allow per method
	/// Name is deliberately indescriptive to prevent "leaking"
	UPROPERTY(config)
	int32 MaxAllowedSize;
};