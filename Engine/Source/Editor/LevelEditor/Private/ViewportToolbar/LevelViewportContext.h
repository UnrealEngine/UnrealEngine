// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "SLevelViewport.h"
#include "LevelEditorMenuContext.h"

#include "LevelViewportContext.generated.h"

// Inherits from ULevelViewportToolBarContext for backwards compatability.
UCLASS()
class LEVELEDITOR_API ULevelViewportContext : public ULevelViewportToolBarContext
{
	GENERATED_BODY()

public:
	TWeakPtr<SLevelViewport> LevelViewport;
	
	virtual FLevelEditorViewportClient* GetLevelViewportClient() const override;
};
