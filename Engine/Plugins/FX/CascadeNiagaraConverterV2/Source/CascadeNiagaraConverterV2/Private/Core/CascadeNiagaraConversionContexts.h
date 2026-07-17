// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "NiagaraEmitter.h"
#include "NiagaraTypes.h"
#include "Core/CascadeNiagaraConversionTypes.h"
#include "CascadeNiagaraConversionContexts.generated.h"

class FNiagaraSystemViewModel;
class FNiagaraEmitterHandleViewModel;
class UNiagaraClipboardFunctionInput;
class UNiagaraNodeFunctionCall;
class UNiagaraRendererProperties;
class UNiagaraScript;
class UNiagaraStatelessEmitter;
class UNiagaraSystem;
class UCascadeConvEmitterContext;
enum class ENiagaraRendererSourceDataMode : uint8;

/**
 * Forked, decomposed reimplementation of the original NiagaraStackGraphUtilitiesAdapterLibrary conversion contexts.
 * These remain UObjects (the clipboard paste delegate binds to a UFUNCTION on the emitter context), but carry no
 * Blueprint exposure.
 */

/** Wrapper for setting the value on a parameter of a Niagara script, applied through a UCascadeConvScriptContext. */
UCLASS()
class UCascadeConvScriptInput : public UObject
{
	GENERATED_BODY()

public:
	void Init(UNiagaraClipboardFunctionInput* InClipboardFunctionInput, const ECascadeConvScriptInputType InInputType, const FNiagaraTypeDefinition& InTypeDefinition);

	UPROPERTY()
	TObjectPtr<UNiagaraClipboardFunctionInput> ClipboardFunctionInput;

	UPROPERTY()
	ECascadeConvScriptInputType InputType = ECascadeConvScriptInputType::NONE;

	UPROPERTY()
	FNiagaraTypeDefinition TypeDefinition;

	TArray<FCascadeConvMessage> StackMessages;
};

/** Wrapper for programmatically configuring a Niagara module/dynamic-input script before it is pasted onto an emitter. */
UCLASS()
class UCascadeConvScriptContext : public UObject
{
	GENERATED_BODY()

public:
	/** Init the script conversion context from the asset data of a UNiagaraScript. */
	void Init(const FAssetData& InNiagaraScriptAssetData, TOptional<FCascadeConvScriptVersion> InNiagaraScriptVersion = TOptional<FCascadeConvScriptVersion>());

	/** Set a parameter on the script this context holds. Returns whether setting the parameter was successful. */
	bool SetParameter(FString ParameterName, UCascadeConvScriptInput* ParameterInput, bool bInHasEditCondition = false, bool bInEditConditionValue = false);

	void Log(FString Message, ENiagaraMessageSeverity Severity, bool bIsVerbose = false);

	void SetModuleEnabled(bool bInModuleEnabled) { bModuleEnabled = bInModuleEnabled; }
	bool GetModuleEnabled() const { return bModuleEnabled; }

	// When set, this module is pasted at its authored position without dependency fixup, so a chain of stacked
	// same-type modules keeps its order instead of each being pinned above the previous one.
	void SetPreserveStackOrder(bool bInPreserveStackOrder) { bPreserveStackOrder = bInPreserveStackOrder; }
	bool ShouldPreserveStackOrder() const { return bPreserveStackOrder; }

	const TArray<const UNiagaraClipboardFunctionInput*>& GetClipboardFunctionInputs() const { return FunctionInputs; }
	/** Find, remove and return a previously-set input by name, for read-modify-write of a parameter (e.g. combining stacked scale modules). */
	const UNiagaraClipboardFunctionInput* ExtractFunctionInput(const FString& InputName);
	UNiagaraScript* GetScript() const { return Script; }
	const FGuid& GetScriptVersionGuid() const { return ScriptVersionGuid; }
	const TArray<FCascadeConvMessage>& GetStackMessages() const { return StackMessages; }

private:
	UPROPERTY()
	TArray<TObjectPtr<const UNiagaraClipboardFunctionInput>> FunctionInputs;

	UPROPERTY()
	TObjectPtr<UNiagaraScript> Script = nullptr;

	FGuid ScriptVersionGuid;

	TArray<FCascadeConvMessage> StackMessages;

	// Map of input variable names to their type defs, for validating inputs that are set.
	TMap<FString, FNiagaraTypeDefinition> InputNameToTypeDefMap;

	bool bModuleEnabled = true;

