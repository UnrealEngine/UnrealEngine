// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditApi/NiagaraEditApiStacks.h"

#include "Algo/Transform.h"
#include "AssetOperations/NiagaraCodeModuleAssetOperations.h"
#include "AssetOperations/NiagaraModuleAssetOperations.h"
#include "EditApi/NiagaraEditApiUtilities.h"
#include "NiagaraEditorModule.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterEditorData.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraNodeAssignment.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraScript.h"
#include "NiagaraSimulationStageBase.h"
#include "NiagaraStackEditorData.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemEditorData.h"
#include "ViewModels/NiagaraEmitterHandleViewModel.h"
#include "ViewModels/NiagaraEmitterViewModel.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraEditApiStacks)

namespace NiagaraEditApiStacksPrivate
{
	using UE::Niagara::EditApi::FormatId;
	using UE::Niagara::EditApi::RaiseError;

	/** A stack record resolved against the current system. */
	struct FResolvedStack
	{
		const FNiagaraEmitterHandle* Handle = nullptr;
		/** A copy of Handle, empty for the system's own stacks, as the native operations take it. */
		FNiagaraEmitterHandle EmitterHandle;
		ENiagaraScriptUsage Usage = ENiagaraScriptUsage::Module;
		UNiagaraNodeOutput* Output = nullptr;
	};

	FString GetUsageName(ENiagaraEditApiScriptUsage Usage)
	{
		return StaticEnum<ENiagaraEditApiScriptUsage>()->GetNameStringByValue(static_cast<int64>(Usage));
	}

	FString DescribeStack(const FNiagaraApiScriptStack& Stack)
	{
		return !Stack.EmitterHandle.GetId().IsValid()
			? FString::Printf(TEXT("the system's %s stack"), *GetUsageName(Stack.Usage))
			: FString::Printf(TEXT("the %s stack of emitter '%s'"), *GetUsageName(Stack.Usage), *Stack.EmitterHandle.GetName().ToString());
	}

	/** A standard emitter's handle in System, or null with OutError set. */
	const FNiagaraEmitterHandle* FindStandardEmitterHandle(const UNiagaraSystem& System, const FNiagaraEmitterHandle& EmitterHandle, FString& OutError)
	{
		const FNiagaraEmitterHandle* Handle = UE::Niagara::EditApi::FindEmitterHandle(System, EmitterHandle, OutError);
		// A lightweight handle still carries an empty standard emitter, so its data alone would not tell.
		if (Handle != nullptr && (Handle->GetEmitterMode() == ENiagaraEmitterMode::Stateless || Handle->GetEmitterData() == nullptr))
		{
			OutError = Handle->GetEmitterMode() == ENiagaraEmitterMode::Stateless
				? FString::Printf(TEXT("Emitter '%s' is lightweight; lightweight emitters have no module stacks."), *Handle->GetName().ToString())
				: FString::Printf(TEXT("Emitter '%s' has no emitter data, so it has no stacks."), *Handle->GetName().ToString());
			return nullptr;
		}
		return Handle;
	}

	/** The output node of a stack, which only looks the stack up and so does not change the system. */
	UNiagaraNodeOutput* FindOutput(const UNiagaraSystem& System, const FNiagaraEmitterHandle& EmitterHandle, ENiagaraScriptUsage Usage, FGuid UsageId)
	{
		return UE::Niagara::AssetOperations::FindStackOutputNode(const_cast<UNiagaraSystem&>(System), EmitterHandle, Usage, UsageId);
	}

