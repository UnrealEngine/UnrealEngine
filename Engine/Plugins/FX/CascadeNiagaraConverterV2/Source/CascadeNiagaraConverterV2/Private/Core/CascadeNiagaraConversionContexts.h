// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "CascadeConvOptions.h"
#include "NiagaraEmitter.h"
#include "NiagaraTypes.h"
#include "Core/CascadeNiagaraConversionTypes.h"
#include "UObject/ObjectKey.h"
#include "CascadeNiagaraConversionContexts.generated.h"

class FNiagaraSystemViewModel;
class FNiagaraEmitterHandleViewModel;
class UNiagaraClipboardFunction;
class UNiagaraClipboardFunctionInput;
class UNiagaraNodeFunctionCall;
class UNiagaraRendererProperties;
class UNiagaraScript;
class UNiagaraStatelessEmitter;
class UNiagaraSystem;
class UParticleEmitter;
class UCascadeConvEmitterContext;
struct FParticleEvent_GenerateInfo;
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

	/** Whether the resolved script version exposes an input with this name. */
	bool HasInput(const FString& InputName) const { return InputNameToTypeDefMap.Contains(InputName); }

	void Log(FString Message, ENiagaraMessageSeverity Severity, bool bIsVerbose = false);

	void SetModuleEnabled(bool bInModuleEnabled) { bModuleEnabled = bInModuleEnabled; }
	bool GetModuleEnabled() const { return bModuleEnabled; }

	void SetModuleName(FName InModuleName);
	const FString& GetModuleName() const { return ModuleName; }

	FString MakeModuleOutputParameter(const TCHAR* Context, const TCHAR* Parameter) const;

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

	FString ModuleName;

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

	/** Adds a module script to the conversion script as a uniquily named module. */
	UCascadeConvScriptContext* AddUniqueModuleScript(FString ScriptNameString, FCascadeConvCreateScriptContextArgs CreateScriptContextArgs, ECascadeConvScriptExecutionCategory ModuleScriptExecutionCategory);

	/** Find or add a module script conversion context by name. Created from the asset data if not already staged. */
	UCascadeConvScriptContext* FindOrAddModuleScript(FString ScriptNameString, FCascadeConvCreateScriptContextArgs CreateScriptContextArgs, ECascadeConvScriptExecutionCategory ModuleScriptExecutionCategory);

	/** Find or add an event-category module script. */
	UCascadeConvScriptContext* FindOrAddModuleEventScript(FString ScriptNameString, FCascadeConvCreateScriptContextArgs CreateScriptContextArgs, FCascadeConvEventHandlerAddAction EventScriptProps);

	UCascadeConvScriptContext* FindModuleScript(FString ScriptNameString);

	// Per-emitter instance counter (0 on first call per key) for chaining stacked same-type Cascade modules.
	[[nodiscard]] int32 NextModuleInstanceIndex(FString Key) { return ModuleInstanceCounts.FindOrAdd(Key)++; }

	void AddModuleScript(FString ScriptNameString, UCascadeConvScriptContext* ScriptConversionContext, ECascadeConvScriptExecutionCategory ModuleScriptExecutionCategory);

	void AddModuleEventScript(FString ScriptNameString, UCascadeConvScriptContext* ScriptConversionContext, FCascadeConvEventHandlerAddAction EventScriptProps);

	/** Add a set-parameter module to the emitter. */
	void SetParameterDirectly(FString ParameterNameString, UCascadeConvScriptInput* ParameterInput, ECascadeConvScriptExecutionCategory SetParameterExecutionCategory);
	void SetParameterDirectly(FString ParameterNameString, UCascadeConvScriptInput* ParameterInput, const FCascadeConvEventHandlerAddAction& EventHandlerAddAction);

	/** Add a set-parameter pasted directly after the named module, inside any event handling placed around it. */
	void SetParameterAfterModule(FName ModuleName, FString ParameterNameString, UCascadeConvScriptInput* ParameterInput, ECascadeConvScriptExecutionCategory Category = ECascadeConvScriptExecutionCategory::ParticleSpawn);

	/** Add a particle spawn set-parameter pasted directly before the named module, inside any event handling placed around it. */
	void SetParameterBeforeModule(FName ModuleName, FString ParameterNameString, UCascadeConvScriptInput* ParameterInput);

	/** Add a set-parameter pasted at the very end of its script, below every deferred module. */
	void SetParameterAtEnd(FString ParameterNameString, UCascadeConvScriptInput* ParameterInput, ECascadeConvScriptExecutionCategory SetParameterExecutionCategory);
	void SetParameterAtEnd(FString ParameterNameString, UCascadeConvScriptInput* ParameterInput, const FCascadeConvEventHandlerAddAction& EventHandlerAddAction);

	const TArray<FCascadeConvEventHandlerAddAction>& GetEventHandlers() const { return EventHandlerAddActions; }

	/** True when a set-parameter staged through SetParameterDirectly writes ParameterName in the category. */
	bool HasSetParameter(FName ParameterName, ECascadeConvScriptExecutionCategory Category) const;

	/** Add a renderer to this emitter through renderer properties. */
	void AddRenderer(FString RendererNameString, UNiagaraRendererProperties* NewRendererProperties);

	UNiagaraRendererProperties* FindRenderer(FString RendererNameString);
	TArray<UNiagaraRendererProperties*> GetAllRenderers();

	void Log(FString Message, ENiagaraMessageSeverity Severity, bool bIsVerbose = false);
	void LogWithTitle(FString Message, FString ShortDescription, ENiagaraMessageSeverity Severity, bool bIsVerbose = false);

	UNiagaraEmitter* GetEmitter() { return Emitter.Emitter; }
	// Target the version the rest of the conversion edits (Emitter.GetEmitterData()), consistent with SetDetailBitMask.
	void SetSimTarget(ENiagaraSimTarget InTarget) { if (FVersionedNiagaraEmitterData* Data = Emitter.GetEmitterData()) { Data->SimTarget = InTarget; } }
	void SetInterpolatedSpawnMode(ENiagaraInterpolatedSpawnMode InMode) { if (FVersionedNiagaraEmitterData* Data = Emitter.GetEmitterData()) { Data->InterpolatedSpawnMode = InMode; } }
	void SetLocalSpace(bool bLocalSpace) { if (FVersionedNiagaraEmitterData* Data = Emitter.GetEmitterData()) { Data->bLocalSpace = bLocalSpace; } }
	bool GetLocalSpace() const { const FVersionedNiagaraEmitterData* Data = Emitter.GetEmitterData(); return Data ? Data->bLocalSpace : false; }

	/** The particle scale axis each drawn mesh axis takes, for a mesh pre-rotation Cascade applies before the scale; (0, 1, 2) draws the scale as is. */
	void SetMeshScaleAxes(const FIntVector& InAxes) { MeshScaleAxes = InAxes; }
	const FIntVector& GetMeshScaleAxes() const { return MeshScaleAxes; }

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

	/** Cascade emitter array index; stamped onto every renderer's SortOrderHint to preserve Cascade's draw order. */
	void SetSortOrderHint(int32 InSortOrderHint) { SortOrderHint = InSortOrderHint; }

	/** Push an enabled state onto the underlying emitter handle view model (does not change the intended bEnabled). */
	void SetViewModelEnabled(bool bInEnabled);

	const TArray<FCascadeConvMessage>& GetEmitterMessages() const { return EmitterMessages; }

	void SetDetailBitMask(int32 BitMask);
	void SetPreAllocationCount(int32 Count);
	int32 SetQualityLevelSpawnRateScale(float Scale);
	void AddEventHandler(FCascadeConvEventHandlerAddAction EventScriptProperties);
	void SetRendererBinding(UNiagaraRendererProperties* InRendererProperties, FName BindingName, FName VariableToBindName, ENiagaraRendererSourceDataMode SourceDataMode);

