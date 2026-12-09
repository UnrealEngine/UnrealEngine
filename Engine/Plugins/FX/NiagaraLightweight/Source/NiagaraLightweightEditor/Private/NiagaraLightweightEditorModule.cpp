// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraLightweightEditorModule.h"

#include "Details/NiagaraLightweightCollisionModuleDetails.h"
#include "Modules/ModuleManager.h"
#include "Modules/NiagaraStatelessModule_SolveVelocitiesAndForcesWithCollision.h"
#include "PropertyEditorModule.h"

void FNiagaraLightweightEditorModule::StartupModule()
{
	FPropertyEditorModule& PropertyEditor = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	PropertyEditor.RegisterCustomClassLayout(UNiagaraStatelessModule_SolveVelocitiesAndForcesWithCollision::StaticClass()->GetFName(), FOnGetDetailCustomizationInstance::CreateStatic(&FNiagaraLightweightCollisionModuleDetails::MakeInstance));
}

void FNiagaraLightweightEditorModule::ShutdownModule()
{
	// UnloadModulesAtShutdown runs after the UObject graph has been purged, so StaticClass() returns
	// a destroyed object and must not be dereferenced here.
	if (!UObjectInitialized() || IsEngineExitRequested())
	{
		return;
	}

	if (FPropertyEditorModule* PropertyEditor = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor"))
	{
		PropertyEditor->UnregisterCustomClassLayout(UNiagaraStatelessModule_SolveVelocitiesAndForcesWithCollision::StaticClass()->GetFName());
	}
}

IMPLEMENT_MODULE(FNiagaraLightweightEditorModule, NiagaraLightweightEditor)
