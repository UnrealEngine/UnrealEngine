// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditApi/NiagaraEditApiStacks.h"

#include "Algo/Transform.h"
#include "AssetOperations/NiagaraCodeModuleAssetOperations.h"
#include "AssetOperations/NiagaraHandleConversions.h"
#include "AssetOperations/NiagaraModuleAssetOperations.h"
#include "EditApi/NiagaraEditApiUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraNodeAssignment.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraScript.h"
#include "NiagaraSystem.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraEditApiStacks)

namespace NiagaraEditApiStacksPrivate
{
	using UE::Niagara::EditApi::FormatId;
	using UE::Niagara::EditApi::RaiseError;

	/** A stack handle resolved against the current system. */
	struct FResolvedStack
	{
		const UNiagaraSystem* System = nullptr;
		const FNiagaraEmitterHandle* Handle = nullptr;
		/** A copy of Handle, empty for the system's own scripts, as the native operations take it. */
		FNiagaraEmitterHandle EmitterHandle;
		UNiagaraNodeOutput* Output = nullptr;
	};

	FString GetUsageName(const FNiagaraStackHandle& Stack)
	{
		return StaticEnum<ENiagaraEditApiScriptUsage>()->GetNameStringByValue(static_cast<int64>(UE::Niagara::EditApi::ToApiUsage(Stack.GetUsage())));
	}

