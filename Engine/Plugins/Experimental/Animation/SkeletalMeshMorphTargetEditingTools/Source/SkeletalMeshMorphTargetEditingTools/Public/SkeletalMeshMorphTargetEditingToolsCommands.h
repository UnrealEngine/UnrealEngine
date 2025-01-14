// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Framework/Commands/Commands.h"

class FSkeletalMeshMorphTargetEditingToolsCommands : public TCommands<FSkeletalMeshMorphTargetEditingToolsCommands>
{
public:
	FSkeletalMeshMorphTargetEditingToolsCommands();


	TSharedPtr<FUICommandInfo> BeginMorphTargetTool;
	TSharedPtr<FUICommandInfo> BeginMorphTargetEditorTool;
	TSharedPtr<FUICommandInfo> BeginMorphTargetManagerTool;

	virtual void RegisterCommands() override;
};
