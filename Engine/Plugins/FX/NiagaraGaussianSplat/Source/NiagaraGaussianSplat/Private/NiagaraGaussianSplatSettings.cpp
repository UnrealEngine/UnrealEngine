// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraGaussianSplatSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraGaussianSplatSettings)

#define LOCTEXT_NAMESPACE "NiagaraGaussianSplatSettings"

FName UNiagaraGaussianSplatSettings::GetCategoryName() const
{
	return TEXT("Plugins");
}

#if WITH_EDITOR
FText UNiagaraGaussianSplatSettings::GetSectionText() const
{
	return LOCTEXT("SectionText", "Niagara Gaussian Splat");
}
#endif

#undef LOCTEXT_NAMESPACE
