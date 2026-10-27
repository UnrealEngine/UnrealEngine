// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetOperations/NiagaraScriptScope.h"
#include "NiagaraGraph.h"

class UNiagaraSystem;
struct FVersionedNiagaraEmitter;
struct FVersionedNiagaraScript;

namespace UE::Niagara::AssetOperations::Parameters
{
	/** Searches system scripts first, then emitters in asset order. Unknown emitter IDs are ignored. */
	NIAGARAEDITOR_API TArray<FNiagaraGraphParameterReference> GetGraphParameterReferences(const UNiagaraSystem& System, const FNiagaraVariable& Parameter, const FNiagaraScriptScope& Scope = {});

	/** Collects read and write references from the specified emitter version, ignoring disabled nodes. */
	NIAGARAEDITOR_API TArray<FNiagaraGraphParameterReference> GetGraphParameterReferences(const FVersionedNiagaraEmitter& Emitter, const FNiagaraVariable& Parameter);

	/** Includes editable scratchpad script copies without requiring an editor model. */
	NIAGARAEDITOR_API TArray<FNiagaraGraphParameterReference> GetGraphParameterReferences(const FVersionedNiagaraScript& Script, const FNiagaraVariable& Parameter);
}