	bool ResolveStack(const UNiagaraSystem& System, const FNiagaraApiScriptStack& Stack, FResolvedStack& OutStack, FString& OutError)
	{
		if (!UE::Niagara::EditApi::ToStackUsage(Stack.Usage, OutStack.Usage))
		{
			OutError = FString::Printf(TEXT("%s names no module stack; read stacks with get_system_stacks or get_emitter_stacks."), *GetUsageName(Stack.Usage));
			return false;
		}
		const bool bIsSystemUsage = OutStack.Usage == ENiagaraScriptUsage::SystemSpawnScript || OutStack.Usage == ENiagaraScriptUsage::SystemUpdateScript;
		if (bIsSystemUsage == Stack.EmitterHandle.GetId().IsValid())
		{
			OutError = bIsSystemUsage
				? FString::Printf(TEXT("%s is a stack of the system itself, which takes no emitter handle; read it with get_system_stacks."), *GetUsageName(Stack.Usage))
				: FString::Printf(TEXT("%s is a stack of an emitter, which needs the emitter's handle; read it with get_emitter_stacks."), *GetUsageName(Stack.Usage));
			return false;
		}
		if (!bIsSystemUsage)
		{
			OutStack.Handle = FindStandardEmitterHandle(System, Stack.EmitterHandle, OutError);
			if (OutStack.Handle == nullptr)
			{
				return false;
			}
			// The stacks belong to one version of the emitter; another version's are other graphs.
			if (OutStack.Handle->GetInstance().Version != Stack.EmitterHandle.GetInstance().Version)
			{
				OutError = FString::Printf(TEXT("Emitter '%s' now uses another version, whose stacks differ; read its stacks again with get_emitter_stacks."), *OutStack.Handle->GetName().ToString());
				return false;
			}
			OutStack.EmitterHandle = *OutStack.Handle;
		}
		OutStack.Output = FindOutput(System, OutStack.EmitterHandle, OutStack.Usage, Stack.UsageId);
		if (OutStack.Output == nullptr)
		{
			OutError = FString::Printf(TEXT("'%s' no longer has %s with usage id %s, as its event handlers or simulation stages changed; read its stacks again."), *System.GetPathName(), *DescribeStack(Stack), *FormatId(Stack.UsageId));
			return false;
		}
		return true;
	}

	FNiagaraApiScriptStack MakeStack(const FNiagaraEmitterHandle* Handle, UNiagaraNodeOutput& Output)
	{
		FNiagaraApiScriptStack Stack;
		if (Handle != nullptr)
		{
			Stack.EmitterHandle = *Handle;
		}
		Stack.Usage = UE::Niagara::EditApi::ToApiUsage(Output.GetUsage());
		Stack.UsageId = Output.GetUsageId();
		return Stack;
	}

	bool IsInherited(const FResolvedStack& Stack, const UNiagaraNodeFunctionCall& Module)
	{
		const FVersionedNiagaraEmitterData* EmitterData = Stack.Handle != nullptr ? Stack.Handle->GetEmitterData() : nullptr;
		return EmitterData != nullptr && !UE::Niagara::AssetOperations::CanMoveAndDeleteModule(Module, *Stack.Output, EmitterData->GetParent());
	}

	FNiagaraApiModule MakeModule(const FResolvedStack& Stack, UNiagaraNodeFunctionCall& Module, int32 Index)
	{
		FNiagaraApiModule Result;
		Result.Id = FNiagaraApiModuleId(Module.NodeGuid);
		Result.Index = Index;
		if (!Module.IsA<UNiagaraNodeAssignment>())
		{
			Result.Script = Module.FunctionScript;
			const bool bIsVersioned = Module.FunctionScript != nullptr && Module.FunctionScript->IsVersioningEnabled();
			Result.ScriptVersion = FNiagaraApiScriptVersionId(bIsVersioned ? Module.SelectedScriptVersion : FGuid());
		}
		const TOptional<bool> bEnabled = FNiagaraStackGraphUtilities::GetModuleIsEnabled(Module);
		Result.bEnabled = bEnabled.Get(false);
		Result.bInherited = IsInherited(Stack, Module);
		if (const UNiagaraNodeAssignment* Assignment = Cast<UNiagaraNodeAssignment>(&Module))
		{
			Algo::Transform(Assignment->GetAssignmentTargets(), Result.Targets, [](const FNiagaraVariable& Target) { return FNiagaraApiVariableDescriptor::FromVariable(Target); });
		}
		return Result;
	}

	/** The module ModuleId names in the stack, or null with OutError set. */
	UNiagaraNodeFunctionCall* FindModule(const FResolvedStack& Stack, const FNiagaraApiScriptStack& StackRecord, const FNiagaraApiModuleId& ModuleId, int32& OutIndex, FString& OutError)
	{
		TArray<UNiagaraNodeFunctionCall*> Modules;
		FNiagaraStackGraphUtilities::GetOrderedModuleNodes(*Stack.Output, Modules);
		OutIndex = Modules.IndexOfByPredicate([&ModuleId](const UNiagaraNodeFunctionCall* Module) { return Module->NodeGuid == ModuleId.GetGuid(); });
		if (OutIndex == INDEX_NONE)
		{
			OutError = FString::Printf(TEXT("%s has no module %s; it was removed or never in this stack. Read the stack's modules again with get_modules."), *DescribeStack(StackRecord), *FormatId(ModuleId.GetGuid()));
			return nullptr;
		}
		return Modules[OutIndex];
	}

