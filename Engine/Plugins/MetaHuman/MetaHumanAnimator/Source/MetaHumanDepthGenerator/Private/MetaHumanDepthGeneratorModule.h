// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleManager.h"
#include "ToolsetCore/ToolsetRegistration.h"

class FMetaHumanDepthGeneratorModule
	: public IModuleInterface
{
public:

	//~ IModuleInterface interface
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:

	void PostEngineInit();

	/** Exposes the AICallable functions over MCP while a toolset registrar is loaded. */
	TOptional<UE::Toolset::FToolsetRegistration> ToolsetRegistration;
};
