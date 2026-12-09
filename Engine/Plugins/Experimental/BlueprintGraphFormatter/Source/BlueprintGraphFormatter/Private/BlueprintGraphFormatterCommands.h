// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Framework/Commands/Commands.h"

/** Keyboard commands the formatter adds to every Blueprint editor. */
class FBlueprintGraphFormatterCommands : public TCommands<FBlueprintGraphFormatterCommands>
{
public:
	FBlueprintGraphFormatterCommands();

	virtual void RegisterCommands() override;

	/** Format the selected execution paths, or the whole focused graph when nothing is selected. Default key: G. */
	TSharedPtr<FUICommandInfo> FormatGraph;
};