	/** The Set Parameters module ModuleId names in the stack, if its entries can be edited, or null with OutError set. */
	UNiagaraNodeAssignment* FindEditableSetParameters(const UNiagaraSystem& System, const FNiagaraApiScriptStack& StackRecord, const FNiagaraApiModuleId& ModuleId, FResolvedStack& OutStack, FString& OutError)
	{
		int32 Index = INDEX_NONE;
		UNiagaraNodeFunctionCall* Module = ResolveStack(System, StackRecord, OutStack, OutError) ? FindModule(OutStack, StackRecord, ModuleId, Index, OutError) : nullptr;
		if (Module == nullptr)
		{
			return nullptr;
		}
		UNiagaraNodeAssignment* Assignment = Cast<UNiagaraNodeAssignment>(Module);
		if (Assignment == nullptr)
		{
			OutError = FString::Printf(TEXT("Module '%s' in %s calls a script, so it has no entries; only a Set Parameters module, which get_modules lists with no script, does."), *Module->GetFunctionName(), *DescribeStack(StackRecord));
			return nullptr;
		}
		if (IsInherited(OutStack, *Assignment))
		{
			OutError = FString::Printf(TEXT("Module '%s' in %s comes from the emitter's parent, so only the parent can change its entries."), *Module->GetFunctionName(), *DescribeStack(StackRecord));
			return nullptr;
		}
		return Assignment;
	}

	/** The module read again after an edit to it. */
	FNiagaraApiModule ReadModule(const FResolvedStack& Stack, UNiagaraNodeFunctionCall& Module)
	{
		TArray<UNiagaraNodeFunctionCall*> Nodes;
		FNiagaraStackGraphUtilities::GetOrderedModuleNodes(*Stack.Output, Nodes);
		return MakeModule(Stack, Module, Nodes.IndexOfByKey(&Module));
	}

	FString JoinErrors(const TArray<FText>& Errors)
	{
		return FString::JoinBy(Errors, TEXT("\n"), [](const FText& Error) { return Error.ToString(); });
	}

	/**
	 * Resets a new module's inputs as the stack's add menu does, which sets up the default data interfaces, dynamic inputs and linked values its
	 * graph alone does not give it. That reset lives in the stack view, so this borrows an open editor's view of the system, or builds one that
	 * neither compiles nor resets it for the call, until input defaults are a native operation.
	 */
	class FModuleInputInitializer
	{
	public:
		FModuleInputInitializer(UNiagaraSystem& System, FGuid EmitterHandleId)
		{
			ViewModel = FNiagaraEditorModule::Get().GetExistingViewModelForSystem(&System);
			// A read-only view would refuse every reset.
			if (!ViewModel.IsValid() || ViewModel->GetIsReadOnly())
			{
				FNiagaraSystemViewModelOptions Options;
				Options.bCanModifyEmittersFromTimeline = false;
				Options.bCanAutoCompile = false;
				Options.bCanSimulate = false;
				Options.bCompileForEdit = false;
				Options.bIsForDataProcessingOnly = true;
				Options.bSkipCompileAndResetOnInitialize = true;
				// A fresh id keeps this view's messages apart from an editor open on the same asset.
				Options.MessageLogGuid = FGuid::NewGuid();
				ViewModel = MakeShared<FNiagaraSystemViewModel>();
				ViewModel->Initialize(System, Options);
				bIsTemporary = true;
			}
			if (EmitterHandleId.IsValid())
			{
				const TSharedPtr<FNiagaraEmitterHandleViewModel> HandleViewModel = ViewModel->GetEmitterHandleViewModelById(EmitterHandleId);
				EmitterViewModel = HandleViewModel.IsValid() ? HandleViewModel->GetEmitterViewModel().ToSharedPtr() : nullptr;
				StackEditorData = EmitterViewModel.IsValid() ? &EmitterViewModel->GetEditorData().GetStackEditorData() : nullptr;
			}
			else
			{
				StackEditorData = &ViewModel->GetEditorData().GetStackEditorData();
			}
		}

		~FModuleInputInitializer()
		{
			if (bIsTemporary)
			{
				ViewModel->Cleanup();
			}
		}

