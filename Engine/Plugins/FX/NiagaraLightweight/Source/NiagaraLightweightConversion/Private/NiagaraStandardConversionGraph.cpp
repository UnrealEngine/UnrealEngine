// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraStandardConversionGraph.h"

#include "EdGraphSchema_Niagara.h"
#include "NiagaraConstants.h"
#include "NiagaraDataInterfaceColorCurve.h"
#include "NiagaraDataInterfaceCurve.h"
#include "NiagaraDataInterfaceVector2DCurve.h"
#include "NiagaraDataInterfaceVectorCurve.h"
#include "NiagaraEmitter.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeAssignment.h"
#include "NiagaraNodeCustomHlsl.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraParameterCollection.h"
#include "NiagaraParameterMapHistory.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraScriptVariable.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemFactoryNew.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

namespace NiagaraStandardConversion::Graph
{
	const TCHAR* RandomFloatPath = TEXT("/Niagara/DynamicInputs/UniformRange/V2/RandomRangeFloat.RandomRangeFloat");
	const TCHAR* RandomIntPath = TEXT("/Niagara/DynamicInputs/UniformRange/V2/RandomRangeInt.RandomRangeInt");
	const TCHAR* RandomVector2Path = TEXT("/Niagara/DynamicInputs/UniformRange/V2/RandomRangeVector2D.RandomRangeVector2D");
	const TCHAR* RandomVectorPath = TEXT("/Niagara/DynamicInputs/UniformRange/V2/RandomRangeVector.RandomRangeVector");

	FName ModuleInputName(const TCHAR* InputName)
	{
		const FString Name(InputName);
		return FName(Name.StartsWith(TEXT("Module.")) ? Name : TEXT("Module.") + Name);
	}

	bool MatchesType(const FNiagaraTypeDefinition& Actual, const FNiagaraTypeDefinition& Expected)
	{
		return Actual == Expected || (Actual.IsStatic() && Actual == Expected.ToStaticDef());
	}

	template<typename TValue>
	FNiagaraVariable MakeLiteral(const FNiagaraTypeDefinition& Type, const TValue& Value)
	{
		FNiagaraVariable Variable(Type, NAME_None);
		Variable.SetData(reinterpret_cast<const uint8*>(&Value));
		return Variable;
	}

	bool FindEnumValue(const UEnum& Enum, const FString& Name, int32& OutValue)
	{
		TOptional<int32> Match;
		for (int32 Index = 0; Index < Enum.NumEnums(); ++Index)
		{
			if (Enum.HasMetaData(TEXT("Hidden"), Index))
			{
				continue;
			}
			if (Enum.GetNameStringByIndex(Index) == Name || Enum.GetNameByIndex(Index).ToString() == Name ||
				Enum.GetDisplayNameTextByIndex(Index).BuildSourceString() == Name)
			{
				const int64 Value = Enum.GetValueByIndex(Index);
				if (Value < MIN_int32 || Value > MAX_int32 || (Match.IsSet() && Match.GetValue() != Value))
				{
					return false;
				}
				Match = int32(Value);
			}
		}
		if (!Match.IsSet())
		{
			return false;
		}
		OutValue = Match.GetValue();
		return true;
	}

	bool CanPreserveCurveGrid(int32 Samples)
	{
		// Curve DIs rebuild a fixed 128-entry LUT on load. Every source knot must lie on that grid.
		return Samples >= 2 && Samples <= UNiagaraDataInterfaceCurveBase::CurveLUTDefaultWidth
			&& (UNiagaraDataInterfaceCurveBase::CurveLUTDefaultWidth - 1) % (Samples - 1) == 0;
	}

	void BuildSampledCurve(FRichCurve& Curve, TConstArrayView<float> Values, int32 Channels, int32 Channel, FVector2f TimeRange)
	{
		Curve.Reset();
		Curve.PreInfinityExtrap = RCCE_Constant;
		Curve.PostInfinityExtrap = RCCE_Constant;
		const int32 Samples = Values.Num() / Channels;
		for (int32 Index = 0; Index < Samples; ++Index)
		{
			const float Time = FMath::Lerp(TimeRange.X, TimeRange.Y, float(Index) / float(Samples - 1));
			const FKeyHandle Key = Curve.AddKey(Time, Values[Index * Channels + Channel]);
			Curve.SetKeyInterpMode(Key, RCIM_Linear);
		}
	}

	template<typename TValue>
	TArray<float> FlattenValues(TConstArrayView<TValue> Values, int32 Channels)
	{
		TArray<float> Result;
		Result.Reserve(Values.Num() * Channels);
		for (const TValue& Value : Values)
		{
			for (int32 Channel = 0; Channel < Channels; ++Channel)
			{
				Result.Add(Value[Channel]);
			}
		}
		return Result;
	}

	bool IsUpstream(const UEdGraphNode& Source, const UEdGraphNode& Consumer)
	{
		TArray<const UEdGraphNode*> Pending = { &Consumer };
		TSet<const UEdGraphNode*> Visited;
		while (!Pending.IsEmpty())
		{
			const UEdGraphNode* Node = Pending.Pop(EAllowShrinking::No);
			if (Node == &Source)
			{
				return true;
			}
			if (Visited.Contains(Node))
			{
				continue;
			}
			Visited.Add(Node);
			for (UEdGraphPin* Pin : Node->Pins)
			{
				if (Pin->Direction == EGPD_Input)
				{
					for (UEdGraphPin* Linked : Pin->LinkedTo)
					{
						Pending.Add(Linked->GetOwningNode());
					}
				}
			}
		}
		return false;
	}
}

