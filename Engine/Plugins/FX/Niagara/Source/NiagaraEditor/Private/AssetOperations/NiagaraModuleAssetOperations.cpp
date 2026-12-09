// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetOperations/NiagaraModuleAssetOperations.h"

#include "AssetOperations/NiagaraDataInterfaceAssetOperations.h"
#include "AssetOperations/NiagaraScriptAssetOperationsInternal.h"
#include "EdGraphSchema_Niagara.h"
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
#include "NiagaraNodeParameterMapSet.h"
#include "NiagaraScratchPadContainer.h"
#include "NiagaraScript.h"
#include "NiagaraScriptMergeManager.h"
#include "NiagaraScriptSource.h"
#include "NiagaraSimulationStageBase.h"
#include "NiagaraSystem.h"
#include "ScopedTransaction.h"
#include "ViewModels/Stack/NiagaraParameterHandle.h"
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

FOnSetParametersEntryAdded& OnSetParametersEntryAdded()
{
	static FOnSetParametersEntryAdded Delegate;
	return Delegate;
}

FOnParameterUsersRemoved& OnParameterUsersRemoved()
{
	static FOnParameterUsersRemoved Delegate;
	return Delegate;
}

namespace ModuleAssetOperationsPrivate
{
	/** Whether a call added to the stack OutputNode ends can take NodeId, which no node of its graph may have already. */
	bool CanUseNodeId(const UNiagaraNodeOutput& OutputNode, const FGuid& NodeId, FText& OutReason)
	{
		const UNiagaraGraph* Graph = OutputNode.GetNiagaraGraph();
		if (NodeId.IsValid() && Graph != nullptr && Graph->Nodes.ContainsByPredicate([&NodeId](const UEdGraphNode* Node) { return Node != nullptr && Node->NodeGuid == NodeId; }))
		{
			OutReason = FText::Format(LOCTEXT("NodeIdTaken", "The node id {0} is already used in the stack's graph."), FText::FromString(NodeId.ToString(EGuidFormats::DigitsWithHyphens)));
			return false;
		}
		return true;
	}

	/** Names a call the stack just added and gives it its id, before its inputs are set up, as the stack keys them by both. */
	void ApplyCallIdentity(UNiagaraNodeFunctionCall& ModuleNode, const FString& CallName, const FGuid& NodeId)
	{
		if (!CallName.IsEmpty() && ModuleNode.GetFunctionName() != CallName)
		{
			ModuleNode.Modify();
			ModuleNode.SuggestName(CallName, true);
		}
		if (NodeId.IsValid())
		{
			ModuleNode.Modify();
			ModuleNode.NodeGuid = NodeId;
			// The graph's cached traversal finds a call's inputs by node id, so it must be rebuilt for the new one.
			ModuleNode.MarkNodeRequiresSynchronization(TEXT("AddModule set the node id"), true);
		}
	}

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
	void RemoveParameterUsers(UNiagaraSystem& System, const FNiagaraEmitterHandle& EmitterHandle, const TArray<FNiagaraVariable>& Unreferenced)
	{
		if (Unreferenced.IsEmpty())
		{
			return;
		}
		const FGuid EmitterHandleId = EmitterHandle.GetId();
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
		OnParameterUsersRemoved().Broadcast(System, EmitterHandle, Unreferenced);
	}

