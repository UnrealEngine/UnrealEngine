// Copyright Epic Games, Inc. All Rights Reserved.

#include "WorkspaceNavigation.h"

void FWorkspaceNavigationRequest::SetDetailsPropertyPath(const FString& InPropertyPath)
{
	DetailsPropertyPath.FromString(InPropertyPath);
}