	FString DescribeStack(const FNiagaraStackHandle& Stack, const FNiagaraEmitterHandle* Emitter)
	{
		return Emitter == nullptr
			? FString::Printf(TEXT("the system's %s stack"), *GetUsageName(Stack))
			: FString::Printf(TEXT("the %s stack of emitter '%s'"), *GetUsageName(Stack), *Emitter->GetName().ToString());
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

	bool ResolveStack(const UNiagaraSystem& System, const FNiagaraStackHandle& Stack, FResolvedStack& OutStack, FString& OutError)
	{
		OutStack.System = &System;
		if (!Stack.IsValid())
		{
			OutError = TEXT("The stack handle is not valid, so it names no stack; read stacks with get_system_stacks or get_emitter_stacks.");
			return false;
		}
		if (!Stack.IsSystemStack())
		{
			const FNiagaraEmitterHandle* Emitter = UE::Niagara::AssetOperations::Private::FindEmitterHandle(System, Stack);
			if (Emitter == nullptr)
			{
				OutError = FString::Printf(TEXT("'%s' does not have the emitter the stack handle names; read its stacks again with get_emitter_stacks."), *System.GetPathName());
				return false;
			}
			OutStack.Handle = FindStandardEmitterHandle(System, *Emitter, OutError);
			if (OutStack.Handle == nullptr)
			{
				return false;
			}
			OutStack.EmitterHandle = *OutStack.Handle;
		}
		const FGuid UsageId = Stack.GetUsageId().Get(FGuid());
		OutStack.Output = FindOutput(System, OutStack.EmitterHandle, Stack.GetUsage(), UsageId);
		if (OutStack.Output == nullptr)
		{
			OutError = FString::Printf(TEXT("'%s' no longer has %s with usage id %s, as its event handlers or simulation stages changed; read its stacks again."), *System.GetPathName(), *DescribeStack(Stack, OutStack.Handle), *FormatId(UsageId));
			return false;
		}
		return true;
	}

	bool IsInherited(const FResolvedStack& Stack, UNiagaraNodeFunctionCall& Module)
	{
		const FVersionedNiagaraEmitterData* EmitterData = Stack.Handle != nullptr ? Stack.Handle->GetEmitterData() : nullptr;
		return EmitterData != nullptr && !UE::Niagara::AssetOperations::CanMoveAndDeleteModule(const_cast<UNiagaraSystem&>(*Stack.System), UE::Niagara::AssetOperations::Private::MakeScriptCallHandle(*Stack.System, Module), EmitterData->GetParent());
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
	UNiagaraNodeFunctionCall* FindModule(const FResolvedStack& Stack, const FNiagaraStackHandle& StackHandle, const FNiagaraApiModuleId& ModuleId, int32& OutIndex, FString& OutError)
	{
		TArray<UNiagaraNodeFunctionCall*> Modules;
		FNiagaraStackGraphUtilities::GetOrderedModuleNodes(*Stack.Output, Modules);
		OutIndex = Modules.IndexOfByPredicate([&ModuleId](const UNiagaraNodeFunctionCall* Module) { return Module->NodeGuid == ModuleId.GetGuid(); });
		if (OutIndex == INDEX_NONE)
		{
			OutError = FString::Printf(TEXT("%s has no module %s; it was removed or never in this stack. Read the stack's modules again with get_modules."), *DescribeStack(StackHandle, Stack.Handle), *FormatId(ModuleId.GetGuid()));
			return nullptr;
		}
		return Modules[OutIndex];
	}

	/** The Set Parameters module ModuleId names in the stack, if its entries can be edited, or null with OutError set. */
	UNiagaraNodeAssignment* FindEditableSetParameters(const UNiagaraSystem& System, const FNiagaraStackHandle& StackHandle, const FNiagaraApiModuleId& ModuleId, FResolvedStack& OutStack, FString& OutError)
	{
		int32 Index = INDEX_NONE;
		UNiagaraNodeFunctionCall* Module = ResolveStack(System, StackHandle, OutStack, OutError) ? FindModule(OutStack, StackHandle, ModuleId, Index, OutError) : nullptr;
		if (Module == nullptr)
		{
			return nullptr;
		}
		UNiagaraNodeAssignment* Assignment = Cast<UNiagaraNodeAssignment>(Module);
		if (Assignment == nullptr)
		{
			OutError = FString::Printf(TEXT("Module '%s' in %s calls a script, so it has no entries; only a Set Parameters module, which get_modules lists with no script, does."), *Module->GetFunctionName(), *DescribeStack(StackHandle, OutStack.Handle));
			return nullptr;
		}
		if (IsInherited(OutStack, *Assignment))
		{
			OutError = FString::Printf(TEXT("Module '%s' in %s comes from the emitter's parent, so only the parent can change its entries."), *Module->GetFunctionName(), *DescribeStack(StackHandle, OutStack.Handle));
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
}

TArray<FNiagaraStackHandle> UNiagaraEditApiStacks::GetSystemStacks(const UNiagaraSystem* System) const
{
	using namespace NiagaraEditApiStacksPrivate;
	if (System == nullptr)
	{
		return RaiseError<TArray<FNiagaraStackHandle>>(TEXT("System is null."));
	}
	return UE::Niagara::AssetOperations::GetSystemStacks(*System);
}

TArray<FNiagaraStackHandle> UNiagaraEditApiStacks::GetEmitterStacks(const UNiagaraSystem* System, const FNiagaraEmitterHandle& EmitterHandle) const
{
	using namespace NiagaraEditApiStacksPrivate;
	if (System == nullptr)
	{
		return RaiseError<TArray<FNiagaraStackHandle>>(TEXT("System is null."));
	}
	FString Error;
	if (FindStandardEmitterHandle(*System, EmitterHandle, Error) == nullptr)
	{
		return RaiseError<TArray<FNiagaraStackHandle>>(Error);
	}
	return UE::Niagara::AssetOperations::GetEmitterStacks(*System, EmitterHandle);
}

TArray<FNiagaraApiModule> UNiagaraEditApiStacks::GetModules(const UNiagaraSystem* System, const FNiagaraStackHandle& Stack) const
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

FNiagaraApiModule UNiagaraEditApiStacks::GetModule(const UNiagaraSystem* System, const FNiagaraStackHandle& Stack, const FNiagaraApiModuleId& ModuleId) const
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

FNiagaraApiModule UNiagaraEditApiStacks::AddModule(UNiagaraSystem* System, const FNiagaraStackHandle& Stack, UNiagaraScript* Script, int32 Index, const FNiagaraApiScriptVersionId& Version, bool bShouldTransact)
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
	if (!UE::Niagara::AssetOperations::CanAddModule(*System, Stack, *Script, Index, Reason, Version.GetGuid()))
	{
		return RaiseError<FNiagaraApiModule>(FString::Printf(TEXT("Cannot add '%s' to %s:\n%s"), *Script->GetName(), *DescribeStack(Stack, Resolved.Handle), *Reason.ToString()));
	}
	TArray<FText> Errors;
	if (!UE::Niagara::AssetOperations::CanWriteCodeModuleOutputs(*System, Resolved.EmitterHandle, Stack.GetUsage(), Stack.GetUsageId().Get(FGuid()), *Script, Errors, Version.GetGuid()))
	{
		return RaiseError<FNiagaraApiModule>(FString::Printf(TEXT("Cannot add '%s' to %s:\n%s"), *Script->GetName(), *DescribeStack(Stack, Resolved.Handle), *JoinErrors(Errors)));
	}

	UE::Niagara::AssetOperations::FAddModuleOptions Options;
	Options.Version = Version.GetGuid();
	UNiagaraNodeFunctionCall* Module = UE::Niagara::AssetOperations::Private::FindScriptCall(*System, UE::Niagara::AssetOperations::AddModule(*System, Stack, *Script, Index, Options, bShouldTransact));
	if (Module == nullptr)
	{
		return RaiseError<FNiagaraApiModule>(FString::Printf(TEXT("Cannot add '%s' to %s."), *Script->GetName(), *DescribeStack(Stack, Resolved.Handle)));
	}

	TArray<UNiagaraNodeFunctionCall*> Nodes;
	FNiagaraStackGraphUtilities::GetOrderedModuleNodes(*Resolved.Output, Nodes);
	return MakeModule(Resolved, *Module, Nodes.IndexOfByKey(Module));
}

FNiagaraApiModule UNiagaraEditApiStacks::AddSetParameters(UNiagaraSystem* System, const FNiagaraStackHandle& Stack, const TArray<FNiagaraApiAssignmentEntry>& Entries, int32 Index, bool bShouldTransact)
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
		return RaiseError<FNiagaraApiModule>(FString::Printf(TEXT("Cannot add Set Parameters to %s: it needs at least one entry to write."), *DescribeStack(Stack, Resolved.Handle)));
	}
	TArray<UE::Niagara::AssetOperations::FSetParametersEntry> NativeEntries;
	for (const FNiagaraApiAssignmentEntry& Entry : Entries)
	{
		UE::Niagara::AssetOperations::FSetParametersEntry& NativeEntry = NativeEntries.AddDefaulted_GetRef();
		FNiagaraTypeDefinition ValueType;
		if (!Entry.Target.ToVariable(NativeEntry.Target, Error) || !Entry.Value.ToStorage(ValueType, NativeEntry.Value, Error))
		{
			return RaiseError<FNiagaraApiModule>(FString::Printf(TEXT("Cannot add Set Parameters to %s, entry %d:\n%s"), *DescribeStack(Stack, Resolved.Handle), NativeEntries.Num() - 1, *Error));
		}
		if (ValueType != NativeEntry.Target.GetType())
		{
			return RaiseError<FNiagaraApiModule>(FString::Printf(TEXT("Cannot add Set Parameters to %s, entry %d: the value must have exactly the type of '%s', %s."), *DescribeStack(Stack, Resolved.Handle), NativeEntries.Num() - 1, *NativeEntry.Target.GetName().ToString(), *Entry.Target.Type.ToDisplayString()));
		}
	}
	FText Reason;
	if (!UE::Niagara::AssetOperations::CanAddSetParametersModule(*System, Stack, NativeEntries, Index, Reason))
	{
		return RaiseError<FNiagaraApiModule>(FString::Printf(TEXT("Cannot add Set Parameters to %s:\n%s"), *DescribeStack(Stack, Resolved.Handle), *Reason.ToString()));
	}

	UE::Niagara::AssetOperations::FAddSetParametersModuleOptions Options;
	UNiagaraNodeAssignment* Module = Cast<UNiagaraNodeAssignment>(UE::Niagara::AssetOperations::Private::FindScriptCall(*System, UE::Niagara::AssetOperations::AddSetParametersModule(*System, Stack, NativeEntries, Index, Options, bShouldTransact)));
	if (Module == nullptr)
	{
		return RaiseError<FNiagaraApiModule>(FString::Printf(TEXT("Cannot add Set Parameters to %s."), *DescribeStack(Stack, Resolved.Handle)));
	}

	TArray<UNiagaraNodeFunctionCall*> Nodes;
	FNiagaraStackGraphUtilities::GetOrderedModuleNodes(*Resolved.Output, Nodes);
	return MakeModule(Resolved, *Module, Nodes.IndexOfByKey(Module));
}

FNiagaraApiModule UNiagaraEditApiStacks::AddSetParametersEntry(UNiagaraSystem* System, const FNiagaraStackHandle& Stack, const FNiagaraApiModuleId& ModuleId, const FNiagaraApiAssignmentEntry& Entry, bool bShouldTransact)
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
		return RaiseError<FNiagaraApiModule>(FString::Printf(TEXT("Cannot add an entry to '%s' in %s:\n%s"), *Module->GetFunctionName(), *DescribeStack(Stack, Resolved.Handle), *Error));
	}
	if (ValueType != NativeEntry.Target.GetType())
	{
		return RaiseError<FNiagaraApiModule>(FString::Printf(TEXT("Cannot add an entry to '%s' in %s: the value must have exactly the type of '%s', %s."), *Module->GetFunctionName(), *DescribeStack(Stack, Resolved.Handle), *NativeEntry.Target.GetName().ToString(), *Entry.Target.Type.ToDisplayString()));
	}
	FText Reason;
	if (!UE::Niagara::AssetOperations::CanAddSetParametersEntry(*System, UE::Niagara::AssetOperations::Private::MakeScriptCallHandle(*System, *Module), NativeEntry, Reason))
	{
		return RaiseError<FNiagaraApiModule>(FString::Printf(TEXT("Cannot add an entry to '%s' in %s:\n%s"), *Module->GetFunctionName(), *DescribeStack(Stack, Resolved.Handle), *Reason.ToString()));
	}

	UE::Niagara::AssetOperations::FAddSetParametersEntryOptions Options;
	if (!UE::Niagara::AssetOperations::AddSetParametersEntry(*System, UE::Niagara::AssetOperations::Private::MakeScriptCallHandle(*System, *Module), NativeEntry, Options, bShouldTransact))
	{
		return RaiseError<FNiagaraApiModule>(FString::Printf(TEXT("Cannot add an entry to '%s' in %s."), *Module->GetFunctionName(), *DescribeStack(Stack, Resolved.Handle)));
	}
	return ReadModule(Resolved, *Module);
}

