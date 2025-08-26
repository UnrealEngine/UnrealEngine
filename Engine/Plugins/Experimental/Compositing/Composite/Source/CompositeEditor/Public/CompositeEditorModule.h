// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "LevelEditor.h"
#include "Logging/LogMacros.h"
#include "Modules/ModuleManager.h"

/** Log category for this module. */
DECLARE_LOG_CATEGORY_EXTERN(LogCompositeEditor, Log, All);

class FCompositeEditorModule : public IModuleInterface
{
public:
	
	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	/** Called after the engine has initialized. */
	void OnPostEngineInit();

	/** Called when an Actor has been added to a level. */
	void OnLevelActorAdded(AActor* InActor);

private:
	void RegisterTabSpawners();
	void UnregisterTabSpawners();

	void RegisterCustomizations();
	void UnregisterCustomizations();

private:
	FDelegateHandle OnTabManagerChangedDelegateHandle;
};
