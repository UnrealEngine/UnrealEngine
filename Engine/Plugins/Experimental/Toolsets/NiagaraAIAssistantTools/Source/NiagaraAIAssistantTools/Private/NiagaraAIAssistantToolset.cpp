// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraAIAssistantToolset.h"

#include "Kismet/KismetSystemLibrary.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraAIAssistantToolset)

#define LOCTEXT_NAMESPACE "UNiagaraAIAssistantToolset"

void UNiagaraAIAssistantToolset::Error(FText Error)
{
	UKismetSystemLibrary::RaiseScriptError(Error.ToString());
}

void UNiagaraAIAssistantToolset::Error(FString Error)
{
	UKismetSystemLibrary::RaiseScriptError(Error);
}

void UNiagaraAIAssistantToolset::Error(TArrayView<FText> Errors)
{
	for (FText& Err : Errors)
	{
		UKismetSystemLibrary::RaiseScriptError(Err.ToString());
	}
}

bool UNiagaraAIAssistantToolset::ValidateSystem(UNiagaraSystem* System)
{
	if (System == nullptr)
	{
		Error(LOCTEXT("NullSystem", "System was null"));
		return false;
	}
	return true;
}

bool UNiagaraAIAssistantToolset::ValidateComponent(UNiagaraComponent* Component)
{
	if (Component == nullptr)
	{
		Error(LOCTEXT("NullComponent", "Component was null"));
		return false;
	}
	return true;
}

#undef LOCTEXT_NAMESPACE