namespace NiagaraStandardConversion
{
FGraphBuilder::FGraphBuilder(UNiagaraEmitter& InEmitter, TArray<FString>& OutErrors, TArray<FString>& OutWarnings, const UNiagaraSystem* SourceSystem)
	: Emitter(InEmitter)
	, Errors(OutErrors)
	, Warnings(OutWarnings)
{
	// The current traversal cache requires a top-level system context even when inspecting
	// a detached emitter. Without one it silently reports valid inputs (e.g. Random Minimum)
	// as hidden. Use a private transient system, never insert into or dirty the user's system.
	if (Emitter.GetOuter() == GetTransientPackage())
	{
		TraversalContext.Reset(NewObject<UNiagaraSystem>(GetTransientPackage(), NAME_None, RF_Transient));
		UNiagaraSystemFactoryNew::InitializeSystem(TraversalContext.Get(), true);
		if (SourceSystem)
		{
			SourceSystem->GetExposedParameters().CopyParametersTo(TraversalContext->GetExposedParameters(), false);
			TArray<FNiagaraVariable> Parameters;
			SourceSystem->GetExposedParameters().GetParameters(Parameters);
			for (const FNiagaraVariable& Parameter : Parameters)
			{
				if (Parameter.GetName().ToString().StartsWith(TEXT("User.")))
				{
					UserBindings.Add(Parameter);
				}
			}
			for (const UNiagaraScript* SystemScript : { SourceSystem->GetSystemSpawnScript(), SourceSystem->GetSystemUpdateScript() })
			{
				if (!SystemScript)
				{
					continue;
				}
				for (const FNiagaraVariableBase& Attribute : SystemScript->GetVMExecutableData().Attributes)
				{
					if (Attribute.IsInNameSpace(FNiagaraConstants::SystemNamespaceString))
					{
						SystemBindings.Add(Attribute);
					}
				}
			}
		}
		if (!Emitter.Rename(nullptr, TraversalContext.Get(), REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty))
		{
			Error(nullptr, TEXT("Traversal context"), TEXT("Could not attach detached candidate to its private traversal context."));
		}
	}
	else
	{
		Error(nullptr, TEXT("Traversal context"), TEXT("Graph builder requires a detached transient candidate, not an existing asset emitter."));
	}
}

bool FGraphBuilder::Error(const UNiagaraNodeFunctionCall* Node, const TCHAR* InputName, const FString& Message)
{
	Errors.Add(FString::Printf(TEXT("%s / %s: %s"), Node ? *Node->GetName() : *Emitter.GetName(), InputName, *Message));
	return false;
}

UNiagaraNodeOutput* FGraphBuilder::FindOutput(ENiagaraScriptUsage Usage, const TCHAR* Context)
{
	FVersionedNiagaraEmitterData* EmitterData = Emitter.GetLatestEmitterData();
	UNiagaraScriptSource* Source = EmitterData ? Cast<UNiagaraScriptSource>(EmitterData->GraphSource) : nullptr;
	UNiagaraGraph* Graph = Source ? Source->NodeGraph.Get() : nullptr;
	UNiagaraNodeOutput* Output = nullptr;
	if (Graph)
	{
		for (UEdGraphNode* GraphNode : Graph->Nodes)
		{
			UNiagaraNodeOutput* Candidate = Cast<UNiagaraNodeOutput>(GraphNode);
			if (Candidate && Candidate->GetUsage() == Usage && !Candidate->GetUsageId().IsValid())
			{
				if (Output)
				{
					Error(nullptr, Context, TEXT("Detached emitter has ambiguous output nodes."));
					return nullptr;
				}
				Output = Candidate;
			}
		}
	}
	if (!Output || !Cast<UEdGraphSchema_Niagara>(Graph->GetSchema()))
	{
		Error(nullptr, Context, TEXT("Detached emitter is missing the requested Niagara stack output."));
		return nullptr;
	}
	return Output;
}

UNiagaraNodeFunctionCall* FGraphBuilder::AddModule(const TCHAR* AssetPath, ENiagaraScriptUsage Usage)
{
	if (!FString(AssetPath).StartsWith(TEXT("/Niagara/")))
	{
		Error(nullptr, AssetPath, TEXT("Convert to Standard only authors existing Niagara module assets."));
		return nullptr;
	}
	UNiagaraScript* Script = LoadObject<UNiagaraScript>(nullptr, AssetPath);
	if (!Script || Script->GetUsage() != ENiagaraScriptUsage::Module)
	{
		Error(nullptr, AssetPath, TEXT("Required Niagara module script could not be loaded."));
		return nullptr;
	}
	const FGuid Version = Script->IsVersioningEnabled() ? Script->GetExposedVersion().VersionGuid : FGuid();
	const FVersionedNiagaraScriptData* ScriptData = Script->GetScriptData(Version);
	if (!ScriptData || !UNiagaraScript::IsSupportedUsageContextForBitmask(ScriptData->ModuleUsageBitmask, Usage))
	{
		Error(nullptr, AssetPath, TEXT("Module's exposed version does not support the requested stack usage."));
		return nullptr;
	}
	UNiagaraNodeOutput* Output = FindOutput(Usage, AssetPath);
	if (!Output)
	{
		return nullptr;
	}
	UNiagaraNodeFunctionCall* Node = FNiagaraStackGraphUtilities::AddScriptModuleToStack(Script, *Output, INDEX_NONE, FString(), Version);
	if (!Node || !Node->GetCalledGraph() || Node->SelectedScriptVersion != Version)
	{
		Error(Node, AssetPath, TEXT("Failed to author the module using its exposed version GUID."));
		return nullptr;
	}
	NodeUsages.Add(Node, Usage);
	return Node;
}

bool FGraphBuilder::ResolveInput(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, FNiagaraVariable& OutVariable, UEdGraphPin*& OutStaticPin, UNiagaraScriptVariable*& OutScriptVariable, bool bRequireActive)
{
	OutStaticPin = nullptr;
	OutScriptVariable = nullptr;
	UNiagaraGraph* Graph = Node.GetCalledGraph();
	const ENiagaraScriptUsage* Usage = NodeUsages.Find(&Node);
	if (!Graph || !Usage || !Cast<UEdGraphSchema_Niagara>(Graph->GetSchema()))
	{
		return Error(&Node, InputName, TEXT("Function is not owned by this builder or has no Niagara script graph."));
	}
	FCompileConstantResolver Resolver(FVersionedNiagaraEmitter(&Emitter, Emitter.GetExposedVersion().VersionGuid), *Usage);
	TArray<UEdGraphPin*> StaticPins;
	TSet<UEdGraphPin*> HiddenStaticPins;
	FNiagaraStackGraphUtilities::GetStackFunctionStaticSwitchPins(Node, StaticPins, HiddenStaticPins, Resolver);
	const FName FullName = NiagaraStandardConversion::Graph::ModuleInputName(InputName);
	const FName ShortName(*FullName.ToString().RightChop(7));
	for (UEdGraphPin* Pin : StaticPins)
	{
		if (Pin && (Pin->PinName == FullName || Pin->PinName == ShortName))
		{
			if (bRequireActive && HiddenStaticPins.Contains(Pin))
			{
				return Error(&Node, InputName, TEXT("Static switch is inactive; configure its parent switches first."));
			}
			OutStaticPin = Pin;
			OutVariable = FNiagaraVariable(UEdGraphSchema_Niagara::PinToTypeDefinition(Pin), Pin->PinName);
			OutScriptVariable = Graph->GetScriptVariable(Pin->PinName);
			return true;
		}
	}
	OutScriptVariable = Graph->GetScriptVariable(FullName);
	if (!OutScriptVariable || OutScriptVariable->GetIsStaticSwitch())
	{
		TArray<FString> Available;
		for (UEdGraphPin* Pin : StaticPins)
		{
			if (Pin)
			{
				Available.AddUnique(Pin->PinName.ToString());
			}
		}
		for (const UNiagaraGraph::FScriptVariableMap::ElementType& Entry : Graph->GetAllMetaData())
		{
			if (Entry.Key.GetName().ToString().StartsWith(TEXT("Module.")))
			{
				Available.AddUnique(Entry.Key.GetName().ToString());
			}
		}
		Available.Sort();
		return Error(&Node, InputName, TEXT("No matching Module input metadata or exposed static switch exists in the selected script version. Available: ") +
			FString::Join(Available, TEXT(", ")));
	}
	OutVariable = OutScriptVariable->Variable;
	if (bRequireActive)
	{
		TArray<FNiagaraVariable> ActiveInputs;
		TSet<FNiagaraVariable> HiddenInputs;
		FNiagaraStackGraphUtilities::GetStackFunctionInputs(Node, ActiveInputs, HiddenInputs, Resolver, FNiagaraStackGraphUtilities::ENiagaraGetStackFunctionInputPinsOptions::ModuleInputsOnly);
		if (!ActiveInputs.Contains(OutVariable) || HiddenInputs.Contains(OutVariable))
		{
			return Error(&Node, InputName, TEXT("Input is inactive in the selected switch configuration; configure static switches first."));
		}
	}
	return true;
}

UEdGraphPin* FGraphBuilder::OverridePin(UNiagaraNodeFunctionCall& Node, const FNiagaraVariable& Variable, const UNiagaraScriptVariable* ScriptVariable)
{
	const FNiagaraParameterHandle Handle = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(Variable.GetName()), &Node);
	UEdGraphPin& Pin = FNiagaraStackGraphUtilities::GetOrCreateStackFunctionInputOverridePin(Node, Handle, Variable.GetType(), ScriptVariable ? ScriptVariable->Metadata.GetVariableGuid() : FGuid(), FGuid());
	if (!Pin.LinkedTo.IsEmpty())
	{
		Error(&Node, *Variable.GetName().ToString(), TEXT("Input already has a linked override; refusing to orphan previously authored nodes."));
		return nullptr;
	}
	return &Pin;
}

