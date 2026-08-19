// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "WorkspaceNavigation.h"
#include "UAFFunctionNavigationRequest.generated.h"

// Navigation payload for a function: the node to open and select in the Functions outliner.
USTRUCT()
struct FUAFFunctionNavigationRequest : public FWorkspaceNavigationRequest
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid EntryGuid;

	UPROPERTY()
	FName FunctionName;
};
