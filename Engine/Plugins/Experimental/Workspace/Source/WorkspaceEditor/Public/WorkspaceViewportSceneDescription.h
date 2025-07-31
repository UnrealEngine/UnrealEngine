// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "WorkspaceViewportSceneDescription.generated.h"

UCLASS()
class WORKSPACEEDITOR_API UWorkspaceViewportSceneDescription : public UObject
{
	GENERATED_BODY()

public:
	FSimpleMulticastDelegate& GetOnConfigChanged();

protected:
	void BroadcastOnConfigChanged();

private:
	FSimpleMulticastDelegate OnConfigChanged;
};