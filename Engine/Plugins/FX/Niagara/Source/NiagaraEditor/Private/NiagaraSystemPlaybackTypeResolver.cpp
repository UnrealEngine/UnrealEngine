// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraSystemPlaybackTypeResolver.h"

#include "EdGraphSchema_Niagara.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeCustomHlsl.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeInput.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraNodeParameterMapGet.h"
#include "NiagaraNodeParameterMapSet.h"
#include "NiagaraParameterMapHistory.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraScriptVariable.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemEmitterState.h"
#include "Stateless/NiagaraStatelessEmitter.h"
#include "ViewModels/Stack/NiagaraParameterHandle.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

namespace NiagaraSystemPlaybackTypeResolverPrivate
{
	const TCHAR* EmitterStateModulePath = TEXT("/Niagara/Modules/Emitter/EmitterState.EmitterState");
	const TCHAR* EmitterLifeCycleModulePath = TEXT("/Niagara/Modules/Emitter/EmitterLifeCycle.EmitterLifeCycle");
	const TCHAR* SystemStateModulePath = TEXT("/Niagara/Modules/System/SystemState.SystemState");
	const TCHAR* SystemLifeCycleModulePath = TEXT("/Niagara/Modules/System/SystemLifeCycle.SystemLifeCycle");
	const TCHAR* CompleteIfUnusedModulePath = TEXT("/Niagara/Modules/System/CompleteIfUnused.CompleteIfUnused");
	const TCHAR* ParticleStateModulePath = TEXT("/Niagara/Modules/Update/Lifetime/ParticleState.ParticleState");
	const TCHAR* StockModulePathPrefix = TEXT("/Niagara/");

	const FName NAME_EmitterExecutionState("Emitter.ExecutionState");
	const FName NAME_SystemExecutionState("System.ExecutionState");
	const FName NAME_DataInstanceAlive("DataInstance.Alive");
	const FName NAME_ParticlesDataInstanceAlive("Particles.DataInstance.Alive");

	enum class EInputStatus : uint8
	{
		Value,
		NotConstant,
		Unreadable,
	};

	struct FInputValue
	{
		EInputStatus Status = EInputStatus::Unreadable;
		int32 IntValue = 0;
		float FloatValue = 0.0f;
		/** Display name of the enum entry when the input is an enum, user defined enums have generated entry names. */
		FString EnumName;
		FString Detail;
	};

	struct FModuleContext
	{
		UNiagaraNodeFunctionCall* Node = nullptr;
		const UNiagaraScript* OwningScript = nullptr;
		FString UniqueEmitterName;
	};

	enum class ELifeCycleClass : uint8
	{
		Finite,
		Endless,
		NotApplied,
		Undefined,
	};

	struct FClassification
	{
		ELifeCycleClass Class = ELifeCycleClass::Undefined;
		/** The emitter's life cycle is computed by the system (Life Cycle Mode System). */
		bool bFollowsSystem = false;
		/** The emitter goes inactive when the system state module ends the system, even though it manages its own loops. */
		bool bEndedBySystem = false;
		bool bInactiveResponseKill = false;
		/** The emitter's Inactive Response keeps it alive until the system completes. */
		bool bWaitsForSystem = false;
		/** The emitter's Inactive Response is the constant Continue. */
		bool bInactiveResponseContinue = false;
		bool bParticlesMayNeverDie = false;
		/** The emitter's particles can never die, so it never completes. */
		bool bParticlesNeverDie = false;
		/** The system has the stock Complete If Unused module, which can only end the system. */
		bool bCompletesWhenUnused = false;
		FString LoopBehavior;
		FString LoopDurationMode;
		FString LifeCycleMode;
	};

	bool IsUndefinedCause(ENiagaraPlaybackTypeReasonCode Code)
	{
		switch (Code)
		{
			case ENiagaraPlaybackTypeReasonCode::ParticlesMayNeverDie:
			case ENiagaraPlaybackTypeReasonCode::CustomExecutionStateWriter:
			case ENiagaraPlaybackTypeReasonCode::LegacyLoopCountNotConstant:
			case ENiagaraPlaybackTypeReasonCode::MultipleStateModules:
			case ENiagaraPlaybackTypeReasonCode::NoStateModule:
			case ENiagaraPlaybackTypeReasonCode::InputNotConstant:
			case ENiagaraPlaybackTypeReasonCode::InputUnreadable:
			case ENiagaraPlaybackTypeReasonCode::NoEnabledEmitters:
			case ENiagaraPlaybackTypeReasonCode::MissingGraph:
			case ENiagaraPlaybackTypeReasonCode::EmitterWaitsForSystem:
				return true;
			default:
				return false;
		}
	}

	FString DescribeInput(const FInputValue& Value)
	{
		if (Value.Status == EInputStatus::NotConstant)
		{
			return TEXT("NotConstant");
		}
		if (Value.Status == EInputStatus::Unreadable)
		{
			return TEXT("Unreadable");
		}
		return Value.EnumName.IsEmpty() ? FString::FromInt(Value.IntValue) : Value.EnumName;
	}

	template<typename TEnum>
	FString DescribeEnum(TEnum Value)
	{
		return StaticEnum<TEnum>()->GetNameStringByValue(int64(Value));
	}

	bool IsKillResponse(const FInputValue& InactiveResponse)
	{
		return InactiveResponse.Status == EInputStatus::Value && InactiveResponse.EnumName.StartsWith(TEXT("Kill"));
	}

	void AddReason(FNiagaraPlaybackTypeResult& Result, ENiagaraPlaybackTypeReasonCode Code, FName EmitterName, FString Text)
	{
		FNiagaraPlaybackTypeReason& Reason = Result.Reasons.AddDefaulted_GetRef();
		Reason.Code = Code;
		Reason.EmitterName = EmitterName;
		Reason.Text = MoveTemp(Text);
	}

	FString GetModulePath(const UNiagaraNodeFunctionCall& Node)
	{
		return Node.FunctionScript ? Node.FunctionScript->GetPathName() : FString();
	}

	FString GetModuleLabel(const UNiagaraNodeFunctionCall& Node)
	{
		const FString Path = GetModulePath(Node);
		return Path.IsEmpty() ? Node.GetFunctionName() : FString::Printf(TEXT("%s (%s)"), *Node.GetFunctionName(), *Path);
	}

	UNiagaraGraph* GetSourceGraph(const UNiagaraScriptSourceBase* SourceBase)
	{
		const UNiagaraScriptSource* Source = Cast<const UNiagaraScriptSource>(SourceBase);
		return Source ? Source->NodeGraph.Get() : nullptr;
	}