	/** Whether the stack exists, is well formed and has a place for a module at Index. */
	bool CanStackTakeModuleAt(UNiagaraSystem& System, const FNiagaraEmitterHandle& EmitterHandle, ENiagaraScriptUsage Usage, FGuid UsageId, int32 Index, FText& OutReason)
	{
		const FText UsageName = StaticEnum<ENiagaraScriptUsage>()->GetDisplayNameTextByValue(static_cast<int64>(Usage));
		const FGuid EmitterHandleId = EmitterHandle.GetId();
		const FNiagaraEmitterHandle* Handle = EmitterHandleId.IsValid() ? System.GetEmitterHandles().FindByPredicate([&EmitterHandleId](const FNiagaraEmitterHandle& Candidate) { return Candidate.GetId() == EmitterHandleId; }) : nullptr;
		if (Handle != nullptr && Handle->GetEmitterMode() == ENiagaraEmitterMode::Stateless)
		{
			OutReason = FText::Format(LOCTEXT("LightweightEmitter", "Emitter '{0}' is lightweight; lightweight emitters have no module stacks."), FText::FromName(Handle->GetName()));
			return false;
		}
		UNiagaraNodeOutput* OutputNode = FindStackOutputNode(System, EmitterHandle, Usage, UsageId);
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

	/**
	 * The targets a Set Parameters module is made with and the pin default it holds for each value. A data interface has no pin default; it is
	 * applied to the placed module by ApplySetParametersDataInterfaces.
	 */
	bool ResolveSetParametersEntries(TConstArrayView<FSetParametersEntry> Entries, TArray<FNiagaraVariable>& OutTargets, TArray<FString>& OutDefaults, FText& OutReason)
	{
		const UEdGraphSchema_Niagara* Schema = GetDefault<UEdGraphSchema_Niagara>();
		TSet<FName> Names;
		for (const FSetParametersEntry& Entry : Entries)
		{
			const FName Name = Entry.Target.GetName();
			const FNiagaraTypeDefinition& Type = Entry.Target.GetType();
			const FText NameText = FText::FromName(Name);
			const FString NameString = Name.ToString();
			if (Name.IsNone() || !NameString.Contains(TEXT(".")) || NameString.StartsWith(TEXT(".")) || NameString.EndsWith(TEXT(".")) || NameString.Contains(TEXT("..")))
			{
				OutReason = FText::Format(LOCTEXT("SetParametersTargetName", "'{0}' is not a parameter a module can write; name it with its namespace, as in Particles.Color."), NameText);
				return false;
			}
			if (!Type.IsValid() || Type == FNiagaraTypeDefinition::GetGenericNumericDef() || Type == FNiagaraTypeDefinition::GetParameterMapDef())
			{
				OutReason = FText::Format(LOCTEXT("SetParametersTargetType", "'{0}' needs a concrete type to be written."), NameText);
				return false;
			}
			bool bIsDuplicate = false;
			Names.Add(Name, &bIsDuplicate);
			if (bIsDuplicate)
			{
				OutReason = FText::Format(LOCTEXT("SetParametersDuplicateTarget", "'{0}' is written more than once; a Set Parameters module writes each parameter once."), NameText);
				return false;
			}

			OutTargets.Emplace(Type, Name);
			FString& Default = OutDefaults.AddDefaulted_GetRef();
			if (!Entry.Value.IsValid())
			{
				Default = FNiagaraConstants::GetAttributeDefaultValue(Entry.Target);
				continue;
			}
			if (Entry.Value.GetMode() == ENiagaraVariantMode::Object)
			{
				OutReason = FText::Format(LOCTEXT("SetParametersObjectValue", "'{0}' is given an object value, which a Set Parameters module cannot be added with yet; leave its value unset and set it on the module."), NameText);
				return false;
			}
			if (!Entry.Value.IsValidLiteral(Type.RemoveStaticDef()))
			{
				OutReason = FText::Format(LOCTEXT("SetParametersValueType", "The value for '{0}' is not a {1}, the parameter's type."), NameText, Type.GetNameText());
				return false;
			}
			// The pin default of an enum falls back to its first value for one the enum does not declare; a bitflags enum holds any mask.
			const UEnum* Enum = Type.GetEnum();
			if (Enum != nullptr && !Enum->HasAnyEnumFlags(EEnumFlags::Flags) && !Enum->HasMetaData(TEXT("Bitflags")) && !Enum->IsValidEnumValue(Entry.Value.GetBytesValue<int32>(Type.RemoveStaticDef())))
			{
				OutReason = FText::Format(LOCTEXT("SetParametersEnumValue", "The value for '{0}' is not one {1} declares."), NameText, Type.GetNameText());
				return false;
			}
			if (Type.IsDataInterface() || Schema->TryGetPinDefaultValueFromNiagaraVariant(Entry.Target, Entry.Value, Default))
			{
				continue;
			}
			// A type with no pin default form takes its default from an empty pin, so only that value can be held.
			FNiagaraVariable TypeDefault(Type, Name);
			FNiagaraEditorUtilities::ResetVariableToDefaultValue(TypeDefault);
			if (!TypeDefault.IsDataAllocated() || TypeDefault.GetSizeInBytes() != Entry.Value.GetNumBytes() || FMemory::Memcmp(TypeDefault.GetData(), Entry.Value.GetBytes(), Entry.Value.GetNumBytes()) != 0)
			{
				OutReason = FText::Format(LOCTEXT("SetParametersValueUnsupported", "A Set Parameters module cannot be added holding a {1} value other than its default, which '{0}' is given; leave its value unset and set it on the module."), NameText, Type.GetNameText());
				return false;
			}
		}
		return true;
	}

	/** Copies each data interface value into the module's input for its target, which a pin default cannot carry. */
	void ApplySetParametersDataInterfaces(UNiagaraNodeAssignment& Module, TConstArrayView<FSetParametersEntry> Entries)
	{
		for (const FSetParametersEntry& Entry : Entries)
		{
			const UNiagaraDataInterface* Source = Entry.Value.GetMode() == ENiagaraVariantMode::DataInterface ? Entry.Value.GetDataInterface() : nullptr;
			if (Source == nullptr)
			{
				continue;
			}
			// The module's input for a target is the target in its Module namespace, such as Module.Emitter.Grid.
			const FNiagaraParameterHandle InputHandle = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle::CreateModuleParameterHandle(Entry.Target.GetName()), &Module);
			UEdGraphPin& OverridePin = FNiagaraStackGraphUtilities::GetOrCreateStackFunctionInputOverridePin(Module, InputHandle, Entry.Target.GetType(), FGuid(), FGuid());
			// Applying the input defaults may already have given the input a default data interface.
			const UNiagaraNodeInput* ExistingInput = OverridePin.LinkedTo.Num() == 1 ? Cast<UNiagaraNodeInput>(OverridePin.LinkedTo[0]->GetOwningNode()) : nullptr;
			UNiagaraDataInterface* Target = ExistingInput != nullptr ? ExistingInput->GetDataInterface() : nullptr;
			if (Target != nullptr && Target->GetClass() == Source->GetClass())
			{
				Target->Modify();
			}
			else
			{
				FNiagaraStackGraphUtilities::RemoveNodesForStackFunctionInputOverridePin(OverridePin);
				Target = nullptr;
				FNiagaraStackGraphUtilities::SetDataInterfaceValueForFunctionInput(OverridePin, Source->GetClass(), InputHandle.GetParameterHandleString().ToString(), Target);
			}
			if (Target != nullptr)
			{
				Source->CopyTo(Target);
			}
		}
	}

	/** The system's emitter handle the node-based code takes: the invalid one for the system's own stacks. */
	const FNiagaraEmitterHandle& GetEmitterHandle(const UNiagaraSystem& System, const FNiagaraStackHandle& Stack)
	{
		const FNiagaraEmitterHandle* Handle = Private::FindEmitterHandle(System, Stack);
		return Handle != nullptr ? *Handle : FNiagaraEmitterHandle::InvalidHandle;
	}

	FGuid GetUsageId(const FNiagaraStackHandle& Stack)
	{
		return Stack.GetUsageId().Get(FGuid());
	}

	/** Whether the handle names a stack the system can have: one of its own, or one of an emitter it holds. */
	bool IsStackOf(const UNiagaraSystem& System, const FNiagaraStackHandle& Stack)
	{
		return Stack.IsValid() && (Stack.IsSystemStack() || Private::FindEmitterHandle(System, Stack) != nullptr);
	}

	bool IsStackOf(const UNiagaraSystem& System, const FNiagaraStackHandle& Stack, FText& OutReason)
	{
		if (!Stack.IsValid())
		{
			OutReason = LOCTEXT("StackHandleInvalid", "The stack handle is not valid, so it names no stack to add a module to.");
			return false;
		}

		if (!IsStackOf(System, Stack))
		{
			OutReason = FText::Format(LOCTEXT("StackEmitterMissing", "'{0}' does not have the emitter the stack handle names."), FText::FromString(System.GetPathName()));
			return false;
		}

		return true;
	}

	/** Null for a stack the system does not have. */
	UNiagaraNodeOutput* FindStackOutputNode(UNiagaraSystem& System, const FNiagaraStackHandle& Stack)
	{
		return IsStackOf(System, Stack) ? AssetOperations::FindStackOutputNode(System, GetEmitterHandle(System, Stack), Stack.GetUsage(), GetUsageId(Stack)) : nullptr;
	}

	/** A module passes the parameter map on to the next one; a dynamic input returns a value to the input it supplies. */
	bool IsModule(UNiagaraNodeFunctionCall& FunctionCall)
	{
		return FNiagaraStackGraphUtilities::GetParameterMapOutputPin(FunctionCall) != nullptr;
	}

