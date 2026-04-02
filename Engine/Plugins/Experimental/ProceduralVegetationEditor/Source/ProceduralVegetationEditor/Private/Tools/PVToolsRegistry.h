// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "InteractiveTool.h"

#include "DataTypes/PVData.h"

#include "UObject/ObjectPtr.h"

class UPVBaseSettings;
class UPVBaseInteractiveTool;
class UInteractiveToolManager;
class UEditorInteractiveToolsContext;

class FPVToolsRegistry
{
public:
	FPVToolsRegistry(const TObjectPtr<UEditorInteractiveToolsContext>& InToolsContext);

	/*
	 * Register all PVE Tools in this function
	 */
	void RegisterTools();

	/*
	 * Unregister all PVE Tools in this function
	 */
	void UnregisterTools();

	/*
	 * Starts the corresponding tool for the settings
	 */
	bool StartToolForNode(const TObjectPtr<UPVBaseSettings>& NodeSettings, const TObjectPtr<const UPVData>& InData = nullptr);

	/*
	 * Stops the current running tool, if any
	 */
	bool ShutdownCurrentTool(EToolShutdownType ShutdownType = EToolShutdownType::Accept);
	
	/*
	 * Checks if there is a tool running
	 */
	bool HasActiveTool();

private:

	void RegisterNodeTool(TSubclassOf<UPVBaseInteractiveTool> ToolClass, TSubclassOf<UPVBaseSettings> NodeClass);

protected:
	TMap<TObjectPtr<UClass>, FString> NodeSettingsToToolMapping;
	
	TObjectPtr<UEditorInteractiveToolsContext> ToolsContext = nullptr;

	TObjectPtr<UInteractiveToolManager> ToolManager = nullptr;
};
