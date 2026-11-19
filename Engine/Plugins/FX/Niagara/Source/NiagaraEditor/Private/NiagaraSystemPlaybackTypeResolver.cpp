// Copyright Epic Games, Inc. All Rights Reserved.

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
	const TCHAR* ParticleStateModulePath = TEXT("/Niagara/Modules/Update/Lifetime/ParticleState.ParticleState");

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
		bool bParticlesMayNeverDie = false;
	};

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
		if (Cast<const UNiagaraNodeParameterMapGet>(LinkedNode))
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
					if (CustomHlslNode->GetCustomHlsl().Contains(ParameterName.ToString()))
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

		if (bIsEmitter)
		{
			const FName NAME_LifeCycleMode("Life Cycle Mode");
			const FInputValue LifeCycleMode = ReadInput(Context, NAME_LifeCycleMode);
			if (ReportNotConstant(Result, EmitterName, Node, NAME_LifeCycleMode, LifeCycleMode))
			{
				return Classification;
			}
			if (LifeCycleMode.EnumName == TEXT("System"))
			{
				Classification.bFollowsSystem = true;
				return Classification;
			}
			if (LifeCycleMode.EnumName != TEXT("Self"))
			{
				AddReason(Result, ENiagaraPlaybackTypeReasonCode::InputUnreadable, EmitterName, FString::Printf(TEXT("%s has unknown Life Cycle Mode %d."), *Node.GetFunctionName(), LifeCycleMode.IntValue));
				return Classification;
			}

			// In Self mode the module only copies an internally driven system state change onto the emitter when Scalability Mode is Self, otherwise it only follows owner and scalability changes.
			const FInputValue ScalabilityMode = ReadInput(Context, FName("Scalability Mode"));
			Classification.bEndedBySystem = ScalabilityMode.Status == EInputStatus::Value && ScalabilityMode.EnumName == TEXT("Self");
		}

		const FName NAME_InactiveResponse("Inactive Response");
		const FInputValue InactiveResponse = ReadInput(Context, NAME_InactiveResponse);
		Classification.bInactiveResponseKill = IsKillResponse(InactiveResponse);

		const FName NAME_LoopBehavior("Loop Behavior");
		const FInputValue LoopBehavior = ReadInput(Context, NAME_LoopBehavior);
		if (ReportNotConstant(Result, EmitterName, Node, NAME_LoopBehavior, LoopBehavior))
		{
			return Classification;
		}

		const ENiagaraPlaybackTypeReasonCode FiniteCode = bIsEmitter ? ENiagaraPlaybackTypeReasonCode::EmitterFinite : ENiagaraPlaybackTypeReasonCode::SystemStateFinite;
		const ENiagaraPlaybackTypeReasonCode InfiniteCode = bIsEmitter ? ENiagaraPlaybackTypeReasonCode::EmitterInfiniteLoop : ENiagaraPlaybackTypeReasonCode::SystemStateInfinite;
		if (LoopBehavior.EnumName == TEXT("Infinite"))
		{
			Classification.Class = ELifeCycleClass::Endless;
			AddReason(Result, InfiniteCode, EmitterName, FString::Printf(TEXT("%s loops forever."), *Node.GetFunctionName()));
		}
		else if (LoopBehavior.EnumName == TEXT("Multiple"))
		{
			Classification.Class = ELifeCycleClass::Finite;
			AddReason(Result, FiniteCode, EmitterName, FString::Printf(TEXT("%s loops multiple times."), *Node.GetFunctionName()));
		}
		else if (LoopBehavior.EnumName == TEXT("Once"))
		{
			const FName NAME_LoopDurationMode("Loop Duration Mode");
			const FInputValue LoopDurationMode = ReadInput(Context, NAME_LoopDurationMode);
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
			AddReason(Result, ENiagaraPlaybackTypeReasonCode::InputUnreadable, EmitterName, FString::Printf(TEXT("%s has unknown Loop Behavior %d."), *Node.GetFunctionName(), LoopBehavior.IntValue));
		}
		return Classification;
	}

	FClassification ClassifyLegacyEmitterLifeCycle(FNiagaraPlaybackTypeResult& Result, const FModuleContext& Context, FName EmitterName)
	{
		FClassification Classification;
		const FName NAME_MaxLoopCount("MaxLoopCount");
		const FInputValue MaxLoopCount = ReadInput(Context, NAME_MaxLoopCount);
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
		for (ENiagaraScriptUsage Usage : { ENiagaraScriptUsage::SystemSpawnScript, ENiagaraScriptUsage::SystemUpdateScript })
		{
			for (UNiagaraNodeFunctionCall* ModuleNode : GetEnabledModules(*SystemGraph, Usage))
			{
				const FString ModulePath = GetModulePath(*ModuleNode);
				if (ModulePath == SystemStateModulePath || ModulePath == SystemLifeCycleModulePath)
				{
					StateModules.Add(ModuleNode);
				}
				else if (ModuleWritesParameter(*ModuleNode, WrittenParameters))
				{
					bHasCustomWriter = true;
					AddReason(Result, ENiagaraPlaybackTypeReasonCode::CustomExecutionStateWriter, NAME_None, FString::Printf(TEXT("System module %s writes System.ExecutionState."), *GetModuleLabel(*ModuleNode)));
				}
			}
		}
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
		if (Classification.Class == ELifeCycleClass::Finite && Classification.bInactiveResponseKill)
		{
			AddReason(Result, ENiagaraPlaybackTypeReasonCode::SystemStateFinite, NAME_None, TEXT("The system state uses Inactive Response Kill so the system completes when its loops end."));
		}
		return Classification;
	}

	bool CanParticlesDie(UNiagaraGraph& EmitterGraph)
	{
		const FName WrittenParameters[] = { NAME_DataInstanceAlive, NAME_ParticlesDataInstanceAlive };
		const FName NAME_KillOnLifetime("Kill Particles When Lifetime Has Elapsed");
		for (UNiagaraNodeFunctionCall* ModuleNode : FNiagaraStackGraphUtilities::GetAllModuleNodes(&EmitterGraph))
		{
			if (ModuleNode == nullptr || !ModuleNode->IsNodeEnabled())
			{
				continue;
			}
			if (GetModulePath(*ModuleNode) == ParticleStateModulePath)
			{
				FModuleContext Context;
				Context.Node = ModuleNode;
				const FInputValue KillOnLifetime = ReadInput(Context, NAME_KillOnLifetime);
				if (KillOnLifetime.Status != EInputStatus::Value || KillOnLifetime.IntValue != 0)
				{
					return true;
				}
			}
			else if (ModuleWritesParameter(*ModuleNode, WrittenParameters))
			{
				return true;
			}
		}
		return false;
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
			Classification.bParticlesMayNeverDie = !CanParticlesDie(*EmitterGraph);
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
			return Result;
		}

		const FClassification SystemState = ClassifySystemState(Result, System, bAllEmittersLightweight);
		if (SystemState.Class == ELifeCycleClass::Finite && SystemState.bInactiveResponseKill)
		{
			Result.PlaybackType = ENiagaraSystemPlaybackType::OneShot;
			return Result;
		}

		int32 NumFinite = 0;
		int32 NumEndless = 0;
		for (const FNiagaraEmitterHandle* Handle : EnabledHandles)
		{
			const FName EmitterName(*Handle->GetUniqueInstanceName());
			FClassification Emitter = Handle->GetEmitterMode() == ENiagaraEmitterMode::Stateless ? ClassifyLightweightEmitter(Result, *Handle, EmitterName) : ClassifyStatefulEmitter(Result, *Handle, EmitterName);
			if (Emitter.bFollowsSystem)
			{
				Emitter.Class = SystemState.Class == ELifeCycleClass::NotApplied ? ELifeCycleClass::Endless : SystemState.Class;
				if (Emitter.Class == ELifeCycleClass::Endless)
				{
					AddReason(Result, ENiagaraPlaybackTypeReasonCode::EmitterFollowsEndlessSystem, EmitterName, TEXT("The emitter follows the system life cycle which never ends."));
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
					AddReason(Result, ENiagaraPlaybackTypeReasonCode::EmitterOutlivesSystem, EmitterName, TEXT("The emitter manages its own life cycle with Scalability Mode System, so it keeps running after the system state ends and the system never completes."));
				}
			}
			if (Emitter.Class == ELifeCycleClass::Finite && Emitter.bParticlesMayNeverDie)
			{
				AddReason(Result, ENiagaraPlaybackTypeReasonCode::ParticlesMayNeverDie, EmitterName, TEXT("No module kills particles, so with Inactive Response Complete the emitter may never complete."));
			}
			NumFinite += Emitter.Class == ELifeCycleClass::Finite ? 1 : 0;
			NumEndless += Emitter.Class == ELifeCycleClass::Endless ? 1 : 0;
		}

		if (NumFinite == EnabledHandles.Num())
		{
			Result.PlaybackType = ENiagaraSystemPlaybackType::OneShot;
		}
		else if (NumEndless > 0 && SystemState.Class != ELifeCycleClass::Undefined)
		{
			Result.PlaybackType = ENiagaraSystemPlaybackType::Continuous;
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
	}
	return TEXT("Unknown");
}
