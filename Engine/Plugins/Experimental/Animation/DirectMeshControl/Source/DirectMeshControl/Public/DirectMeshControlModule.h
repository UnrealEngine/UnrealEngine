// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleManager.h"
#include "SkeletalMeshModelingModeToolExtensions.h"

struct FExtensionToolDescription;
struct FExtensionToolQueryInfo;
class IControlRigEditor;
class FUICommandList;
class FExtender;
class FRigVMEditorBase;

/**
 * 
 */
class FDirectMeshControlModule : public IModuleInterface, public ISkeletalMeshModelingModeToolExtension
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	/** IModelingModeToolExtension implementation */
	virtual FText GetExtensionName() override;
	virtual FText GetToolSectionName() override;
	virtual void GetExtensionTools(const FExtensionToolQueryInfo& InQueryInfo, TArray<FExtensionToolDescription>& OutTools) override;
};