FNiagaraApiModule UNiagaraEditApiStacks::RemoveSetParametersEntry(UNiagaraSystem* System, const FNiagaraStackHandle& Stack, const FNiagaraApiModuleId& ModuleId, const FNiagaraApiVariableDescriptor& Target, bool bShouldTransact)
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
	if (!UE::Niagara::AssetOperations::CanRemoveSetParametersEntry(*System, UE::Niagara::AssetOperations::Private::MakeScriptCallHandle(*System, *Module), NativeTarget, Reason))
	{
		return RaiseError<FNiagaraApiModule>(FString::Printf(TEXT("Cannot remove an entry from '%s' in %s:\n%s"), *Module->GetFunctionName(), *DescribeStack(Stack, Resolved.Handle), *Reason.ToString()));
	}
	if (!UE::Niagara::AssetOperations::RemoveSetParametersEntry(*System, UE::Niagara::AssetOperations::Private::MakeScriptCallHandle(*System, *Module), NativeTarget, bShouldTransact))
	{
		return RaiseError<FNiagaraApiModule>(FString::Printf(TEXT("Cannot remove an entry from '%s' in %s."), *Module->GetFunctionName(), *DescribeStack(Stack, Resolved.Handle)));
	}
	System->RequestCompile(false);
	return ReadModule(Resolved, *Module);
}