		FModuleInputInitializer(const FModuleInputInitializer&) = delete;
		FModuleInputInitializer& operator=(const FModuleInputInitializer&) = delete;

		/** False when the view has no stacks for the emitter, so the inputs could not be set up. */
		bool IsValid() const
		{
			return StackEditorData != nullptr;
		}

		void Initialize(UNiagaraNodeFunctionCall& Module) const
		{
			FNiagaraStackGraphUtilities::InitializeStackFunctionInputs(ViewModel.ToSharedRef(), EmitterViewModel, *StackEditorData, Module, Module);
		}

		void Initialize(UNiagaraNodeFunctionCall& Module, FName InputName) const
		{
			FNiagaraStackGraphUtilities::InitializeStackFunctionInput(ViewModel.ToSharedRef(), EmitterViewModel, *StackEditorData, Module, Module, InputName);
		}

	private:
		TSharedPtr<FNiagaraSystemViewModel> ViewModel;
		TSharedPtr<FNiagaraEmitterViewModel> EmitterViewModel;
		UNiagaraStackEditorData* StackEditorData = nullptr;
		bool bIsTemporary = false;
	};
}

TArray<FNiagaraApiScriptStack> UNiagaraEditApiStacks::GetSystemStacks(const UNiagaraSystem* System) const
{
	using namespace NiagaraEditApiStacksPrivate;
	if (System == nullptr)
	{
		return RaiseError<TArray<FNiagaraApiScriptStack>>(TEXT("System is null."));
	}
	TArray<FNiagaraApiScriptStack> Stacks;
	for (const ENiagaraScriptUsage Usage : { ENiagaraScriptUsage::SystemSpawnScript, ENiagaraScriptUsage::SystemUpdateScript })
	{
		if (UNiagaraNodeOutput* Output = FindOutput(*System, FNiagaraEmitterHandle(), Usage, FGuid()))
		{
			Stacks.Add(MakeStack(nullptr, *Output));
		}
	}
	return Stacks;
}

TArray<FNiagaraApiScriptStack> UNiagaraEditApiStacks::GetEmitterStacks(const UNiagaraSystem* System, const FNiagaraEmitterHandle& EmitterHandle) const
{
	using namespace NiagaraEditApiStacksPrivate;
	if (System == nullptr)
	{
		return RaiseError<TArray<FNiagaraApiScriptStack>>(TEXT("System is null."));
	}
	FString Error;
	const FNiagaraEmitterHandle* Handle = FindStandardEmitterHandle(*System, EmitterHandle, Error);
	if (Handle == nullptr)
	{
		return RaiseError<TArray<FNiagaraApiScriptStack>>(Error);
	}
	TArray<TPair<ENiagaraScriptUsage, FGuid>> Usages = { { ENiagaraScriptUsage::EmitterSpawnScript, FGuid() }, { ENiagaraScriptUsage::EmitterUpdateScript, FGuid() }, { ENiagaraScriptUsage::ParticleSpawnScript, FGuid() }, { ENiagaraScriptUsage::ParticleUpdateScript, FGuid() } };
	const FVersionedNiagaraEmitterData* EmitterData = Handle->GetEmitterData();
	for (const FNiagaraEventScriptProperties& EventHandler : EmitterData->GetEventHandlers())
	{
		if (EventHandler.Script != nullptr)
		{
			Usages.Emplace(ENiagaraScriptUsage::ParticleEventScript, EventHandler.Script->GetUsageId());
		}
	}
	for (const UNiagaraSimulationStageBase* Stage : EmitterData->GetSimulationStages())
	{
		if (Stage != nullptr && Stage->Script != nullptr)
		{
			Usages.Emplace(ENiagaraScriptUsage::ParticleSimulationStageScript, Stage->Script->GetUsageId());
		}
	}
	TArray<FNiagaraApiScriptStack> Stacks;
	for (const TPair<ENiagaraScriptUsage, FGuid>& Usage : Usages)
	{
		if (UNiagaraNodeOutput* Output = FindOutput(*System, *Handle, Usage.Key, Usage.Value))
		{
			Stacks.Add(MakeStack(Handle, *Output));
		}
	}
	return Stacks;
}