	TArray<UNiagaraNodeFunctionCall*> GetEnabledModules(UNiagaraGraph& Graph, ENiagaraScriptUsage Usage, const FGuid& UsageId = FGuid())
	{
		TArray<UNiagaraNodeFunctionCall*> ModuleNodes;
		if (UNiagaraNodeOutput* OutputNode = Graph.FindEquivalentOutputNode(Usage, UsageId))
		{
			FNiagaraStackGraphUtilities::GetOrderedModuleNodes(*OutputNode, ModuleNodes);
		}
		ModuleNodes.RemoveAll([](const UNiagaraNodeFunctionCall* Node) { return Node == nullptr || !Node->IsNodeEnabled(); });
		return ModuleNodes;
	}

	FString DescribeLink(const UEdGraphPin& Pin)
	{
		const UEdGraphPin* LinkedPin = Pin.LinkedTo.Num() > 0 ? Pin.LinkedTo[0] : nullptr;
		const UEdGraphNode* LinkedNode = LinkedPin ? LinkedPin->GetOwningNode() : nullptr;
		if (const UNiagaraNodeFunctionCall* DynamicInput = Cast<const UNiagaraNodeFunctionCall>(LinkedNode))
		{
			return FString::Printf(TEXT("set by dynamic input %s"), *GetModuleLabel(*DynamicInput));
		}
		if (LinkedPin != nullptr && Cast<const UNiagaraNodeParameterMapGet>(LinkedNode))
		{
			return FString::Printf(TEXT("linked to parameter %s"), *LinkedPin->PinName.ToString());
		}
		if (Cast<const UNiagaraNodeInput>(LinkedNode))
		{
			return TEXT("bound to a data input");
		}
		return TEXT("linked");
	}

	void SetValueFromVariable(const FNiagaraVariable& Variable, FInputValue& OutValue)
	{
		const FNiagaraTypeDefinition& Type = Variable.GetType();
		if (!Variable.IsDataAllocated())
		{
			OutValue.Status = EInputStatus::Unreadable;
			OutValue.Detail = TEXT("has no value");
			return;
		}
		if (Type == FNiagaraTypeDefinition::GetFloatDef())
		{
			OutValue.FloatValue = Variable.GetValue<float>();
		}
		else if (Type == FNiagaraTypeDefinition::GetBoolDef())
		{
			OutValue.IntValue = Variable.GetValue<FNiagaraBool>().GetValue() ? 1 : 0;
		}
		else if (Type.GetSize() == sizeof(int32))
		{
			OutValue.IntValue = Variable.GetValue<int32>();
		}
		else
		{
			OutValue.Status = EInputStatus::Unreadable;
			OutValue.Detail = FString::Printf(TEXT("has unexpected type %s"), *Type.GetName());
			return;
		}
		if (const UEnum* Enum = Type.GetEnum())
		{
			OutValue.EnumName = Enum->GetDisplayNameTextByValue(OutValue.IntValue).ToString();
		}
		OutValue.Status = EInputStatus::Value;
	}

	bool ReadPinValue(const UEdGraphPin& Pin, FInputValue& OutValue)
	{
		if (Pin.LinkedTo.Num() > 0)
		{
			OutValue.Status = EInputStatus::NotConstant;
			OutValue.Detail = DescribeLink(Pin);
			return true;
		}
		if (Pin.DefaultValue.IsEmpty())
		{
			return false;
		}
		SetValueFromVariable(UEdGraphSchema_Niagara::PinToNiagaraVariable(&Pin, true), OutValue);
		return true;
	}

	/** Reads a module input as a constant, whether it is a static switch or a regular input set locally, in the stack or by the module default. */
	FInputValue ReadInput(const FModuleContext& Context, FName InputName)
	{
		FInputValue Value;
		UNiagaraNodeFunctionCall& Node = *Context.Node;
		UNiagaraGraph* CalledGraph = Node.GetCalledGraph();
		if (CalledGraph == nullptr)
		{
			Value.Detail = TEXT("module graph is missing");
			return Value;
		}

		for (const FNiagaraVariable& SwitchInput : CalledGraph->FindStaticSwitchInputs())
		{
			if (SwitchInput.GetName() != InputName)
			{
				continue;
			}
			if (const UEdGraphPin* SwitchPin = Node.FindStaticSwitchInputPin(InputName))
			{
				if (ReadPinValue(*SwitchPin, Value))
				{
					return Value;
				}
			}
			if (const UNiagaraScriptVariable* ScriptVariable = CalledGraph->GetScriptVariable(SwitchInput))
			{
				FNiagaraVariable DefaultVariable(SwitchInput.GetType(), InputName);
				DefaultVariable.AllocateData();
				const int32 DefaultValue = ScriptVariable->GetStaticSwitchDefaultValue();
				if (SwitchInput.GetType() == FNiagaraTypeDefinition::GetBoolDef())
				{
					DefaultVariable.SetValue(FNiagaraBool(DefaultValue != 0));
				}
				else
				{
					DefaultVariable.SetData(reinterpret_cast<const uint8*>(&DefaultValue));
				}
				SetValueFromVariable(DefaultVariable, Value);
				return Value;
			}
			Value.Detail = TEXT("static switch has no value");
			return Value;
		}

		const FName ModuleInputName(*(FString(TEXT("Module.")) + InputName.ToString()));
		const UNiagaraScriptVariable* ScriptVariable = CalledGraph->GetScriptVariable(ModuleInputName);
		if (ScriptVariable == nullptr)
		{
			Value.Detail = TEXT("input not found on the module");
			return Value;
		}
		const FNiagaraTypeDefinition InputType = ScriptVariable->Variable.GetType();
		const FNiagaraParameterHandle AliasedHandle = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(ModuleInputName), &Node);

		if (const UEdGraphPin* OverridePin = FNiagaraStackGraphUtilities::GetStackFunctionInputOverridePin(Node, AliasedHandle))
		{
			if (ReadPinValue(*OverridePin, Value))
			{
				return Value;
			}
		}

		if (Context.OwningScript && FNiagaraStackGraphUtilities::IsRapidIterationType(InputType))
		{
			const FNiagaraVariable RapidIterationParameter = FNiagaraStackGraphUtilities::CreateRapidIterationParameter(Context.UniqueEmitterName, Context.OwningScript->GetUsage(), AliasedHandle.GetParameterHandleString(), InputType);
			if (const uint8* ParameterData = Context.OwningScript->RapidIterationParameters.GetParameterData(RapidIterationParameter))
			{
				FNiagaraVariable Variable(RapidIterationParameter);
				Variable.SetData(ParameterData);
				SetValueFromVariable(Variable, Value);
				return Value;
			}
		}

