// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "WorkspaceNavigation.h"
#include "UAFVariableNavigationRequest.generated.h"

// Navigation payload for a variable: the entry to select in the Variables outliner.
USTRUCT()
struct FUAFVariableNavigationRequest : public FWorkspaceNavigationRequest
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid EntryGuid;

	UPROPERTY()
	FName VariableName;
};
