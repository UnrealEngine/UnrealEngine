// Copyright Epic Games, Inc. All Rights Reserved.

#include "WaterAdvancedEditorModule.h"
#include "WaterInputPaintCommands.h"
#include "Modules/ModuleManager.h"

DEFINE_LOG_CATEGORY(LogWaterAdvancedEditor);

#define LOCTEXT_NAMESPACE "WaterAdvancedEditor"

// WaterAdvancedEditor hosts editor-only tooling for the WaterAdvanced plugin (the shallow water
// input-painting editor mode). The UWaterInputPaintEdMode UCLASS is auto-discovered by the level
// editor mode manager; we only need to register the mode's tool commands here.
void FWaterAdvancedEditorModule::StartupModule()
{
	FWaterInputPaintCommands::Register();
}

void FWaterAdvancedEditorModule::ShutdownModule()
{
	FWaterInputPaintCommands::Unregister();
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FWaterAdvancedEditorModule, WaterAdvancedEditor);
