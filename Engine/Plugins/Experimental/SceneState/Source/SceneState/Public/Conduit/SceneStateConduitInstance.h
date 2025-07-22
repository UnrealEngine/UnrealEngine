// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "StructUtils/PropertyBag.h"
#include "SceneStateConduitInstance.generated.h"

/** Instance data of a conduit */
USTRUCT()
struct FSceneStateConduitInstance
{
	GENERATED_BODY()

	UPROPERTY()
	bool bInitialized = false;
};
