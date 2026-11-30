// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetOperations/NiagaraModuleAssetOperations.h"

#include "NiagaraCommon.h"
#include "NiagaraConstants.h"
#include "NiagaraDataInterface.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeAssignment.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeInput.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraScratchPadContainer.h"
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

FOnParameterUsersRemoved& OnParameterUsersRemoved()
{
	static FOnParameterUsersRemoved Delegate;
	return Delegate;
}

namespace ModuleAssetOperationsPrivate
{
	UNiagaraGraph* GetEmitterGraph(const FNiagaraEmitterHandle& Handle)
	{
		const FVersionedNiagaraEmitterData* EmitterData = Handle.GetEmitterData();
		const UNiagaraScriptSource* Source = EmitterData != nullptr ? Cast<UNiagaraScriptSource>(EmitterData->GraphSource) : nullptr;
		return Source != nullptr ? Source->NodeGraph : nullptr;
	}

	// Parameters a user created, or a binding names, leave empty reference collections behind, so only real references count.
	bool IsReferencedByGraph(const UNiagaraGraph* Graph, const FNiagaraVariable& Parameter)
	{
		const FNiagaraGraphParameterReferenceCollection* References = Graph != nullptr ? Graph->GetParameterReferenceMap().Find(Parameter) : nullptr;
		return References != nullptr && References->ParameterReferences.Num() > 0;
	}

	/** The parameters RemoveUnreferencedParameterUsers would clear, with stack context ones in the namespace they run in. */
	TArray<FNiagaraVariable> FindUnreferencedParameters(const UNiagaraSystem& System, FGuid EmitterHandleId, TConstArrayView<FNiagaraVariable> Parameters, TOptional<FName> StackContextNamespace)
	{
		const FNiagaraEmitterHandle* OwningHandle = EmitterHandleId.IsValid() ? System.GetEmitterHandles().FindByPredicate([&EmitterHandleId](const FNiagaraEmitterHandle& Handle) { return Handle.GetId() == EmitterHandleId; }) : nullptr;
		TArray<const UNiagaraGraph*> AllGraphs;
		if (const UNiagaraScriptSource* SystemSource = System.GetSystemSpawnScript() != nullptr ? Cast<UNiagaraScriptSource>(System.GetSystemSpawnScript()->GetLatestSource()) : nullptr)
		{
			AllGraphs.Add(SystemSource->NodeGraph);
		}
		for (const FNiagaraEmitterHandle& Handle : System.GetEmitterHandles())
		{
			if (const UNiagaraGraph* Graph = GetEmitterGraph(Handle))
			{
				AllGraphs.Add(Graph);
			}
		}

		TArray<FNiagaraVariable> Unreferenced;
		for (const FNiagaraVariable& Authored : Parameters)
		{
			FNiagaraVariable Parameter = Authored;
			if (StackContextNamespace.IsSet())
			{
				Parameter.ReplaceRootNamespace(FNiagaraConstants::StackContextNamespaceString, StackContextNamespace->ToString());
			}
			if (Parameter.IsInNameSpace(FNiagaraConstants::EmitterNamespaceString) || Parameter.IsInNameSpace(FNiagaraConstants::ParticleAttributeNamespaceString))
			{
				const UNiagaraGraph* Graph = OwningHandle != nullptr ? GetEmitterGraph(*OwningHandle) : nullptr;
				if (Graph != nullptr && !IsReferencedByGraph(Graph, Parameter) && !IsReferencedByGraph(Graph, Authored))
				{
					Unreferenced.AddUnique(Parameter);
				}
			}
			else if (Parameter.IsInNameSpace(FNiagaraConstants::UserNamespaceString) || Parameter.IsInNameSpace(FNiagaraConstants::SystemNamespaceString))
			{
				if (!AllGraphs.ContainsByPredicate([&Parameter](const UNiagaraGraph* Graph) { return IsReferencedByGraph(Graph, Parameter); }))
				{
					Unreferenced.AddUnique(Parameter);
				}
			}
		}
		return Unreferenced;
	}

	/** Clears Unreferenced, as FindUnreferencedParameters returns them; running instances are left for the caller to reset. */
	void RemoveParameterUsers(UNiagaraSystem& System, FGuid EmitterHandleId, const TArray<FNiagaraVariable>& Unreferenced)
	{
		if (Unreferenced.IsEmpty())
		{
			return;
		}
		const FNiagaraEmitterHandle* OwningHandle = EmitterHandleId.IsValid() ? System.GetEmitterHandles().FindByPredicate([&EmitterHandleId](const FNiagaraEmitterHandle& Handle) { return Handle.GetId() == EmitterHandleId; }) : nullptr;
		for (const FNiagaraVariable& Parameter : Unreferenced)
		{
			if (Parameter.IsInNameSpace(FNiagaraConstants::UserNamespaceString) || Parameter.IsInNameSpace(FNiagaraConstants::SystemNamespaceString))
			{
				// HandleVariableRemoved removes an exposed User parameter without recording the system for undo.
				System.Modify();
				System.HandleVariableRemoved(Parameter, false);
			}
			else if (OwningHandle != nullptr)
			{
				const FVersionedNiagaraEmitter Emitter = OwningHandle->GetInstance();
				Emitter.Emitter->HandleVariableRemoved(Parameter, false, Emitter.Version);
			}
		}
		OnParameterUsersRemoved().Broadcast(System, EmitterHandleId, Unreferenced);
	}