	bool bPreserveStackOrder = false;
};

/** Delegate target that captures the function-call node produced when one clipboard function is pasted, so a single
 *  batched multi-module paste can still apply per-module finalization (enabled state, stack messages). */
UCLASS()
class UCascadeConvPastedModuleHandle : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TObjectPtr<UCascadeConvScriptContext> ScriptContext;

	UPROPERTY()
	TObjectPtr<UNiagaraNodeFunctionCall> PastedFunctionCall;

	UFUNCTION()
	void SetPastedFunctionCall(UNiagaraNodeFunctionCall* InFunctionCall) { PastedFunctionCall = InFunctionCall; }
};

/** Wrapper for building a UNiagaraEmitter by staging module scripts, set-parameter actions and renderers. */
UCLASS()
class UCascadeConvEmitterContext : public UObject
{
	GENERATED_BODY()

	DECLARE_DYNAMIC_DELEGATE_OneParam(FOnPasteScript, int32, ScriptIdx);

public:
	void Cleanup();

	/** Find or add a module script conversion context by name. Created from the asset data if not already staged. */
	UCascadeConvScriptContext* FindOrAddModuleScript(FString ScriptNameString, FCascadeConvCreateScriptContextArgs CreateScriptContextArgs, ECascadeConvScriptExecutionCategory ModuleScriptExecutionCategory);

	/** Find or add an event-category module script. */
	UCascadeConvScriptContext* FindOrAddModuleEventScript(FString ScriptNameString, FCascadeConvCreateScriptContextArgs CreateScriptContextArgs, FCascadeConvEventHandlerAddAction EventScriptProps);

	UCascadeConvScriptContext* FindModuleScript(FString ScriptNameString);

	// Per-emitter instance counter (0 on first call per key) for chaining stacked same-type Cascade modules.
	int32 NextModuleInstanceIndex(FString Key) { return ModuleInstanceCounts.FindOrAdd(Key)++; }

	void AddModuleScript(FString ScriptNameString, UCascadeConvScriptContext* ScriptConversionContext, ECascadeConvScriptExecutionCategory ModuleScriptExecutionCategory);

	void AddModuleEventScript(FString ScriptNameString, UCascadeConvScriptContext* ScriptConversionContext, FCascadeConvEventHandlerAddAction EventScriptProps);

	/** Add a set-parameter module to the emitter. */
	void SetParameterDirectly(FString ParameterNameString, UCascadeConvScriptInput* ParameterInput, ECascadeConvScriptExecutionCategory SetParameterExecutionCategory);

	/** Add a renderer to this emitter through renderer properties. */
	void AddRenderer(FString RendererNameString, UNiagaraRendererProperties* NewRendererProperties);

	UNiagaraRendererProperties* FindRenderer(FString RendererNameString);
	TArray<UNiagaraRendererProperties*> GetAllRenderers();

	void Log(FString Message, ENiagaraMessageSeverity Severity, bool bIsVerbose = false);
	void LogWithTitle(FString Message, FString ShortDescription, ENiagaraMessageSeverity Severity, bool bIsVerbose = false);

	UNiagaraEmitter* GetEmitter() { return Emitter.Emitter; }
	// Target the version the rest of the conversion edits (Emitter.GetEmitterData()), consistent with SetDetailBitMask.
	void SetSimTarget(ENiagaraSimTarget InTarget) { if (FVersionedNiagaraEmitterData* Data = Emitter.GetEmitterData()) { Data->SimTarget = InTarget; } }
	void SetLocalSpace(bool bLocalSpace) { if (FVersionedNiagaraEmitterData* Data = Emitter.GetEmitterData()) { Data->bLocalSpace = bLocalSpace; } }
	bool GetLocalSpace() const { const FVersionedNiagaraEmitterData* Data = Emitter.GetEmitterData(); return Data ? Data->bLocalSpace : false; }

	void InternalFinalizeEvents(class UCascadeConvSystemContext* OwningSystemConversionContext);
	void InternalFinalizeStackEntryAddActions();

	void Init(FVersionedNiagaraEmitter InEmitter, const TSharedPtr<FNiagaraEmitterHandleViewModel>& InEmitterHandleViewModel)
	{
		Emitter = InEmitter;
		EmitterHandleViewModel = InEmitterHandleViewModel;
		bEnabled = true;
	}

	FGuid GetEmitterHandleId() const;

