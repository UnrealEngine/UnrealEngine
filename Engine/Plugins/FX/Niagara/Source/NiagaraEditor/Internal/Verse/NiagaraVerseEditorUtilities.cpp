// Copyright Epic Games, Inc. All Rights Reserved.

#include "Verse/NiagaraVerseEditorUtilities.h"

#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "NiagaraEditorModule.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeConvert.h"
#include "NiagaraNodeCustomHlsl.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeIf.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraNodeParameterMapFor.h"
#include "NiagaraNodeParameterMapGet.h"
#include "NiagaraNodeParameterMapSet.h"
#include "NiagaraNodeSelect.h"
#include "NiagaraNodeStaticSwitch.h"
#include "NiagaraNodeUsageSelector.h"
#include "NiagaraNodeWithDynamicPins.h"
#include "NiagaraParameterMapHistory.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

namespace UE::Niagara::Verse::Private
{

// Weak, so a class whose module went away without unregistering drops out rather than being handed to NewObject.
static TArray<TWeakObjectPtr<UClass>> GCustomCodeNodeClasses;

/** Mirrors what AllocateDefaultPins builds: one option pin per output variable, option major, plus a selector pin. */
static bool BuildSelectorOptions(const UNiagaraNodeUsageSelector& Node, const UEdGraphPin& OutputPin, const FGuid& SelectorGuid, FNiagaraVerseSelectorOptions& OutOptions)
{
	FPinCollectorArray InputPins;
	Node.GetInputPins(InputPins);
	// Parameter map pins stay in, because a routed map is one of the output variables and so occupies an option slot.
	InputPins.RemoveAll(
		[](const UEdGraphPin* Pin)
		{
			return Pin == nullptr || Pin->bOrphanedPin || UNiagaraNodeWithDynamicPins::IsAddPin(Pin);
		});
	// Option pins carry no persistent guid, so an unset selector guid would match the first of them rather than nothing.
	if (SelectorGuid.IsValid())
	{
		const int32 SelectorIndex = InputPins.IndexOfByPredicate(
			[&SelectorGuid](const UEdGraphPin* Pin)
			{
				return Pin->PersistentGuid == SelectorGuid;
			});
		if (SelectorIndex != INDEX_NONE)
		{
			OutOptions.SelectorPin = InputPins[SelectorIndex];
			InputPins.RemoveAt(SelectorIndex);
		}
	}
	const int32 NumVariables = Node.OutputVars.Num();
	const int32 VariableIndex = Node.OutputVarGuids.IndexOfByKey(OutputPin.PersistentGuid);
	if (NumVariables <= 0 || VariableIndex == INDEX_NONE || InputPins.Num() % NumVariables != 0)
	{
		return false;
	}
	const int32 NumOptions = InputPins.Num() / NumVariables;
	for (int32 OptionIndex = 0; OptionIndex < NumOptions; ++OptionIndex)
	{
		OutOptions.OptionPins.Add(InputPins[OptionIndex * NumVariables + VariableIndex]);
	}
	// The node owns which selector value each option answers to, so ask it rather than rederive it from the type.
	OutOptions.OptionValues = Node.GetOptionValues();
	return OutOptions.OptionValues.Num() == NumOptions;
}

static FNiagaraTypeDefinition GetStaticSwitchSelectorType(const FStaticSwitchTypeData& SwitchTypeData)
{
	if (SwitchTypeData.SwitchType == ENiagaraStaticSwitchType::Bool)
	{
		return FNiagaraTypeDefinition::GetBoolDef();
	}
	if (SwitchTypeData.SwitchType == ENiagaraStaticSwitchType::Integer)
	{
		return FNiagaraTypeDefinition::GetIntDef();
	}
	if (SwitchTypeData.Enum != nullptr)
	{
		return FNiagaraTypeDefinition(SwitchTypeData.Enum);
	}
	return FNiagaraTypeDefinition();
}

}

