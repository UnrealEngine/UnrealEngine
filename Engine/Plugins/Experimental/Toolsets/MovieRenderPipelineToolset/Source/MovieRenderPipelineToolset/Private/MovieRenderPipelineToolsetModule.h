// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"

class FMovieRenderPipelineToolsetModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	void OnAllModuleLoadingPhasesComplete();
	void OnPreExit();

	void RegisterToolset();
	void UnregisterToolset();

	bool bToolsetRegistered = false;
};