bool FGraphBuilder::SetLiteral(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, const FNiagaraVariable& Value)
{
	FNiagaraVariable Input;
	UEdGraphPin* StaticPin = nullptr;
	UNiagaraScriptVariable* ScriptVariable = nullptr;
	if (!ResolveInput(Node, InputName, Input, StaticPin, ScriptVariable))
	{
		return false;
	}
	if (!NiagaraStandardConversion::Graph::MatchesType(Input.GetType(), Value.GetType()))
	{
		return Error(&Node, InputName, FString::Printf(TEXT("Type mismatch: script expects %s, writer supplied %s."), *Input.GetType().GetName(), *Value.GetType().GetName()));
	}
	const UEdGraphSchema_Niagara* Schema = Cast<UEdGraphSchema_Niagara>(Node.GetGraph()->GetSchema());
	FString DefaultValue;
	if (!Schema || !Schema->TryGetPinDefaultValueFromNiagaraVariable(Value, DefaultValue))
	{
		return Error(&Node, InputName, TEXT("Niagara schema cannot serialize this literal."));
	}
	// Editor vector/quaternion utilities format pin defaults to only three decimal places.
	// Keep their accepted syntax, but use enough significant digits to round-trip float32.
	const FNiagaraTypeDefinition Type = Value.GetType();
	const int32 Channels = Type == FNiagaraTypeDefinition::GetFloatDef() ? 1 :
		Type == FNiagaraTypeDefinition::GetVec2Def() ? 2 :
		(Type == FNiagaraTypeDefinition::GetVec3Def() || Type == FNiagaraTypeDefinition::GetPositionDef()) ? 3 :
		(Type == FNiagaraTypeDefinition::GetVec4Def() || Type == FNiagaraTypeDefinition::GetQuatDef() || Type == FNiagaraTypeDefinition::GetColorDef()) ? 4 : 0;
	if (Channels > 0)
	{
		if (!Value.IsDataAllocated() || Value.GetSizeInBytes() != Channels * sizeof(float))
		{
			return Error(&Node, InputName, TEXT("Numeric literal has invalid storage."));
		}
		TArray<FString> Parts;
		const float* Components = reinterpret_cast<const float*>(Value.GetData());
		for (int32 Channel = 0; Channel < Channels; ++Channel)
		{
			if (!FMath::IsFinite(Components[Channel])) { return Error(&Node, InputName, TEXT("Numeric literal must be finite.")); }
			Parts.Add(FString::Printf(TEXT("%.9g"), Components[Channel]));
		}
		DefaultValue = Type == FNiagaraTypeDefinition::GetVec2Def() ?
			FString::Printf(TEXT("(X=%s, Y=%s)"), *Parts[0], *Parts[1]) :
			Type == FNiagaraTypeDefinition::GetColorDef() ?
			FString::Printf(TEXT("(R=%s,G=%s,B=%s,A=%s)"), *Parts[0], *Parts[1], *Parts[2], *Parts[3]) :
			FString::Join(Parts, TEXT(","));
	}
	UEdGraphPin* Pin = StaticPin ? StaticPin : OverridePin(Node, Input, ScriptVariable);
	if (!Pin || !Pin->LinkedTo.IsEmpty())
	{
		return Error(&Node, InputName, TEXT("Literal input pin is unavailable or already linked."));
	}
	Schema->TrySetDefaultValue(*Pin, DefaultValue);
	if (Pin->DefaultValue != DefaultValue)
	{
		return Error(&Node, InputName, TEXT("Niagara schema rejected the literal default."));
	}
	if (Channels > 0)
	{
		const FNiagaraVariable RoundTrip = UEdGraphSchema_Niagara::PinToNiagaraVariable(Pin, true);
		if (!RoundTrip.IsDataAllocated() || RoundTrip.GetSizeInBytes() != Value.GetSizeInBytes() ||
			FMemory::Memcmp(RoundTrip.GetData(), Value.GetData(), Value.GetSizeInBytes()) != 0)
		{
			return Error(&Node, InputName, TEXT("Niagara pin parsing changed the numeric literal; conversion requires lossless float32 storage."));
		}
	}
	return true;
}