namespace FNiagaraVerseEditorUtilities
{

void PreloadSelectablePluginAssetsByClass(UClass* InClass)
{
	FNiagaraEditorModule::Get().PreloadSelectablePluginAssetsByClass(InClass);
}

void InvalidateCachedScriptAssetData()
{
	FNiagaraEditorModule::Get().InvalidateCachedScriptAssetData();
}

void RefreshAllScriptsFromExternalChanges(UNiagaraScript& OriginatingScript, UNiagaraGraph& OriginatingGraph)
{
	FRefreshAllScriptsFromExternalChangesArgs Args;
	Args.OriginatingScript = &OriginatingScript;
	Args.OriginatingGraph = &OriginatingGraph;
	FNiagaraEditorUtilities::RefreshAllScriptsFromExternalChanges(Args);
}

void BuildParameterMapHistories(UNiagaraNodeOutput& OutputNode, ENiagaraScriptUsage Usage, TArray<FNiagaraParameterMapHistory>& OutHistories)
{
	FNiagaraParameterMapHistoryBuilder Builder;
	Builder.SetIgnoreDisabled(false);
	Builder.BeginUsage(Usage);
	OutputNode.BuildParameterMapHistory(Builder, true, false);
	Builder.EndUsage();
	OutHistories = MoveTemp(Builder.Histories);
}

void RemoveEmittersFromSystem(UNiagaraSystem& System, const TSet<FGuid>& EmitterHandleIds)
{
	// Through the system's first registered view model, because that resets its handle view models and sequencer tracks
	// before the handles go, which the utilities helper underneath it does not do. A system can carry more than one view
	// model and only this one is reset; that matches every other GetExistingViewModelForSystem caller in the editor.
	if (const TSharedPtr<FNiagaraSystemViewModel> ViewModel = FNiagaraEditorModule::Get().GetExistingViewModelForSystem(&System))
	{
		ViewModel->DeleteEmitters(EmitterHandleIds);
		return;
	}
	FNiagaraEditorUtilities::RemoveEmittersFromSystemByEmitterHandleId(System, EmitterHandleIds);
}

void RelayoutGraph(UEdGraph& Graph)
{
	FNiagaraStackGraphUtilities::RelayoutGraph(Graph);
}

void NotifyGraphNeedsRecompile(UNiagaraGraph& Graph)
{
	Graph.NotifyGraphNeedsRecompile();
}

void GetOrderedModuleNodes(UNiagaraNodeOutput& OutputNode, TArray<UNiagaraNodeFunctionCall*>& OutModuleNodes)
{
	FNiagaraStackGraphUtilities::GetOrderedModuleNodes(OutputNode, OutModuleNodes);
}

bool RemoveModuleFromStack(UNiagaraScript& OwningScript, UNiagaraNodeFunctionCall& ModuleNode)
{
	return FNiagaraStackGraphUtilities::RemoveModuleFromStack(OwningScript, ModuleNode);
}

void RemoveNodesForStackFunctionInputOverridePin(UEdGraphPin& StackFunctionInputOverridePin)
{
	FNiagaraStackGraphUtilities::RemoveNodesForStackFunctionInputOverridePin(StackFunctionInputOverridePin);
}

FNiagaraVariable CreateRapidIterationParameter(const FString& UniqueEmitterName, ENiagaraScriptUsage ScriptUsage, const FName& AliasedInputName, const FNiagaraTypeDefinition& InputType)
{
	return FNiagaraStackGraphUtilities::CreateRapidIterationParameter(UniqueEmitterName, ScriptUsage, AliasedInputName, InputType);
}

ENiagaraVerseNodeKind GetNodeKind(const UEdGraphNode& Node)
{
	// Most derived first, so a kind never stands in for one of its own subclasses.
	if (Node.IsA<UNiagaraNodeSelect>())
	{
		return ENiagaraVerseNodeKind::Select;
	}
	if (Node.IsA<UNiagaraNodeStaticSwitch>())
	{
		return ENiagaraVerseNodeKind::StaticSwitch;
	}
	if (Node.IsA<UNiagaraNodeConvert>())
	{
		return ENiagaraVerseNodeKind::Convert;
	}
	if (Node.IsA<UNiagaraNodeParameterMapGet>())
	{
		return ENiagaraVerseNodeKind::ParameterMapGet;
	}
	if (Node.IsA<UNiagaraNodeParameterMapFor>())
	{
		return ENiagaraVerseNodeKind::ParameterMapFor;
	}
	if (Node.IsA<UNiagaraNodeParameterMapSet>())
	{
		return ENiagaraVerseNodeKind::ParameterMapSet;
	}
	if (Node.IsA<UNiagaraNodeIf>())
	{
		return ENiagaraVerseNodeKind::If;
	}
	if (Node.IsA<UNiagaraNodeCustomHlsl>())
	{
		return ENiagaraVerseNodeKind::CustomHlsl;
	}
	if (Node.IsA<UNiagaraNodeFunctionCall>())
	{
		return ENiagaraVerseNodeKind::FunctionCall;
	}
	return ENiagaraVerseNodeKind::Other;
}

void GetConvertConnections(const UNiagaraNode& ConvertNode, TArray<FNiagaraVerseConvertConnection>& OutConnections)
{
	OutConnections.Reset();
	const UNiagaraNodeConvert* Convert = Cast<UNiagaraNodeConvert>(&ConvertNode);
	if (Convert == nullptr)
	{
		return;
	}
	for (const FNiagaraConvertConnection& Connection : Convert->GetConnections())
	{
		FNiagaraVerseConvertConnection& OutConnection = OutConnections.AddDefaulted_GetRef();
		OutConnection.SourcePinId = Connection.SourcePinId;
		OutConnection.SourcePath = Connection.SourcePath;
		OutConnection.DestinationPinId = Connection.DestinationPinId;
		OutConnection.DestinationPath = Connection.DestinationPath;
	}
}

bool GetSelectorOptions(const UNiagaraNode& SelectorNode, const UEdGraphPin& OutputPin, FNiagaraVerseSelectorOptions& OutOptions)
{
	using namespace UE::Niagara::Verse::Private;
	OutOptions = FNiagaraVerseSelectorOptions();
	if (const UNiagaraNodeSelect* Select = Cast<UNiagaraNodeSelect>(&SelectorNode))
	{
		OutOptions.SelectorType = Select->SelectorPinType;
		return BuildSelectorOptions(*Select, OutputPin, Select->SelectorPinGuid, OutOptions) && OutOptions.SelectorPin != nullptr;
	}
	if (const UNiagaraNodeStaticSwitch* Switch = Cast<UNiagaraNodeStaticSwitch>(&SelectorNode))
	{
		OutOptions.SelectorType = GetStaticSwitchSelectorType(Switch->SwitchTypeData);
		OutOptions.InputParameterName = Switch->InputParameterName;
		OutOptions.SwitchConstant = Switch->SwitchTypeData.SwitchConstant;
		return BuildSelectorOptions(*Switch, OutputPin, Switch->SelectorGuid, OutOptions);
	}
	return false;
}

UNiagaraNodeWithDynamicPins* CreateParameterMapGetNode(UNiagaraGraph& Graph)
{
	FGraphNodeCreator<UNiagaraNodeParameterMapGet> NodeCreator(Graph);
	UNiagaraNodeParameterMapGet* Node = NodeCreator.CreateNode();
	NodeCreator.Finalize();
	return Node;
}

UNiagaraNodeWithDynamicPins* CreateParameterMapSetNode(UNiagaraGraph& Graph)
{
	FGraphNodeCreator<UNiagaraNodeParameterMapSet> NodeCreator(Graph);
	UNiagaraNodeParameterMapSet* Node = NodeCreator.CreateNode();
	NodeCreator.Finalize();
	return Node;
}

UEdGraphPin* GetParameterMapGetDefaultPin(const UNiagaraNode& GetNode, const UEdGraphPin& OutputPin)
{
	const UNiagaraNodeParameterMapGet* Get = Cast<UNiagaraNodeParameterMapGet>(&GetNode);
	return Get != nullptr ? Get->GetDefaultPin(&OutputPin) : nullptr;
}

UEdGraphPin* AddTypedPin(UNiagaraNodeWithDynamicPins& Node, EEdGraphPinDirection Direction, const FNiagaraTypeDefinition& Type, FName PinName)
{
	return Node.RequestNewTypedPin(Direction, Type, PinName);
}

bool IsAddPin(const UEdGraphPin* Pin)
{
	return UNiagaraNodeWithDynamicPins::IsAddPin(Pin);
}

void RegisterCustomCodeNodeClass(UClass& NodeClass)
{
	// Rejected here rather than when the menu builds, so the report names the registration instead of the menu.
	if (!ensureMsgf(NodeClass.IsChildOf<UNiagaraNodeCustomHlsl>() && !NodeClass.HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists),
		TEXT("%s cannot be offered as a custom code node."), *NodeClass.GetPathName()))
	{
		return;
	}
	UE::Niagara::Verse::Private::GCustomCodeNodeClasses.AddUnique(&NodeClass);
}

void UnregisterCustomCodeNodeClass(UClass& NodeClass)
{
	UE::Niagara::Verse::Private::GCustomCodeNodeClasses.Remove(&NodeClass);
}

TArray<UClass*> GetCustomCodeNodeClasses()
{
	TArray<UClass*> NodeClasses;
	NodeClasses.Reserve(UE::Niagara::Verse::Private::GCustomCodeNodeClasses.Num());
	for (const TWeakObjectPtr<UClass>& WeakNodeClass : UE::Niagara::Verse::Private::GCustomCodeNodeClasses)
	{
		if (UClass* NodeClass = WeakNodeClass.Get())
		{
			NodeClasses.Add(NodeClass);
		}
	}
	return NodeClasses;
}

}