		if (const UEdGraphPin* DefaultPin = Node.FindParameterMapDefaultValuePin(ModuleInputName, Context.OwningScript ? Context.OwningScript->GetUsage() : ENiagaraScriptUsage::Module, FCompileConstantResolver()))
		{
			if (ReadPinValue(*DefaultPin, Value))
			{
				if (Value.Status == EInputStatus::NotConstant)
				{
					Value.Detail = FString::Printf(TEXT("module default is %s"), *Value.Detail);
				}
				return Value;
			}
			SetValueFromVariable(UEdGraphSchema_Niagara::PinToNiagaraVariable(DefaultPin, true), Value);
			return Value;
		}

		Value.Detail = TEXT("no value found");
		return Value;
	}

	/** Whether the HLSL assigns to the parameter rather than only reading it. */
	bool HlslAssigns(const FString& Hlsl, const FString& ParameterName)
	{
		for (int32 Index = Hlsl.Find(ParameterName, ESearchCase::CaseSensitive); Index != INDEX_NONE; Index = Hlsl.Find(ParameterName, ESearchCase::CaseSensitive, ESearchDir::FromStart, Index + ParameterName.Len()))
		{
			int32 Next = Index + ParameterName.Len();
			while (Next < Hlsl.Len() && FChar::IsWhitespace(Hlsl[Next]))
			{
				++Next;
			}
			const bool bCompound = Next + 1 < Hlsl.Len() && FCString::Strchr(TEXT("+-*/%&|^"), Hlsl[Next]) != nullptr && Hlsl[Next + 1] == TEXT('=');
			const bool bShift = Next + 2 < Hlsl.Len() && (Hlsl[Next] == TEXT('<') || Hlsl[Next] == TEXT('>')) && Hlsl[Next + 1] == Hlsl[Next] && Hlsl[Next + 2] == TEXT('=');
			if (bCompound || bShift || (Next < Hlsl.Len() && Hlsl[Next] == TEXT('=') && (Next + 1 >= Hlsl.Len() || Hlsl[Next + 1] != TEXT('='))))
			{
				return true;
			}
		}
		return false;
	}

	bool GraphWritesParameter(const UNiagaraGraph* Graph, TConstArrayView<FName> ParameterNames, TSet<const UNiagaraGraph*>& VisitedGraphs)
	{
		if (Graph == nullptr || VisitedGraphs.Contains(Graph))
		{
			return false;
		}
		VisitedGraphs.Add(Graph);

		for (const UEdGraphNode* GraphNode : Graph->Nodes)
		{
			if (const UNiagaraNodeParameterMapSet* MapSetNode = Cast<const UNiagaraNodeParameterMapSet>(GraphNode))
			{
				for (const UEdGraphPin* Pin : MapSetNode->Pins)
				{
					if (Pin->Direction == EGPD_Input && ParameterNames.Contains(Pin->PinName))
					{
						return true;
					}
				}
			}
			else if (const UNiagaraNodeCustomHlsl* CustomHlslNode = Cast<const UNiagaraNodeCustomHlsl>(GraphNode))
			{
				for (FName ParameterName : ParameterNames)
				{
					if (HlslAssigns(CustomHlslNode->GetCustomHlsl(), ParameterName.ToString()))
					{
						return true;
					}
				}
			}
			else if (const UNiagaraNodeFunctionCall* FunctionCallNode = Cast<const UNiagaraNodeFunctionCall>(GraphNode))
			{
				if (GraphWritesParameter(FunctionCallNode->GetCalledGraph(), ParameterNames, VisitedGraphs))
				{
					return true;
				}
			}
		}
		return false;
	}

	bool ModuleWritesParameter(const UNiagaraNodeFunctionCall& ModuleNode, TConstArrayView<FName> ParameterNames)
	{
		TSet<const UNiagaraGraph*> VisitedGraphs;
		return GraphWritesParameter(ModuleNode.GetCalledGraph(), ParameterNames, VisitedGraphs);
	}

	bool ReportNotConstant(FNiagaraPlaybackTypeResult& Result, FName EmitterName, const UNiagaraNodeFunctionCall& ModuleNode, FName InputName, const FInputValue& Value)
	{
		if (Value.Status == EInputStatus::Value)
		{
			return false;
		}
		const ENiagaraPlaybackTypeReasonCode Code = Value.Status == EInputStatus::NotConstant ? ENiagaraPlaybackTypeReasonCode::InputNotConstant : ENiagaraPlaybackTypeReasonCode::InputUnreadable;
		AddReason(Result, Code, EmitterName, FString::Printf(TEXT("%s input '%s' %s."), *ModuleNode.GetFunctionName(), *InputName.ToString(), *Value.Detail));
		return true;
	}

	/** Classifies a stock Emitter State or System State module from its loop inputs. Both share the stateful loop enum (Infinite, Once, Multiple). */
	FClassification ClassifyStateModule(FNiagaraPlaybackTypeResult& Result, const FModuleContext& Context, FName EmitterName, bool bIsEmitter)
	{
		FClassification Classification;
		const UNiagaraNodeFunctionCall& Node = *Context.Node;

		const FName NAME_InactiveResponse("Inactive Response");
		const FInputValue InactiveResponse = ReadInput(Context, NAME_InactiveResponse);
		Classification.bInactiveResponseKill = IsKillResponse(InactiveResponse);
		// Continue leaves an inactive emitter waiting on the system. An input that cannot be read is taken as the module default, Complete, as older versions of the module do not have it.
		Classification.bInactiveResponseContinue = bIsEmitter && InactiveResponse.Status == EInputStatus::Value && InactiveResponse.EnumName.StartsWith(TEXT("Continue"));
		Classification.bWaitsForSystem = bIsEmitter && (InactiveResponse.Status == EInputStatus::NotConstant || Classification.bInactiveResponseContinue);

		if (bIsEmitter)
		{
			const FName NAME_LifeCycleMode("Life Cycle Mode");
			const FInputValue LifeCycleModeInput = ReadInput(Context, NAME_LifeCycleMode);
			Classification.LifeCycleMode = DescribeInput(LifeCycleModeInput);
			if (ReportNotConstant(Result, EmitterName, Node, NAME_LifeCycleMode, LifeCycleModeInput))
			{
				return Classification;
			}
			if (LifeCycleModeInput.EnumName == TEXT("System"))
			{
				Classification.bFollowsSystem = true;
				return Classification;
			}
			if (LifeCycleModeInput.EnumName != TEXT("Self"))
			{
				AddReason(Result, ENiagaraPlaybackTypeReasonCode::InputUnreadable, EmitterName, FString::Printf(TEXT("%s has unknown Life Cycle Mode %d."), *Node.GetFunctionName(), LifeCycleModeInput.IntValue));
				return Classification;
			}

			// In Self mode the module only copies an internally driven system state change onto the emitter when Scalability Mode is Self, otherwise it only follows owner and scalability changes.
			const FInputValue ScalabilityMode = ReadInput(Context, FName("Scalability Mode"));
			Classification.bEndedBySystem = ScalabilityMode.Status == EInputStatus::Value && ScalabilityMode.EnumName == TEXT("Self");
		}

		const FName NAME_LoopBehavior("Loop Behavior");
		const FInputValue LoopBehaviorInput = ReadInput(Context, NAME_LoopBehavior);
		Classification.LoopBehavior = DescribeInput(LoopBehaviorInput);
		if (ReportNotConstant(Result, EmitterName, Node, NAME_LoopBehavior, LoopBehaviorInput))
		{
			return Classification;
		}

		const ENiagaraPlaybackTypeReasonCode FiniteCode = bIsEmitter ? ENiagaraPlaybackTypeReasonCode::EmitterFinite : ENiagaraPlaybackTypeReasonCode::SystemStateFinite;
		const ENiagaraPlaybackTypeReasonCode InfiniteCode = bIsEmitter ? ENiagaraPlaybackTypeReasonCode::EmitterInfiniteLoop : ENiagaraPlaybackTypeReasonCode::SystemStateInfinite;
		if (LoopBehaviorInput.EnumName == TEXT("Infinite"))
		{
			Classification.Class = ELifeCycleClass::Endless;
			AddReason(Result, InfiniteCode, EmitterName, FString::Printf(TEXT("%s loops forever."), *Node.GetFunctionName()));
		}
		else if (LoopBehaviorInput.EnumName == TEXT("Multiple"))
		{
			Classification.Class = ELifeCycleClass::Finite;
			AddReason(Result, FiniteCode, EmitterName, FString::Printf(TEXT("%s loops multiple times."), *Node.GetFunctionName()));
		}
		else if (LoopBehaviorInput.EnumName == TEXT("Once"))
		{
			const FName NAME_LoopDurationMode("Loop Duration Mode");
			const FInputValue LoopDurationMode = ReadInput(Context, NAME_LoopDurationMode);
			Classification.LoopDurationMode = DescribeInput(LoopDurationMode);
			if (LoopDurationMode.Status == EInputStatus::Unreadable && !bIsEmitter)
			{
				Classification.Class = ELifeCycleClass::Finite;
				AddReason(Result, FiniteCode, EmitterName, FString::Printf(TEXT("%s loops once."), *Node.GetFunctionName()));
			}
			else if (ReportNotConstant(Result, EmitterName, Node, NAME_LoopDurationMode, LoopDurationMode))
			{
				return Classification;
			}
			else if (LoopDurationMode.EnumName == TEXT("Infinite"))
			{
				Classification.Class = ELifeCycleClass::Endless;
				AddReason(Result, bIsEmitter ? ENiagaraPlaybackTypeReasonCode::EmitterInfiniteDuration : ENiagaraPlaybackTypeReasonCode::SystemStateInfinite, EmitterName, FString::Printf(TEXT("%s loops once with an infinite duration."), *Node.GetFunctionName()));
			}
			else if (LoopDurationMode.EnumName == TEXT("Fixed"))
			{
				Classification.Class = ELifeCycleClass::Finite;
				AddReason(Result, FiniteCode, EmitterName, FString::Printf(TEXT("%s loops once with a fixed duration."), *Node.GetFunctionName()));
			}
			else
			{
				AddReason(Result, ENiagaraPlaybackTypeReasonCode::InputUnreadable, EmitterName, FString::Printf(TEXT("%s has unknown Loop Duration Mode %d."), *Node.GetFunctionName(), LoopDurationMode.IntValue));
			}
		}
		else
		{
			AddReason(Result, ENiagaraPlaybackTypeReasonCode::InputUnreadable, EmitterName, FString::Printf(TEXT("%s has unknown Loop Behavior %d."), *Node.GetFunctionName(), LoopBehaviorInput.IntValue));
		}
		return Classification;
	}

	FClassification ClassifyLegacyEmitterLifeCycle(FNiagaraPlaybackTypeResult& Result, const FModuleContext& Context, FName EmitterName)
	{
		FClassification Classification;
		const FName NAME_MaxLoopCount("MaxLoopCount");
		const FInputValue MaxLoopCount = ReadInput(Context, NAME_MaxLoopCount);
		Classification.LifeCycleMode = TEXT("LegacyEmitterLifeCycle");
		Classification.LoopBehavior = MaxLoopCount.Status == EInputStatus::Value ? FString::Printf(TEXT("MaxLoopCount=%d"), MaxLoopCount.IntValue) : DescribeInput(MaxLoopCount);
		if (MaxLoopCount.Status != EInputStatus::Value)
		{
			AddReason(Result, ENiagaraPlaybackTypeReasonCode::LegacyLoopCountNotConstant, EmitterName, FString::Printf(TEXT("%s input 'MaxLoopCount' %s."), *Context.Node->GetFunctionName(), *MaxLoopCount.Detail));
			return Classification;
		}
		if (MaxLoopCount.IntValue <= 0)
		{
			Classification.Class = ELifeCycleClass::Endless;
			AddReason(Result, ENiagaraPlaybackTypeReasonCode::EmitterInfiniteLoop, EmitterName, FString::Printf(TEXT("%s has MaxLoopCount %d which loops forever."), *Context.Node->GetFunctionName(), MaxLoopCount.IntValue));
		}
		else
		{
			Classification.Class = ELifeCycleClass::Finite;
			AddReason(Result, ENiagaraPlaybackTypeReasonCode::EmitterFinite, EmitterName, FString::Printf(TEXT("%s has MaxLoopCount %d."), *Context.Node->GetFunctionName(), MaxLoopCount.IntValue));
		}
		// The legacy module copies any system state change that is not driven by scalability onto the emitter.
		Classification.bEndedBySystem = true;
		return Classification;
	}

	FClassification ClassifySystemState(FNiagaraPlaybackTypeResult& Result, const UNiagaraSystem& System, bool bAllEmittersLightweight)
	{
		FClassification Classification;
		const FNiagaraSystemStateData& SystemStateData = System.GetSystemStateData();
		if (bAllEmittersLightweight && !SystemStateData.bRunUpdateScript)
		{
			if (SystemStateData.bIgnoreSystemState)
			{
				Classification.Class = ELifeCycleClass::NotApplied;
				AddReason(Result, ENiagaraPlaybackTypeReasonCode::SystemStateNotApplied, NAME_None, TEXT("The system update script does not run and the resolved system state is ignored at runtime, so only the emitters can end the system."));
			}
			else if (SystemStateData.LoopBehavior == ENiagaraLoopBehavior::Infinite)
			{
				Classification.Class = ELifeCycleClass::Endless;
				AddReason(Result, ENiagaraPlaybackTypeReasonCode::SystemStateInfinite, NAME_None, TEXT("The resolved system state loops forever."));
			}
			else
			{
				Classification.Class = ELifeCycleClass::Finite;
				Classification.bInactiveResponseKill = SystemStateData.InactiveResponse == ENiagaraSystemInactiveResponse::Kill;
				AddReason(Result, ENiagaraPlaybackTypeReasonCode::SystemStateFinite, NAME_None, TEXT("The resolved system state ends the system."));
			}
			return Classification;
		}

		UNiagaraGraph* SystemGraph = System.GetSystemSpawnScript() ? GetSourceGraph(System.GetSystemSpawnScript()->GetLatestSource()) : nullptr;
		if (SystemGraph == nullptr)
		{
			AddReason(Result, ENiagaraPlaybackTypeReasonCode::MissingGraph, NAME_None, TEXT("The system has no script graph."));
			return Classification;
		}

		const FName WrittenParameters[] = { NAME_SystemExecutionState };
		TArray<UNiagaraNodeFunctionCall*> StateModules;
		bool bHasCustomWriter = false;
		bool bCompletesWhenUnused = false;
		for (ENiagaraScriptUsage Usage : { ENiagaraScriptUsage::SystemSpawnScript, ENiagaraScriptUsage::SystemUpdateScript })
		{
			for (UNiagaraNodeFunctionCall* ModuleNode : GetEnabledModules(*SystemGraph, Usage))
			{
				const FString ModulePath = GetModulePath(*ModuleNode);
				if (ModulePath == SystemStateModulePath || ModulePath == SystemLifeCycleModulePath)
				{
					StateModules.Add(ModuleNode);
				}
				else if (ModulePath == CompleteIfUnusedModulePath)
				{
					bCompletesWhenUnused = true;
					AddReason(Result, ENiagaraPlaybackTypeReasonCode::SystemCompletesWhenUnused, NAME_None, FString::Printf(TEXT("System module %s completes the system once it has had no particles for a while."), *GetModuleLabel(*ModuleNode)));
				}
				else if (ModuleWritesParameter(*ModuleNode, WrittenParameters))
				{
					bHasCustomWriter = true;
					AddReason(Result, ENiagaraPlaybackTypeReasonCode::CustomExecutionStateWriter, NAME_None, FString::Printf(TEXT("System module %s writes System.ExecutionState."), *GetModuleLabel(*ModuleNode)));
				}
			}
		}
		Classification.bCompletesWhenUnused = bCompletesWhenUnused;
		if (bHasCustomWriter)
		{
			return Classification;
		}
		if (StateModules.Num() > 1)
		{
			AddReason(Result, ENiagaraPlaybackTypeReasonCode::MultipleStateModules, NAME_None, FString::Printf(TEXT("The system has %d life cycle modules."), StateModules.Num()));
			return Classification;
		}
		if (StateModules.Num() == 0)
		{
			Classification.Class = ELifeCycleClass::Endless;
			AddReason(Result, ENiagaraPlaybackTypeReasonCode::SystemStateMissing, NAME_None, TEXT("The system has no life cycle module so it never ends by itself."));
			return Classification;
		}

		FModuleContext Context;
		Context.Node = StateModules[0];
		Context.OwningScript = System.GetSystemUpdateScript();
		if (GetModulePath(*Context.Node) == SystemLifeCycleModulePath)
		{
			AddReason(Result, ENiagaraPlaybackTypeReasonCode::NoStateModule, NAME_None, TEXT("The legacy System Life Cycle module is not supported."));
			return Classification;
		}
		Classification = ClassifyStateModule(Result, Context, NAME_None, false);
		Classification.bCompletesWhenUnused = bCompletesWhenUnused;
		if (Classification.Class == ELifeCycleClass::Finite && Classification.bInactiveResponseKill)
		{
			AddReason(Result, ENiagaraPlaybackTypeReasonCode::SystemStateFinite, NAME_None, TEXT("The system state uses Inactive Response Kill so the system completes when its loops end."));
		}
		return Classification;
	}

	enum class EParticleDeath : uint8
	{
		Proven,
		Never,
		Unknown,
	};

	/**
	 * The stock Particle State module proves that particles die when it kills them once their lifetime has elapsed, looping or not (a looping lifetime only restarts while the emitter is active), or lets infinitely lived particles die once the emitter deactivates.
	 * When it kills nothing and no other module writes the alive attribute, particles never die.
	 * Without that module, any other module that writes the alive attribute is taken as proof, except the stock modules which only kill on a condition.
	 * An infinite or very long lifetime value is not detected.
	 */
	EParticleDeath GetParticleDeath(UNiagaraGraph& EmitterGraph)
	{
		const FName NAME_KillOnLifetime("Kill Particles When Lifetime Has Elapsed");
		const FName NAME_DieWhenEmitterDeactivates("Let Infinitely Lived Particles Die When Emitter Deactivates");
		const FName AliveParameters[] = { NAME_DataInstanceAlive, NAME_ParticlesDataInstanceAlive };
		auto IsConstant = [](const FInputValue& Value, bool bExpected) { return Value.Status == EInputStatus::Value && (Value.IntValue != 0) == bExpected; };
		int32 NumParticleStateModules = 0;
		bool bParticleStateKillsNothing = true;
		bool bOtherModuleKills = false;
		bool bAnyOtherAliveWriter = false;
		for (UNiagaraNodeFunctionCall* ModuleNode : FNiagaraStackGraphUtilities::GetAllModuleNodes(&EmitterGraph))
		{
			if (ModuleNode == nullptr || !ModuleNode->IsNodeEnabled())
			{
				continue;
			}
			const FString ModulePath = GetModulePath(*ModuleNode);
			if (ModulePath != ParticleStateModulePath)
			{
				if (ModuleWritesParameter(*ModuleNode, AliveParameters))
				{
					bAnyOtherAliveWriter = true;
					bOtherModuleKills |= !ModulePath.StartsWith(StockModulePathPrefix);
				}
				continue;
			}
			++NumParticleStateModules;
			FModuleContext Context;
			Context.Node = ModuleNode;
			const FInputValue DieWhenEmitterDeactivates = ReadInput(Context, NAME_DieWhenEmitterDeactivates);
			const FInputValue KillOnLifetime = ReadInput(Context, NAME_KillOnLifetime);
			if (IsConstant(DieWhenEmitterDeactivates, true) || IsConstant(KillOnLifetime, true))
			{
				return EParticleDeath::Proven;
			}
			// Older versions of the module have no deactivation input, which reads as unreadable and means it does not kill.
			bParticleStateKillsNothing &= IsConstant(KillOnLifetime, false) && (IsConstant(DieWhenEmitterDeactivates, false) || DieWhenEmitterDeactivates.Status == EInputStatus::Unreadable);
		}
		if (NumParticleStateModules == 0)
		{
			return bOtherModuleKills ? EParticleDeath::Proven : EParticleDeath::Unknown;
		}
		return NumParticleStateModules == 1 && bParticleStateKillsNothing && !bAnyOtherAliveWriter ? EParticleDeath::Never : EParticleDeath::Unknown;
	}

	FClassification ClassifyStatefulEmitter(FNiagaraPlaybackTypeResult& Result, const FNiagaraEmitterHandle& Handle, FName EmitterName)
	{
		FClassification Classification;
		FVersionedNiagaraEmitterData* EmitterData = Handle.GetEmitterData();
		UNiagaraGraph* EmitterGraph = EmitterData ? GetSourceGraph(EmitterData->GraphSource) : nullptr;
		if (EmitterGraph == nullptr)
		{
			AddReason(Result, ENiagaraPlaybackTypeReasonCode::MissingGraph, EmitterName, TEXT("The emitter has no script graph."));
			return Classification;
		}

		const FName WrittenParameters[] = { NAME_EmitterExecutionState };
		TArray<TPair<UNiagaraNodeFunctionCall*, const UNiagaraScript*>> StateModules;
		bool bHasCustomWriter = false;
		for (ENiagaraScriptUsage Usage : { ENiagaraScriptUsage::EmitterSpawnScript, ENiagaraScriptUsage::EmitterUpdateScript })
		{
			const UNiagaraScript* OwningScript = Usage == ENiagaraScriptUsage::EmitterSpawnScript ? EmitterData->EmitterSpawnScriptProps.Script : EmitterData->EmitterUpdateScriptProps.Script;
			for (UNiagaraNodeFunctionCall* ModuleNode : GetEnabledModules(*EmitterGraph, Usage))
			{
				const FString ModulePath = GetModulePath(*ModuleNode);
				if (ModulePath == EmitterStateModulePath || ModulePath == EmitterLifeCycleModulePath)
				{
					StateModules.Emplace(ModuleNode, OwningScript);
				}
				else if (ModuleWritesParameter(*ModuleNode, WrittenParameters))
				{
					bHasCustomWriter = true;
					AddReason(Result, ENiagaraPlaybackTypeReasonCode::CustomExecutionStateWriter, EmitterName, FString::Printf(TEXT("Emitter module %s writes Emitter.ExecutionState."), *GetModuleLabel(*ModuleNode)));
				}
			}
		}
		if (bHasCustomWriter)
		{
			return Classification;
		}
		if (StateModules.Num() > 1)
		{
			AddReason(Result, ENiagaraPlaybackTypeReasonCode::MultipleStateModules, EmitterName, FString::Printf(TEXT("The emitter has %d life cycle modules."), StateModules.Num()));
			return Classification;
		}
		if (StateModules.Num() == 0)
		{
			AddReason(Result, ENiagaraPlaybackTypeReasonCode::NoStateModule, EmitterName, TEXT("The emitter has no Emitter State module."));
			return Classification;
		}

		FModuleContext Context;
		Context.Node = StateModules[0].Key;
		Context.OwningScript = StateModules[0].Value;
		Context.UniqueEmitterName = Handle.GetUniqueInstanceName();
		if (GetModulePath(*Context.Node) == EmitterLifeCycleModulePath)
		{
			Classification = ClassifyLegacyEmitterLifeCycle(Result, Context, EmitterName);
		}
		else
		{
			Classification = ClassifyStateModule(Result, Context, EmitterName, true);
		}

		if (!Classification.bInactiveResponseKill)
		{
			const EParticleDeath ParticleDeath = GetParticleDeath(*EmitterGraph);
			Classification.bParticlesMayNeverDie = ParticleDeath == EParticleDeath::Unknown;
			Classification.bParticlesNeverDie = ParticleDeath == EParticleDeath::Never;
		}
		return Classification;
	}

	FClassification ClassifyLightweightEmitter(FNiagaraPlaybackTypeResult& Result, const FNiagaraEmitterHandle& Handle, FName EmitterName)
	{
		FClassification Classification;
		const UNiagaraStatelessEmitter* StatelessEmitter = Handle.GetStatelessEmitter();
		if (StatelessEmitter == nullptr)
		{
			AddReason(Result, ENiagaraPlaybackTypeReasonCode::MissingGraph, EmitterName, TEXT("The lightweight emitter is missing."));
			return Classification;
		}

		const FNiagaraEmitterStateData& EmitterState = StatelessEmitter->GetEmitterState();
		Classification.bEndedBySystem = true;
		Classification.bInactiveResponseKill = EmitterState.InactiveResponse == ENiagaraEmitterInactiveResponse::Kill;
		Classification.LoopBehavior = DescribeEnum(EmitterState.LoopBehavior);
		Classification.LoopDurationMode = DescribeEnum(EmitterState.LoopDurationMode);
		Classification.LifeCycleMode = TEXT("Self");
		switch (EmitterState.LoopBehavior)
		{
			case ENiagaraLoopBehavior::Infinite:
				Classification.Class = ELifeCycleClass::Endless;
				AddReason(Result, ENiagaraPlaybackTypeReasonCode::EmitterInfiniteLoop, EmitterName, TEXT("Lightweight emitter loops forever."));
				break;
			case ENiagaraLoopBehavior::Multiple:
				Classification.Class = ELifeCycleClass::Finite;
				AddReason(Result, ENiagaraPlaybackTypeReasonCode::EmitterFinite, EmitterName, FString::Printf(TEXT("Lightweight emitter loops %d times."), EmitterState.LoopCount));
				break;
			case ENiagaraLoopBehavior::Once:
				if (EmitterState.LoopDurationMode == ENiagaraLoopDurationMode::Infinite)
				{
					Classification.Class = ELifeCycleClass::Endless;
					AddReason(Result, ENiagaraPlaybackTypeReasonCode::EmitterInfiniteDuration, EmitterName, TEXT("Lightweight emitter loops once with an infinite duration."));
				}
				else
				{
					Classification.Class = ELifeCycleClass::Finite;
					AddReason(Result, ENiagaraPlaybackTypeReasonCode::EmitterFinite, EmitterName, TEXT("Lightweight emitter loops once with a fixed duration."));
				}
				break;
			default:
				AddReason(Result, ENiagaraPlaybackTypeReasonCode::InputUnreadable, EmitterName, FString::Printf(TEXT("Lightweight emitter has unknown loop behavior %d."), int32(EmitterState.LoopBehavior)));
				break;
		}
		return Classification;
	}
}

