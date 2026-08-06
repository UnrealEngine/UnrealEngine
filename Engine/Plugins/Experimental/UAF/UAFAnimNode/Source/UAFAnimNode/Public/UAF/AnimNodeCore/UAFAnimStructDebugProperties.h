// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

#include "UAFAnimStructDebugProperties.generated.h"

// Struct for displaying traced properties in the details panel
// Details customization will look up all the traced properties of this Struct Instance, at the current scrub time and display them
USTRUCT()
struct FUAFAnimStructDebugProperties
{
	GENERATED_BODY()

	// Struct Id (Anim Node or Anim Op)
	UPROPERTY()
	int64 Id = 0;

	// Owning RunAnimNode graph instance.
	UPROPERTY()
	int64 GraphInstanceId = 0;
};