void UNiagaraEditApiStacks::SetModuleEnabled(UNiagaraSystem* System, const FNiagaraStackHandle& Stack, const FNiagaraApiModuleId& ModuleId, bool bEnabled, bool bShouldTransact)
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
	UE::Niagara::AssetOperations::SetModuleEnabled(*System, UE::Niagara::AssetOperations::Private::MakeScriptCallHandle(*System, *Module), bEnabled, bShouldTransact);
	System->RequestCompile(false);
}

void UNiagaraEditApiStacks::RemoveModule(UNiagaraSystem* System, const FNiagaraStackHandle& Stack, const FNiagaraApiModuleId& ModuleId, bool bShouldTransact)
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
		RaiseError<void>(FString::Printf(TEXT("Module '%s' in %s comes from the emitter's parent, so only the parent can remove it; disable it with set_module_enabled instead."), *Module->GetFunctionName(), *DescribeStack(Stack, Resolved.Handle)));
		return;
	}
	if (!UE::Niagara::AssetOperations::RemoveModule(*System, UE::Niagara::AssetOperations::Private::MakeScriptCallHandle(*System, *Module), bShouldTransact))
	{
		RaiseError<void>(FString::Printf(TEXT("Cannot remove module '%s' from %s."), *Module->GetFunctionName(), *DescribeStack(Stack, Resolved.Handle)));
		return;
	}
	System->RequestCompile(false);
}

