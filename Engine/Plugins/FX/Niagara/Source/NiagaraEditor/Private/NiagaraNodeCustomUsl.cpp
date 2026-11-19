// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraNodeCustomUsl.h"

#include "CustomCode/NiagaraCustomCodeCompiler.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraNodeCustomUsl)

#define LOCTEXT_NAMESPACE "NiagaraNodeCustomUsl"

UNiagaraNodeCustomUsl::UNiagaraNodeCustomUsl(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	Signature.Name = TEXT("Custom USL");
	FunctionDisplayName = Signature.Name.ToString();
}

FText UNiagaraNodeCustomUsl::GetTooltipText() const
{
	return LOCTEXT("CustomUslTooltip", "Runs code written in USL, a restricted subset of hlsl: math on the node's pins, locals, if/else and data interface calls.");
}

void UNiagaraNodeCustomUsl::SetDefaultCode()
{
	SetCode(TEXT("// Add inputs and outputs with the pins above, then assign every output, e.g.\n// Result = Input * 2.0;\n"));
}

bool UNiagaraNodeCustomUsl::CompileCode(FString& OutHlsl, TArray<FText>& OutErrors) const
{
	UE::Niagara::CustomCode::FCompileResult Result;
	const bool bCompiled = UE::Niagara::CustomCode::CompileUsl(Signature, GetCode(), Result);
	OutHlsl = MoveTemp(Result.Hlsl);
	OutErrors = MoveTemp(Result.Errors);
	return bCompiled;
}

#undef LOCTEXT_NAMESPACE
