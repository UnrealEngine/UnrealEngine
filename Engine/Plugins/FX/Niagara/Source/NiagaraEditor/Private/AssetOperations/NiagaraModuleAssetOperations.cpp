// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetOperations/NiagaraModuleAssetOperations.h"

#include "NiagaraDataInterface.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeInput.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraScript.h"
#include "NiagaraScriptMergeManager.h"
#include "NiagaraScriptSource.h"
#include "NiagaraSystem.h"
#include "ScopedTransaction.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

#define LOCTEXT_NAMESPACE "NiagaraModuleAssetOperations"

namespace UE::Niagara::AssetOperations
{

FOnModuleEnabledChanged& OnModuleEnabledChanged()
{
	static FOnModuleEnabledChanged Delegate;
	return Delegate;
}

FOnModuleRemoved& OnModuleRemoved()
{
	static FOnModuleRemoved Delegate;
	return Delegate;
}

FOnModuleAdded& OnModuleAdded()
{
	static FOnModuleAdded Delegate;
	return Delegate;
}

bool CanMoveAndDeleteModule(const UNiagaraNodeFunctionCall& ModuleNode, const UNiagaraNodeOutput& OutputNode,
	FVersionedNiagaraEmitter BaseEmitter)
{
	if (BaseEmitter.Emitter == nullptr)
	{
		return true;
	}

	TSharedRef<FNiagaraScriptMergeManager> MergeManager = FNiagaraScriptMergeManager::Get();
	const bool bHasBaseModule = MergeManager->IsMergeableScriptUsage(OutputNode.GetUsage())
		&& MergeManager->HasBaseModule(BaseEmitter, OutputNode.GetUsage(), OutputNode.GetUsageId(), ModuleNode.NodeGuid);
	return bHasBaseModule == false;
}

void SetModuleEnabled(UNiagaraNodeFunctionCall& ModuleNode, bool bEnabled, bool bShouldTransact)
{
	const FScopedTransaction Transaction(LOCTEXT("EnableDisableModule", "Enable/Disable Module"), bShouldTransact);
	FNiagaraStackGraphUtilities::SetModuleIsEnabled(ModuleNode, bEnabled);
	OnModuleEnabledChanged().Broadcast(ModuleNode);
}

bool RemoveModule(UNiagaraSystem& OwningSystem, FGuid OwningEmitterId, UNiagaraNodeFunctionCall& ModuleNode,
	bool bShouldTransact)
{
	const FScopedTransaction Transaction(LOCTEXT("RemoveModule", "Delete modules"), bShouldTransact);
	TArray<TWeakObjectPtr<UNiagaraNodeInput>> RemovedNodes;
	if (FNiagaraStackGraphUtilities::RemoveModuleFromStack(OwningSystem, OwningEmitterId, ModuleNode, RemovedNodes) == false)
	{
		return false;
	}

	UNiagaraGraph* Graph = ModuleNode.GetNiagaraGraph();
	Graph->NotifyGraphNeedsRecompile();
	FNiagaraStackGraphUtilities::RelayoutGraph(*ModuleNode.GetGraph());
	TArray<UObject*> RemovedDataInterfaces;
	for (TWeakObjectPtr<UNiagaraNodeInput> InputNode : RemovedNodes)
	{
		if (InputNode != nullptr && InputNode->Usage == ENiagaraInputNodeUsage::Parameter && InputNode->GetDataInterface() != nullptr)
		{
			RemovedDataInterfaces.Add(InputNode->GetDataInterface());
		}
	}
	OnModuleRemoved().Broadcast(OwningSystem, ModuleNode, RemovedDataInterfaces);
	return true;
}

UNiagaraNodeOutput* FindStackOutputNode(UNiagaraSystem& System, FGuid EmitterHandleId, ENiagaraScriptUsage Usage, FGuid UsageId)
{
	if (EmitterHandleId.IsValid())
	{
		const FNiagaraEmitterHandle* Handle = System.GetEmitterHandles().FindByPredicate([&EmitterHandleId](const FNiagaraEmitterHandle& Candidate) { return Candidate.GetId() == EmitterHandleId; });
		if (Handle == nullptr || Handle->GetEmitterMode() == ENiagaraEmitterMode::Stateless || Handle->GetEmitterData() == nullptr)
		{
			return nullptr;
		}
	}
	UNiagaraScript* StackScript = FNiagaraEditorUtilities::GetScriptFromSystem(System, EmitterHandleId, Usage, UsageId);
	return StackScript != nullptr ? FNiagaraEditorUtilities::GetScriptOutputNode(*StackScript) : nullptr;
}

bool FindStackEmitterHandleId(const UNiagaraSystem& System, const UNiagaraNodeFunctionCall& Node, FGuid& OutEmitterHandleId)
{
	const UNiagaraGraph* Graph = Node.GetNiagaraGraph();
	const UNiagaraScriptSource* SystemSource = System.GetSystemSpawnScript() != nullptr ? Cast<UNiagaraScriptSource>(System.GetSystemSpawnScript()->GetLatestSource()) : nullptr;
	if (SystemSource != nullptr && SystemSource->NodeGraph == Graph)
	{
		OutEmitterHandleId = FGuid();
		return true;
	}
	for (const FNiagaraEmitterHandle& Handle : System.GetEmitterHandles())
	{
		const FVersionedNiagaraEmitterData* EmitterData = Handle.GetEmitterData();
		const UNiagaraScriptSource* EmitterSource = EmitterData != nullptr ? Cast<UNiagaraScriptSource>(EmitterData->GraphSource) : nullptr;
		if (EmitterSource != nullptr && EmitterSource->NodeGraph == Graph)
		{
			OutEmitterHandleId = Handle.GetId();
			return true;
		}
	}
	return false;
}

bool CanAddModule(UNiagaraSystem& System, FGuid EmitterHandleId, ENiagaraScriptUsage Usage, FGuid UsageId, const UNiagaraScript& ModuleScript, int32 Index, FText& OutReason)
{
	const FText UsageName = StaticEnum<ENiagaraScriptUsage>()->GetDisplayNameTextByValue(static_cast<int64>(Usage));
	if (ModuleScript.GetUsage() != ENiagaraScriptUsage::Module)
	{
		OutReason = FText::Format(LOCTEXT("NotModuleScript", "'{0}' is not a module script."), FText::FromString(ModuleScript.GetPathName()));
		return false;
	}
	// A scratch pad of another system or of an emitter would be called from a system that does not own it.
	if (!ModuleScript.IsAsset() && !(ModuleScript.GetOuter() == &System && System.ScratchPadScripts.Contains(&ModuleScript)))
	{
		OutReason = FText::Format(LOCTEXT("ModuleNotOwned", "'{0}' is neither a module asset nor one of the scratch pads of '{1}'; make it a scratch pad of this system, or a module asset to share it between systems."), FText::FromString(ModuleScript.GetPathName()), FText::FromString(System.GetPathName()));
		return false;
	}
	const bool bSystemUsage = Usage == ENiagaraScriptUsage::SystemSpawnScript || Usage == ENiagaraScriptUsage::SystemUpdateScript;
	if (bSystemUsage == EmitterHandleId.IsValid())
	{
		OutReason = bSystemUsage
			? FText::Format(LOCTEXT("SystemStackWithEmitter", "{0} is a stack of the system itself, which takes no emitter handle."), UsageName)
			: FText::Format(LOCTEXT("EmitterStackWithoutEmitter", "{0} is a stack of an emitter, which needs the emitter's handle."), UsageName);
		return false;
	}
	const FVersionedNiagaraScriptData* ModuleData = ModuleScript.GetScriptData(ModuleScript.GetExposedVersion().VersionGuid);
	const int32 ModuleUsageBitmask = ModuleData != nullptr ? ModuleData->ModuleUsageBitmask : 0;
	if (!UNiagaraScript::IsSupportedUsageContextForBitmask(ModuleUsageBitmask, Usage))
	{
		const FString Supported = FString::JoinBy(UNiagaraScript::GetSupportedUsageContextsForBitmask(ModuleUsageBitmask, true), TEXT(", "), [](ENiagaraScriptUsage SupportedUsage) { return StaticEnum<ENiagaraScriptUsage>()->GetDisplayNameTextByValue(static_cast<int64>(SupportedUsage)).ToString(); });
		OutReason = FText::Format(LOCTEXT("UnsupportedStack", "'{0}' cannot be added to the {1} stack; it supports {2}."), FText::FromString(ModuleScript.GetName()), UsageName, Supported.IsEmpty() ? LOCTEXT("NoStacks", "no stacks") : FText::FromString(Supported));
		return false;
	}
	const FNiagaraEmitterHandle* Handle = EmitterHandleId.IsValid() ? System.GetEmitterHandles().FindByPredicate([&EmitterHandleId](const FNiagaraEmitterHandle& Candidate) { return Candidate.GetId() == EmitterHandleId; }) : nullptr;
	if (Handle != nullptr && Handle->GetEmitterMode() == ENiagaraEmitterMode::Stateless)
	{
		OutReason = FText::Format(LOCTEXT("LightweightEmitter", "Emitter '{0}' is lightweight; lightweight emitters have no module stacks."), FText::FromName(Handle->GetName()));
		return false;
	}
	UNiagaraNodeOutput* OutputNode = FindStackOutputNode(System, EmitterHandleId, Usage, UsageId);
	if (OutputNode == nullptr)
	{
		OutReason = FText::Format(LOCTEXT("NoStack", "'{0}' has no {1} stack for emitter handle {2} and usage id {3}."), FText::FromString(System.GetPathName()), UsageName, FText::FromString(EmitterHandleId.ToString(EGuidFormats::DigitsWithHyphens)), FText::FromString(UsageId.ToString(EGuidFormats::DigitsWithHyphens)));
		return false;
	}
	// A stack graph is at least its input and output groups, which inserting a module asserts on.
	TArray<FNiagaraStackGraphUtilities::FStackNodeGroup> StackNodeGroups;
	FNiagaraStackGraphUtilities::GetStackNodeGroups(*OutputNode, StackNodeGroups);
	if (StackNodeGroups.Num() < 2)
	{
		OutReason = FText::Format(LOCTEXT("MalformedStack", "The {0} stack's graph is malformed, so it cannot take a module; open it in the system editor to repair it."), UsageName);
		return false;
	}
	TArray<UNiagaraNodeFunctionCall*> Modules;
	FNiagaraStackGraphUtilities::GetOrderedModuleNodes(*OutputNode, Modules);
	if (Index < INDEX_NONE || Index > Modules.Num())
	{
		OutReason = FText::Format(LOCTEXT("IndexOutsideStack", "Index {0} is outside the stack, which has {1} modules; use 0 to {1}, or -1 to append."), FText::AsNumber(Index), FText::AsNumber(Modules.Num()));
		return false;
	}
	return true;
}

UNiagaraNodeFunctionCall* AddModule(UNiagaraSystem& System, FGuid EmitterHandleId, ENiagaraScriptUsage Usage, FGuid UsageId, UNiagaraScript& ModuleScript, int32 Index, bool bShouldTransact)
{
	FText Reason;
	if (!CanAddModule(System, EmitterHandleId, Usage, UsageId, ModuleScript, Index, Reason))
	{
		return nullptr;
	}
	UNiagaraNodeOutput* OutputNode = FindStackOutputNode(System, EmitterHandleId, Usage, UsageId);

	const FScopedTransaction Transaction(LOCTEXT("AddModule", "Add module"), bShouldTransact);
	System.Modify();
	UNiagaraNodeFunctionCall* ModuleNode = FNiagaraStackGraphUtilities::AddScriptModuleToStack(&ModuleScript, *OutputNode, Index);
	UNiagaraGraph* Graph = OutputNode->GetNiagaraGraph();
	FNiagaraStackGraphUtilities::RelayoutGraph(*Graph);
	Graph->NotifyGraphNeedsRecompile();
	System.RequestCompile(false);
	OnModuleAdded().Broadcast(System, *ModuleNode);
	return ModuleNode;
}

}

#undef LOCTEXT_NAMESPACE