	/** The compiled copies of removed data interfaces are refreshed, as the system view model does for an open editor. */
	void CompleteRemovedDataInterfaces(UNiagaraSystem& System, TConstArrayView<UObject*> RemovedDataInterfaces)
	{
		for (UObject* Object : RemovedDataInterfaces)
		{
			UNiagaraDataInterface* DataInterface = CastChecked<UNiagaraDataInterface>(Object);
			if (UNiagaraDataInterface* Compiled = FNiagaraEditorUtilities::GetResolvedRuntimeInstanceForEditorDataInterfaceInstance(System, *DataInterface))
			{
				Compiled->Modify(false);
				DataInterface->CopyTo(Compiled);
			}
			else if (System.GetExposedParameters().FindVariableFromDataInterface(DataInterface) != nullptr)
			{
				System.GetExposedParameters().OnInterfaceChange();
			}
		}
		if (!RemovedDataInterfaces.IsEmpty())
		{
			System.OnCompiledDataInterfaceChanged();
		}
	}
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
	// Read while the module is still in its stack, whose output node gives the namespace its stack context targets run in.
	const UNiagaraNodeAssignment* Assignment = Cast<UNiagaraNodeAssignment>(&ModuleNode);
	const TArray<FNiagaraVariable> AssignmentTargets = Assignment != nullptr ? Assignment->GetAssignmentTargets() : TArray<FNiagaraVariable>();
	const TOptional<FName> StackContextNamespace = Assignment != nullptr ? FNiagaraStackGraphUtilities::GetNamespaceForOutputNode(FNiagaraStackGraphUtilities::GetEmitterOutputNodeForStackNode(ModuleNode)) : TOptional<FName>();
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
	ModuleAssetOperationsPrivate::RemoveParameterUsers(OwningSystem, OwningEmitterId, ModuleAssetOperationsPrivate::FindUnreferencedParameters(OwningSystem, OwningEmitterId, AssignmentTargets, StackContextNamespace));
	ModuleAssetOperationsPrivate::CompleteRemovedDataInterfaces(OwningSystem, RemovedDataInterfaces);
	OnModuleRemoved().Broadcast(OwningSystem, ModuleNode, RemovedDataInterfaces);
	FNiagaraSystemUpdateContext UpdateContext(&OwningSystem, true);
	return true;
}