bool FGraphBuilder::SetEnum(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, const TCHAR* DisplayValue)
{
	FNiagaraVariable Input;
	UEdGraphPin* StaticPin = nullptr;
	UNiagaraScriptVariable* ScriptVariable = nullptr;
	if (!ResolveInput(Node, InputName, Input, StaticPin, ScriptVariable))
	{
		return false;
	}
	int32 EnumValue = INDEX_NONE;
	if (const UEnum* Enum = Input.GetType().GetEnum())
	{
		if (!NiagaraStandardConversion::Graph::FindEnumValue(*Enum, DisplayValue, EnumValue))
		{
			TArray<FString> Choices;
			for (int32 Index = 0; Index < Enum->NumEnums(); ++Index)
			{
				if (!Enum->HasMetaData(TEXT("Hidden"), Index))
				{
					Choices.Add(Enum->GetDisplayNameTextByIndex(Index).ToString());
				}
			}
			return Error(&Node, InputName, FString::Printf(TEXT("Enum has no unambiguous entry named '%s'. Available: %s"),
				DisplayValue, *FString::Join(Choices, TEXT(", "))));
		}
	}
	else if (ScriptVariable && NiagaraStandardConversion::Graph::MatchesType(Input.GetType(), FNiagaraTypeDefinition::GetIntDef()) && ScriptVariable->Metadata.WidgetCustomization.WidgetType == ENiagaraInputWidgetType::EnumStyle)
	{
		const TArray<FNiagaraWidgetNamedIntegerInputValue>& Entries = ScriptVariable->Metadata.WidgetCustomization.EnumStyleDropdownValues;
		for (int32 Index = 0; Index < Entries.Num(); ++Index)
		{
			if (Entries[Index].DisplayName.BuildSourceString() == DisplayValue)
			{
				if (EnumValue != INDEX_NONE)
				{
					return Error(&Node, InputName, TEXT("Integer enum metadata contains ambiguous display names."));
				}
				EnumValue = Index;
			}
		}
		if (EnumValue == INDEX_NONE)
		{
			TArray<FString> Choices;
			for (const FNiagaraWidgetNamedIntegerInputValue& Entry : Entries)
			{
				Choices.Add(Entry.DisplayName.ToString());
			}
			return Error(&Node, InputName, FString::Printf(TEXT("Integer enum metadata has no entry named '%s'. Available: %s"),
				DisplayValue, *FString::Join(Choices, TEXT(", "))));
		}
	}
	else
	{
		return Error(&Node, InputName, TEXT("Input is neither an enum nor an explicitly named integer enum."));
	}
	return SetLiteral(Node, InputName, NiagaraStandardConversion::Graph::MakeLiteral(Input.GetType().RemoveStaticDef(), EnumValue));
}

bool FGraphBuilder::SetBool(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, bool Value)
{
	FNiagaraBool BoolValue;
	BoolValue.SetValue(Value);
	return SetLiteral(Node, InputName, NiagaraStandardConversion::Graph::MakeLiteral(FNiagaraTypeDefinition::GetBoolDef(), BoolValue));
}

bool FGraphBuilder::SetFloat(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, float Value)
{
	if (!FMath::IsFinite(Value))
	{
		return Error(&Node, InputName, TEXT("Non-finite float cannot be converted."));
	}
	return SetLiteral(Node, InputName, NiagaraStandardConversion::Graph::MakeLiteral(FNiagaraTypeDefinition::GetFloatDef(), Value));
}

bool FGraphBuilder::SetInt(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, int32 Value)
{
	return SetLiteral(Node, InputName, NiagaraStandardConversion::Graph::MakeLiteral(FNiagaraTypeDefinition::GetIntDef(), Value));
}

bool FGraphBuilder::SetVector2(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, FVector2f Value)
{
	if (!FMath::IsFinite(Value.X) || !FMath::IsFinite(Value.Y))
	{
		return Error(&Node, InputName, TEXT("Non-finite vector cannot be converted."));
	}
	return SetLiteral(Node, InputName, NiagaraStandardConversion::Graph::MakeLiteral(FNiagaraTypeDefinition::GetVec2Def(), Value));
}

bool FGraphBuilder::SetVector(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, FVector3f Value)
{
	if (!FMath::IsFinite(Value.X) || !FMath::IsFinite(Value.Y) || !FMath::IsFinite(Value.Z))
	{
		return Error(&Node, InputName, TEXT("Non-finite vector cannot be converted."));
	}
	return SetLiteral(Node, InputName, NiagaraStandardConversion::Graph::MakeLiteral(FNiagaraTypeDefinition::GetVec3Def(), Value));
}

bool FGraphBuilder::SetEditCondition(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, bool bEnabled)
{
	FNiagaraVariable Input;
	UEdGraphPin* StaticPin = nullptr;
	UNiagaraScriptVariable* ScriptVariable = nullptr;
	if (!ResolveInput(Node, InputName, Input, StaticPin, ScriptVariable, false))
	{
		return false;
	}
	if (!ScriptVariable || ScriptVariable->Metadata.EditCondition.InputName.IsNone())
	{
		return Error(&Node, InputName, TEXT("Input has no edit-condition metadata."));
	}
	const FNiagaraInputConditionMetadata& Condition = ScriptVariable->Metadata.EditCondition;
	bool bTarget = true;
	if (Condition.TargetValues.Num() > 1 || (Condition.TargetValues.Num() == 1 && Condition.TargetValues[0] != TEXT("true") && Condition.TargetValues[0] != TEXT("false")))
	{
		return Error(&Node, InputName, TEXT("Only explicit boolean edit conditions can be converted."));
	}
	if (Condition.TargetValues.Num() == 1)
	{
		bTarget = Condition.TargetValues[0] == TEXT("true");
	}
	return SetBool(Node, *Condition.InputName.ToString(), bEnabled ? bTarget : !bTarget);
}

