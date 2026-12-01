// Copyright Epic Games, Inc. All Rights Reserved.

#include "GaussianSplatEditorModule.h"

#include "EditorModeRegistry.h"
#include "GaussianSplatEditorEdMode.h"
#include "Interfaces/IPluginManager.h"
#include "UObject/UObjectBase.h"

#define LOCTEXT_NAMESPACE "GaussianSplatEditorModule"

void FGaussianSplatEditorModule::StartupModule()
{
	FEditorModeRegistry::Get().RegisterMode<FGaussianSplatEditorEdMode>(FGaussianSplatEditorEdMode::Id);

	if (IPluginManager::Get().FindEnabledPlugin(TEXT("Niagara")))
	{
		FModuleManager::Get().LoadModule(TEXT("GaussianSplatNiagaraEditor"));
	}
}

void FGaussianSplatEditorModule::ShutdownModule()
{
	if (UObjectInitialized())
	{
		FEditorModeRegistry::Get().UnregisterMode(FGaussianSplatEditorEdMode::Id);
	}
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FGaussianSplatEditorModule, GaussianSplatEditor)