bool RemoveUnreferencedParameterUsers(UNiagaraSystem& System, FGuid EmitterHandleId, TConstArrayView<FNiagaraVariable> Parameters, TOptional<FName> StackContextNamespace, bool bShouldTransact)
{
	const TArray<FNiagaraVariable> Unreferenced = ModuleAssetOperationsPrivate::FindUnreferencedParameters(System, EmitterHandleId, Parameters, StackContextNamespace);
	if (Unreferenced.IsEmpty())
	{
		return false;
	}
	const FScopedTransaction Transaction(LOCTEXT("RemoveUnreferencedParameterUsers", "Remove parameter users"), bShouldTransact);
	ModuleAssetOperationsPrivate::RemoveParameterUsers(System, EmitterHandleId, Unreferenced);
	FNiagaraSystemUpdateContext UpdateContext(&System, true);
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

bool FindStackEmitterHandleId(const UNiagaraSystem& System, const UNiagaraNode& Node, FGuid& OutEmitterHandleId)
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

bool CanAddModule(UNiagaraSystem& System, FGuid EmitterHandleId, ENiagaraScriptUsage Usage, FGuid UsageId, const UNiagaraScript& ModuleScript, int32 Index, FText& OutReason, const FGuid& Version)
{
	const FText UsageName = StaticEnum<ENiagaraScriptUsage>()->GetDisplayNameTextByValue(static_cast<int64>(Usage));
	if (ModuleScript.GetUsage() != ENiagaraScriptUsage::Module)
	{
		OutReason = FText::Format(LOCTEXT("NotModuleScript", "'{0}' is not a module script."), FText::FromString(ModuleScript.GetPathName()));
		return false;
	}
	const FNiagaraEmitterHandle* Handle = EmitterHandleId.IsValid() ? System.GetEmitterHandles().FindByPredicate([&EmitterHandleId](const FNiagaraEmitterHandle& Candidate) { return Candidate.GetId() == EmitterHandleId; }) : nullptr;
	const FVersionedNiagaraEmitterData* EmitterData = Handle != nullptr && Handle->GetEmitterMode() == ENiagaraEmitterMode::Standard ? Handle->GetEmitterData() : nullptr;
	const bool bIsSystemScratchPad = ModuleScript.GetOuter() == &System && System.ScratchPadScripts.Contains(&ModuleScript);
	// An emitter without a parent owns the scratch pads its former parent left in ParentScratchPads, as the merge counts them.
	const bool bIsEmitterScratchPad = EmitterData != nullptr && ((EmitterData->ScratchPads != nullptr && EmitterData->ScratchPads->Scripts.Contains(&ModuleScript))
		|| (EmitterData->GetParent().Emitter == nullptr && EmitterData->ParentScratchPads != nullptr && EmitterData->ParentScratchPads->Scripts.Contains(&ModuleScript)));
	// A scratch pad of another system or emitter would be called from a stack whose owner does not own it.
	if (!ModuleScript.IsAsset() && !bIsSystemScratchPad && !bIsEmitterScratchPad)
	{
		OutReason = FText::Format(LOCTEXT("ModuleNotOwned", "'{0}' is neither a module asset nor one of the scratch pads of '{1}' or of the target emitter; make it a scratch pad of this system, or a module asset to share it between systems."), FText::FromString(ModuleScript.GetPathName()), FText::FromString(System.GetPathName()));
		return false;
	}
	if (Version.IsValid() && (!ModuleScript.IsVersioningEnabled() || ModuleScript.GetScriptData(Version) == nullptr))
	{
		const FString Versions = FString::JoinBy(ModuleScript.GetAllAvailableVersions(), TEXT(", "), [](const FNiagaraAssetVersion& Available) { return FString::Printf(TEXT("%d.%d"), Available.MajorVersion, Available.MinorVersion); });
		OutReason = ModuleScript.IsVersioningEnabled()
			? FText::Format(LOCTEXT("UnknownVersion", "'{0}' has no version {1}; it has {2}. Leave the version empty for the exposed one."), FText::FromString(ModuleScript.GetName()), FText::FromString(Version.ToString(EGuidFormats::DigitsWithHyphens)), FText::FromString(Versions))
			: FText::Format(LOCTEXT("NotVersioned", "'{0}' is not versioned, so it takes no version; leave the version empty."), FText::FromString(ModuleScript.GetName()));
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
	const FVersionedNiagaraScriptData* ModuleData = ModuleScript.GetScriptData(Version.IsValid() ? Version : ModuleScript.GetExposedVersion().VersionGuid);
	const int32 ModuleUsageBitmask = ModuleData != nullptr ? ModuleData->ModuleUsageBitmask : 0;
	if (!UNiagaraScript::IsSupportedUsageContextForBitmask(ModuleUsageBitmask, Usage))
	{
		const FString Supported = FString::JoinBy(UNiagaraScript::GetSupportedUsageContextsForBitmask(ModuleUsageBitmask, true), TEXT(", "), [](ENiagaraScriptUsage SupportedUsage) { return StaticEnum<ENiagaraScriptUsage>()->GetDisplayNameTextByValue(static_cast<int64>(SupportedUsage)).ToString(); });
		OutReason = FText::Format(LOCTEXT("UnsupportedStack", "'{0}' cannot be added to the {1} stack; it supports {2}."), FText::FromString(ModuleScript.GetName()), UsageName, Supported.IsEmpty() ? LOCTEXT("NoStacks", "no stacks") : FText::FromString(Supported));
		return false;
	}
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

UNiagaraNodeFunctionCall* AddModule(UNiagaraSystem& System, FGuid EmitterHandleId, ENiagaraScriptUsage Usage, FGuid UsageId, UNiagaraScript& ModuleScript, int32 Index, const FAddModuleOptions& Options, bool bShouldTransact)
{
	FText Reason;
	if (!CanAddModule(System, EmitterHandleId, Usage, UsageId, ModuleScript, Index, Reason, Options.Version))
	{
		return nullptr;
	}
	UNiagaraNodeOutput* OutputNode = FindStackOutputNode(System, EmitterHandleId, Usage, UsageId);

	const FScopedTransaction Transaction(LOCTEXT("AddModule", "Add module"), bShouldTransact);
	System.Modify();
	FNiagaraStackGraphUtilities::FAddScriptModuleToStackArgs Args(&ModuleScript, *OutputNode);
	Args.TargetIndex = Index;
	Args.bFixupTargetIndex = Options.bFixupIndexForDependencies;
	Args.VersionGuid = Options.Version;
	UNiagaraNodeFunctionCall* ModuleNode = FNiagaraStackGraphUtilities::AddScriptModuleToStack(Args);
	if (Options.InitializeInputs)
	{
		Options.InitializeInputs(*ModuleNode);
	}
	UNiagaraGraph* Graph = OutputNode->GetNiagaraGraph();
	FNiagaraStackGraphUtilities::RelayoutGraph(*Graph);
	Graph->NotifyGraphNeedsRecompile();
	if (Options.bRequestCompile)
	{
		System.RequestCompile(false);
	}
	OnModuleAdded().Broadcast(System, *ModuleNode);
	return ModuleNode;
}

}

#undef LOCTEXT_NAMESPACE
