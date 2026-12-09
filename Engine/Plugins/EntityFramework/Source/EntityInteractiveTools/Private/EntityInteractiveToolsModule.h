// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ModelingModeToolExtensions.h"
#include "Modules/ModuleInterface.h"

/**
 * Exposes Scene Graph entities to Modeling Mode.
 *
 * This extension exists to register UEntityStaticMeshToolTargetFactory with Modeling Mode's tool target manager.
 */
class FEntityInteractiveToolsModule : public IModuleInterface, public IModelingModeToolExtension
{
public:
	//~ Begin IModuleInterface interface
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	//~ End IModuleInterface interface

	//~ Begin IModelingModeToolExtension interface
	virtual FText GetExtensionName() override;
	virtual FText GetToolSectionName() override;
	virtual bool GetExtensionToolTargets(TArray<TSubclassOf<UToolTargetFactory>>& ToolTargetFactoriesOut) override;
	virtual void GetExtensionTools(const FExtensionToolQueryInfo& QueryInfo, TArray<FExtensionToolDescription>& ToolsOut) override;
	//~ End IModelingModeToolExtension interface
};