	void SetEnabled(bool bInEnabled) { bEnabled = bInEnabled; }
	bool GetEnabled() const { return bEnabled; }

	/** Push an enabled state onto the underlying emitter handle view model (does not change the intended bEnabled). */
	void SetViewModelEnabled(bool bInEnabled);

	const TArray<FCascadeConvMessage>& GetEmitterMessages() const { return EmitterMessages; }

	void SetDetailBitMask(int32 BitMask);
	void SetPreAllocationCount(int32 Count);
	void AddEventHandler(FCascadeConvEventHandlerAddAction EventScriptProperties);
	void SetRendererBinding(UNiagaraRendererProperties* InRendererProperties, FName BindingName, FName VariableToBindName, ENiagaraRendererSourceDataMode SourceDataMode);

private:
	UPROPERTY()
	FVersionedNiagaraEmitter Emitter;

	TSharedPtr<FNiagaraEmitterHandleViewModel> EmitterHandleViewModel;

	TArray<FCascadeConvEventHandlerAddAction> EventHandlerAddActions;

	UPROPERTY()
	TArray<FCascadeConvStackEntryAddAction> StackEntryAddActions;

	UPROPERTY()
	TMap<FString, TObjectPtr<UNiagaraRendererProperties>> RendererNameToStagedRendererPropertiesMap;

	TArray<FCascadeConvMessage> EmitterMessages;

	TMap<FString, int32> ModuleInstanceCounts;

	bool bEnabled = false;

	// Handles for the modules pasted in the current batch, used to apply per-module finalization after the single paste.
	UPROPERTY()
	TArray<TObjectPtr<UCascadeConvPastedModuleHandle>> BatchPastedModuleHandles;

	UCascadeConvScriptContext* PrivateFindOrAddModuleScript(const FString& ScriptNameString, const FCascadeConvCreateScriptContextArgs& CreateScriptContextArgs, const FCascadeConvStackEntryID& StackEntryID);
};

/** Wrapper for building a UNiagaraSystem by adding emitters through UCascadeConvEmitterContexts. */
UCLASS()
class UCascadeConvSystemContext : public UObject
{
	GENERATED_BODY()

public:
	void Init(UNiagaraSystem* InSystem, const TSharedPtr<FNiagaraSystemViewModel>& InSystemViewModel)
	{
		System = InSystem;
		SystemViewModel = InSystemViewModel;
	}

	void Cleanup();

	/** Add an empty emitter to the system and return an emitter conversion context. */
	UCascadeConvEmitterContext* AddEmptyEmitter(FString NewEmitterNameString);

	/** Add an emitter based on the specified template asset and return an emitter conversion context. */
	UCascadeConvEmitterContext* AddTemplateEmitter(FString NewEmitterNameString, FString Template);

	/**
	 * Add a Lightweight (stateless) emitter to the system and return it for direct configuration. The emitter comes with
	 * the default stateless template (fixed module set, mostly disabled), one spawn info, and a default sprite renderer;
	 * the caller reconfigures those. Returns nullptr if the emitter could not be created.
	 */
	UNiagaraStatelessEmitter* AddStatelessEmitter(FString NewEmitterNameString);

	void SetWarmupTime(float InWarmupTime);
	void SetWarmupTickDelta(float InWarmupTickDelta);

	/** Apply all staged emitter changes and request a compile. */
	void Finalize();

	UCascadeConvEmitterContext* FindEmitterConversionContextByName(const FName& EmitterName);

	/** Per-emitter conversion contexts, keyed by emitter name. Valid until Cleanup(). */
	const TMap<FName, TObjectPtr<UCascadeConvEmitterContext>>& GetEmitterContexts() const { return EmitterNameToConversionContextMap; }

private:
	UPROPERTY()
	TObjectPtr<UNiagaraSystem> System = nullptr;

	TSharedPtr<FNiagaraSystemViewModel> SystemViewModel;

	UPROPERTY()
	TMap<FName, TObjectPtr<UCascadeConvEmitterContext>> EmitterNameToConversionContextMap;
};

namespace CascadeConv
{
	/** Create a script conversion context from the supplied args (free-function equivalent of the old library helper). */
	UCascadeConvScriptContext* CreateScriptContext(const FCascadeConvCreateScriptContextArgs& Args);

	/** Create a system conversion context (and its backing system view model) for the supplied Niagara system. */
	UCascadeConvSystemContext* CreateSystemConversionContext(UNiagaraSystem* InSystem);
}
