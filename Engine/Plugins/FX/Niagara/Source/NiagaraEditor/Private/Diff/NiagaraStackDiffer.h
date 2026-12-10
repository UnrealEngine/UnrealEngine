// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Diff/NiagaraDiffTypes.h"
#include "NiagaraEmitter.h"
#include "Templates/Tuple.h"

class UNiagaraNodeFunctionCall;
class UNiagaraNodeOutput;
class UNiagaraScript;
class UNiagaraSystem;

namespace UE::Niagara::Diff
{
	/** One script stack, e.g. Particle Update or a single simulation stage. */
	struct FStackSource
	{
		ENiagaraScriptUsage Usage = ENiagaraScriptUsage::Function;
		FGuid UsageId;
		UNiagaraNodeOutput* OutputNode = nullptr;

		/** Script holding the rapid iteration parameters for this stack's local input values. */
		UNiagaraScript* Script = nullptr;
	};

	/** The stacks of a system, or of one emitter inside a system. */
	struct FStackOwner
	{
		UNiagaraSystem* System = nullptr;
		FVersionedNiagaraEmitter Emitter;
		FString UniqueEmitterName;
		TArray<FStackSource> Stacks;

		static FStackOwner FromSystem(UNiagaraSystem& InSystem);
		static FStackOwner FromEmitter(UNiagaraSystem* InOwningSystem, const FVersionedNiagaraEmitter& InEmitter);
	};

	using FStackKey = TPair<ENiagaraScriptUsage, FGuid>;
	using FModuleEntriesByStack = TMap<FStackKey, TArray<TSharedRef<FNiagaraDiffEntry>>>;

	/** Diffs the modules of every stack; removed modules are keyed by their old stack, everything else by the new one. */
	FModuleEntriesByStack DiffStacks(const FStackOwner& OldOwner, const FStackOwner& NewOwner);

	/** What DiffStacks pairs modules by when their node guids differ. */
	FString GetModulePairingKey(const UNiagaraNodeFunctionCall& Node);

	FText GetStackDisplayName(ENiagaraScriptUsage Usage);
}
