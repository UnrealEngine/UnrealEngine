// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraAIAssistantToolsSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraAIAssistantToolsSettings)

FName UNiagaraAIAssistantToolsSettings::GetCategoryName() const
{
	return TEXT("Plugins");
}

FText UNiagaraAIAssistantToolsSettings::GetSectionText() const
{
	return NSLOCTEXT("NiagaraAIAssistantToolsPlugin", "NiagaraAIAssistantToolsSection", "Niagara AI Assistant Tools");
}

