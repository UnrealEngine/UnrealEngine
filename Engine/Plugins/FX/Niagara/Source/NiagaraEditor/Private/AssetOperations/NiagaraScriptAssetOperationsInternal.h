// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetOperations/NiagaraScriptAssetOperations.h"

namespace UE::Niagara::AssetOperations::Private
{
	bool ValidateInputLocalValue(UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input, FConstStructView Value);

	/**
	 * Has every input of a function call just placed in a system/emitter stack hold the default its called script declares, in the form it is
	 * edited through: an object input gets its override, a data interface input gets its own copy of a default the script authored, and a value
	 * left behind under the call's name is reset. Part of placing a call, so an operation that places one runs it itself. Opens no transaction
	 * of its own.
	 */
	void ApplyInputDefaults(UNiagaraNodeFunctionCall& FunctionCall);

	/** ApplyInputDefaults for one input, for an operation that adds a single input to a call already in a stack. */
	void ApplyInputDefault(UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input);
}
