// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraBakerFunctionLibrary.h"

#include "NiagaraBakerOutput.h"
#include "NiagaraBakerRenderer.h"
#include "NiagaraBakerRendererOutputStaticMesh.h"
#include "NiagaraBakerSettings.h"
#include "NiagaraSystem.h"
#include "ScopedTransaction.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraBakerFunctionLibrary)

#define LOCTEXT_NAMESPACE "NiagaraBakerFunctionLibrary"

void UNiagaraBakerFunctionLibrary::CaptureNiagaraToStaticMesh(UNiagaraComponent* ComponentToCapture, UStaticMesh* StaticMeshOutput, FNiagaraRendererReadbackParameters ReadbackParameters)
{
#if WITH_NIAGARA_RENDERER_READBACK
	NiagaraRendererReadback::EnqueueReadback(
		ComponentToCapture,
		[ComponentToCapture, StaticMeshOutput](const FNiagaraRendererReadbackResult& ReadbackResult)
		{
			// Failed or no data
			if (ReadbackResult.NumVertices == 0)
			{
				return;
			}

			FNiagaraBakerRendererOutputStaticMesh::ConvertReadbackResultsToStaticMesh(ReadbackResult, StaticMeshOutput);
		},
		ReadbackParameters
	);
#endif
}

bool UNiagaraBakerFunctionLibrary::BakeNiagaraSystem(UNiagaraSystem* NiagaraSystem, TArray<FString>& OutErrors, TArray<FString>& OutWarnings)
{
	OutErrors.Empty();
	OutWarnings.Empty();

	if (NiagaraSystem == nullptr)
	{
		OutErrors.Emplace(TEXT("No system provided to bake."));
		return false;
	}

	NiagaraSystem->WaitForCompilationComplete(true);

	FNiagaraBakerRenderer BakerRenderer(NiagaraSystem);
	FNiagaraBakerFeedbackContext FeedbackContext = BakerRenderer.RenderBaker();

	OutErrors = MoveTemp(FeedbackContext.Errors);
	OutWarnings = MoveTemp(FeedbackContext.Warnings);

	return OutErrors.Num() == 0;
}

UNiagaraBakerSettings* UNiagaraBakerFunctionLibrary::GetNiagaraBakerSettings(UNiagaraSystem* NiagaraSystem)
{
	return NiagaraSystem ? NiagaraSystem->GetBakerSettings() : nullptr;
}

UNiagaraBakerOutput* UNiagaraBakerFunctionLibrary::AddNiagaraBakerOutput(UNiagaraSystem* NiagaraSystem, TSubclassOf<UNiagaraBakerOutput> OutputClass)
{
	// An abstract class would give us a null output, which the bake loop has no reason to defend against
	if (NiagaraSystem == nullptr || OutputClass.Get() == nullptr || OutputClass->HasAnyClassFlags(CLASS_Abstract))
	{
		return nullptr;
	}

	UNiagaraBakerSettings* BakerSettings = NiagaraSystem->GetBakerSettings();
	UNiagaraBakerOutput* NewOutput = NewObject<UNiagaraBakerOutput>(BakerSettings, OutputClass);

	const FScopedTransaction Transaction(LOCTEXT("AddOutput", "Add Output"));
	BakerSettings->Modify();
	BakerSettings->Outputs.Add(NewOutput);
	return NewOutput;
}

#undef LOCTEXT_NAMESPACE