TArray<FNiagaraApiModule> UNiagaraEditApiStacks::GetModules(const UNiagaraSystem* System, const FNiagaraApiScriptStack& Stack) const
{
	using namespace NiagaraEditApiStacksPrivate;
	if (System == nullptr)
	{
		return RaiseError<TArray<FNiagaraApiModule>>(TEXT("System is null."));
	}
	FResolvedStack Resolved;
	FString Error;
	if (!ResolveStack(*System, Stack, Resolved, Error))
	{
		return RaiseError<TArray<FNiagaraApiModule>>(Error);
	}
	TArray<UNiagaraNodeFunctionCall*> Nodes;
	FNiagaraStackGraphUtilities::GetOrderedModuleNodes(*Resolved.Output, Nodes);
	TArray<FNiagaraApiModule> Modules;
	for (int32 Index = 0; Index < Nodes.Num(); ++Index)
	{
		Modules.Add(MakeModule(Resolved, *Nodes[Index], Index));
	}
	return Modules;
}

FNiagaraApiModule UNiagaraEditApiStacks::GetModule(const UNiagaraSystem* System, const FNiagaraApiScriptStack& Stack, const FNiagaraApiModuleId& ModuleId) const
{
	using namespace NiagaraEditApiStacksPrivate;
	if (System == nullptr)
	{
		return RaiseError<FNiagaraApiModule>(TEXT("System is null."));
	}
	FResolvedStack Resolved;
	FString Error;
	int32 Index = INDEX_NONE;
	UNiagaraNodeFunctionCall* Module = ResolveStack(*System, Stack, Resolved, Error) ? FindModule(Resolved, Stack, ModuleId, Index, Error) : nullptr;
	if (Module == nullptr)
	{
		return RaiseError<FNiagaraApiModule>(Error);
	}
	return MakeModule(Resolved, *Module, Index);
}

TArray<FNiagaraApiScriptVersion> UNiagaraEditApiStacks::GetScriptVersions(const UNiagaraScript* Script) const
{
	using namespace NiagaraEditApiStacksPrivate;
	if (Script == nullptr)
	{
		return RaiseError<TArray<FNiagaraApiScriptVersion>>(TEXT("Script is null."));
	}
	TArray<FNiagaraApiScriptVersion> Versions;
	if (!Script->IsVersioningEnabled())
	{
		return Versions;
	}
	TArray<FNiagaraAssetVersion> AssetVersions = Script->GetAllAvailableVersions();
	AssetVersions.Sort();
	const FGuid ExposedVersion = Script->GetExposedVersion().VersionGuid;
	for (const FNiagaraAssetVersion& AssetVersion : AssetVersions)
	{
		FNiagaraApiScriptVersion& Version = Versions.AddDefaulted_GetRef();
		Version.Id = FNiagaraApiScriptVersionId(AssetVersion.VersionGuid);
		Version.MajorVersion = AssetVersion.MajorVersion;
		Version.MinorVersion = AssetVersion.MinorVersion;
		Version.bExposed = AssetVersion.VersionGuid == ExposedVersion;
		Version.bVisibleInVersionSelector = AssetVersion.bIsVisibleInVersionSelector;
		const FVersionedNiagaraScriptData* ScriptData = Script->GetScriptData(AssetVersion.VersionGuid);
		Version.ChangeDescription = ScriptData != nullptr ? ScriptData->VersionChangeDescription.ToString() : FString();
	}
	return Versions;
}

