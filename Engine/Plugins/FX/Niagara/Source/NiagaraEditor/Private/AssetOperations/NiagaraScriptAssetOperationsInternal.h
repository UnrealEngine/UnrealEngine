// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetOperations/NiagaraScriptAssetOperations.h"

namespace UE::Niagara::AssetOperations::Private
{
	bool ValidateInputLocalValue(UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input, FConstStructView Value);
}