	/** Null for a call the system does not have and for a dynamic input, which is a script call but not a module. */
	UNiagaraNodeFunctionCall* ResolveModule(UNiagaraSystem& System, const FNiagaraScriptCallHandle& Module)
	{
		UNiagaraNodeFunctionCall* FunctionCall = Private::FindScriptCall(System, Module);
		return FunctionCall != nullptr && IsModule(*FunctionCall) ? FunctionCall : nullptr;
	}

	/** The Set Parameters module a handle identifies in the system, or null with OutReason, when given, saying why it identifies none. */
	UNiagaraNodeAssignment* FindSetParametersModule(UNiagaraSystem& System, const FNiagaraScriptCallHandle& Module, FText* OutReason)
	{
		UNiagaraNodeFunctionCall* FunctionCall = ModuleAssetOperationsPrivate::ResolveModule(System, Module);
		if (FunctionCall == nullptr)
		{
			if (OutReason != nullptr)
			{
				*OutReason = FText::Format(LOCTEXT("SetParametersModuleMissing", "'{0}' does not have the module the handle names; it may have been removed or moved to another stack."), FText::FromString(System.GetPathName()));
			}

			return nullptr;
		}

		UNiagaraNodeAssignment* Assignment = Cast<UNiagaraNodeAssignment>(FunctionCall);
		if (Assignment == nullptr && OutReason != nullptr)
		{
			*OutReason = FText::Format(LOCTEXT("NotSetParametersModule", "'{0}' is not a Set Parameters module."), FText::FromString(FunctionCall->GetFunctionName()));
		}

		return Assignment;
	}
}

namespace Private
{
	bool RemoveModule(UNiagaraSystem& OwningSystem, const FNiagaraEmitterHandle& OwningEmitterHandle, UNiagaraNodeFunctionCall& ModuleNode, bool bShouldTransact);
	bool CanAddModule(UNiagaraSystem& System, const FNiagaraEmitterHandle& EmitterHandle, ENiagaraScriptUsage Usage, FGuid UsageId, const UNiagaraScript& ModuleScript, int32 Index, FText& OutReason, const FGuid& Version, const FGuid& NodeId);
	FNiagaraScriptCallHandle AddModule(UNiagaraSystem& System, const FNiagaraEmitterHandle& EmitterHandle, ENiagaraScriptUsage Usage, FGuid UsageId, UNiagaraScript& ModuleScript, int32 Index, const FAddModuleOptions& Options, bool bShouldTransact);
	bool CanAddSetParametersModule(UNiagaraSystem& System, const FNiagaraEmitterHandle& EmitterHandle, ENiagaraScriptUsage Usage, FGuid UsageId, TConstArrayView<FSetParametersEntry> Entries, int32 Index, FText& OutReason, const FGuid& NodeId);
	FNiagaraScriptCallHandle AddSetParametersModule(UNiagaraSystem& System, const FNiagaraEmitterHandle& EmitterHandle, ENiagaraScriptUsage Usage, FGuid UsageId, TConstArrayView<FSetParametersEntry> Entries, int32 Index, const FAddSetParametersModuleOptions& Options, bool bShouldTransact);
	bool CanAddSetParametersEntry(UNiagaraSystem& System, const UNiagaraNodeAssignment& Module, const FSetParametersEntry& Entry, FText& OutReason);
	bool AddSetParametersEntry(UNiagaraSystem& System, UNiagaraNodeAssignment& Module, const FSetParametersEntry& Entry, const FAddSetParametersEntryOptions& Options, bool bShouldTransact);
	bool CanRemoveSetParametersEntry(UNiagaraSystem& System, const UNiagaraNodeAssignment& Module, const FNiagaraVariableBase& Target, FText& OutReason);
	bool RemoveSetParametersEntry(UNiagaraSystem& System, UNiagaraNodeAssignment& Module, const FNiagaraVariableBase& Target, bool bShouldTransact, bool* OutClearedUsers);
}

FNiagaraStackHandle Private::MakeStackHandle(const FNiagaraEmitterHandle& EmitterHandle, ENiagaraScriptUsage Usage, const FGuid& UsageId)
{
	const bool bIsSystemUsage = Usage == ENiagaraScriptUsage::SystemSpawnScript || Usage == ENiagaraScriptUsage::SystemUpdateScript;
	const bool bHasUsageId = Usage == ENiagaraScriptUsage::ParticleEventScript || Usage == ENiagaraScriptUsage::ParticleSimulationStageScript;
	// The factories refuse a missing emitter or id; what they cannot see is one given where the usage takes none.
	if ((bIsSystemUsage && EmitterHandle.GetId().IsValid()) || (!bHasUsageId && UsageId.IsValid()))
	{
		return FNiagaraStackHandle();
	}

	switch (Usage)
	{
	case ENiagaraScriptUsage::SystemSpawnScript:
		return FNiagaraStackHandle::SystemSpawn();
	case ENiagaraScriptUsage::SystemUpdateScript:
		return FNiagaraStackHandle::SystemUpdate();
	case ENiagaraScriptUsage::EmitterSpawnScript:
		return FNiagaraStackHandle::EmitterSpawn(EmitterHandle);
	case ENiagaraScriptUsage::EmitterUpdateScript:
		return FNiagaraStackHandle::EmitterUpdate(EmitterHandle);
	case ENiagaraScriptUsage::ParticleSpawnScript:
	case ENiagaraScriptUsage::ParticleSpawnScriptInterpolated:
		return FNiagaraStackHandle::ParticleSpawn(EmitterHandle);
	case ENiagaraScriptUsage::ParticleUpdateScript:
		return FNiagaraStackHandle::ParticleUpdate(EmitterHandle);
	case ENiagaraScriptUsage::ParticleEventScript:
		return FNiagaraStackHandle::EventHandler(EmitterHandle, UsageId);
	case ENiagaraScriptUsage::ParticleSimulationStageScript:
		return FNiagaraStackHandle::SimulationStage(EmitterHandle, UsageId);
	default:
		return FNiagaraStackHandle();
	}
}

const FNiagaraEmitterHandle* Private::FindEmitterHandle(const UNiagaraSystem& System, const FNiagaraStackHandle& Stack)
{
	const FGuid& EmitterId = FHandleAccess::GetEmitterId(Stack);
	return EmitterId.IsValid() ? System.GetEmitterHandles().FindByPredicate([&EmitterId](const FNiagaraEmitterHandle& Handle) { return Handle.GetId() == EmitterId; }) : nullptr;
}