FNiagaraApiModule UNiagaraEditApiStacks::AddModule(UNiagaraSystem* System, const FNiagaraApiScriptStack& Stack, UNiagaraScript* Script, int32 Index, const FNiagaraApiScriptVersionId& Version, bool bShouldTransact)
{
	using namespace NiagaraEditApiStacksPrivate;
	if (System == nullptr || Script == nullptr)
	{
		return RaiseError<FNiagaraApiModule>(System == nullptr ? TEXT("System is null.") : TEXT("Script is null."));
	}
	FResolvedStack Resolved;
	FString Error;
	if (!ResolveStack(*System, Stack, Resolved, Error))
	{
		return RaiseError<FNiagaraApiModule>(Error);
	}
	FText Reason;
	if (!UE::Niagara::AssetOperations::CanAddModule(*System, Resolved.EmitterHandle, Resolved.Usage, Stack.UsageId, *Script, Index, Reason, Version.GetGuid()))
	{
		return RaiseError<FNiagaraApiModule>(FString::Printf(TEXT("Cannot add '%s' to %s:\n%s"), *Script->GetName(), *DescribeStack(Stack), *Reason.ToString()));
	}
	TArray<FText> Errors;
	if (!UE::Niagara::AssetOperations::CanWriteCodeModuleOutputs(*System, Resolved.EmitterHandle, Resolved.Usage, Stack.UsageId, *Script, Errors, Version.GetGuid()))
	{
		return RaiseError<FNiagaraApiModule>(FString::Printf(TEXT("Cannot add '%s' to %s:\n%s"), *Script->GetName(), *DescribeStack(Stack), *JoinErrors(Errors)));
	}

	const FModuleInputInitializer InputInitializer(*System, Resolved.EmitterHandle.GetId());
	if (!InputInitializer.IsValid())
	{
		return RaiseError<FNiagaraApiModule>(FString::Printf(TEXT("Cannot add '%s' to %s: its inputs could not be set up, as the system's view has no stacks for the emitter."), *Script->GetName(), *DescribeStack(Stack)));
	}
	UE::Niagara::AssetOperations::FAddModuleOptions Options;
	Options.Version = Version.GetGuid();
	Options.InitializeInputs = [&InputInitializer](UNiagaraNodeFunctionCall& PlacedModule) { InputInitializer.Initialize(PlacedModule); };
	UNiagaraNodeFunctionCall* Module = UE::Niagara::AssetOperations::AddModule(*System, Resolved.EmitterHandle, Resolved.Usage, Stack.UsageId, *Script, Index, Options, bShouldTransact);
	if (Module == nullptr)
	{
		return RaiseError<FNiagaraApiModule>(FString::Printf(TEXT("Cannot add '%s' to %s."), *Script->GetName(), *DescribeStack(Stack)));
	}

	TArray<UNiagaraNodeFunctionCall*> Nodes;
	FNiagaraStackGraphUtilities::GetOrderedModuleNodes(*Resolved.Output, Nodes);
	return MakeModule(Resolved, *Module, Nodes.IndexOfByKey(Module));
}

FNiagaraApiModule UNiagaraEditApiStacks::AddSetParameters(UNiagaraSystem* System, const FNiagaraApiScriptStack& Stack, const TArray<FNiagaraApiAssignmentEntry>& Entries, int32 Index, bool bShouldTransact)
{
	using namespace NiagaraEditApiStacksPrivate;
	if (System == nullptr)
	{
		return RaiseError<FNiagaraApiModule>(TEXT("System is null."));
	}
	FResolvedStack Resolved;
	FString Error;
	if (!ResolveStack(*System, Stack, Resolved, Error))
	{
		return RaiseError<FNiagaraApiModule>(Error);
	}
	if (Entries.IsEmpty())
	{
		return RaiseError<FNiagaraApiModule>(FString::Printf(TEXT("Cannot add Set Parameters to %s: it needs at least one entry to write."), *DescribeStack(Stack)));
	}
	TArray<UE::Niagara::AssetOperations::FSetParametersEntry> NativeEntries;
	for (const FNiagaraApiAssignmentEntry& Entry : Entries)
	{
		UE::Niagara::AssetOperations::FSetParametersEntry& NativeEntry = NativeEntries.AddDefaulted_GetRef();
		FNiagaraTypeDefinition ValueType;
		if (!Entry.Target.ToVariable(NativeEntry.Target, Error) || !Entry.Value.ToStorage(ValueType, NativeEntry.Value, Error))
		{
			return RaiseError<FNiagaraApiModule>(FString::Printf(TEXT("Cannot add Set Parameters to %s, entry %d:\n%s"), *DescribeStack(Stack), NativeEntries.Num() - 1, *Error));
		}
		if (ValueType != NativeEntry.Target.GetType())
		{
			return RaiseError<FNiagaraApiModule>(FString::Printf(TEXT("Cannot add Set Parameters to %s, entry %d: the value must have exactly the type of '%s', %s."), *DescribeStack(Stack), NativeEntries.Num() - 1, *NativeEntry.Target.GetName().ToString(), *Entry.Target.Type.ToDisplayString()));
		}
	}
	FText Reason;
	if (!UE::Niagara::AssetOperations::CanAddSetParametersModule(*System, Resolved.EmitterHandle, Resolved.Usage, Stack.UsageId, NativeEntries, Index, Reason))
	{
		return RaiseError<FNiagaraApiModule>(FString::Printf(TEXT("Cannot add Set Parameters to %s:\n%s"), *DescribeStack(Stack), *Reason.ToString()));
	}

	const FModuleInputInitializer InputInitializer(*System, Resolved.EmitterHandle.GetId());
	if (!InputInitializer.IsValid())
	{
		return RaiseError<FNiagaraApiModule>(FString::Printf(TEXT("Cannot add Set Parameters to %s: its inputs could not be set up, as the system's view has no stacks for the emitter."), *DescribeStack(Stack)));
	}
	UE::Niagara::AssetOperations::FAddSetParametersModuleOptions Options;
	Options.InitializeInputs = [&InputInitializer](UNiagaraNodeFunctionCall& PlacedModule) { InputInitializer.Initialize(PlacedModule); };
	UNiagaraNodeAssignment* Module = UE::Niagara::AssetOperations::AddSetParametersModule(*System, Resolved.EmitterHandle, Resolved.Usage, Stack.UsageId, NativeEntries, Index, Options, bShouldTransact);
	if (Module == nullptr)
	{
		return RaiseError<FNiagaraApiModule>(FString::Printf(TEXT("Cannot add Set Parameters to %s."), *DescribeStack(Stack)));
	}

	TArray<UNiagaraNodeFunctionCall*> Nodes;
	FNiagaraStackGraphUtilities::GetOrderedModuleNodes(*Resolved.Output, Nodes);
	return MakeModule(Resolved, *Module, Nodes.IndexOfByKey(Module));
}

