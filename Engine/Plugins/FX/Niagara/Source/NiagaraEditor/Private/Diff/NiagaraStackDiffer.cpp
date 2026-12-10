// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Diff/NiagaraStackDiffer.h"

#include "Diff/NiagaraDiffUtilities.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_Niagara.h"
#include "NiagaraDataInterface.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeAssignment.h"
#include "NiagaraNodeCustomHlsl.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeInput.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraNodeParameterMapGet.h"
#include "NiagaraParameterMapHistory.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraSimulationStageBase.h"
#include "NiagaraSystem.h"
#include "ViewModels/Stack/NiagaraParameterHandle.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

#define LOCTEXT_NAMESPACE "NiagaraStackDiffer"

namespace NiagaraStackDifferPrivate
{
	using namespace UE::Niagara::Diff;

	enum class EInputMode : uint8
	{
		Default,
		Local,
		Linked,
		DynamicInput,
		DataInterface,
		ObjectAsset,
		Expression,
		Invalid,
	};

	struct FInputValue
	{
		FName Name;
		FNiagaraTypeDefinition Type;
		EInputMode Mode = EInputMode::Default;

		/** True when the stack stores a value for this input rather than relying on the module default. */
		bool bIsOverride = false;
		bool bIsHidden = false;

		FNiagaraVariable LocalValue;
		FString LocalString;
		FName LinkedName;
		UNiagaraDataInterface* DataInterface = nullptr;
		UObject* ObjectAsset = nullptr;
		UNiagaraNodeFunctionCall* DynamicInputNode = nullptr;
		FString Expression;
	};

	/** What a function call node needs to resolve its inputs. */
	struct FFunctionContext
	{
		const FStackOwner* Owner = nullptr;
		UNiagaraScript* Script = nullptr;
		ENiagaraScriptUsage Usage = ENiagaraScriptUsage::Function;

		FCompileConstantResolver MakeResolver() const
		{
			if (Owner->Emitter.Emitter != nullptr)
			{
				return FCompileConstantResolver(Owner->Emitter, Usage);
			}
			return FCompileConstantResolver(Owner->System, Usage);
		}
	};

	struct FModuleRef
	{
		UNiagaraNodeFunctionCall* Node = nullptr;
		int32 StackIndex = INDEX_NONE;
		int32 PositionInStack = INDEX_NONE;
	};

	FText GetFunctionDisplayName(const UNiagaraNodeFunctionCall& Node)
	{
		return FText::FromString(Node.GetNodeTitle(ENodeTitleType::ListView).ToString().Replace(TEXT("\n"), TEXT(" ")));
	}

	/** Scratch pad scripts live inside the owning asset so their path differs between revisions; compare those by name. */
	FString GetScriptIdentity(const UNiagaraScript* Script)
	{
		if (Script == nullptr)
		{
			return FString();
		}
		return Script->IsAsset() ? Script->GetPathName() : Script->GetName();
	}

	/** Set Parameters nodes own a generated script whose name, and the function name derived from it, embed a guid. */
	bool IsGeneratedFunction(const UNiagaraNodeFunctionCall& OldNode, const UNiagaraNodeFunctionCall& NewNode)
	{
		return OldNode.IsA<UNiagaraNodeAssignment>() && NewNode.IsA<UNiagaraNodeAssignment>();
	}

	FText GetScriptVersionText(UNiagaraScript* Script, const FGuid& VersionGuid)
	{
		const FVersionedNiagaraScriptData* ScriptData = Script ? Script->GetScriptData(VersionGuid) : nullptr;
		if (ScriptData == nullptr)
		{
			return FText::FromString(VersionGuid.ToString());
		}
		return FText::Format(LOCTEXT("VersionFormat", "{0}.{1}"), ScriptData->Version.MajorVersion, ScriptData->Version.MinorVersion);
	}