FNiagaraScriptCallHandle Private::MakeScriptCallHandle(const UNiagaraSystem& System, UNiagaraNodeFunctionCall& FunctionCall)
{
	// A call whose script is missing is still placed, and can be disabled or removed.
	const UNiagaraNodeOutput* OutputNode = FNiagaraStackGraphUtilities::GetEmitterOutputNodeForStackNode(FunctionCall);
	FNiagaraEmitterHandle EmitterHandle;
	if (OutputNode == nullptr || !FindStackEmitterHandle(System, FunctionCall, EmitterHandle))
	{
		return FNiagaraScriptCallHandle();
	}

	const FNiagaraStackHandle Stack = MakeStackHandle(EmitterHandle, OutputNode->GetUsage(), OutputNode->GetUsageId());
	return Stack.IsValid() ? FHandleAccess::MakeScriptCall(Stack, FunctionCall.NodeGuid) : FNiagaraScriptCallHandle();
}

UNiagaraNodeFunctionCall* Private::FindScriptCall(UNiagaraSystem& System, const FNiagaraScriptCallHandle& ScriptCall)
{
	const UNiagaraNodeOutput* OutputNode = ScriptCall.IsValid() ? ModuleAssetOperationsPrivate::FindStackOutputNode(System, ScriptCall.GetStack()) : nullptr;
	const UNiagaraGraph* Graph = OutputNode != nullptr ? OutputNode->GetNiagaraGraph() : nullptr;
	if (Graph == nullptr)
	{
		return nullptr;
	}

	const FGuid& NodeId = FHandleAccess::GetNodeId(ScriptCall);
	for (UEdGraphNode* Node : Graph->Nodes)
	{
		UNiagaraNodeFunctionCall* FunctionCall = Node != nullptr && Node->NodeGuid == NodeId ? Cast<UNiagaraNodeFunctionCall>(Node) : nullptr;
		// The stacks of an emitter share one graph, so finding the id in it does not put the call in this stack.
		if (FunctionCall != nullptr && FNiagaraStackGraphUtilities::GetEmitterOutputNodeForStackNode(*FunctionCall) == OutputNode)
		{
			return FunctionCall;
		}
	}

	return nullptr;
}

TOptional<ENiagaraScriptCallKind> Private::FindScriptCallKind(UNiagaraSystem& System, const FNiagaraScriptCallHandle& ScriptCall)
{
	UNiagaraNodeFunctionCall* FunctionCall = FindScriptCall(System, ScriptCall);
	if (FunctionCall == nullptr)
	{
		return TOptional<ENiagaraScriptCallKind>();
	}

	return ModuleAssetOperationsPrivate::IsModule(*FunctionCall) ? ENiagaraScriptCallKind::Module : ENiagaraScriptCallKind::DynamicInput;
}

TArray<FNiagaraStackHandle> GetSystemStacks(const UNiagaraSystem& System)
{
	TArray<FNiagaraStackHandle> Stacks;
	if (System.GetSystemSpawnScript() != nullptr)
	{
		Stacks.Add(FNiagaraStackHandle::SystemSpawn());
	}

	if (System.GetSystemUpdateScript() != nullptr)
	{
		Stacks.Add(FNiagaraStackHandle::SystemUpdate());
	}

	return Stacks;
}

TArray<FNiagaraStackHandle> GetEmitterStacks(const UNiagaraSystem& System, const FNiagaraEmitterHandle& EmitterHandle)
{
	TArray<FNiagaraStackHandle> Stacks;
	const FGuid EmitterHandleId = EmitterHandle.GetId();
	const FNiagaraEmitterHandle* Handle = EmitterHandleId.IsValid() ? System.GetEmitterHandles().FindByPredicate([&EmitterHandleId](const FNiagaraEmitterHandle& Candidate) { return Candidate.GetId() == EmitterHandleId; }) : nullptr;
	const FVersionedNiagaraEmitterData* EmitterData = Handle != nullptr && Handle->GetEmitterMode() != ENiagaraEmitterMode::Stateless ? Handle->GetEmitterData() : nullptr;
	if (Handle == nullptr || EmitterData == nullptr)
	{
		return Stacks;
	}

	Stacks.Add(FNiagaraStackHandle::EmitterSpawn(*Handle));
	Stacks.Add(FNiagaraStackHandle::EmitterUpdate(*Handle));
	Stacks.Add(FNiagaraStackHandle::ParticleSpawn(*Handle));
	Stacks.Add(FNiagaraStackHandle::ParticleUpdate(*Handle));
	for (const FNiagaraEventScriptProperties& EventHandler : EmitterData->GetEventHandlers())
	{
		if (EventHandler.Script != nullptr && EventHandler.Script->GetUsageId().IsValid())
		{
			Stacks.Add(FNiagaraStackHandle::EventHandler(*Handle, EventHandler.Script->GetUsageId()));
		}
	}

	for (const UNiagaraSimulationStageBase* SimulationStage : EmitterData->GetSimulationStages())
	{
		if (SimulationStage != nullptr && SimulationStage->Script != nullptr && SimulationStage->Script->GetUsageId().IsValid())
		{
			Stacks.Add(FNiagaraStackHandle::SimulationStage(*Handle, SimulationStage->Script->GetUsageId()));
		}
	}

	return Stacks;
}

TArray<FNiagaraScriptCallHandle> GetModules(UNiagaraSystem& System, const FNiagaraStackHandle& Stack)
{
	TArray<FNiagaraScriptCallHandle> Modules;
	UNiagaraNodeOutput* OutputNode = ModuleAssetOperationsPrivate::FindStackOutputNode(System, Stack);
	if (OutputNode == nullptr)
	{
		return Modules;
	}

	TArray<UNiagaraNodeFunctionCall*> ModuleNodes;
	FNiagaraStackGraphUtilities::GetOrderedModuleNodes(*OutputNode, ModuleNodes);
	for (const UNiagaraNodeFunctionCall* ModuleNode : ModuleNodes)
	{
		if (ModuleNode != nullptr)
		{
			Modules.Add(Private::FHandleAccess::MakeScriptCall(Stack, ModuleNode->NodeGuid));
		}
	}

	return Modules;
}