bool FGraphBuilder::ValidateRead(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, FNiagaraVariableBase Value)
{
	const ENiagaraScriptUsage* Usage = NodeUsages.Find(&Node);
	if (!Usage || Value.GetName().ToString().Contains(TEXT("LightweightPromotion")))
	{
		return Error(&Node, InputName, TEXT("Conversion cannot introduce helper attributes."));
	}
	if (IsSourceBinding(Value)) { return true; }
	bool bInitializer = false, bParticleState = false, bSolver = false;
	for (const TPair<const UNiagaraNodeFunctionCall*, ENiagaraScriptUsage>& Entry : NodeUsages)
	{
		if (!Entry.Key->FunctionScript) { continue; }
		const FString Path = Entry.Key->FunctionScript->GetPathName();
		bInitializer |= Entry.Value == ENiagaraScriptUsage::ParticleSpawnScript && Path == TEXT("/Niagara/Modules/Spawn/Initialization/V2/InitializeParticle.InitializeParticle");
		if (Entry.Value == *Usage && NiagaraStandardConversion::Graph::IsUpstream(*Entry.Key, Node))
		{
			bParticleState |= Path == TEXT("/Niagara/Modules/Update/Lifetime/ParticleState.ParticleState");
			bSolver |= Path == TEXT("/Niagara/Modules/Solvers/SolveForcesAndVelocity.SolveForcesAndVelocity");
		}
	}
	if (*Usage == ENiagaraScriptUsage::ParticleUpdateScript)
	{
		if (bParticleState && Value.GetType() == FNiagaraTypeDefinition::GetFloatDef() &&
			(Value.GetName() == TEXT("Particles.NormalizedAge") || Value.GetName() == TEXT("Particles.Age"))) { return true; }
		const FNiagaraVariableBase Initial[] = {
			{ FNiagaraTypeDefinition::GetColorDef(), TEXT("Particles.Initial.Color") },
			{ FNiagaraTypeDefinition::GetVec3Def(), TEXT("Particles.Initial.Scale") },
			{ FNiagaraTypeDefinition::GetVec2Def(), TEXT("Particles.Initial.SpriteSize") },
			{ FNiagaraTypeDefinition::GetFloatDef(), TEXT("Particles.Initial.RibbonWidth") } };
		if (bInitializer && MakeArrayView(Initial).Contains(Value)) { return true; }
		if (bSolver && Value == FNiagaraVariableBase(FNiagaraTypeDefinition::GetVec3Def(), TEXT("Particles.Velocity"))) { return true; }
	}
	if ((*Usage == ENiagaraScriptUsage::ParticleSpawnScript || *Usage == ENiagaraScriptUsage::ParticleUpdateScript) &&
		Value == FNiagaraVariableBase(FNiagaraTypeDefinition::GetQuatDef(), TEXT("Engine.Owner.Rotation"))) { return true; }
	if (Value == FNiagaraVariableBase(FNiagaraTypeDefinition::GetVec3Def(), TEXT("Engine.Owner.Scale")) ||
		Value == FNiagaraVariableBase(FNiagaraTypeDefinition::GetPositionDef(), TEXT("Engine.Emitter.SimulationPosition"))) { return true; }
	return Error(&Node, InputName, FString::Printf(TEXT("Parameter '%s' has no checked standard-module input mapping."), *Value.GetName().ToString()));
}

bool FGraphBuilder::IsSourceBinding(const FNiagaraVariableBase& Value) const
{
	if (UserBindings.Contains(Value) || SystemBindings.Contains(Value))
	{
		return true;
	}
	if (Value.IsInNameSpace(FNiagaraConstants::ParameterCollectionNamespaceString))
	{
		const UNiagaraParameterCollection* Collection = GetDefault<UEdGraphSchema_Niagara>()->VariableIsFromParameterCollection(FNiagaraVariable(Value));
		return Collection && Collection->GetParameters().Contains(Value);
	}
	return false;
}

bool FGraphBuilder::SetLinked(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, FNiagaraVariableBase Value)
{
	if (!ValidateRead(Node, InputName, Value))
	{
		return false;
	}
	FNiagaraVariable Input;
	UEdGraphPin* StaticPin = nullptr;
	UNiagaraScriptVariable* ScriptVariable = nullptr;
	if (!ResolveInput(Node, InputName, Input, StaticPin, ScriptVariable))
	{
		return false;
	}
	if (StaticPin || Input.GetType() != Value.GetType())
	{
		return Error(&Node, InputName, TEXT("Linked parameter must match the non-static input type exactly."));
	}
	UEdGraphPin* Pin = OverridePin(Node, Input, ScriptVariable);
	if (!Pin)
	{
		return false;
	}
	TSet<FNiagaraVariableBase> KnownParameters;
	KnownParameters.Add(Value);
	FNiagaraStackGraphUtilities::SetLinkedParameterValueForFunctionInput(*Pin, Value, KnownParameters);
	return !Pin->LinkedTo.IsEmpty() || Error(&Node, InputName, TEXT("Failed to connect linked parameter."));
}

UNiagaraNodeFunctionCall* FGraphBuilder::SetDynamic(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, const FNiagaraTypeDefinition& Type, const TCHAR* AssetPath)
{
	if (!FString(AssetPath).StartsWith(TEXT("/Niagara/")))
	{
		Error(&Node, InputName, TEXT("Convert to Standard only authors existing Niagara dynamic-input assets."));
		return nullptr;
	}
	FNiagaraVariable Input;
	UEdGraphPin* StaticPin = nullptr;
	UNiagaraScriptVariable* ScriptVariable = nullptr;
	if (!ResolveInput(Node, InputName, Input, StaticPin, ScriptVariable))
	{
		return nullptr;
	}
	if (StaticPin || Input.GetType() != Type)
	{
		Error(&Node, InputName, TEXT("Dynamic input requires an exactly matching non-static type."));
		return nullptr;
	}
	UNiagaraScript* Script = LoadObject<UNiagaraScript>(nullptr, AssetPath);
	const FGuid Version = Script && Script->IsVersioningEnabled() ? Script->GetExposedVersion().VersionGuid : FGuid();
	FVersionedNiagaraScriptData* Data = Script ? Script->GetScriptData(Version) : nullptr;
	UNiagaraScriptSource* Source = Data ? Cast<UNiagaraScriptSource>(Data->GetSource()) : nullptr;
	bool bMatchingOutput = false;
	if (Script && Script->GetUsage() == ENiagaraScriptUsage::DynamicInput && Source && Source->NodeGraph)
	{
		for (UEdGraphNode* GraphNode : Source->NodeGraph->Nodes)
		{
			if (UNiagaraNodeOutput* Output = Cast<UNiagaraNodeOutput>(GraphNode))
			{
				if (Output->GetUsage() == ENiagaraScriptUsage::DynamicInput && Output->GetOutputs().Num() == 1 && Output->GetOutputs()[0].GetType() == Type)
				{
					bMatchingOutput = true;
				}
			}
		}
	}
	if (!bMatchingOutput)
	{
		Error(&Node, InputName, FString::Printf(TEXT("Dynamic script '%s' is missing or its selected graph output type does not match."), AssetPath));
		return nullptr;
	}
	UEdGraphPin* Pin = OverridePin(Node, Input, ScriptVariable);
	if (!Pin)
	{
		return nullptr;
	}
	UNiagaraNodeFunctionCall* Dynamic = nullptr;
	const ENiagaraScriptUsage Usage = NodeUsages.FindChecked(&Node);
	FNiagaraStackGraphUtilities::SetDynamicInputForFunctionInput(*Pin, Script, Dynamic, FGuid(), FString(), Version);
	if (!Dynamic || Dynamic->SelectedScriptVersion != Version || Pin->LinkedTo.IsEmpty())
	{
		Error(&Node, InputName, TEXT("Failed to connect versioned dynamic input."));
		return nullptr;
	}
	NodeUsages.Add(Dynamic, Usage);
	return Dynamic;
}

