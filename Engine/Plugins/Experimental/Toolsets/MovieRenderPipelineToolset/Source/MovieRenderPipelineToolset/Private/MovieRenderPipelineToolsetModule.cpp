// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovieRenderPipelineToolsetModule.h"

#include "CoreGlobals.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleManager.h"
#include "MovieRenderPipelineToolset.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

void FMovieRenderPipelineToolsetModule::StartupModule()
{
	FCoreDelegates::OnAllModuleLoadingPhasesComplete.AddRaw(
		this, &FMovieRenderPipelineToolsetModule::OnAllModuleLoadingPhasesComplete);
	FCoreDelegates::OnPreExit.AddRaw(
		this, &FMovieRenderPipelineToolsetModule::OnPreExit);

	if (IsEngineStartupModuleLoadingComplete())
	{
		RegisterToolset();
	}
}

void FMovieRenderPipelineToolsetModule::ShutdownModule()
{
	FCoreDelegates::OnAllModuleLoadingPhasesComplete.RemoveAll(this);
	FCoreDelegates::OnPreExit.RemoveAll(this);

	UnregisterToolset();
}

void FMovieRenderPipelineToolsetModule::OnAllModuleLoadingPhasesComplete()
{
	RegisterToolset();
}

void FMovieRenderPipelineToolsetModule::OnPreExit()
{
	UnregisterToolset();
}

void FMovieRenderPipelineToolsetModule::RegisterToolset()
{
	if (bToolsetRegistered)
	{
		return;
	}

	if (!UToolsetRegistry::IsAvailable())
	{
		return;
	}

	bToolsetRegistered = true;
	UToolsetRegistry::RegisterToolsetClass(UMovieRenderPipelineToolset::StaticClass());
}

void FMovieRenderPipelineToolsetModule::UnregisterToolset()
{
	if (!bToolsetRegistered)
	{
		return;
	}

	bToolsetRegistered = false;
	UToolsetRegistry::UnregisterToolsetClass(UMovieRenderPipelineToolset::StaticClass());
}

IMPLEMENT_MODULE(FMovieRenderPipelineToolsetModule, MovieRenderPipelineToolset)