bool CanMoveAndDeleteModule(UNiagaraSystem& System, const FNiagaraScriptCallHandle& Module, FVersionedNiagaraEmitter BaseEmitter)
{
	const UNiagaraNodeFunctionCall* ModuleNode = ModuleAssetOperationsPrivate::ResolveModule(System, Module);
	const UNiagaraNodeOutput* OutputNode = ModuleNode != nullptr ? ModuleAssetOperationsPrivate::FindStackOutputNode(System, Module.GetStack()) : nullptr;
	if (OutputNode == nullptr)
	{
		return false;
	}

	if (BaseEmitter.Emitter == nullptr)
	{
		return true;
	}

	TSharedRef<FNiagaraScriptMergeManager> MergeManager = FNiagaraScriptMergeManager::Get();
	return !MergeManager->IsMergeableScriptUsage(OutputNode->GetUsage()) || !MergeManager->HasBaseModule(BaseEmitter, OutputNode->GetUsage(), OutputNode->GetUsageId(), ModuleNode->NodeGuid);
}

void SetModuleEnabled(UNiagaraSystem& System, const FNiagaraScriptCallHandle& Module, bool bEnabled, bool bShouldTransact)
{
	if (UNiagaraNodeFunctionCall* ModuleNode = ModuleAssetOperationsPrivate::ResolveModule(System, Module))
	{
		const FScopedTransaction Transaction(LOCTEXT("EnableDisableModule", "Enable/Disable Module"), bShouldTransact);
		FNiagaraStackGraphUtilities::SetModuleIsEnabled(*ModuleNode, bEnabled);
		OnModuleEnabledChanged().Broadcast(System, Module);
	}
}

bool RemoveModule(UNiagaraSystem& System, const FNiagaraScriptCallHandle& Module, bool bShouldTransact)
{
	UNiagaraNodeFunctionCall* ModuleNode = ModuleAssetOperationsPrivate::ResolveModule(System, Module);
	if (ModuleNode == nullptr)
	{
		return false;
	}

	const FNiagaraEmitterHandle& EmitterHandle = ModuleAssetOperationsPrivate::GetEmitterHandle(System, Module.GetStack());
	return Private::RemoveModule(System, EmitterHandle, *ModuleNode, bShouldTransact);
}

bool Private::RemoveModule(UNiagaraSystem& OwningSystem, const FNiagaraEmitterHandle& OwningEmitterHandle, UNiagaraNodeFunctionCall& ModuleNode, bool bShouldTransact)
{
	const FScopedTransaction Transaction(LOCTEXT("RemoveModule", "Delete modules"), bShouldTransact);
	// Once removed the call is in no stack, so its handle has to be made first.
	const FNiagaraScriptCallHandle Module = MakeScriptCallHandle(OwningSystem, ModuleNode);
	// Read while the module is still in its stack, whose output node gives the namespace its stack context targets run in.
	const UNiagaraNodeAssignment* Assignment = Cast<UNiagaraNodeAssignment>(&ModuleNode);
	const TArray<FNiagaraVariable> AssignmentTargets = Assignment != nullptr ? Assignment->GetAssignmentTargets() : TArray<FNiagaraVariable>();
	const TOptional<FName> StackContextNamespace = Assignment != nullptr ? FNiagaraStackGraphUtilities::GetNamespaceForOutputNode(FNiagaraStackGraphUtilities::GetEmitterOutputNodeForStackNode(ModuleNode)) : TOptional<FName>();
	TArray<TWeakObjectPtr<UNiagaraNodeInput>> RemovedNodes;
	if (FNiagaraStackGraphUtilities::RemoveModuleFromStack(OwningSystem, OwningEmitterHandle.GetId(), ModuleNode, RemovedNodes) == false)
	{
		return false;
	}

	UNiagaraGraph* Graph = ModuleNode.GetNiagaraGraph();
	Graph->NotifyGraphNeedsRecompile();
	FNiagaraStackGraphUtilities::RelayoutGraph(*ModuleNode.GetGraph());
	TArray<UNiagaraDataInterface*> RemovedDataInterfaces;
	for (TWeakObjectPtr<UNiagaraNodeInput> InputNode : RemovedNodes)
	{
		if (InputNode != nullptr && InputNode->Usage == ENiagaraInputNodeUsage::Parameter && InputNode->GetDataInterface() != nullptr)
		{
			RemovedDataInterfaces.Add(InputNode->GetDataInterface());
		}
	}
	ModuleAssetOperationsPrivate::RemoveParameterUsers(OwningSystem, OwningEmitterHandle, ModuleAssetOperationsPrivate::FindUnreferencedParameters(OwningSystem, OwningEmitterHandle.GetId(), AssignmentTargets, StackContextNamespace));
	PropagateDataObjectChange(OwningSystem, RemovedDataInterfaces);
	OnModuleRemoved().Broadcast(OwningSystem, Module, TArray<UObject*>(RemovedDataInterfaces));
	FNiagaraSystemUpdateContext UpdateContext(&OwningSystem, true);
	return true;
}

bool RemoveUnreferencedParameterUsers(UNiagaraSystem& System, const FNiagaraEmitterHandle& EmitterHandle, TConstArrayView<FNiagaraVariable> Parameters, TOptional<FName> StackContextNamespace, bool bShouldTransact)
{
	const TArray<FNiagaraVariable> Unreferenced = ModuleAssetOperationsPrivate::FindUnreferencedParameters(System, EmitterHandle.GetId(), Parameters, StackContextNamespace);
	if (Unreferenced.IsEmpty())
	{
		return false;
	}
	const FScopedTransaction Transaction(LOCTEXT("RemoveUnreferencedParameterUsers", "Remove parameter users"), bShouldTransact);
	ModuleAssetOperationsPrivate::RemoveParameterUsers(System, EmitterHandle, Unreferenced);
	FNiagaraSystemUpdateContext UpdateContext(&System, true);
	return true;
}

