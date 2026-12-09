// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NiagaraCommon.h"

class FNiagaraCompilationGraph;
class FNiagaraCompilationNode;
class FNiagaraCompilationNodeEmitter;
class FNiagaraCompilationNodeFunctionCall;
class FNiagaraFixedConstantResolver;

#define WITH_NIAGARA_TRAVERSAL_FRIENDLY_NAME (UE_BUILD_DEBUG)

struct FNiagaraTraversalStackEntry
{
	FGuid NodeGuid;
	FGuid FullStackHash;
#if WITH_NIAGARA_TRAVERSAL_FRIENDLY_NAME
	FString FriendlyName;
#endif
};

struct FNiagaraTraversalStateContext
{
	/**
	 * bInDefaultUnresolvedStaticSwitches gives static switches that nothing can resolve (and that are not set by a
	 * pin) the value 0, like the legacy compiler; used for standalone script compiles, which have no caller for the
	 * root graph and no emitter for compiler constants. Otherwise such switches stay unset.
	 */
	void BeginContext(const FNiagaraCompilationGraph* ParentGraph, const FNiagaraFixedConstantResolver& ConstantResolver, bool bInDefaultUnresolvedStaticSwitches = false);

	void PushFunction(const FNiagaraCompilationNodeFunctionCall* FunctionCall, const FNiagaraFixedConstantResolver& ConstantResolver);
	void PopFunction(const FNiagaraCompilationNodeFunctionCall* FunctionCall);

	void PushEmitter(const FNiagaraCompilationNodeEmitter* Emitter);
	void PopEmitter(const FNiagaraCompilationNodeEmitter* Emitter);

	bool GetStaticSwitchValue(const FGuid& NodeGuid, int32& StaticSwitchValue) const;
	bool GetFunctionDefaultValue(const FGuid& NodeGuid, FName PinName, FString& FunctionDefaultValue) const;
	bool GetFunctionDebugState(const FGuid& NodeGuid, ENiagaraFunctionDebugState& DebugState) const;

	bool GetCurrentDebugState(ENiagaraFunctionDebugState& DebugState) const;

	TArray<FNiagaraTraversalStackEntry> TraversalStack;

	using FFunctionDefaultValueMapKey = TTuple<FGuid /*Traversal stack guid*/, FName /*PinName*/>;

	TMap<FGuid, int32> StaticSwitchValueMap;
	TMap<FFunctionDefaultValueMapKey, FString> FunctionDefaultValueMap;
	TMap<FGuid, ENiagaraFunctionDebugState> FunctionDebugStateMap;

	bool bDefaultUnresolvedStaticSwitches = false;

protected:
	void PushGraphInternal(const FNiagaraCompilationNode* CallingNode, const FNiagaraCompilationGraph* Graph, const FNiagaraFixedConstantResolver& ConstantResolver);
};
