// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Delegates/IDelegateInstance.h"
#include "InputCoreTypes.h"
#include "Modules/ModuleInterface.h"

/** Registers the Format Graph command on every Blueprint editor and runs the formatter when it fires. */
class FBlueprintGraphFormatterModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	void MapCommands();
	void ExecuteFormat();
	/** The Format Graph command: a press in a graph formats on release, so a held key can still click-spawn a node. */
	void ExecuteFormatFromKey();
	void ExecuteFormatOn(const struct FActiveGraphContext& Context);
	bool CanFormat() const;
	void Diagnose();
	/** The key currently bound to Format Graph, honoring user rebinds. */
	struct FKey FormatKey() const;
	FString FormatKeyName() const;

	FDelegateHandle PostEngineInitHandle;
	TArray<class IConsoleObject*> ConsoleCommands;
	TSharedPtr<class FFormatterKeyTrace> KeyTrace;
};