	TArray<FInputValue> ReadInputs(const FFunctionContext& Context, UNiagaraNodeFunctionCall& Node)
	{
		TArray<FInputValue> Inputs;
		if (Node.FunctionScript == nullptr)
		{
			return Inputs;
		}

		const FCompileConstantResolver Resolver = Context.MakeResolver();
		TArray<FNiagaraVariable> InputVariables;
		TSet<FNiagaraVariable> HiddenVariables;
		FNiagaraStackGraphUtilities::GetStackFunctionInputs(Node, InputVariables, HiddenVariables, Resolver, FNiagaraStackGraphUtilities::ENiagaraGetStackFunctionInputPinsOptions::ModuleInputsOnly, false);

		TArray<FName> InputVariableNames;
		for (const FNiagaraVariable& InputVariable : InputVariables)
		{
			InputVariableNames.Add(InputVariable.GetName());
		}
		TArray<UEdGraphPin*> DefaultValuePins;
		DefaultValuePins.AddZeroed(InputVariables.Num());
		Node.FindParameterMapDefaultValuePins(InputVariableNames, Context.Usage, Resolver, DefaultValuePins);

		for (int32 InputIndex = 0; InputIndex < InputVariables.Num(); ++InputIndex)
		{
			const FNiagaraVariable& InputVariable = InputVariables[InputIndex];
			if (!InputVariable.IsValid())
			{
				continue;
			}

			FInputValue& Input = Inputs.AddDefaulted_GetRef();
			Input.Name = FNiagaraParameterHandle(InputVariable.GetName()).GetName();
			Input.Type = InputVariable.GetType();
			Input.bIsHidden = HiddenVariables.Contains(InputVariable);

			const FNiagaraParameterHandle AliasedHandle = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(InputVariable.GetName()), &Node);
			if (UEdGraphPin* OverridePin = FNiagaraStackGraphUtilities::GetStackFunctionInputOverridePin(Node, AliasedHandle))
			{
				Input.bIsOverride = true;
				if (OverridePin->LinkedTo.Num() == 0)
				{
					Input.Mode = EInputMode::Local;
					Input.LocalString = OverridePin->DefaultValue;

					// Typed data lets a pin value compare equal to the same value held as a rapid iteration parameter.
					const FNiagaraVariable PinVariable = UEdGraphSchema_Niagara::PinToNiagaraVariable(OverridePin);
					if (PinVariable.IsDataAllocated() && PinVariable.GetType() == Input.Type)
					{
						Input.LocalValue = PinVariable;
					}
				}
				else if (OverridePin->LinkedTo.Num() == 1)
				{
					UEdGraphNode* LinkedNode = OverridePin->LinkedTo[0]->GetOwningNode();
					if (LinkedNode->IsA<UNiagaraNodeParameterMapGet>())
					{
						Input.Mode = EInputMode::Linked;
						Input.LinkedName = OverridePin->LinkedTo[0]->PinName;
					}
					else if (UNiagaraNodeInput* InputNode = Cast<UNiagaraNodeInput>(LinkedNode))
					{
						if (InputNode->IsDataInterface())
						{
							Input.Mode = EInputMode::DataInterface;
							Input.DataInterface = InputNode->GetDataInterface();
						}
						else
						{
							Input.Mode = EInputMode::ObjectAsset;
							Input.ObjectAsset = InputNode->GetObjectAsset();
						}
					}
					else if (UNiagaraNodeCustomHlsl* ExpressionNode = Cast<UNiagaraNodeCustomHlsl>(LinkedNode))
					{
						Input.Mode = EInputMode::Expression;
						Input.Expression = ExpressionNode->GetCustomHlsl();
					}
					else if (UNiagaraNodeFunctionCall* DynamicInputNode = Cast<UNiagaraNodeFunctionCall>(LinkedNode))
					{
						Input.Mode = EInputMode::DynamicInput;
						Input.DynamicInputNode = DynamicInputNode;
					}
					else
					{
						Input.Mode = EInputMode::Invalid;
					}
				}
				else
				{
					Input.Mode = EInputMode::Invalid;
				}
				continue;
			}

			if (!FNiagaraStackGraphUtilities::IsRapidIterationType(Input.Type))
			{
				// Set Parameters keeps each target's authored default on the node rather than in a shared script.
				if (Node.IsA<UNiagaraNodeAssignment>() && DefaultValuePins[InputIndex] != nullptr)
				{
					Input.Mode = EInputMode::Local;
					Input.LocalString = DefaultValuePins[InputIndex]->DefaultValue;
					const FNiagaraVariable PinVariable = UEdGraphSchema_Niagara::PinToNiagaraVariable(DefaultValuePins[InputIndex]);
					if (PinVariable.IsDataAllocated() && PinVariable.GetType() == Input.Type)
					{
						Input.LocalValue = PinVariable;
					}
				}
				continue;
			}

			// Rapid iteration values at the module default are equivalent to no value, so both resolve to Local with the same data.
			Input.Mode = EInputMode::Local;
			Input.LocalValue = FNiagaraVariable(Input.Type, Input.Name);
			const FNiagaraVariable RapidIterationParameter = FNiagaraStackGraphUtilities::CreateRapidIterationParameter(Context.Owner->UniqueEmitterName, Context.Usage, AliasedHandle.GetParameterHandleString(), Input.Type);
			if (const uint8* RapidIterationData = Context.Script ? Context.Script->RapidIterationParameters.GetParameterData(RapidIterationParameter) : nullptr)
			{
				Input.bIsOverride = true;
				Input.LocalValue.SetData(RapidIterationData);
				continue;
			}

			if (DefaultValuePins[InputIndex] != nullptr)
			{
				// A connected default is computed inside the module, so its literal is unused and must not match an explicit value.
				if (DefaultValuePins[InputIndex]->LinkedTo.Num() > 0)
				{
					Input.LocalValue = FNiagaraVariable();
					Input.LocalString = LOCTEXT("LinkedModuleDefault", "Module default (linked)").ToString();
					continue;
				}
				const FNiagaraVariable DefaultVariable = UEdGraphSchema_Niagara::PinToNiagaraVariable(DefaultValuePins[InputIndex]);
				if (DefaultVariable.IsDataAllocated() && DefaultVariable.GetSizeInBytes() == Input.LocalValue.GetSizeInBytes())
				{
					Input.LocalValue.SetData(DefaultVariable.GetData());
				}
			}
			if (!Input.LocalValue.IsDataAllocated())
			{
				FNiagaraEditorUtilities::ResetVariableToDefaultValue(Input.LocalValue);
			}
		}
		return Inputs;
	}

	struct FSwitchValue
	{
		FString Value;
		FText DisplayText;
	};

	/** Enum switches store the enumerator's name, which for user defined enums is an internal one like NewEnumerator0. */
	FText GetSwitchDisplayText(const UEdGraphPin& SwitchPin)
	{
		if (const UEnum* Enum = Cast<UEnum>(SwitchPin.PinType.PinSubCategoryObject.Get()))
		{
			const int64 EnumValue = Enum->GetValueByNameString(SwitchPin.DefaultValue);
			if (EnumValue != INDEX_NONE)
			{
				return Enum->GetDisplayNameTextByValue(EnumValue);
			}
		}
		return FText::FromString(SwitchPin.DefaultValue);
	}

	TMap<FName, FSwitchValue> ReadStaticSwitches(const FFunctionContext& Context, const UNiagaraNodeFunctionCall& Node)
	{
		TMap<FName, FSwitchValue> Switches;
		FCompileConstantResolver Resolver = Context.MakeResolver();
		TArray<UEdGraphPin*> SwitchPins;
		TSet<UEdGraphPin*> HiddenSwitchPins;
		FNiagaraStackGraphUtilities::GetStackFunctionStaticSwitchPins(Node, SwitchPins, HiddenSwitchPins, Resolver);
		for (const UEdGraphPin* SwitchPin : SwitchPins)
		{
			Switches.Add(SwitchPin->PinName, { SwitchPin->DefaultValue, GetSwitchDisplayText(*SwitchPin) });
		}
		return Switches;
	}

	FText LocalValueToText(const FInputValue& Input)
	{
		return Input.LocalValue.IsDataAllocated() ? VariableValueToText(Input.LocalValue) : FText::FromString(Input.LocalString);
	}

	FText DescribeInput(const FInputValue& Input)
	{
		switch (Input.Mode)
		{
			case EInputMode::Default:		return LOCTEXT("DefaultMode", "Default");
			case EInputMode::Local:			return LocalValueToText(Input);
			case EInputMode::Linked:		return FText::Format(LOCTEXT("LinkedMode", "Linked: {0}"), FText::FromName(Input.LinkedName));
			case EInputMode::DynamicInput:	return FText::Format(LOCTEXT("DynamicMode", "Dynamic Input: {0}"), GetFunctionDisplayName(*Input.DynamicInputNode));
			case EInputMode::DataInterface:	return FText::Format(LOCTEXT("DataInterfaceMode", "Data Interface: {0}"), ObjectToText(Input.DataInterface));
			case EInputMode::ObjectAsset:	return FText::Format(LOCTEXT("ObjectMode", "Object: {0}"), ObjectToText(Input.ObjectAsset));
			case EInputMode::Expression:	return FText::Format(LOCTEXT("ExpressionMode", "Expression: {0}"), FText::FromString(Input.Expression));
			case EInputMode::Invalid:		return LOCTEXT("InvalidMode", "Invalid");
		}
		return FText();
	}

	bool AreLocalValuesEqual(const FInputValue& Old, const FInputValue& New)
	{
		if (Old.LocalValue.IsDataAllocated() && New.LocalValue.IsDataAllocated())
		{
			return Old.Type == New.Type && FMemory::Memcmp(Old.LocalValue.GetData(), New.LocalValue.GetData(), Old.LocalValue.GetSizeInBytes()) == 0;
		}
		return !Old.LocalValue.IsDataAllocated() && !New.LocalValue.IsDataAllocated() && Old.LocalString == New.LocalString;
	}

	void DiffFunction(const FFunctionContext& OldContext, UNiagaraNodeFunctionCall& OldNode, const FFunctionContext& NewContext, UNiagaraNodeFunctionCall& NewNode, FNiagaraDiffEntry& OutEntry);

	void DiffInput(const FFunctionContext& OldContext, const FInputValue& Old, const FFunctionContext& NewContext, const FInputValue& New, FNiagaraDiffEntry& OutParent)
	{
		const FText Label = FText::FromName(New.Name);
		const bool bCosmetic = Old.bIsHidden && New.bIsHidden;

		if (Old.Type != New.Type || Old.Mode != New.Mode)
		{
			FNiagaraDiffEntry& Entry = OutParent.AddChange(ENiagaraDiffCategory::Input, Label, DescribeInput(Old), DescribeInput(New));
			Entry.Locator.InputPath = New.Name.ToString();
			Entry.bCosmetic = bCosmetic;
			return;
		}

		FNiagaraDiffEntry& Entry = OutParent.AddChild(ENiagaraDiffKind::Container, ENiagaraDiffCategory::Input, Label);
		Entry.Locator.InputPath = New.Name.ToString();
		Entry.bCosmetic = bCosmetic;

		bool bChanged = false;
		switch (New.Mode)
		{
			case EInputMode::Local:			bChanged = !AreLocalValuesEqual(Old, New); break;
			case EInputMode::Linked:		bChanged = Old.LinkedName != New.LinkedName; break;
			case EInputMode::ObjectAsset:	bChanged = Old.ObjectAsset != New.ObjectAsset && ObjectToText(Old.ObjectAsset).ToString() != ObjectToText(New.ObjectAsset).ToString(); break;
			case EInputMode::Expression:	bChanged = !Old.Expression.Equals(New.Expression, ESearchCase::CaseSensitive); break;
			case EInputMode::DataInterface:	DiffObjects(Old.DataInterface, New.DataInterface, {}, Entry); break;
			case EInputMode::DynamicInput:
				Entry.Label = FText::Format(LOCTEXT("DynamicInputLabel", "{0} ({1})"), Label, GetFunctionDisplayName(*New.DynamicInputNode));
				DiffFunction(OldContext, *Old.DynamicInputNode, NewContext, *New.DynamicInputNode, Entry);
				break;
			default:
				break;
		}

		if (bChanged)
		{
			Entry.Kind = ENiagaraDiffKind::Changed;
			Entry.OldValue = DescribeInput(Old);
			Entry.NewValue = DescribeInput(New);
		}
	}

	void DiffFunction(const FFunctionContext& OldContext, UNiagaraNodeFunctionCall& OldNode, const FFunctionContext& NewContext, UNiagaraNodeFunctionCall& NewNode, FNiagaraDiffEntry& OutEntry)
	{
		// Generated scripts are diffed through their assignment targets below instead.
		const bool bIsGenerated = IsGeneratedFunction(OldNode, NewNode);
		const FString OldScriptIdentity = GetScriptIdentity(OldNode.FunctionScript);
		const FString NewScriptIdentity = GetScriptIdentity(NewNode.FunctionScript);
		if (!bIsGenerated && OldScriptIdentity != NewScriptIdentity)
		{
			OutEntry.AddChange(ENiagaraDiffCategory::Property, LOCTEXT("ScriptLabel", "Script"), FText::FromString(OldScriptIdentity), FText::FromString(NewScriptIdentity)).Locator.Setting = ENiagaraDiffSetting::ModuleScript;
		}
		else if (!bIsGenerated && OldNode.SelectedScriptVersion != NewNode.SelectedScriptVersion)
		{
			OutEntry.AddChange(ENiagaraDiffCategory::Property, LOCTEXT("VersionLabel", "Version"), GetScriptVersionText(OldNode.FunctionScript, OldNode.SelectedScriptVersion), GetScriptVersionText(NewNode.FunctionScript, NewNode.SelectedScriptVersion)).Locator.Setting = ENiagaraDiffSetting::ModuleVersion;
		}

		const TMap<FName, FSwitchValue> OldSwitches = ReadStaticSwitches(OldContext, OldNode);
		const TMap<FName, FSwitchValue> NewSwitches = ReadStaticSwitches(NewContext, NewNode);
		for (const TPair<FName, FSwitchValue>& NewSwitch : NewSwitches)
		{
			const FSwitchValue* OldValue = OldSwitches.Find(NewSwitch.Key);
			if (OldValue == nullptr)
			{
				FNiagaraDiffEntry& Entry = OutEntry.AddChild(ENiagaraDiffKind::Added, ENiagaraDiffCategory::Input, FText::FromName(NewSwitch.Key));
				Entry.Locator.InputPath = NewSwitch.Key.ToString();
				Entry.NewValue = NewSwitch.Value.DisplayText;
			}
			else if (OldValue->Value != NewSwitch.Value.Value)
			{
				FNiagaraDiffEntry& Entry = OutEntry.AddChange(ENiagaraDiffCategory::Input, FText::FromName(NewSwitch.Key), OldValue->DisplayText, NewSwitch.Value.DisplayText);
				Entry.Locator.InputPath = NewSwitch.Key.ToString();
			}
		}
		for (const TPair<FName, FSwitchValue>& OldSwitch : OldSwitches)
		{
			if (!NewSwitches.Contains(OldSwitch.Key))
			{
				FNiagaraDiffEntry& Entry = OutEntry.AddChild(ENiagaraDiffKind::Removed, ENiagaraDiffCategory::Input, FText::FromName(OldSwitch.Key));
				Entry.Locator.InputPath = OldSwitch.Key.ToString();
				Entry.OldValue = OldSwitch.Value.DisplayText;
			}
		}

		// Set Parameters targets are authored even when left at their default value, unlike ordinary module inputs.
		const bool bAddedInputsAreAuthored = bIsGenerated;
		const TArray<FInputValue> OldInputs = ReadInputs(OldContext, OldNode);
		const TArray<FInputValue> NewInputs = ReadInputs(NewContext, NewNode);
		for (const FInputValue& NewInput : NewInputs)
		{
			const FInputValue* OldInput = OldInputs.FindByPredicate([&NewInput](const FInputValue& Candidate) { return Candidate.Name == NewInput.Name; });
			if (OldInput != nullptr)
			{
				DiffInput(OldContext, *OldInput, NewContext, NewInput, OutEntry);
			}
			else if (NewInput.bIsOverride || bAddedInputsAreAuthored)
			{
				FNiagaraDiffEntry& Entry = OutEntry.AddChild(ENiagaraDiffKind::Added, ENiagaraDiffCategory::Input, FText::FromName(NewInput.Name));
				Entry.Locator.InputPath = NewInput.Name.ToString();
				Entry.NewValue = DescribeInput(NewInput);
			}
		}
		for (const FInputValue& OldInput : OldInputs)
		{
			const bool bStillExists = NewInputs.ContainsByPredicate([&OldInput](const FInputValue& Candidate) { return Candidate.Name == OldInput.Name; });
			if (!bStillExists && (OldInput.bIsOverride || bAddedInputsAreAuthored))
			{
				FNiagaraDiffEntry& Entry = OutEntry.AddChild(ENiagaraDiffKind::Removed, ENiagaraDiffCategory::Input, FText::FromName(OldInput.Name));
				Entry.Locator.InputPath = OldInput.Name.ToString();
				Entry.OldValue = DescribeInput(OldInput);
			}
		}
	}

	void DiffModule(const FFunctionContext& OldContext, UNiagaraNodeFunctionCall& OldNode, const FFunctionContext& NewContext, UNiagaraNodeFunctionCall& NewNode, FNiagaraDiffEntry& OutEntry)
	{
		const bool bOldEnabled = FNiagaraStackGraphUtilities::GetModuleIsEnabled(OldNode).Get(true);
		const bool bNewEnabled = FNiagaraStackGraphUtilities::GetModuleIsEnabled(NewNode).Get(true);
		if (bOldEnabled != bNewEnabled)
		{
			OutEntry.AddChange(ENiagaraDiffCategory::Property, LOCTEXT("EnabledLabel", "Enabled"), BoolToText(bOldEnabled), BoolToText(bNewEnabled)).Locator.Setting = ENiagaraDiffSetting::ModuleEnabled;
		}
		if (OldNode.GetFunctionName() != NewNode.GetFunctionName() && !IsGeneratedFunction(OldNode, NewNode))
		{
			OutEntry.AddChange(ENiagaraDiffCategory::Property, LOCTEXT("NameLabel", "Name"), FText::FromString(OldNode.GetFunctionName()), FText::FromString(NewNode.GetFunctionName())).Locator.Setting = ENiagaraDiffSetting::ModuleName;
		}
		DiffFunction(OldContext, OldNode, NewContext, NewNode, OutEntry);
	}

	void GatherModules(const FStackOwner& Owner, TArray<FModuleRef>& OutModules)
	{
		for (int32 StackIndex = 0; StackIndex < Owner.Stacks.Num(); ++StackIndex)
		{
			TArray<UNiagaraNodeFunctionCall*> ModuleNodes;
			FNiagaraStackGraphUtilities::GetOrderedModuleNodes(*Owner.Stacks[StackIndex].OutputNode, ModuleNodes);
			for (int32 Position = 0; Position < ModuleNodes.Num(); ++Position)
			{
				OutModules.Add({ ModuleNodes[Position], StackIndex, Position });
			}
		}
	}

	/** Fallback identity when node guids differ; some generated nodes, such as Set Parameters, have no function name. */
	FString GetModuleMatchKey(const UNiagaraNodeFunctionCall& Node)
	{
		const FString FunctionName = Node.GetFunctionName();
		return FunctionName.IsEmpty() ? GetFunctionDisplayName(Node).ToString() : FunctionName;
	}

	FString GetStackScopedMatchKey(const FStackSource& Stack, const UNiagaraNodeFunctionCall& Node)
	{
		return FString::Printf(TEXT("%d %s %s"), int32(Stack.Usage), *Stack.UsageId.ToString(), *GetModuleMatchKey(Node));
	}

	FText GetModulePositionText(const FStackSource& Stack, int32 Position)
	{
		return FText::Format(LOCTEXT("ModulePositionFormat", "{0} #{1}"), GetStackDisplayName(Stack.Usage), Position + 1);
	}

	bool IsSameStack(const FStackSource& Old, const FStackSource& New)
	{
		return Old.Usage == New.Usage && Old.UsageId == New.UsageId;
	}

	FNiagaraDiffEntry& AddModuleEntry(FModuleEntriesByStack& ModuleEntries, const FStackSource& Stack, ENiagaraDiffKind Kind, const UNiagaraNodeFunctionCall& Node)
	{
		TSharedRef<FNiagaraDiffEntry> ModuleEntry = MakeShared<FNiagaraDiffEntry>(Kind, ENiagaraDiffCategory::Module, GetFunctionDisplayName(Node));
		ModuleEntry->Locator.Usage = Stack.Usage;
		ModuleEntry->Locator.UsageId = Stack.UsageId;
		ModuleEntry->Locator.ModuleNodeGuid = Node.NodeGuid;
		ModuleEntry->Locator.bIsAssignmentModule = Node.IsA<UNiagaraNodeAssignment>();
		ModuleEntries.FindOrAdd(FStackKey(Stack.Usage, Stack.UsageId)).Add(ModuleEntry);
		return *ModuleEntry;
	}

	void AddStackSource(FStackOwner& Owner, UNiagaraGraph* Graph, ENiagaraScriptUsage Usage, const FGuid& UsageId, UNiagaraScript* Script)
	{
		UNiagaraNodeOutput* OutputNode = Graph ? Graph->FindEquivalentOutputNode(Usage, UsageId) : nullptr;
		if (OutputNode != nullptr)
		{
			Owner.Stacks.Add({ Usage, UsageId, OutputNode, Script });
		}
	}
}

