// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
