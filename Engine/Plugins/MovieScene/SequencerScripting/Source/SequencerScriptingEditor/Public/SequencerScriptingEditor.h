// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/Optional.h"
#include "Modules/ModuleInterface.h"
#include "ToolsetCore/ToolsetRegistration.h"

class FSequencerScriptingEditorModule : public IModuleInterface
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	TOptional<UE::Toolset::FToolsetRegistration> SequencerToolsRegistration;
};