private:
	UPROPERTY()
	FVersionedNiagaraEmitter Emitter;

	TSharedPtr<FNiagaraEmitterHandleViewModel> EmitterHandleViewModel;

	TArray<FCascadeConvEventHandlerAddAction> EventHandlerAddActions;

	UPROPERTY()
	TArray<FCascadeConvStackEntryAddAction> StackEntryAddActions;

	// Set-parameters that wrap a module; ModuleName holds the module they wrap.
	UPROPERTY()
	TArray<FCascadeConvStackEntryAddAction> AfterModuleSetActions;

	UPROPERTY()
	TArray<FCascadeConvStackEntryAddAction> BeforeModuleSetActions;

	UPROPERTY()
	TArray<FCascadeConvStackEntryAddAction> AtEndSetActions;

	UPROPERTY()
	TMap<FString, TObjectPtr<UNiagaraRendererProperties>> RendererNameToStagedRendererPropertiesMap;

	TArray<FCascadeConvMessage> EmitterMessages;

	TMap<FString, int32> ModuleInstanceCounts;

	bool bEnabled = false;

	int32 SortOrderHint = 0;

	FIntVector MeshScaleAxes = FIntVector(0, 1, 2);

	// Handles for the modules pasted in the current batch, used to apply per-module finalization after the single paste.
	UPROPERTY()
	TArray<TObjectPtr<UCascadeConvPastedModuleHandle>> BatchPastedModuleHandles;

	UCascadeConvScriptContext* PrivateFindOrAddModuleScript(const FString& ScriptNameString, const FCascadeConvCreateScriptContextArgs& CreateScriptContextArgs, const FCascadeConvStackEntryID& StackEntryID);
	void PrivateSetParameterDirectly(const FString& ParameterNameString, UCascadeConvScriptInput* ParameterInput, const FCascadeConvStackEntryID& StackEntryID);
	bool MakeSetParameterAction(const FString& ParameterNameString, UCascadeConvScriptInput* ParameterInput, const FCascadeConvStackEntryID& StackEntryID, FCascadeConvStackEntryAddAction& OutAction);
};