FNiagaraApiModule UNiagaraEditApiStacks::AddSetParametersEntry(UNiagaraSystem* System, const FNiagaraApiScriptStack& Stack, const FNiagaraApiModuleId& ModuleId, const FNiagaraApiAssignmentEntry& Entry, bool bShouldTransact)
{
	using namespace NiagaraEditApiStacksPrivate;
	if (System == nullptr)
	{
		return RaiseError<FNiagaraApiModule>(TEXT("System is null."));
	}
	FResolvedStack Resolved;
	FString Error;
	UNiagaraNodeAssignment* Module = FindEditableSetParameters(*System, Stack, ModuleId, Resolved, Error);
	if (Module == nullptr)
	{
		return RaiseError<FNiagaraApiModule>(Error);
	}
	UE::Niagara::AssetOperations::FSetParametersEntry NativeEntry;
	FNiagaraTypeDefinition ValueType;
	if (!Entry.Target.ToVariable(NativeEntry.Target, Error) || !Entry.Value.ToStorage(ValueType, NativeEntry.Value, Error))
	{
		return RaiseError<FNiagaraApiModule>(FString::Printf(TEXT("Cannot add an entry to '%s' in %s:\n%s"), *Module->GetFunctionName(), *DescribeStack(Stack), *Error));
	}
	if (ValueType != NativeEntry.Target.GetType())
	{
		return RaiseError<FNiagaraApiModule>(FString::Printf(TEXT("Cannot add an entry to '%s' in %s: the value must have exactly the type of '%s', %s."), *Module->GetFunctionName(), *DescribeStack(Stack), *NativeEntry.Target.GetName().ToString(), *Entry.Target.Type.ToDisplayString()));
	}
	FText Reason;
	if (!UE::Niagara::AssetOperations::CanAddSetParametersEntry(*System, *Module, NativeEntry, Reason))
	{
		return RaiseError<FNiagaraApiModule>(FString::Printf(TEXT("Cannot add an entry to '%s' in %s:\n%s"), *Module->GetFunctionName(), *DescribeStack(Stack), *Reason.ToString()));
	}

	const FModuleInputInitializer InputInitializer(*System, Resolved.EmitterHandle.GetId());
	if (!InputInitializer.IsValid())
	{
		return RaiseError<FNiagaraApiModule>(FString::Printf(TEXT("Cannot add an entry to '%s' in %s: its input could not be set up, as the system's view has no stacks for the emitter."), *Module->GetFunctionName(), *DescribeStack(Stack)));
	}
	UE::Niagara::AssetOperations::FAddSetParametersEntryOptions Options;
	Options.InitializeInput = [&InputInitializer](UNiagaraNodeAssignment& EditedModule, FName InputName) { InputInitializer.Initialize(EditedModule, InputName); };
	if (!UE::Niagara::AssetOperations::AddSetParametersEntry(*System, *Module, NativeEntry, Options, bShouldTransact))
	{
		return RaiseError<FNiagaraApiModule>(FString::Printf(TEXT("Cannot add an entry to '%s' in %s."), *Module->GetFunctionName(), *DescribeStack(Stack)));
	}
	return ReadModule(Resolved, *Module);
}

