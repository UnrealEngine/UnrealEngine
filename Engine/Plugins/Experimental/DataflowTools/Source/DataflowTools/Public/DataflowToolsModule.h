// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Set.h"
#include "Modules/ModuleManager.h"
#include "SkeletalMeshModelingModeToolExtensions.h"

/** Adds one tool per Dataflow tool template to the skeletal mesh modeling mode palette. */
class FDataflowToolsModule : public IModuleInterface, public ISkeletalMeshModelingModeToolExtension
{
public:
	/** Registers the style, commands, terminal node, template folder and mode extension. */
	virtual void StartupModule() override;

	/** Unregisters what StartupModule registered. */
	virtual void ShutdownModule() override;

	/** Name of the extension in the mode. */
	virtual FText GetExtensionName() override;

	/** Name of the palette section holding the template tools. */
	virtual FText GetToolSectionName() override;

	/** Provides the palette command of the extension. */
	virtual bool GetExtensionExtendedInfo(FModelingModeExtensionExtendedInfo& InfoOut) override;

	/** Lists one tool per valid template registered for UDataflowTemplateTool. */
	virtual void GetExtensionTools(const FExtensionToolQueryInfo& InQueryInfo, TArray<FExtensionToolDescription>& OutTools) override;

private:
	/** Invalid templates already logged, to warn only once per template. */
	TSet<FName> ReportedInvalidTemplates;
};