namespace FNiagaraSystemPlaybackTypeResolver
{
	FNiagaraPlaybackTypeResult Resolve(const UNiagaraSystem& System)
	{
		using namespace NiagaraSystemPlaybackTypeResolverPrivate;

		FNiagaraPlaybackTypeResult Result;

		TArray<const FNiagaraEmitterHandle*> EnabledHandles;
		bool bAllEmittersLightweight = true;
		for (const FNiagaraEmitterHandle& Handle : System.GetEmitterHandles())
		{
			if (Handle.GetIsEnabled())
			{
				EnabledHandles.Add(&Handle);
				bAllEmittersLightweight &= Handle.GetEmitterMode() == ENiagaraEmitterMode::Stateless;
			}
		}
		if (EnabledHandles.Num() == 0)
		{
			AddReason(Result, ENiagaraPlaybackTypeReasonCode::NoEnabledEmitters, NAME_None, TEXT("The system has no enabled emitters."));
			Result.PrimaryCode = ENiagaraPlaybackTypeReasonCode::NoEnabledEmitters;
			return Result;
		}

		const int32 NumSystemReasons = Result.Reasons.Num();
		const FClassification SystemState = ClassifySystemState(Result, System, bAllEmittersLightweight);
		const bool bSystemKills = SystemState.Class == ELifeCycleClass::Finite && SystemState.bInactiveResponseKill;
		TOptional<ENiagaraPlaybackTypeReasonCode> SystemUndefinedCode;
		for (int32 ReasonIndex = NumSystemReasons; ReasonIndex < Result.Reasons.Num(); ++ReasonIndex)
		{
			if (IsUndefinedCause(Result.Reasons[ReasonIndex].Code))
			{
				SystemUndefinedCode = Result.Reasons[ReasonIndex].Code;
				break;
			}
		}

		int32 NumFinite = 0;
		int32 NumEndless = 0;
		for (const FNiagaraEmitterHandle* Handle : EnabledHandles)
		{
			const FName EmitterName(*Handle->GetUniqueInstanceName());
			const int32 FirstEmitterReason = Result.Reasons.Num();
			FClassification Emitter = Handle->GetEmitterMode() == ENiagaraEmitterMode::Stateless ? ClassifyLightweightEmitter(Result, *Handle, EmitterName) : ClassifyStatefulEmitter(Result, *Handle, EmitterName);
			TOptional<ENiagaraPlaybackTypeReasonCode> DecidingCode;
			if (bSystemKills && Emitter.Class != ELifeCycleClass::Finite)
			{
				// The system sets itself complete when its loops end, whatever the emitter does.
				Emitter.Class = ELifeCycleClass::Finite;
				DecidingCode = ENiagaraPlaybackTypeReasonCode::SystemStateFinite;
			}
			else if (Emitter.bFollowsSystem)
			{
				Emitter.Class = SystemState.Class == ELifeCycleClass::NotApplied ? ELifeCycleClass::Endless : SystemState.Class;
				if (Emitter.Class == ELifeCycleClass::Endless)
				{
					AddReason(Result, ENiagaraPlaybackTypeReasonCode::EmitterFollowsEndlessSystem, EmitterName, TEXT("The emitter follows the system life cycle which never ends."));
				}
				else if (Emitter.Class == ELifeCycleClass::Finite)
				{
					DecidingCode = ENiagaraPlaybackTypeReasonCode::SystemStateFinite;
				}
				else
				{
					DecidingCode = SystemUndefinedCode;
				}
			}
			else if (SystemState.Class == ELifeCycleClass::Finite && Emitter.Class != ELifeCycleClass::Finite)
			{
				if (Emitter.bEndedBySystem)
				{
					Emitter.Class = ELifeCycleClass::Finite;
					AddReason(Result, ENiagaraPlaybackTypeReasonCode::EmitterEndedBySystem, EmitterName, TEXT("The emitter manages its own loops but goes inactive when the system state ends the system."));
				}
				else if (Emitter.Class == ELifeCycleClass::Endless)
				{
					DecidingCode = ENiagaraPlaybackTypeReasonCode::EmitterOutlivesSystem;
					AddReason(Result, ENiagaraPlaybackTypeReasonCode::EmitterOutlivesSystem, EmitterName, TEXT("The system state ends but the emitter manages its own life cycle with Scalability Mode System and does not end by itself, so the system never completes."));
				}
			}
			// A finite emitter only completes once it is told to and its particles are gone, unless the system completes itself regardless.
			if (Emitter.Class == ELifeCycleClass::Finite && !bSystemKills)
			{
				if (Emitter.bInactiveResponseContinue && !Emitter.bFollowsSystem)
				{
					// The system only completes once every emitter has, so an emitter that waits for the system never completes.
					Emitter.Class = ELifeCycleClass::Endless;
					DecidingCode = ENiagaraPlaybackTypeReasonCode::EmitterWaitsForSystem;
					AddReason(Result, ENiagaraPlaybackTypeReasonCode::EmitterWaitsForSystem, EmitterName, TEXT("The emitter's Inactive Response is Continue, so it only completes when the system does, which waits for the emitter: the system never completes."));
				}
				else if (Emitter.bWaitsForSystem && !Emitter.bInactiveResponseContinue)
				{
					Emitter.Class = ELifeCycleClass::Undefined;
					DecidingCode = ENiagaraPlaybackTypeReasonCode::EmitterWaitsForSystem;
					AddReason(Result, ENiagaraPlaybackTypeReasonCode::EmitterWaitsForSystem, EmitterName, TEXT("The emitter's Inactive Response is not a constant, so it may only complete when the system does."));
				}
				else if (Emitter.bParticlesNeverDie)
				{
					Emitter.Class = ELifeCycleClass::Endless;
					DecidingCode = ENiagaraPlaybackTypeReasonCode::ParticlesNeverDie;
					AddReason(Result, ENiagaraPlaybackTypeReasonCode::ParticlesNeverDie, EmitterName, TEXT("The Particle State module neither kills particles when their lifetime has elapsed nor lets them die when the emitter deactivates, and no other module kills them, so the emitter never completes."));
				}
				else if (Emitter.bParticlesMayNeverDie)
				{
					Emitter.Class = ELifeCycleClass::Undefined;
					DecidingCode = ENiagaraPlaybackTypeReasonCode::ParticlesMayNeverDie;
					AddReason(Result, ENiagaraPlaybackTypeReasonCode::ParticlesMayNeverDie, EmitterName, TEXT("The emitter's particles are not proven to die: the Particle State module does not kill them when their lifetime has elapsed or let them die when the emitter deactivates, and no other module kills them. With Inactive Response Complete the emitter may never complete."));
				}
			}
			for (int32 ReasonIndex = Result.Reasons.Num() - 1; !DecidingCode.IsSet() && ReasonIndex >= FirstEmitterReason; --ReasonIndex)
			{
				DecidingCode = Result.Reasons[ReasonIndex].Code;
			}

			FNiagaraPlaybackTypeEmitterResult& EmitterResult = Result.Emitters.AddDefaulted_GetRef();
			EmitterResult.EmitterName = EmitterName;
			EmitterResult.Class = Emitter.Class == ELifeCycleClass::Finite ? ENiagaraPlaybackTypeEmitterClass::Finite : Emitter.Class == ELifeCycleClass::Endless ? ENiagaraPlaybackTypeEmitterClass::Endless : ENiagaraPlaybackTypeEmitterClass::Unclassified;
			EmitterResult.Code = DecidingCode.Get(ENiagaraPlaybackTypeReasonCode::InputUnreadable);
			EmitterResult.LoopBehavior = MoveTemp(Emitter.LoopBehavior);
			EmitterResult.LoopDurationMode = MoveTemp(Emitter.LoopDurationMode);
			EmitterResult.LifeCycleMode = MoveTemp(Emitter.LifeCycleMode);
			NumFinite += Emitter.Class == ELifeCycleClass::Finite ? 1 : 0;
			NumEndless += Emitter.Class == ELifeCycleClass::Endless ? 1 : 0;
		}

		if (NumFinite == EnabledHandles.Num())
		{
			Result.PlaybackType = ENiagaraSystemPlaybackType::OneShot;
			Result.PrimaryCode = SystemState.Class == ELifeCycleClass::Finite ? ENiagaraPlaybackTypeReasonCode::SystemStateFinite : ENiagaraPlaybackTypeReasonCode::EmitterFinite;
		}
		else if (NumEndless > 0 && SystemState.Class != ELifeCycleClass::Undefined && SystemState.bCompletesWhenUnused)
		{
			// Endless emitters may still stop producing particles, for example when they only burst, and then the module ends the system.
			Result.PrimaryCode = ENiagaraPlaybackTypeReasonCode::SystemCompletesWhenUnused;
		}
		else if (NumEndless > 0 && SystemState.Class != ELifeCycleClass::Undefined)
		{
			Result.PlaybackType = ENiagaraSystemPlaybackType::Continuous;
			const ENiagaraPlaybackTypeReasonCode ContinuousCodes[] = { ENiagaraPlaybackTypeReasonCode::EmitterFollowsEndlessSystem, ENiagaraPlaybackTypeReasonCode::EmitterInfiniteLoop, ENiagaraPlaybackTypeReasonCode::EmitterInfiniteDuration, ENiagaraPlaybackTypeReasonCode::EmitterOutlivesSystem, ENiagaraPlaybackTypeReasonCode::EmitterWaitsForSystem, ENiagaraPlaybackTypeReasonCode::ParticlesNeverDie };
			for (ENiagaraPlaybackTypeReasonCode Code : ContinuousCodes)
			{
				if (Result.Emitters.ContainsByPredicate([Code](const FNiagaraPlaybackTypeEmitterResult& EmitterResult) { return EmitterResult.Class == ENiagaraPlaybackTypeEmitterClass::Endless && EmitterResult.Code == Code; }))
				{
					Result.PrimaryCode = Code;
					break;
				}
			}
		}
		else if (SystemUndefinedCode.IsSet())
		{
			Result.PrimaryCode = SystemUndefinedCode.GetValue();
		}
		else if (const FNiagaraPlaybackTypeEmitterResult* Unclassified = Result.Emitters.FindByPredicate([](const FNiagaraPlaybackTypeEmitterResult& EmitterResult) { return EmitterResult.Class == ENiagaraPlaybackTypeEmitterClass::Unclassified; }))
		{
			Result.PrimaryCode = Unclassified->Code;
		}
		return Result;
	}
}

