// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraGaussianSplatEditorModule.h"
#include "GaussianSplatEditorModule.h"
#include "NiagaraSplatRendererProperties.h"
#include "Toolkit/NiagaraGaussianSplatToolkit.h"

#include "NiagaraEditorModule.h"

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

	// Offer the Splat Renderer alongside Niagara's built in renderers in the emitter stack.
	FNiagaraEditorModule& NiagaraEditorModule = FModuleManager::LoadModuleChecked<FNiagaraEditorModule>(TEXT("NiagaraEditor"));
	NiagaraEditorModule.RegisterRendererCreationInfo(FNiagaraRendererCreationInfo(
		UNiagaraSplatRendererProperties::StaticClass()->GetDisplayNameText(),
		LOCTEXT("SplatRendererDescription", "Emits each particle as a 3D Gaussian, rendered by the Gaussian Splat plugin rather than by a material."),
		UNiagaraSplatRendererProperties::StaticClass()->GetClassPathName(),
		FNiagaraRendererCreationInfo::FRendererFactory::CreateLambda(
			[](UObject* OuterEmitter)
			{
				return NewObject<UNiagaraSplatRendererProperties>(OuterEmitter, NAME_None, RF_Transactional);
			})));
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