/** A user (User.*) parameter the conversion needs to create on the system, gathered while modules convert. */
struct FCascadeConvUserParam
{
	FNiagaraTypeDefinition Type;
	TArray<uint8> DefaultData;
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

	/** Record a User.* parameter (a Cascade parameter distribution) to expose on the system during Finalize. First
	 *  registration for a name wins; a later one with a mismatched type is ignored with a verbose warning. Returns
	 *  whether the name is now registered with Type. */
	bool RegisterUserParameter(const FString& UserName, const FNiagaraTypeDefinition& Type, TConstArrayView<uint8> DefaultData);

	/** Record a parameter distribution's User.<Name> for the emitter being converted. */
	void AddRandomParameterUserName(const FString& UserName) { RandomParameterUserNames.AddUnique(UserName); }

	/** Record a death, spawn or burst event a Cascade emitter generates for a Cascade Events receiver; Finalize adds the emitter's write module. */
	void AddCascadeEventGenerator(const UParticleEmitter* CascadeEmitter, const FParticleEvent_GenerateInfo& Info);

	/** Explain how the recorded parameter distributions handle Scalar/Vector Rand on the emitter, then clear the record. */
	void LogRandomParameterUsage(UCascadeConvEmitterContext& EmitterContext);

	/** Record that the emitter being converted samples a distribution by emitter time. */
	void NoteEmitterTimeCurve() { bEmitterTimeCurveUsed = true; }

	/** Write Emitter.CascadeEmitterTime after the emitter's state when a distribution sampled it, then clear the record. */
	void ApplyEmitterTimeCurve(UCascadeConvEmitterContext& EmitterContext);

	/** Cascade bKillOnDeactivate -> the System State module's "Inactive Response" (Kill vs the default Complete), applied
	 *  during Finalize. bMixed==true means emitters disagreed (some kill, some complete); Niagara has one system-wide
	 *  reaction, so we pick Kill and add a warning to the system stack. */
	void SetKillOnDeactivate(bool bKill, bool bMixed);

	/** Write ParameterName (a System.* parameter) in System Spawn, so every emitter reads one value per activation. Applied during Finalize. */
	void SetSystemSpawnParameter(FName ParameterName, UCascadeConvScriptInput* ParameterInput);

	void Cleanup();

	/** Add an empty emitter to the system and return an emitter conversion context. CascadeEmitter, when given, is the emitter it converts. */
	UCascadeConvEmitterContext* AddEmptyEmitter(FString NewEmitterNameString, const UParticleEmitter* CascadeEmitter = nullptr);

	/** Add an emitter based on the specified template asset and return an emitter conversion context. CascadeEmitter, when given, is the emitter it converts. */
	UCascadeConvEmitterContext* AddTemplateEmitter(FString NewEmitterNameString, FString Template, const UParticleEmitter* CascadeEmitter = nullptr);

	/**
	 * Add a Lightweight (stateless) emitter to the system and return it for direct configuration. The emitter comes with
	 * the default stateless template (fixed module set, mostly disabled), one spawn info, and a default sprite renderer;
	 * the caller reconfigures those. Returns nullptr if the emitter could not be created.
	 */
	UNiagaraStatelessEmitter* AddStatelessEmitter(FString NewEmitterNameString, bool bEnabled, const UParticleEmitter* CascadeEmitter = nullptr);
	/** Show a stateless conversion error on its live emitter stack and persist it on the system stack. */
	void LogStatelessEmitterMessage(const UNiagaraStatelessEmitter* StatelessEmitter, const FString& EmitterName, const FString& Message, ENiagaraMessageSeverity Severity);

	void SetWarmupTime(float InWarmupTime);
	void SetWarmupTickDelta(float InWarmupTickDelta);

	void SetRandomParameterMode(ECascadeConvRandomParameterMode InMode) { RandomParameterMode = InMode; }
	ECascadeConvRandomParameterMode GetRandomParameterMode() const { return RandomParameterMode; }

	void SetOwnerScaleMode(ECascadeConvOwnerScaleMode InMode) { OwnerScaleMode = InMode; }
	ECascadeConvOwnerScaleMode GetOwnerScaleMode() const { return OwnerScaleMode; }

	/** Apply all staged emitter changes and request a compile. */
	void Finalize();