const TCHAR* LexToString(ENiagaraPlaybackTypeReasonCode Code)
{
	switch (Code)
	{
		case ENiagaraPlaybackTypeReasonCode::SystemStateFinite:				return TEXT("SystemStateFinite");
		case ENiagaraPlaybackTypeReasonCode::SystemStateInfinite:			return TEXT("SystemStateInfinite");
		case ENiagaraPlaybackTypeReasonCode::SystemStateMissing:			return TEXT("SystemStateMissing");
		case ENiagaraPlaybackTypeReasonCode::SystemStateNotApplied:			return TEXT("SystemStateNotApplied");
		case ENiagaraPlaybackTypeReasonCode::EmitterFinite:					return TEXT("EmitterFinite");
		case ENiagaraPlaybackTypeReasonCode::EmitterInfiniteLoop:			return TEXT("EmitterInfiniteLoop");
		case ENiagaraPlaybackTypeReasonCode::EmitterInfiniteDuration:		return TEXT("EmitterInfiniteDuration");
		case ENiagaraPlaybackTypeReasonCode::EmitterFollowsEndlessSystem:	return TEXT("EmitterFollowsEndlessSystem");
		case ENiagaraPlaybackTypeReasonCode::EmitterEndedBySystem:			return TEXT("EmitterEndedBySystem");
		case ENiagaraPlaybackTypeReasonCode::EmitterOutlivesSystem:			return TEXT("EmitterOutlivesSystem");
		case ENiagaraPlaybackTypeReasonCode::ParticlesMayNeverDie:			return TEXT("ParticlesMayNeverDie");
		case ENiagaraPlaybackTypeReasonCode::CustomExecutionStateWriter:	return TEXT("CustomExecutionStateWriter");
		case ENiagaraPlaybackTypeReasonCode::LegacyLoopCountNotConstant:	return TEXT("LegacyLoopCountNotConstant");
		case ENiagaraPlaybackTypeReasonCode::MultipleStateModules:			return TEXT("MultipleStateModules");
		case ENiagaraPlaybackTypeReasonCode::NoStateModule:					return TEXT("NoStateModule");
		case ENiagaraPlaybackTypeReasonCode::InputNotConstant:				return TEXT("InputNotConstant");
		case ENiagaraPlaybackTypeReasonCode::InputUnreadable:				return TEXT("InputUnreadable");
		case ENiagaraPlaybackTypeReasonCode::NoEnabledEmitters:				return TEXT("NoEnabledEmitters");
		case ENiagaraPlaybackTypeReasonCode::MissingGraph:					return TEXT("MissingGraph");
		case ENiagaraPlaybackTypeReasonCode::SystemCompletesWhenUnused:	return TEXT("SystemCompletesWhenUnused");
		case ENiagaraPlaybackTypeReasonCode::EmitterWaitsForSystem:		return TEXT("EmitterWaitsForSystem");
		case ENiagaraPlaybackTypeReasonCode::ParticlesNeverDie:			return TEXT("ParticlesNeverDie");
	}
	return TEXT("Unknown");
}

const TCHAR* LexToString(ENiagaraPlaybackTypeEmitterClass Class)
{
	switch (Class)
	{
		case ENiagaraPlaybackTypeEmitterClass::Finite:			return TEXT("Finite");
		case ENiagaraPlaybackTypeEmitterClass::Endless:			return TEXT("Endless");
		case ENiagaraPlaybackTypeEmitterClass::Unclassified:	return TEXT("Unclassified");
	}
	return TEXT("Unknown");
}