bool FGraphBuilder::SetFloatDistribution(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, const FNiagaraDistributionBase& Distribution,
	TConstArrayView<float> Values, FVector2f TimeRange, int32 Channels, const FNiagaraTypeDefinition& Type, bool bAllowCurve)
{
	if (Distribution.IsBinding())
	{
		if (!IsSourceBinding(Distribution.ParameterBinding) || Distribution.ParameterBinding.GetType() != Type)
		{
			return Error(&Node, InputName, FString::Printf(TEXT("Binding '%s' requires an existing exactly typed User, System or parameter collection parameter."), *Distribution.ParameterBinding.GetName().ToString()));
		}
		return SetLinked(Node, InputName, Distribution.ParameterBinding);
	}
	if (Distribution.IsExpression() || Distribution.IsArray())
	{
		return Error(&Node, InputName, TEXT("No stock dynamic-input mapping is implemented for this expression/array. No generated fallback will be inserted."));
	}
	if (Values.Num() < Channels || Values.Num() % Channels != 0)
	{
		return Error(&Node, InputName, TEXT("Distribution has missing or malformed values."));
	}
	for (float Value : Values) { if (!FMath::IsFinite(Value)) { return Error(&Node, InputName, TEXT("Distribution contains a non-finite value.")); } }
	const auto SetSample = [this, &Type, Channels](UNiagaraNodeFunctionCall& Target, const TCHAR* Name, TConstArrayView<float> Sample)
	{
		FNiagaraVariable Literal(Type, NAME_None);
		if (Literal.GetSizeInBytes() != Channels * sizeof(float)) { return Error(&Target, Name, TEXT("Distribution storage/type mismatch.")); }
		Literal.SetData(reinterpret_cast<const uint8*>(Sample.GetData()));
		return SetLiteral(Target, Name, Literal);
	};
	if (Distribution.IsConstant())
	{
		for (int32 Index = Channels; Index < Values.Num(); ++Index)
		{
			if (Values[Index] != Values[Index % Channels]) { return Error(&Node, InputName, TEXT("Constant distribution endpoints do not agree.")); }
		}
		return SetSample(Node, InputName, Values);
	}
	if (Distribution.IsRange())
	{
		if (Values.Num() != Channels * 2) { return Error(&Node, InputName, TEXT("Range requires two endpoints.")); }
		const bool bUniformRange = Distribution.Mode == ENiagaraDistributionMode::UniformRange;
		if (bUniformRange && Channels > 1)
		{
			for (int32 Channel = 1; Channel < Channels; ++Channel)
			{
				if (Values[Channel] != Values[0] || Values[Channels + Channel] != Values[Channels])
				{
					return Error(&Node, InputName, TEXT("Uniform range has nonuniform endpoints."));
				}
			}
		}
		bool bConstant = true;
		for (int32 Channel = 0; Channel < Channels; ++Channel)
		{
			bConstant &= Values[Channel] == Values[Channel + Channels];
			if (!FMath::IsFinite(Values[Channel + Channels] - Values[Channel])) { return Error(&Node, InputName, TEXT("Range span overflows float storage.")); }
		}
		if (bConstant) { return SetSample(Node, InputName, Values); }
		if (Type == FNiagaraTypeDefinition::GetPositionDef()) { return Error(&Node, InputName, TEXT("Position range requires a stock vector/position input conversion.")); }
		if (bUniformRange && Channels > 1 && Channels < 4)
		{
			const TCHAR* Path = Channels == 2 ? TEXT("/Niagara/DynamicInputs/TypeConversions/Vector2DFromFloat.Vector2DFromFloat") : TEXT("/Niagara/DynamicInputs/TypeConversions/VectorFromFloat.VectorFromFloat");
			UNiagaraNodeFunctionCall* Broadcast = SetDynamic(Node, InputName, Type, Path);
			UNiagaraNodeFunctionCall* Random = Broadcast ? SetDynamic(*Broadcast, TEXT("Value"), FNiagaraTypeDefinition::GetFloatDef(), NiagaraStandardConversion::Graph::RandomFloatPath) : nullptr;
			return Random && ConfigureRandom(*Random) && SetFloat(*Random, TEXT("Minimum"), Values[0]) && SetFloat(*Random, TEXT("Maximum"), Values[Channels]);
		}
		const TCHAR* Path = Channels == 1 ? NiagaraStandardConversion::Graph::RandomFloatPath : Channels == 2 ? NiagaraStandardConversion::Graph::RandomVector2Path : Channels == 3 ? NiagaraStandardConversion::Graph::RandomVectorPath :
			TEXT("/Niagara/DynamicInputs/UniformRange/V3/RandomRangeLinearColor.RandomRangeLinearColor");
		UNiagaraNodeFunctionCall* Random = SetDynamic(Node, InputName, Type, Path);
		if (Random && Channels == 4 && !SetEnum(*Random, TEXT("Color Channel Mode"), bUniformRange ? TEXT("Link RGBA") : TEXT("Random Individual Channels")))
		{
			return false;
		}
		return Random && ConfigureRandom(*Random) && SetSample(*Random, TEXT("Minimum"), Values) && SetSample(*Random, TEXT("Maximum"), Values.Slice(Channels, Channels));
	}
	if (!bAllowCurve || (!Distribution.IsCurve() && !Distribution.IsGradient()))
	{
		return Error(&Node, InputName, TEXT("Range-only distribution contains an unsupported mode."));
	}
	if (Values.Num() == Channels) { return SetSample(Node, InputName, Values); }
	const ENiagaraScriptUsage* Usage = NodeUsages.Find(&Node);
	if (!Usage || *Usage != ENiagaraScriptUsage::ParticleUpdateScript || Distribution.GetLookupValueMode() != uint8(ENiagaraDistributionLookupValueMode::ParticlesNormalizedAge))
	{
		return Error(&Node, InputName, TEXT("Stock curve mapping currently requires normalized-age particle-update lookup."));
	}
	if (!FMath::IsFinite(TimeRange.X) || !FMath::IsFinite(TimeRange.Y) || TimeRange.Y <= TimeRange.X || Type == FNiagaraTypeDefinition::GetPositionDef())
	{
		return Error(&Node, InputName, TEXT("Curve has an unsupported domain or position type."));
	}
	if (!NiagaraStandardConversion::Graph::CanPreserveCurveGrid(Values.Num() / Channels))
	{
		Warnings.Add(TEXT("Curve is represented by an existing Niagara curve data interface; its fixed LUT may resample the source's baked grid."));
	}
	const TCHAR* CurvePath = nullptr;
	const TCHAR* CurveInput = nullptr;
	UClass* CurveClass = nullptr;
	switch (Channels)
	{
	case 1:
		CurvePath = TEXT("/Niagara/DynamicInputs/ValueFromCurve/FloatFromCurve.FloatFromCurve");
		CurveInput = TEXT("FloatCurve");
		CurveClass = UNiagaraDataInterfaceCurve::StaticClass();
		break;
	case 2:
		CurvePath = TEXT("/Niagara/DynamicInputs/ValueFromCurve/Vector2DFromCurve.Vector2DFromCurve");
		CurveInput = TEXT("Vector2Curve");
		CurveClass = UNiagaraDataInterfaceVector2DCurve::StaticClass();
		break;
	case 3:
		CurvePath = TEXT("/Niagara/DynamicInputs/ValueFromCurve/VectorFromCurve.VectorFromCurve");
		CurveInput = TEXT("VectorCurve");
		CurveClass = UNiagaraDataInterfaceVectorCurve::StaticClass();
		break;
	case 4:
		CurvePath = TEXT("/Niagara/DynamicInputs/ValueFromCurve/ColorFromCurve.ColorFromCurve");
		CurveInput = TEXT("ColorCurve");
		CurveClass = UNiagaraDataInterfaceColorCurve::StaticClass();
		break;
	default:
		return Error(&Node, InputName, TEXT("Unsupported curve channel count."));
	}
	UNiagaraNodeFunctionCall* Dynamic = SetDynamic(Node, InputName, Type, CurvePath);
	if (!Dynamic || !SetLinked(*Dynamic, TEXT("CurveIndex"), FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Particles.NormalizedAge"))))
	{
		return false;
	}
	FNiagaraVariable Input;
	UEdGraphPin* StaticPin = nullptr;
	UNiagaraScriptVariable* ScriptVariable = nullptr;
	if (!ResolveInput(*Dynamic, CurveInput, Input, StaticPin, ScriptVariable))
	{
		return false;
	}
	if (StaticPin || Input.GetType() != FNiagaraTypeDefinition(CurveClass))
	{
		return Error(Dynamic, CurveInput, TEXT("Curve data-interface input has the wrong type."));
	}
	UEdGraphPin* Pin = OverridePin(*Dynamic, Input, ScriptVariable);
	if (!Pin)
	{
		return false;
	}
	UNiagaraDataInterface* DataInterface = nullptr;
	FNiagaraStackGraphUtilities::SetDataInterfaceValueForFunctionInput(*Pin, CurveClass, CurveInput, DataInterface);
	UNiagaraDataInterfaceCurveBase* Curve = Cast<UNiagaraDataInterfaceCurveBase>(DataInterface);
	if (!Curve)
	{
		return Error(Dynamic, CurveInput, TEXT("Failed to create curve data interface."));
	}
	TArray<UNiagaraDataInterfaceCurveBase::FCurveData> CurveData;
	Curve->GetCurveData(CurveData);
	if (CurveData.Num() != Channels)
	{
		return Error(Dynamic, CurveInput, TEXT("Curve data interface channel count does not match the distribution."));
	}
	for (int32 Channel = 0; Channel < Channels; ++Channel)
	{
		const int32 SourceChannel = Distribution.Mode == ENiagaraDistributionMode::UniformCurve ? 0 : Channel;
		if (Distribution.ChannelCurves.IsValidIndex(SourceChannel) && Distribution.ChannelCurves[SourceChannel].GetNumKeys() > 0)
		{
			*CurveData[Channel].Curve = Distribution.ChannelCurves[SourceChannel];
		}
		else { NiagaraStandardConversion::Graph::BuildSampledCurve(*CurveData[Channel].Curve, Values, Channels, Channel, TimeRange); }
	}
	Curve->bUseLUT = true;
	Curve->bOptimizeLUT = false;
	Curve->UpdateLUT();
	return true;
}

bool FGraphBuilder::SetDistribution(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, const FNiagaraDistributionRangeFloat& Value)
{
	const float Values[] = {Value.Min, Value.Max};
	return SetFloatDistribution(Node, InputName, Value, MakeArrayView(Values), FVector2f(0.0f, 1.0f), 1, FNiagaraTypeDefinition::GetFloatDef(), false);
}

bool FGraphBuilder::SetDistribution(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, const FNiagaraDistributionRangeInt& Value)
{
	if (Value.IsBinding())
	{
		if (Value.ParameterBinding.GetType() != FNiagaraTypeDefinition::GetIntDef() || !IsSourceBinding(Value.ParameterBinding))
		{
			return Error(&Node, InputName, FString::Printf(TEXT("Integer binding '%s' requires an existing typed User, System or parameter collection parameter."), *Value.ParameterBinding.GetName().ToString()));
		}
		return SetLinked(Node, InputName, Value.ParameterBinding);
	}
	if ((!Value.IsConstant() && !Value.IsRange()) || Value.Max < Value.Min || int64(Value.Max) - Value.Min >= MAX_int32 ||
		(Value.IsConstant() && Value.Min != Value.Max)) { return Error(&Node, InputName, TEXT("Integer distribution requires a valid constant/range.")); }
	if (Value.Min == Value.Max) { return SetInt(Node, InputName, Value.Min); }
	UNiagaraNodeFunctionCall* Random = SetDynamic(Node, InputName, FNiagaraTypeDefinition::GetIntDef(), NiagaraStandardConversion::Graph::RandomIntPath);
	return Random && ConfigureRandom(*Random) && SetInt(*Random, TEXT("Minimum"), Value.Min) && SetInt(*Random, TEXT("Maximum"), Value.Max);
}

bool FGraphBuilder::SetDistribution(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, const FNiagaraDistributionRangeVector2& Value)
{
	const float Values[] = {Value.Min.X, Value.Min.Y, Value.Max.X, Value.Max.Y};
	return SetFloatDistribution(Node, InputName, Value, MakeArrayView(Values), FVector2f(0.0f, 1.0f), 2, FNiagaraTypeDefinition::GetVec2Def(), false);
}

bool FGraphBuilder::SetDistribution(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, const FNiagaraDistributionRangeVector3& Value)
{
	const float Values[] = {Value.Min.X, Value.Min.Y, Value.Min.Z, Value.Max.X, Value.Max.Y, Value.Max.Z};
	return SetFloatDistribution(Node, InputName, Value, MakeArrayView(Values), FVector2f(0.0f, 1.0f), 3, FNiagaraTypeDefinition::GetVec3Def(), false);
}

bool FGraphBuilder::SetDistribution(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, const FNiagaraDistributionFloat& Value)
{
	return SetFloatDistribution(Node, InputName, Value, Value.Values, Value.ValuesTimeRange, 1, FNiagaraTypeDefinition::GetFloatDef(), true);
}

bool FGraphBuilder::SetDistribution(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, const FNiagaraDistributionVector2& Value)
{
	const TArray<float> Values = NiagaraStandardConversion::Graph::FlattenValues<FVector2f>(Value.Values, 2);
	return SetFloatDistribution(Node, InputName, Value, Values, Value.ValuesTimeRange, 2, FNiagaraTypeDefinition::GetVec2Def(), true);
}

bool FGraphBuilder::SetDistribution(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, const FNiagaraDistributionVector3& Value)
{
	const TArray<float> Values = NiagaraStandardConversion::Graph::FlattenValues<FVector3f>(Value.Values, 3);
	return SetFloatDistribution(Node, InputName, Value, Values, Value.ValuesTimeRange, 3, FNiagaraTypeDefinition::GetVec3Def(), true);
}

bool FGraphBuilder::SetDistribution(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, const FNiagaraDistributionColor& Value)
{
	TArray<float> Values;
	Values.Reserve(Value.Values.Num() * 4);
	for (const FLinearColor& Color : Value.Values)
	{
		Values.Add(Color.R);
		Values.Add(Color.G);
		Values.Add(Color.B);
		Values.Add(Color.A);
	}
	return SetFloatDistribution(Node, InputName, Value, Values, Value.ValuesTimeRange, 4, FNiagaraTypeDefinition::GetColorDef(), true);
}

bool FGraphBuilder::SetDistribution(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, const FNiagaraDistributionPosition& Value)
{
	const TArray<float> Values = NiagaraStandardConversion::Graph::FlattenValues<FVector3f>(Value.Values, 3);
	return SetFloatDistribution(Node, InputName, Value, Values, Value.ValuesTimeRange, 3, FNiagaraTypeDefinition::GetPositionDef(), true);
}

bool FGraphBuilder::SetQuaternion(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, FQuat4f Value)
{
	return SetLiteral(Node, InputName, NiagaraStandardConversion::Graph::MakeLiteral(FNiagaraTypeDefinition::GetQuatDef(), Value));
}

bool FGraphBuilder::ConfigureRandom(UNiagaraNodeFunctionCall& Node)
{
	const ENiagaraScriptUsage* Usage = NodeUsages.Find(&Node);
	// Use the stock input's own evaluation controls; never create particle cache assignments.
	return Usage && (*Usage != ENiagaraScriptUsage::ParticleUpdateScript || SetEnum(Node, TEXT("Evaluation Type"), TEXT("Spawn Only")));
}

bool FGraphBuilder::SetCurveData(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, const FNiagaraDistributionFloat& Value)
{
	if (!Value.IsCurve() || Value.Values.Num() < 2 || !FMath::IsFinite(Value.ValuesTimeRange.X) ||
		!FMath::IsFinite(Value.ValuesTimeRange.Y) || Value.ValuesTimeRange.Y <= Value.ValuesTimeRange.X)
	{
		return Error(&Node, InputName, TEXT("Stock curve data requires a valid authored curve."));
	}
	for (float Sample : Value.Values) { if (!FMath::IsFinite(Sample)) { return Error(&Node, InputName, TEXT("Curve contains a non-finite value.")); } }
	FNiagaraVariable Input;
	UEdGraphPin* Static = nullptr;
	UNiagaraScriptVariable* Metadata = nullptr;
	if (!ResolveInput(Node, InputName, Input, Static, Metadata)) { return false; }
	if (Static || Input.GetType() != FNiagaraTypeDefinition(UNiagaraDataInterfaceCurve::StaticClass()))
	{
		return Error(&Node, InputName, TEXT("Module input is not a stock float curve data interface."));
	}
	UEdGraphPin* Pin = OverridePin(Node, Input, Metadata);
	if (!Pin) { return false; }
	UNiagaraDataInterface* Interface = nullptr;
	FNiagaraStackGraphUtilities::SetDataInterfaceValueForFunctionInput(*Pin, UNiagaraDataInterfaceCurve::StaticClass(), InputName, Interface);
	UNiagaraDataInterfaceCurve* Curve = Cast<UNiagaraDataInterfaceCurve>(Interface);
	if (!Curve) { return Error(&Node, InputName, TEXT("Failed to create stock curve data.")); }
	if (Value.ChannelCurves.Num() == 1 && Value.ChannelCurves[0].GetNumKeys() > 0) { Curve->Curve = Value.ChannelCurves[0]; }
	else { NiagaraStandardConversion::Graph::BuildSampledCurve(Curve->Curve, Value.Values, 1, 0, Value.ValuesTimeRange); }
	Curve->bUseLUT = true;
	Curve->bOptimizeLUT = false;
	Curve->UpdateLUT();
	return true;
}

bool FGraphBuilder::ValidateStandardStack()
{
	FVersionedNiagaraEmitterData* Data = Emitter.GetLatestEmitterData();
	UNiagaraScriptSource* Source = Data ? Cast<UNiagaraScriptSource>(Data->GraphSource) : nullptr;
	if (!Source || !Source->NodeGraph) { return Error(nullptr, TEXT("Stack"), TEXT("Missing converted graph.")); }
	for (UEdGraphNode* Node : Source->NodeGraph->Nodes)
	{
		if (Node->IsA<UNiagaraNodeAssignment>() || Node->IsA<UNiagaraNodeCustomHlsl>())
		{
			return Error(nullptr, TEXT("Stack"), TEXT("Generated Set rows/custom HLSL are forbidden in Convert to Standard."));
		}
		if (const UNiagaraNodeFunctionCall* Function = Cast<UNiagaraNodeFunctionCall>(Node))
		{
			if (!Function->FunctionScript || !Function->FunctionScript->GetPathName().StartsWith(TEXT("/Niagara/")))
			{
				return Error(Function, TEXT("Stack"), TEXT("Every authored function must reference an existing Niagara asset."));
			}
		}
		for (const UEdGraphPin* Pin : Node->Pins)
		{
			if (Pin->PinName.ToString().Contains(TEXT("LightweightPromotion")))
			{
				return Error(nullptr, TEXT("Stack"), TEXT("Conversion helper attributes are forbidden."));
			}
		}
	}
	return true;
}

}