FNiagaraApiModule UNiagaraEditApiStacks::RemoveSetParametersEntry(UNiagaraSystem* System, const FNiagaraApiScriptStack& Stack, const FNiagaraApiModuleId& ModuleId, const FNiagaraApiVariableDescriptor& Target, bool bShouldTransact)
{
	using namespace NiagaraEditApiStacksPrivate;
	if (System == nullptr)
	{
		return RaiseError<FNiagaraApiModule>(TEXT("System is null."));
	}
	FResolvedStack Resolved;
	FString Error;
	UNiagaraNodeAssignment* Module = FindEditableSetParameters(*System, Stack, ModuleId, Resolved, Error);
	FNiagaraVariableBase NativeTarget;
	if (Module == nullptr || !Target.ToVariable(NativeTarget, Error))
	{
		return RaiseError<FNiagaraApiModule>(Error);
	}
	FText Reason;
	if (!UE::Niagara::AssetOperations::CanRemoveSetParametersEntry(*System, *Module, NativeTarget, Reason))
	{
		return RaiseError<FNiagaraApiModule>(FString::Printf(TEXT("Cannot remove an entry from '%s' in %s:\n%s"), *Module->GetFunctionName(), *DescribeStack(Stack), *Reason.ToString()));
	}
	if (!UE::Niagara::AssetOperations::RemoveSetParametersEntry(*System, *Module, NativeTarget, bShouldTransact))
	{
		return RaiseError<FNiagaraApiModule>(FString::Printf(TEXT("Cannot remove an entry from '%s' in %s."), *Module->GetFunctionName(), *DescribeStack(Stack)));
	}
	System->RequestCompile(false);
	return ReadModule(Resolved, *Module);
}

void UNiagaraEditApiStacks::SetModuleEnabled(UNiagaraSystem* System, const FNiagaraApiScriptStack& Stack, const FNiagaraApiModuleId& ModuleId, bool bEnabled, bool bShouldTransact)
{
	using namespace NiagaraEditApiStacksPrivate;
	if (System == nullptr)
	{
		RaiseError<void>(TEXT("System is null."));
		return;
	}
	FResolvedStack Resolved;
	FString Error;
	int32 Index = INDEX_NONE;
	UNiagaraNodeFunctionCall* Module = ResolveStack(*System, Stack, Resolved, Error) ? FindModule(Resolved, Stack, ModuleId, Index, Error) : nullptr;
	if (Module == nullptr)
	{
		RaiseError<void>(Error);
		return;
	}
	UE::Niagara::AssetOperations::SetModuleEnabled(*Module, bEnabled, bShouldTransact);
	System->RequestCompile(false);
}

void UNiagaraEditApiStacks::RemoveModule(UNiagaraSystem* System, const FNiagaraApiScriptStack& Stack, const FNiagaraApiModuleId& ModuleId, bool bShouldTransact)
{
	using namespace NiagaraEditApiStacksPrivate;
	if (System == nullptr)
	{
		RaiseError<void>(TEXT("System is null."));
		return;
	}
	FResolvedStack Resolved;
	FString Error;
	int32 Index = INDEX_NONE;
	UNiagaraNodeFunctionCall* Module = ResolveStack(*System, Stack, Resolved, Error) ? FindModule(Resolved, Stack, ModuleId, Index, Error) : nullptr;
	if (Module == nullptr)
	{
		RaiseError<void>(Error);
		return;
	}
	if (IsInherited(Resolved, *Module))
	{
		RaiseError<void>(FString::Printf(TEXT("Module '%s' in %s comes from the emitter's parent, so only the parent can remove it; disable it with set_module_enabled instead."), *Module->GetFunctionName(), *DescribeStack(Stack)));
		return;
	}
	if (!UE::Niagara::AssetOperations::RemoveModule(*System, Resolved.EmitterHandle, *Module, bShouldTransact))
	{
		RaiseError<void>(FString::Printf(TEXT("Cannot remove module '%s' from %s."), *Module->GetFunctionName(), *DescribeStack(Stack)));
		return;
	}
	System->RequestCompile(false);
}