UNiagaraNodeOutput* FindStackOutputNode(UNiagaraSystem& System, const FNiagaraEmitterHandle& EmitterHandle, ENiagaraScriptUsage Usage, FGuid UsageId)
{
	const FGuid EmitterHandleId = EmitterHandle.GetId();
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

bool FindStackEmitterHandle(const UNiagaraSystem& System, const UNiagaraNode& Node, FNiagaraEmitterHandle& OutEmitterHandle)
{
	const UNiagaraGraph* Graph = Node.GetNiagaraGraph();
	const UNiagaraScriptSource* SystemSource = System.GetSystemSpawnScript() != nullptr ? Cast<UNiagaraScriptSource>(System.GetSystemSpawnScript()->GetLatestSource()) : nullptr;
	if (SystemSource != nullptr && SystemSource->NodeGraph == Graph)
	{
		OutEmitterHandle = FNiagaraEmitterHandle();
		return true;
	}
	for (const FNiagaraEmitterHandle& Handle : System.GetEmitterHandles())
	{
		const FVersionedNiagaraEmitterData* EmitterData = Handle.GetEmitterData();
		const UNiagaraScriptSource* EmitterSource = EmitterData != nullptr ? Cast<UNiagaraScriptSource>(EmitterData->GraphSource) : nullptr;
		if (EmitterSource != nullptr && EmitterSource->NodeGraph == Graph)
		{
			OutEmitterHandle = Handle;
			return true;
		}
	}
	return false;
}

bool CanAddModule(UNiagaraSystem& System, const FNiagaraStackHandle& Stack, const UNiagaraScript& ModuleScript, int32 Index, FText& OutReason, const FGuid& Version, const FGuid& NodeId)
{
	return ModuleAssetOperationsPrivate::IsStackOf(System, Stack, OutReason) && Private::CanAddModule(System, ModuleAssetOperationsPrivate::GetEmitterHandle(System, Stack), Stack.GetUsage(), ModuleAssetOperationsPrivate::GetUsageId(Stack), ModuleScript, Index, OutReason, Version, NodeId);
}

FNiagaraScriptCallHandle AddModule(UNiagaraSystem& System, const FNiagaraStackHandle& Stack, UNiagaraScript& ModuleScript, int32 Index, const FAddModuleOptions& Options, bool bShouldTransact)
{
	if (!ModuleAssetOperationsPrivate::IsStackOf(System, Stack))
	{
		return FNiagaraScriptCallHandle();
	}

	return Private::AddModule(System, ModuleAssetOperationsPrivate::GetEmitterHandle(System, Stack), Stack.GetUsage(), ModuleAssetOperationsPrivate::GetUsageId(Stack), ModuleScript, Index, Options, bShouldTransact);
}

bool CanAddSetParametersModule(UNiagaraSystem& System, const FNiagaraStackHandle& Stack, TConstArrayView<FSetParametersEntry> Entries, int32 Index, FText& OutReason, const FGuid& NodeId)
{
	return ModuleAssetOperationsPrivate::IsStackOf(System, Stack, OutReason) && Private::CanAddSetParametersModule(System, ModuleAssetOperationsPrivate::GetEmitterHandle(System, Stack), Stack.GetUsage(), ModuleAssetOperationsPrivate::GetUsageId(Stack), Entries, Index, OutReason, NodeId);
}

FNiagaraScriptCallHandle AddSetParametersModule(UNiagaraSystem& System, const FNiagaraStackHandle& Stack, TConstArrayView<FSetParametersEntry> Entries, int32 Index, const FAddSetParametersModuleOptions& Options, bool bShouldTransact)
{
	if (!ModuleAssetOperationsPrivate::IsStackOf(System, Stack))
	{
		return FNiagaraScriptCallHandle();
	}

	return Private::AddSetParametersModule(System, ModuleAssetOperationsPrivate::GetEmitterHandle(System, Stack), Stack.GetUsage(), ModuleAssetOperationsPrivate::GetUsageId(Stack), Entries, Index, Options, bShouldTransact);
}

bool Private::CanAddModule(UNiagaraSystem& System, const FNiagaraEmitterHandle& EmitterHandle, ENiagaraScriptUsage Usage, FGuid UsageId, const UNiagaraScript& ModuleScript, int32 Index, FText& OutReason, const FGuid& Version, const FGuid& NodeId)
{
	const FText UsageName = StaticEnum<ENiagaraScriptUsage>()->GetDisplayNameTextByValue(static_cast<int64>(Usage));
	const FGuid EmitterHandleId = EmitterHandle.GetId();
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
	const FVersionedNiagaraScriptData* ModuleData = ModuleScript.GetScriptData(Version.IsValid() ? Version : ModuleScript.GetExposedVersion().VersionGuid);
	const int32 ModuleUsageBitmask = ModuleData != nullptr ? ModuleData->ModuleUsageBitmask : 0;
	if (!UNiagaraScript::IsSupportedUsageContextForBitmask(ModuleUsageBitmask, Usage))
	{
		const FString Supported = FString::JoinBy(UNiagaraScript::GetSupportedUsageContextsForBitmask(ModuleUsageBitmask, true), TEXT(", "), [](ENiagaraScriptUsage SupportedUsage) { return StaticEnum<ENiagaraScriptUsage>()->GetDisplayNameTextByValue(static_cast<int64>(SupportedUsage)).ToString(); });
		OutReason = FText::Format(LOCTEXT("UnsupportedStack", "'{0}' cannot be added to the {1} stack; it supports {2}."), FText::FromString(ModuleScript.GetName()), UsageName, Supported.IsEmpty() ? LOCTEXT("NoStacks", "no stacks") : FText::FromString(Supported));
		return false;
	}
	if (!ModuleAssetOperationsPrivate::CanStackTakeModuleAt(System, EmitterHandle, Usage, UsageId, Index, OutReason))
	{
		return false;
	}
	return ModuleAssetOperationsPrivate::CanUseNodeId(*FindStackOutputNode(System, EmitterHandle, Usage, UsageId), NodeId, OutReason);
}

FNiagaraScriptCallHandle Private::AddModule(UNiagaraSystem& System, const FNiagaraEmitterHandle& EmitterHandle, ENiagaraScriptUsage Usage, FGuid UsageId, UNiagaraScript& ModuleScript, int32 Index, const FAddModuleOptions& Options, bool bShouldTransact)
{
	FText Reason;
	if (!CanAddModule(System, EmitterHandle, Usage, UsageId, ModuleScript, Index, Reason, Options.Version, Options.NodeId))
	{
		return FNiagaraScriptCallHandle();
	}
	UNiagaraNodeOutput* OutputNode = FindStackOutputNode(System, EmitterHandle, Usage, UsageId);

	const FScopedTransaction Transaction(LOCTEXT("AddModule", "Add module"), bShouldTransact);
	System.Modify();
	FNiagaraStackGraphUtilities::FAddScriptModuleToStackArgs Args(&ModuleScript, *OutputNode);
	Args.TargetIndex = Index;
	Args.bFixupTargetIndex = Options.bFixupIndexForDependencies;
	Args.VersionGuid = Options.Version;
	UNiagaraNodeFunctionCall* ModuleNode = FNiagaraStackGraphUtilities::AddScriptModuleToStack(Args);
	ModuleAssetOperationsPrivate::ApplyCallIdentity(*ModuleNode, Options.CallName, Options.NodeId);
	Private::ApplyInputDefaults(*ModuleNode);
	UNiagaraGraph* Graph = OutputNode->GetNiagaraGraph();
	FNiagaraStackGraphUtilities::RelayoutGraph(*Graph);
	Graph->NotifyGraphNeedsRecompile();
	if (Options.bRequestCompile)
	{
		System.RequestCompile(false);
	}
	const FNiagaraScriptCallHandle Module = Private::MakeScriptCallHandle(System, *ModuleNode);
	OnModuleAdded().Broadcast(System, Module);
	return Module;
}

bool Private::CanAddSetParametersModule(UNiagaraSystem& System, const FNiagaraEmitterHandle& EmitterHandle, ENiagaraScriptUsage Usage, FGuid UsageId, TConstArrayView<FSetParametersEntry> Entries, int32 Index, FText& OutReason, const FGuid& NodeId)
{
	TArray<FNiagaraVariable> Targets;
	TArray<FString> Defaults;
	return ModuleAssetOperationsPrivate::CanStackTakeModuleAt(System, EmitterHandle, Usage, UsageId, Index, OutReason)
		&& ModuleAssetOperationsPrivate::CanUseNodeId(*FindStackOutputNode(System, EmitterHandle, Usage, UsageId), NodeId, OutReason)
		&& ModuleAssetOperationsPrivate::ResolveSetParametersEntries(Entries, Targets, Defaults, OutReason);
}

FNiagaraScriptCallHandle Private::AddSetParametersModule(UNiagaraSystem& System, const FNiagaraEmitterHandle& EmitterHandle, ENiagaraScriptUsage Usage, FGuid UsageId, TConstArrayView<FSetParametersEntry> Entries, int32 Index, const FAddSetParametersModuleOptions& Options, bool bShouldTransact)
{
	FText Reason;
	TArray<FNiagaraVariable> Targets;
	TArray<FString> Defaults;
	if (!CanAddSetParametersModule(System, EmitterHandle, Usage, UsageId, Entries, Index, Reason, Options.NodeId) || !ModuleAssetOperationsPrivate::ResolveSetParametersEntries(Entries, Targets, Defaults, Reason))
	{
		return FNiagaraScriptCallHandle();
	}
	UNiagaraNodeOutput* OutputNode = FindStackOutputNode(System, EmitterHandle, Usage, UsageId);

	const FScopedTransaction Transaction(LOCTEXT("AddSetParametersModule", "Add Set Parameters module"), bShouldTransact);
	System.Modify();
	UNiagaraNodeAssignment* ModuleNode = FNiagaraStackGraphUtilities::AddParameterModuleToStack(Targets, *OutputNode, Index, Defaults);
	ModuleAssetOperationsPrivate::ApplyCallIdentity(*ModuleNode, Options.CallName, Options.NodeId);
	// Before the data interface values, which a reset would otherwise replace.
	Private::ApplyInputDefaults(*ModuleNode);
	ModuleAssetOperationsPrivate::ApplySetParametersDataInterfaces(*ModuleNode, Entries);
	UNiagaraGraph* Graph = OutputNode->GetNiagaraGraph();
	FNiagaraStackGraphUtilities::RelayoutGraph(*Graph);
	Graph->NotifyGraphNeedsRecompile();
	if (Options.bRequestCompile)
	{
		System.RequestCompile(false);
	}
	const FNiagaraScriptCallHandle Module = Private::MakeScriptCallHandle(System, *ModuleNode);
	OnModuleAdded().Broadcast(System, Module);
	return Module;
}

bool CanAddSetParametersEntry(UNiagaraSystem& System, const FNiagaraScriptCallHandle& Module, const FSetParametersEntry& Entry, FText& OutReason)
{
	const UNiagaraNodeAssignment* Assignment = ModuleAssetOperationsPrivate::FindSetParametersModule(System, Module, &OutReason);
	return Assignment != nullptr && Private::CanAddSetParametersEntry(System, *Assignment, Entry, OutReason);
}

bool AddSetParametersEntry(UNiagaraSystem& System, const FNiagaraScriptCallHandle& Module, const FSetParametersEntry& Entry, const FAddSetParametersEntryOptions& Options, bool bShouldTransact)
{
	UNiagaraNodeAssignment* Assignment = ModuleAssetOperationsPrivate::FindSetParametersModule(System, Module, nullptr);
	return Assignment != nullptr && Private::AddSetParametersEntry(System, *Assignment, Entry, Options, bShouldTransact);
}

bool CanRemoveSetParametersEntry(UNiagaraSystem& System, const FNiagaraScriptCallHandle& Module, const FNiagaraVariableBase& Target, FText& OutReason)
{
	const UNiagaraNodeAssignment* Assignment = ModuleAssetOperationsPrivate::FindSetParametersModule(System, Module, &OutReason);
	return Assignment != nullptr && Private::CanRemoveSetParametersEntry(System, *Assignment, Target, OutReason);
}

bool RemoveSetParametersEntry(UNiagaraSystem& System, const FNiagaraScriptCallHandle& Module, const FNiagaraVariableBase& Target, bool bShouldTransact, bool* OutClearedUsers)
{
	if (OutClearedUsers != nullptr)
	{
		*OutClearedUsers = false;
	}

	UNiagaraNodeAssignment* Assignment = ModuleAssetOperationsPrivate::FindSetParametersModule(System, Module, nullptr);
	return Assignment != nullptr && Private::RemoveSetParametersEntry(System, *Assignment, Target, bShouldTransact, OutClearedUsers);
}

bool Private::CanAddSetParametersEntry(UNiagaraSystem& System, const UNiagaraNodeAssignment& Module, const FSetParametersEntry& Entry, FText& OutReason)
{
	FNiagaraEmitterHandle EmitterHandle;
	if (!FindStackEmitterHandle(System, Module, EmitterHandle))
	{
		OutReason = FText::Format(LOCTEXT("SetParametersModuleNotInStack", "'{0}' is not a module in a stack of '{1}'."), FText::FromString(Module.GetFunctionName()), FText::FromString(System.GetPathName()));
		return false;
	}
	if (Module.GetAssignmentTargets().ContainsByPredicate([&Entry](const FNiagaraVariable& Written) { return Written.GetName() == Entry.Target.GetName(); }))
	{
		OutReason = FText::Format(LOCTEXT("SetParametersEntryExists", "'{0}' already writes '{1}'; remove that entry first to write it again."), FText::FromString(Module.GetFunctionName()), FText::FromName(Entry.Target.GetName()));
		return false;
	}
	TArray<FNiagaraVariable> Targets;
	TArray<FString> Defaults;
	return ModuleAssetOperationsPrivate::ResolveSetParametersEntries(MakeArrayView(&Entry, 1), Targets, Defaults, OutReason);
}

bool Private::AddSetParametersEntry(UNiagaraSystem& System, UNiagaraNodeAssignment& Module, const FSetParametersEntry& Entry, const FAddSetParametersEntryOptions& Options, bool bShouldTransact)
{
	FText Reason;
	TArray<FNiagaraVariable> Targets;
	TArray<FString> Defaults;
	if (!CanAddSetParametersEntry(System, Module, Entry, Reason) || !ModuleAssetOperationsPrivate::ResolveSetParametersEntries(MakeArrayView(&Entry, 1), Targets, Defaults, Reason))
	{
		return false;
	}

	const FScopedTransaction Transaction(FText::Format(LOCTEXT("AddSetParametersEntry", "Add the parameter {0}."), FText::FromName(Targets[0].GetName())), bShouldTransact);
	System.Modify();
	Module.AddParameter(Targets[0], Defaults[0]);
	Private::ApplyInputDefault(Module, FNiagaraVariableBase(Targets[0].GetType(), FNiagaraParameterHandle::CreateModuleParameterHandle(Targets[0].GetName()).GetParameterHandleString()));
	ModuleAssetOperationsPrivate::ApplySetParametersDataInterfaces(Module, MakeArrayView(&Entry, 1));
	// An object or data interface entry places a node for its value.
	FNiagaraStackGraphUtilities::RelayoutGraph(*Module.GetGraph());
	Module.GetNiagaraGraph()->NotifyGraphNeedsRecompile();
	if (Options.bRequestCompile)
	{
		System.RequestCompile(false);
	}
	OnSetParametersEntryAdded().Broadcast(System, MakeScriptCallHandle(System, Module));
	return true;
}

bool Private::CanRemoveSetParametersEntry(UNiagaraSystem& System, const UNiagaraNodeAssignment& Module, const FNiagaraVariableBase& Target, FText& OutReason)
{
	FNiagaraEmitterHandle EmitterHandle;
	if (!FindStackEmitterHandle(System, Module, EmitterHandle))
	{
		OutReason = FText::Format(LOCTEXT("SetParametersModuleNotInStack", "'{0}' is not a module in a stack of '{1}'."), FText::FromString(Module.GetFunctionName()), FText::FromString(System.GetPathName()));
		return false;
	}
	const FNiagaraVariable* Written = Module.GetAssignmentTargets().FindByPredicate([&Target](const FNiagaraVariable& Candidate) { return Candidate.GetName() == Target.GetName(); });
	if (Written == nullptr)
	{
		const FString WrittenNames = FString::JoinBy(Module.GetAssignmentTargets(), TEXT(", "), [](const FNiagaraVariable& Candidate) { return Candidate.GetName().ToString(); });
		OutReason = FText::Format(LOCTEXT("SetParametersEntryMissing", "'{0}' does not write '{1}'; it writes {2}."), FText::FromString(Module.GetFunctionName()), FText::FromName(Target.GetName()), WrittenNames.IsEmpty() ? LOCTEXT("SetParametersNoEntries", "nothing") : FText::FromString(WrittenNames));
		return false;
	}
	if (Written->GetType() != Target.GetType())
	{
		OutReason = FText::Format(LOCTEXT("SetParametersEntryType", "'{0}' writes '{1}' as a {2}, not a {3}."), FText::FromString(Module.GetFunctionName()), FText::FromName(Target.GetName()), Written->GetType().GetNameText(), Target.GetType().GetNameText());
		return false;
	}
	return true;
}

bool Private::RemoveSetParametersEntry(UNiagaraSystem& System, UNiagaraNodeAssignment& Module, const FNiagaraVariableBase& Target, bool bShouldTransact, bool* OutClearedUsers)
{
	if (OutClearedUsers != nullptr)
	{
		*OutClearedUsers = false;
	}
	FText Reason;
	FNiagaraEmitterHandle EmitterHandle;
	if (!CanRemoveSetParametersEntry(System, Module, Target, Reason) || !FindStackEmitterHandle(System, Module, EmitterHandle))
	{
		return false;
	}

	const FNiagaraVariable Variable(Target.GetType(), Target.GetName());
	const FScopedTransaction Transaction(FText::Format(LOCTEXT("RemoveSetParametersEntry", "Remove the parameter {0}."), FText::FromName(Target.GetName())), bShouldTransact);
	// The removal can change the rapid iteration parameters of the scripts the module runs in.
	TArray<TWeakObjectPtr<UNiagaraScript>> AffectedScripts;
	FNiagaraStackGraphUtilities::FindAffectedScripts(&System, EmitterHandle.GetInstance(), Module, AffectedScripts);
	for (const TWeakObjectPtr<UNiagaraScript>& AffectedScript : AffectedScripts)
	{
		if (AffectedScript.IsValid())
		{
			AffectedScript->Modify();
		}
	}
	// The input's value is found through the input, so it goes first.
	const FNiagaraParameterHandle InputHandle = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle::CreateModuleParameterHandle(Target.GetName()), &Module);
	if (UEdGraphPin* OverridePin = FNiagaraStackGraphUtilities::GetStackFunctionInputOverridePin(Module, InputHandle))
	{
		FNiagaraStackGraphUtilities::RemoveNodesForStackFunctionInputOverridePin(*OverridePin);
		UNiagaraNodeParameterMapSet* OverrideNode = CastChecked<UNiagaraNodeParameterMapSet>(OverridePin->GetOwningNode());
		OverrideNode->Modify();
		OverrideNode->RemovePin(OverridePin);
	}
	const TOptional<FName> StackContextNamespace = FNiagaraStackGraphUtilities::GetNamespaceForOutputNode(FNiagaraStackGraphUtilities::GetEmitterOutputNodeForStackNode(Module));
	Module.Modify();
	Module.RemoveParameter(Variable);
	Module.GetNiagaraGraph()->NotifyGraphNeedsRecompile();

	const TArray<FNiagaraVariable> Unreferenced = ModuleAssetOperationsPrivate::FindUnreferencedParameters(System, EmitterHandle.GetId(), { Variable }, StackContextNamespace);
	ModuleAssetOperationsPrivate::RemoveParameterUsers(System, EmitterHandle, Unreferenced);
	if (OutClearedUsers != nullptr)
	{
		*OutClearedUsers = !Unreferenced.IsEmpty();
	}
	FNiagaraSystemUpdateContext UpdateContext(&System, true);
	return true;
}

}

#undef LOCTEXT_NAMESPACE
