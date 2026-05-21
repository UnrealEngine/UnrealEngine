// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"

/**
 * Editor-side module for OpenXR Spatial Entities.
 *
 * Exists so the plugin's .uplugin editor entry resolves cleanly. Reserved
 * for editor-only utilities such as developer-settings pages or in-editor
 * anchor visualization helpers; carries no behaviour today.
 */
class FOpenXRSpatialEntitiesEditorModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override {}
	virtual void ShutdownModule() override {}
};

IMPLEMENT_MODULE(FOpenXRSpatialEntitiesEditorModule, OpenXRSpatialEntitiesEditor);
