// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraLightweightEditorModule.h"

#include "Modules/ModuleManager.h"

// Asset definitions and factories self-register through their CDOs, so the module needs no explicit setup.
void FNiagaraLightweightEditorModule::StartupModule()
{
}

void FNiagaraLightweightEditorModule::ShutdownModule()
{
}

IMPLEMENT_MODULE(FNiagaraLightweightEditorModule, NiagaraLightweightEditor)
