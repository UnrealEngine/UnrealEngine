// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Framework/Commands/Commands.h"

/**
 * 
 */
class DIRECTMESHCONTROL_API FDirectMeshControlCommands : public TCommands<FDirectMeshControlCommands>
{
public:
	FDirectMeshControlCommands();

	TSharedPtr<FUICommandInfo> BeginDirectMeshPolygroupTool;
	TSharedPtr<FUICommandInfo> BeginDirectMeshControlTool;

	/**
	 * Initialize commands
	 */
	virtual void RegisterCommands() override;
};