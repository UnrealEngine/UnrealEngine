// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InteractiveToolBuilder.h"

#include "PCGInteractiveToolBuilder.generated.h"

UCLASS()
class PCGEDITOR_API UPCGInteractiveToolBuilder : public UInteractiveToolBuilder
{
	GENERATED_BODY()

public:
	// ~Begin UInteractiveToolBuilder interface
	virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override;
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;
	virtual void PostBuildTool(UInteractiveTool* Tool, const FToolBuilderState& SceneState) const override;
	// ~End UInteractiveToolBuilder interface
};
