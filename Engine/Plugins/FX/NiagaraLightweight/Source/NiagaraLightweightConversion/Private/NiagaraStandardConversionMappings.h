// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
class UNiagaraStatelessEmitter;
namespace NiagaraStandardConversion
{
class FGraphBuilder;
int32 BuildStandardModules(FGraphBuilder& Graph, UNiagaraStatelessEmitter& Source, TArray<FString>& Errors, TArray<FString>& Warnings);
}
