// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "WorkspaceNavigation.h"
#include "PropertyBindingPath.h"
#include "UAFStateTreeNavigationRequest.generated.h"

// Navigation payload for a binding on a state-tree node (task/condition). A distinct request type because state-tree focus is binding-path based
USTRUCT()
struct FUAFStateTreeNavigationRequest : public FWorkspaceNavigationRequest
{
	GENERATED_BODY()

	UPROPERTY()
	FPropertyBindingPath BindingPath;
};
