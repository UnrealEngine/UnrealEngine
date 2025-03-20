// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CineAssetProperties.generated.h"

/**
 * The properties required to configure a new cine asset after it has been created
 */
USTRUCT()
struct FCineAssetProperties
{
	GENERATED_BODY()

public:
	/** This level will be opened whenever the cine asset is opened. Defaults to the currently open level. This can be modified later. */
	UPROPERTY(EditAnywhere, Category = "TargetLevel", meta = (AllowedClasses = "/Script/Engine.World"))
	FSoftObjectPath Level;
};
