// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraGaussianSplatEditorModule.h"
#include "GaussianSplatEditorModule.h"
#include "Toolkit/NiagaraGaussianSplatToolkit.h"

#define LOCTEXT_NAMESPACE "NiagaraGaussianSplatEditorModule"

void FNiagaraGaussianSplatEditorModule::StartupModule()
{
	// Take precedence when opening UGaussianSplat assets, so we can use the Niagara viewport and view model
	FGaussianSplatEditorModule& GaussianSplatEditorModule = FModuleManager::LoadModuleChecked<FGaussianSplatEditorModule>(TEXT("GaussianSplatEditor"));
	GaussianSplatEditorModule.OnOpenToolkit.BindLambda(
		[](EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& InitToolkitHost, UGaussianSplat* Asset)
		{
			const TSharedRef<FNiagaraGaussianSplatToolkit> NewToolkit(new FNiagaraGaussianSplatToolkit());
			NewToolkit->Initialize(Mode, InitToolkitHost, Asset);
		});
}

void FNiagaraGaussianSplatEditorModule::ShutdownModule()
{
	if (FGaussianSplatEditorModule* GaussianSplatEditorModule = FModuleManager::GetModulePtr<FGaussianSplatEditorModule>(TEXT("GaussianSplatEditor")))
	{
		GaussianSplatEditorModule->OnOpenToolkit.Unbind();
	}
}

#undef LOCTEXT_NAMESPACE
	
IMPLEMENT_MODULE(FNiagaraGaussianSplatEditorModule, NiagaraGaussianSplatEditor)
