// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "VerseFileCreationConfig.generated.h"

/** Parameters for creating a verse file */
USTRUCT()
struct FVerseFileCreationConfig
{
public:
	GENERATED_BODY()

	FVerseFileCreationConfig() {}

	UPROPERTY(Transient)
	FString FileContent;
};
