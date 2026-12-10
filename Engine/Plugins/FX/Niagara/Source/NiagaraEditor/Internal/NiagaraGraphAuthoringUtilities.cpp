// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraGraphAuthoringUtilities.h"

#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "NiagaraEditorCommon.h"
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
#include "NiagaraNodeReroute.h"
#include "NiagaraNodeSelect.h"
#include "NiagaraNodeStaticSwitch.h"
#include "NiagaraNodeUsageSelector.h"
#include "NiagaraNodeWithDynamicPins.h"
#include "NiagaraParameterMapHistory.h"
#include "NiagaraScriptVariable.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

namespace UE::Niagara::GraphAuthoring::Private
{

// Weak, so a class whose module went away without unregistering drops out rather than being handed to NewObject.
static TArray<TWeakObjectPtr<UClass>> GCustomCodeNodeClasses;

/** Mirrors what AllocateDefaultPins builds: one option pin per output variable, option major, plus a selector pin. */
static bool BuildSelectorOptions(const UNiagaraNodeUsageSelector& Node, const UEdGraphPin& OutputPin, const FGuid& SelectorGuid, FNiagaraAuthoringSelectorOptions& OutOptions)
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

namespace FNiagaraGraphAuthoringUtilities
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

ENiagaraAuthoringNodeKind GetNodeKind(const UEdGraphNode& Node)
{
	// Most derived first, so a kind never stands in for one of its own subclasses.
	if (Node.IsA<UNiagaraNodeSelect>())
	{
		return ENiagaraAuthoringNodeKind::Select;
	}
	if (Node.IsA<UNiagaraNodeStaticSwitch>())
	{
		return ENiagaraAuthoringNodeKind::StaticSwitch;
	}
	if (Node.IsA<UNiagaraNodeUsageSelector>())
	{
		return ENiagaraAuthoringNodeKind::UsageSelector;
	}
	if (Node.IsA<UNiagaraNodeReroute>())
	{
		return ENiagaraAuthoringNodeKind::Reroute;
	}
	if (Node.IsA<UNiagaraNodeConvert>())
	{
		return ENiagaraAuthoringNodeKind::Convert;
	}
	if (Node.IsA<UNiagaraNodeParameterMapGet>())
	{
		return ENiagaraAuthoringNodeKind::ParameterMapGet;
	}
	if (Node.IsA<UNiagaraNodeParameterMapFor>())
	{
		return ENiagaraAuthoringNodeKind::ParameterMapFor;
	}
	if (Node.IsA<UNiagaraNodeParameterMapSet>())
	{
		return ENiagaraAuthoringNodeKind::ParameterMapSet;
	}
	if (Node.IsA<UNiagaraNodeIf>())
	{
		return ENiagaraAuthoringNodeKind::If;
	}
	if (Node.IsA<UNiagaraNodeCustomCode>())
	{
		return ENiagaraAuthoringNodeKind::CustomHlsl;
	}
	if (Node.IsA<UNiagaraNodeFunctionCall>())
	{
		return ENiagaraAuthoringNodeKind::FunctionCall;
	}
	return ENiagaraAuthoringNodeKind::Other;
}

void GetConvertConnections(const UNiagaraNode& ConvertNode, TArray<FNiagaraAuthoringConvertConnection>& OutConnections)
{
	OutConnections.Reset();
	const UNiagaraNodeConvert* Convert = Cast<UNiagaraNodeConvert>(&ConvertNode);
	if (Convert == nullptr)
	{
		return;
	}
	for (const FNiagaraConvertConnection& Connection : Convert->GetConnections())
	{
		FNiagaraAuthoringConvertConnection& OutConnection = OutConnections.AddDefaulted_GetRef();
		OutConnection.SourcePinId = Connection.SourcePinId;
		OutConnection.SourcePath = Connection.SourcePath;
		OutConnection.DestinationPinId = Connection.DestinationPinId;
		OutConnection.DestinationPath = Connection.DestinationPath;
	}
}

bool GetSelectorOptions(const UNiagaraNode& SelectorNode, const UEdGraphPin& OutputPin, FNiagaraAuthoringSelectorOptions& OutOptions)
{
	using namespace UE::Niagara::GraphAuthoring::Private;
	OutOptions = FNiagaraAuthoringSelectorOptions();
	if (const UNiagaraNodeSelect* Select = Cast<UNiagaraNodeSelect>(&SelectorNode))
	{
		OutOptions.SelectorType = Select->SelectorPinType;
		return BuildSelectorOptions(*Select, OutputPin, Select->SelectorPinGuid, OutOptions) && OutOptions.SelectorPin != nullptr;
	}
	if (const UNiagaraNodeStaticSwitch* Switch = Cast<UNiagaraNodeStaticSwitch>(&SelectorNode))
	{
		GetStaticSwitchSelector(*Switch, OutOptions);
		return BuildSelectorOptions(*Switch, OutputPin, Switch->SelectorGuid, OutOptions);
	}
	if (const UNiagaraNodeUsageSelector* UsageSelector = Cast<UNiagaraNodeUsageSelector>(&SelectorNode))
	{
		const int32 NumVariables = UsageSelector->OutputVars.Num();
		int32 OutputIndex = INDEX_NONE;
		for (int32 Index = 0; Index < NumVariables; ++Index)
		{
			if (UsageSelector->GetOutputPin(Index) == &OutputPin)
			{
				OutputIndex = Index;
			}
		}
		if (OutputIndex == INDEX_NONE)
		{
			return false;
		}
		// The input pins are grouped by script group, as GetPassThroughPin reads them; Script.Context numbers the groups the other way round.
		for (int32 Group = 0; Group < int32(ENiagaraScriptGroup::Max); ++Group)
		{
			UEdGraphPin* InputPin = UsageSelector->GetInputPin(Group * NumVariables + OutputIndex);
			if (InputPin == nullptr)
			{
				return false;
			}
			OutOptions.OptionPins.Add(InputPin);
			const ENiagaraScriptGroup ScriptGroup = ENiagaraScriptGroup(Group);
			OutOptions.OptionValues.Add(ScriptGroup == ENiagaraScriptGroup::System ? int32(ENiagaraScriptContextStaticSwitch::System) : (ScriptGroup == ENiagaraScriptGroup::Emitter ? int32(ENiagaraScriptContextStaticSwitch::Emitter) : int32(ENiagaraScriptContextStaticSwitch::Particle)));
		}
		return true;
	}
	return false;
}

bool GetStaticSwitchSelector(const UEdGraphNode& Node, FNiagaraAuthoringSelectorOptions& OutOptions)
{
	const UNiagaraNodeStaticSwitch* Switch = Cast<UNiagaraNodeStaticSwitch>(&Node);
	if (Switch == nullptr)
	{
		return false;
	}
	OutOptions.SelectorType = UE::Niagara::GraphAuthoring::Private::GetStaticSwitchSelectorType(Switch->SwitchTypeData);
	OutOptions.InputParameterName = Switch->InputParameterName;
	OutOptions.SwitchConstant = Switch->SwitchTypeData.SwitchConstant;
	OutOptions.bSelectorExposedAsPin = Switch->SwitchTypeData.bExposeAsPin;
	return true;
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
	UE::Niagara::GraphAuthoring::Private::GCustomCodeNodeClasses.AddUnique(&NodeClass);
}

void UnregisterCustomCodeNodeClass(UClass& NodeClass)
{
	UE::Niagara::GraphAuthoring::Private::GCustomCodeNodeClasses.Remove(&NodeClass);
}

TArray<UClass*> GetCustomCodeNodeClasses()
{
	TArray<UClass*> NodeClasses;
	NodeClasses.Reserve(UE::Niagara::GraphAuthoring::Private::GCustomCodeNodeClasses.Num());
	for (const TWeakObjectPtr<UClass>& WeakNodeClass : UE::Niagara::GraphAuthoring::Private::GCustomCodeNodeClasses)
	{
		if (UClass* NodeClass = WeakNodeClass.Get())
		{
			NodeClasses.Add(NodeClass);
		}
	}
	return NodeClasses;
}

const FString& GetCustomHlsl(const UNiagaraNodeCustomCode& Node)
{
	return Node.GetCustomHlsl();
}

void SetCustomHlsl(UNiagaraNodeCustomCode& Node, const FString& Hlsl)
{
	Node.SetCustomHlsl(Hlsl);
}

void SetFunctionCallName(UNiagaraNodeFunctionCall& Node, const FString& Name)
{
	Node.Modify();
	Node.SuggestName(Name, true);
}

bool GetOpHlsl(FName OpName, int32 OutputIndex, int32 NumInputs, FString& OutHlsl, ENiagaraNumericOutputTypeSelectionMode& OutNumericMode)
{
	const FNiagaraOpInfo* OpInfo = FNiagaraOpInfo::GetOpInfo(OpName);
	if (OpInfo == nullptr || !OpInfo->Outputs.IsValidIndex(OutputIndex))
	{
		return false;
	}
	OutNumericMode = OpInfo->NumericOuputTypeSelectionMode;
	if (OpInfo->bSupportsAddedInputs)
	{
		return OpInfo->CreateHlslForAddedInputs(NumInputs, OutHlsl);
	}
	OutHlsl = OpInfo->Outputs[OutputIndex].HlslSnippet;
	// A snippet that spells an input by its pin name rather than '{n}' (Select Int (Static) is 'A ? B : C') gets the placeholder, so every op formats alike.
	for (int32 Index = 0; Index < OpInfo->Inputs.Num(); ++Index)
	{
		const FString Placeholder = FString::Printf(TEXT("{%d}"), Index);
		const FString PinName = OpInfo->Inputs[Index].Name.ToString();
		if (OutHlsl.Contains(Placeholder, ESearchCase::CaseSensitive) || PinName.IsEmpty())
		{
			continue;
		}
		FString Replaced;
		for (int32 Char = 0; Char < OutHlsl.Len(); )
		{
			const bool bStart = Char == 0 || !(FChar::IsAlnum(OutHlsl[Char - 1]) || OutHlsl[Char - 1] == TEXT('_') || OutHlsl[Char - 1] == TEXT('.'));
			const int32 End = Char + PinName.Len();
			const bool bEnd = End >= OutHlsl.Len() || !(FChar::IsAlnum(OutHlsl[End]) || OutHlsl[End] == TEXT('_'));
			if (bStart && bEnd && FCString::Strncmp(*OutHlsl + Char, *PinName, PinName.Len()) == 0)
			{
				Replaced += Placeholder;
				Char = End;
				continue;
			}
			Replaced.AppendChar(OutHlsl[Char]);
			++Char;
		}
		OutHlsl = MoveTemp(Replaced);
	}
	return !OutHlsl.IsEmpty();
}

void GetAllOpHlsl(TArray<FString>& OutHlsl)
{
	for (const FNiagaraOpInfo& OpInfo : FNiagaraOpInfo::GetOpInfoArray())
	{
		for (const FNiagaraOpInOutInfo& Output : OpInfo.Outputs)
		{
			OutHlsl.Add(Output.HlslSnippet);
		}
		if (OpInfo.bSupportsAddedInputs)
		{
			FString Added;
			if (OpInfo.CreateHlslForAddedInputs(2, Added))
			{
				OutHlsl.Add(Added);
			}
		}
	}
}

UNiagaraScriptVariable* FindOrAddScriptVariable(UNiagaraGraph& Graph, const FNiagaraVariable& Parameter)
{
	const auto WithoutStatic = [](const FNiagaraTypeDefinition& Type) { return Type.IsStatic() ? Type.RemoveStaticDef() : Type; };
	UNiagaraScriptVariable* Existing = Graph.GetScriptVariable(Parameter.GetName());
	if (Existing != nullptr && WithoutStatic(Existing->Variable.GetType()) != WithoutStatic(Parameter.GetType()))
	{
		// Niagara keys a graph's variables by name and type: a module may write one name with a type per static switch branch.
		for (const TPair<FNiagaraVariable, TObjectPtr<UNiagaraScriptVariable>>& Entry : Graph.GetAllMetaData())
		{
			if (Entry.Key.GetName() == Parameter.GetName() && WithoutStatic(Entry.Key.GetType()) == WithoutStatic(Parameter.GetType()))
			{
				return Entry.Value;
			}
		}
		return Graph.AddParameter(Parameter);
	}
	return Existing != nullptr ? Existing : Graph.AddParameter(Parameter);
}

bool EvaluateStaticOp(FName OpName, const TArray<int32>& InputValues, int32& OutValue)
{
	const FNiagaraOpInfo* OpInfo = FNiagaraOpInfo::GetOpInfo(OpName);
	if (OpInfo == nullptr || !OpInfo->bSupportsStaticResolution || !OpInfo->StaticVariableResolveFunction.IsBound())
	{
		return false;
	}
	OutValue = OpInfo->StaticVariableResolveFunction.Execute(InputValues);
	return true;
}

UNiagaraNode* CreateStaticSwitchNode(UNiagaraGraph& Graph, FName InputParameterName, const FNiagaraTypeDefinition& SelectorType, FName SwitchConstant, const TArray<FNiagaraVariable>& Outputs, int32 NumIntegerOptions, bool bExposeAsPin)
{
	// An enum switch whose enum is not known yet comes with no type.
	const ENiagaraStaticSwitchType SwitchType = SelectorType.IsEnum() || !SelectorType.IsValid() ? ENiagaraStaticSwitchType::Enum : (SelectorType == FNiagaraTypeDefinition::GetBoolDef() ? ENiagaraStaticSwitchType::Bool : ENiagaraStaticSwitchType::Integer);
	// An integer switch has as many options as its input's dropdown has entries (as the switch node keeps them, without making the input an enum-style widget), so the input is made first.
	// The node counts the entries only while the input is an enum-style widget, and keeps the count it found when its pins are made; with any other widget a new node would get no option pins.
	UNiagaraScriptVariable* IntegerVariable = nullptr;
	ENiagaraInputWidgetType PreviousWidgetType = ENiagaraInputWidgetType::Default;
	if (SwitchType == ENiagaraStaticSwitchType::Integer && SwitchConstant.IsNone() && !bExposeAsPin)
	{
		IntegerVariable = Graph.AddParameter(FNiagaraVariable(FNiagaraTypeDefinition::GetIntDef(), InputParameterName), true);
		if (IntegerVariable != nullptr)
		{
			TArray<FNiagaraWidgetNamedIntegerInputValue>& Values = IntegerVariable->Metadata.WidgetCustomization.EnumStyleDropdownValues;
			for (int32 Index = Values.Num(); Index < FMath::Max(2, NumIntegerOptions); ++Index)
			{
				Values.AddDefaulted_GetRef().DisplayName = FText::AsNumber(Index);
			}
			PreviousWidgetType = IntegerVariable->Metadata.WidgetCustomization.WidgetType;
			IntegerVariable->Metadata.WidgetCustomization.WidgetType = ENiagaraInputWidgetType::EnumStyle;
		}
	}
	FGraphNodeCreator<UNiagaraNodeStaticSwitch> NodeCreator(Graph);
	UNiagaraNodeStaticSwitch* Node = NodeCreator.CreateNode();
	Node->InputParameterName = InputParameterName;
	Node->SwitchTypeData.SwitchType = SwitchType;
	Node->SwitchTypeData.Enum = SelectorType.IsEnum() ? SelectorType.GetEnum() : nullptr;
	Node->SwitchTypeData.SwitchConstant = SwitchConstant;
	// Set by a pin: the selector is wired from a static value, such as a static parameter on the map.
	Node->SwitchTypeData.bExposeAsPin = bExposeAsPin;
	for (const FNiagaraVariable& Output : Outputs)
	{
		Node->OutputVars.Add(Output);
		Node->OutputVarGuids.Add(FGuid::NewGuid());
	}
	NodeCreator.Finalize();
	if (IntegerVariable != nullptr)
	{
		IntegerVariable->Metadata.WidgetCustomization.WidgetType = PreviousWidgetType;
	}
	return Node;
}

}
