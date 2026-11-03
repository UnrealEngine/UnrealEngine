// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"

/**
 * Hosts the plugin's global shaders and owns the /Plugin/MeshModelingToolset shader source
 * mapping. Loads at PostConfigInit because both must happen before the global shader map compiles,
 * and the modules consuming these shaders cannot move to that phase: ModelingComponents'
 * StartupModule loads GeometryFramework, which in turn LoadModuleChecked's LevelEditor.
 */
class FMeshModelingToolsetShadersModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
};
