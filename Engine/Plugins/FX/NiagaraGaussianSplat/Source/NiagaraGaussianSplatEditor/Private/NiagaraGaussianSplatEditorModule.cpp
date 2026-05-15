// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraGaussianSplatEditorModule.h"
#include "NiagaraEditorModule.h"
#include "NiagaraEditorSettings.h"

#include "PropertyEditorModule.h"

#define LOCTEXT_NAMESPACE "NiagaraGaussianSplatEditorModule"

void FNiagaraGaussianSplatEditorModule::StartupModule()
{
}

void FNiagaraGaussianSplatEditorModule::ShutdownModule()
{
}

#undef LOCTEXT_NAMESPACE
	
IMPLEMENT_MODULE(FNiagaraGaussianSplatEditorModule, NiagaraGaussianSplatEditor)