namespace UE::Niagara::Diff
{
	FStackOwner FStackOwner::FromSystem(UNiagaraSystem& InSystem)
	{
		using namespace NiagaraStackDifferPrivate;

		FStackOwner Owner;
		Owner.System = &InSystem;

		UNiagaraScriptSource* Source = Cast<UNiagaraScriptSource>(InSystem.GetSystemSpawnScript()->GetLatestSource());
		UNiagaraGraph* Graph = Source ? Source->NodeGraph.Get() : nullptr;
		AddStackSource(Owner, Graph, ENiagaraScriptUsage::SystemSpawnScript, FGuid(), InSystem.GetSystemSpawnScript());
		AddStackSource(Owner, Graph, ENiagaraScriptUsage::SystemUpdateScript, FGuid(), InSystem.GetSystemUpdateScript());
		return Owner;
	}

	FStackOwner FStackOwner::FromEmitter(UNiagaraSystem* InOwningSystem, const FVersionedNiagaraEmitter& InEmitter)
	{
		using namespace NiagaraStackDifferPrivate;

		FStackOwner Owner;
		Owner.System = InOwningSystem;
		Owner.Emitter = InEmitter;

		FVersionedNiagaraEmitterData* EmitterData = InEmitter.GetEmitterData();
		if (InEmitter.Emitter == nullptr || EmitterData == nullptr)
		{
			return Owner;
		}
		Owner.UniqueEmitterName = InEmitter.Emitter->GetUniqueEmitterName();

		UNiagaraScriptSource* Source = Cast<UNiagaraScriptSource>(EmitterData->GraphSource);
		UNiagaraGraph* Graph = Source ? Source->NodeGraph.Get() : nullptr;
		AddStackSource(Owner, Graph, ENiagaraScriptUsage::EmitterSpawnScript, FGuid(), EmitterData->EmitterSpawnScriptProps.Script);
		AddStackSource(Owner, Graph, ENiagaraScriptUsage::EmitterUpdateScript, FGuid(), EmitterData->EmitterUpdateScriptProps.Script);
		AddStackSource(Owner, Graph, ENiagaraScriptUsage::ParticleSpawnScript, FGuid(), EmitterData->SpawnScriptProps.Script);
		AddStackSource(Owner, Graph, ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), EmitterData->UpdateScriptProps.Script);
		for (const FNiagaraEventScriptProperties& EventHandler : EmitterData->GetEventHandlers())
		{
			if (EventHandler.Script != nullptr)
			{
				AddStackSource(Owner, Graph, ENiagaraScriptUsage::ParticleEventScript, EventHandler.Script->GetUsageId(), EventHandler.Script);
			}
		}
		for (const UNiagaraSimulationStageBase* SimulationStage : EmitterData->GetSimulationStages())
		{
			if (SimulationStage != nullptr && SimulationStage->Script != nullptr)
			{
				AddStackSource(Owner, Graph, ENiagaraScriptUsage::ParticleSimulationStageScript, SimulationStage->Script->GetUsageId(), SimulationStage->Script);
			}
		}
		return Owner;
	}

	FModuleEntriesByStack DiffStacks(const FStackOwner& OldOwner, const FStackOwner& NewOwner)
	{
		using namespace NiagaraStackDifferPrivate;

		FModuleEntriesByStack ModuleEntries;
		TArray<FModuleRef> OldModules;
		TArray<FModuleRef> NewModules;
		GatherModules(OldOwner, OldModules);
		GatherModules(NewOwner, NewModules);

		// Name fallbacks stay within a stack; a module moved across stacks keeps its node guid and still matches.
		TArray<FGuid> OldIds;
		TArray<FString> OldKeys;
		for (const FModuleRef& Module : OldModules)
		{
			OldIds.Add(Module.Node->NodeGuid);
			OldKeys.Add(GetStackScopedMatchKey(OldOwner.Stacks[Module.StackIndex], *Module.Node));
		}
		TArray<FGuid> NewIds;
		TArray<FString> NewKeys;
		for (const FModuleRef& Module : NewModules)
		{
			NewIds.Add(Module.Node->NodeGuid);
			NewKeys.Add(GetStackScopedMatchKey(NewOwner.Stacks[Module.StackIndex], *Module.Node));
		}
		const FMatchResult Match = MatchItems(OldIds, NewIds, OldKeys, NewKeys);

		// Reordering is only meaningful within a stack; cross-stack pairs are always moves.
		TSet<int32> MovedWithinStack;
		for (int32 NewStackIndex = 0; NewStackIndex < NewOwner.Stacks.Num(); ++NewStackIndex)
		{
			FMatchResult StackMatch;
			for (const TPair<int32, int32>& Pair : Match.Matched)
			{
				const FModuleRef& OldModule = OldModules[Pair.Key];
				const FModuleRef& NewModule = NewModules[Pair.Value];
				if (NewModule.StackIndex == NewStackIndex && IsSameStack(OldOwner.Stacks[OldModule.StackIndex], NewOwner.Stacks[NewStackIndex]))
				{
					StackMatch.Matched.Emplace(Pair.Key, Pair.Value);
				}
			}
			ComputeMoves(StackMatch);
			MovedWithinStack.Append(StackMatch.MovedNew);
		}

		for (const TPair<int32, int32>& Pair : Match.Matched)
		{
			const FModuleRef& OldModule = OldModules[Pair.Key];
			const FModuleRef& NewModule = NewModules[Pair.Value];
			const FStackSource& OldStack = OldOwner.Stacks[OldModule.StackIndex];
			const FStackSource& NewStack = NewOwner.Stacks[NewModule.StackIndex];

			FNiagaraDiffEntry& ModuleEntry = AddModuleEntry(ModuleEntries, NewStack, ENiagaraDiffKind::Container, *NewModule.Node);
			ModuleEntry.Locator.OldItemId = OldModule.Node->NodeGuid != NewModule.Node->NodeGuid ? OldModule.Node->NodeGuid : FGuid();
			if (!IsSameStack(OldStack, NewStack) || MovedWithinStack.Contains(Pair.Value))
			{
				ModuleEntry.Kind = ENiagaraDiffKind::Moved;
				ModuleEntry.OldValue = GetModulePositionText(OldStack, OldModule.PositionInStack);
				ModuleEntry.NewValue = GetModulePositionText(NewStack, NewModule.PositionInStack);
			}

			const FFunctionContext OldContext{ &OldOwner, OldStack.Script, OldStack.Usage };
			const FFunctionContext NewContext{ &NewOwner, NewStack.Script, NewStack.Usage };
			DiffModule(OldContext, *OldModule.Node, NewContext, *NewModule.Node, ModuleEntry);
		}

		for (const int32 NewIndex : Match.Added)
		{
			const FModuleRef& NewModule = NewModules[NewIndex];
			const FStackSource& NewStack = NewOwner.Stacks[NewModule.StackIndex];
			AddModuleEntry(ModuleEntries, NewStack, ENiagaraDiffKind::Added, *NewModule.Node).NewValue = GetModulePositionText(NewStack, NewModule.PositionInStack);
		}

		for (const int32 OldIndex : Match.Removed)
		{
			const FModuleRef& OldModule = OldModules[OldIndex];
			const FStackSource& OldStack = OldOwner.Stacks[OldModule.StackIndex];
			AddModuleEntry(ModuleEntries, OldStack, ENiagaraDiffKind::Removed, *OldModule.Node).OldValue = GetModulePositionText(OldStack, OldModule.PositionInStack);
		}
		return ModuleEntries;
	}

	FString GetModulePairingKey(const UNiagaraNodeFunctionCall& Node)
	{
		return NiagaraStackDifferPrivate::GetModuleMatchKey(Node);
	}

	FText GetStackDisplayName(ENiagaraScriptUsage Usage)
	{
		switch (Usage)
		{
			case ENiagaraScriptUsage::SystemSpawnScript:				return LOCTEXT("SystemSpawn", "System Spawn");
			case ENiagaraScriptUsage::SystemUpdateScript:				return LOCTEXT("SystemUpdate", "System Update");
			case ENiagaraScriptUsage::EmitterSpawnScript:				return LOCTEXT("EmitterSpawn", "Emitter Spawn");
			case ENiagaraScriptUsage::EmitterUpdateScript:				return LOCTEXT("EmitterUpdate", "Emitter Update");
			case ENiagaraScriptUsage::ParticleSpawnScript:				return LOCTEXT("ParticleSpawn", "Particle Spawn");
			case ENiagaraScriptUsage::ParticleUpdateScript:				return LOCTEXT("ParticleUpdate", "Particle Update");
			case ENiagaraScriptUsage::ParticleEventScript:				return LOCTEXT("EventHandler", "Event Handler");
			case ENiagaraScriptUsage::ParticleSimulationStageScript:	return LOCTEXT("SimulationStage", "Simulation Stage");
			default:													return UEnum::GetDisplayValueAsText(Usage);
		}
	}
}

#undef LOCTEXT_NAMESPACE
