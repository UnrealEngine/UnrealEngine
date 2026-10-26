// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Framework/Commands/Commands.h"

/** Keyboard commands the formatter adds to every Blueprint editor. */
class FBlueprintGraphFormatterCommands : public TCommands<FBlueprintGraphFormatterCommands>
{
public:
	FBlueprintGraphFormatterCommands();

	virtual void RegisterCommands() override;

	/** Format the selected execution paths, or the whole focused graph when nothing is selected. Default key: F. */
	TSharedPtr<FUICommandInfo> FormatGraph;
};
