// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraToolsetsSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraToolsetsSettings)

FName UNiagaraToolsetsSettings::GetCategoryName() const
{
	return TEXT("Plugins");
}

FName UNiagaraToolsetsSettings::GetSectionName() const
{
	return TEXT("NiagaraToolsetsSettings");
}

FText UNiagaraToolsetsSettings::GetSectionText() const
{
	return NSLOCTEXT("NiagaraToolsetsPlugin", "NiagaraToolsetsSection", "Niagara Toolsets");
}

