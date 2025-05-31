// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "SLevelViewport.h"
#include "LevelEditorMenuContext.h"

#include "LevelViewportContext.generated.h"

#define UE_API LEVELEDITOR_API

UCLASS(MinimalAPI)
class ULevelViewportContext : public UObject
{
	GENERATED_BODY()

public:
	TWeakPtr<SLevelViewport> LevelViewport;
};

// Customizes ULevelViewportToolBarContext for backwards compatability
// TODO: Remove this once the old toolbars are deprecated.
UCLASS(MinimalAPI)
class ULegacyLevelViewportToolbarContext : public ULevelViewportToolBarContext
{
	GENERATED_BODY()
	
public:
	TWeakPtr<SLevelViewport> LevelViewport;
	
	UE_API virtual FLevelEditorViewportClient* GetLevelViewportClient() const override;
};

#undef UE_API