	UCascadeConvEmitterContext* FindEmitterConversionContextByName(const FName& EmitterName);

	/** The stateful context converting CascadeEmitter, or nullptr if it converted to a stateless emitter or not at all. */
	UCascadeConvEmitterContext* FindEmitterConversionContext(const UParticleEmitter* CascadeEmitter);

	/**
	 * Point a particle-reading data interface input at SourceEmitter's converted Niagara name in Finalize, once every emitter
	 * is named; the source may convert after the reader, and its name may be sanitized or de-duplicated.
	 */
	void BindSourceEmitterName(UCascadeConvScriptInput* DataInterfaceInput, const UParticleEmitter* SourceEmitter);

	/** Per-emitter conversion contexts, keyed by emitter name. Valid until Cleanup(). */
	const TMap<FName, TObjectPtr<UCascadeConvEmitterContext>>& GetEmitterContexts() const { return EmitterNameToConversionContextMap; }

private:
	UPROPERTY()
	TObjectPtr<UNiagaraSystem> System = nullptr;

	TSharedPtr<FNiagaraSystemViewModel> SystemViewModel;

	UPROPERTY()
	TMap<FName, TObjectPtr<UCascadeConvEmitterContext>> EmitterNameToConversionContextMap;

	// Each Cascade emitter name to the Niagara name it converted to, so lookups by Cascade name resolve after renames.
	TMap<FName, FName> CascadeToEmitterName;

	// Each Cascade emitter to the Niagara name it converted to; unique where Cascade names are not.
	TMap<TObjectKey<UParticleEmitter>, FName> CascadeEmitterToEmitterName;

	// Particle-reading data interface inputs and, at the same index, the Cascade emitter each reads; resolved to Niagara names in Finalize.
	UPROPERTY()
	TArray<TObjectPtr<UCascadeConvScriptInput>> SourceEmitterBindingInputs;

	TArray<TObjectKey<UParticleEmitter>> SourceEmitterBindingSources;

	void ResolveSourceEmitterBindings();

	// User.* parameters gathered from parameter distributions during conversion, added to the system in Finalize.
	TMap<FName, FCascadeConvUserParam> CollectedUserParams;

	TArray<FString> RandomParameterUserNames;
	bool bEmitterTimeCurveUsed = false;

	// Names and their Frequency per event type, as Cascade counts each type separately.
	struct FCascadeEventGenerators
	{
		TArray<FName> DeathEvents;
		TArray<FName> SpawnEvents;
		TArray<FName> BurstEvents;
		TMap<FName, int32> DeathFrequencies;
		TMap<FName, int32> SpawnFrequencies;
		TMap<FName, int32> BurstFrequencies;
	};

	// Cascade emitter to the events it generates through the Cascade Events data interface.
	TMap<TObjectKey<UParticleEmitter>, FCascadeEventGenerators> CascadeEventGenerators;

	ECascadeConvRandomParameterMode RandomParameterMode = ECascadeConvRandomParameterMode::IgnoreAndWarn;

	ECascadeConvOwnerScaleMode OwnerScaleMode = ECascadeConvOwnerScaleMode::EmulateCascade;

	// Deferred system-state completion reaction (from Cascade bKillOnDeactivate); applied in Finalize.
	bool bSetInactiveResponseToKill = false;
	bool bWarnMixedInactiveResponse = false;

	/** Set the System State module's "Inactive Response" to Kill (and warn on mixed mode) per the deferred flags. */
	void ApplyKillOnDeactivate();

	UPROPERTY()
	TArray<TObjectPtr<UNiagaraClipboardFunction>> SystemSpawnAssignments;

	void ApplySystemSpawnParameters();
};

namespace CascadeConv
{
	/** Create a script conversion context from the supplied args (free-function equivalent of the old library helper). */
	UCascadeConvScriptContext* CreateScriptContext(const FCascadeConvCreateScriptContextArgs& Args);

	/** Create a system conversion context (and its backing system view model) for the supplied Niagara system. */
	UCascadeConvSystemContext* CreateSystemConversionContext(UNiagaraSystem* InSystem);

	/** The system context for the conversion currently running on this thread (null outside a conversion). Lets the
	 *  stateless distribution helpers register User.* parameters without threading a context through every call site. */
	UCascadeConvSystemContext* GetActiveConversion();

	/** RAII: makes SystemContext the active conversion for its scope, restoring the previous one on exit. */
	struct FScopedActiveConversion
	{
		explicit FScopedActiveConversion(UCascadeConvSystemContext* SystemContext);
		~FScopedActiveConversion();
		FScopedActiveConversion(const FScopedActiveConversion&) = delete;
		FScopedActiveConversion& operator=(const FScopedActiveConversion&) = delete;

	private:
		UCascadeConvSystemContext* Previous = nullptr;
	};
}
