// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraValidationRule.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraValidationRule)

static bool GNiagaraValidationUEFNMode = false;
static FAutoConsoleVariableRef CVarNiagaraValidationUEFNMode(
	TEXT("fx.Niagara.Validation.UEFNMode"),
	GNiagaraValidationUEFNMode,
	TEXT("Allows rules to permute behavior based on being inside UEFN or not, as not all rules are relevant to UEFN."),
	ECVF_Default
);

#if WITH_EDITOR
void UNiagaraValidationRule::CheckValidity(const FNiagaraValidationContext& Context, TArray<FNiagaraValidationResult>& Results) const
{
}
#endif

bool UNiagaraValidationRule::IsUEFNMode()
{
	return GNiagaraValidationUEFNMode;
}
