// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetOperations/NiagaraCodeModuleAssetOperations.h"

#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"
#include "AssetOperations/NiagaraModuleAssetOperations.h"
#include "AssetOperations/NiagaraScratchPadAssetOperations.h"
#include "CustomCode/NiagaraCustomCodeCompiler.h"
#include "EdGraphSchema_Niagara.h"
#include "NiagaraConstants.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraGraph.h"
#include "NiagaraHlslTranslator.h"
#include "NiagaraNodeCustomUsl.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeInput.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraNodeParameterMapGet.h"
#include "NiagaraNodeParameterMapSet.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraScriptVariable.h"
#include "NiagaraSimulationStageBase.h"
#include "NiagaraSystem.h"
#include "ScopedTransaction.h"
#include "ViewModels/Stack/NiagaraParameterHandle.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

#define LOCTEXT_NAMESPACE "NiagaraCodeModuleAssetOperations"

namespace UE::Niagara::AssetOperations
{

namespace CodeModulePrivate
{
	// The code node passes the parameter map through, so the translator keeps it, and its data interface calls, when it has no outputs.
	const FName MapInName(TEXT("MapIn"));
	const FName MapOutName(TEXT("MapOut"));

	/** Version's data, or with an invalid Version the one a stack calls by default, which is the one a definition is written to. */
	const FVersionedNiagaraScriptData* GetVersionData(const UNiagaraScript& Script, const FGuid& Version = FGuid())
	{
		return Script.GetScriptData(Version.IsValid() ? Version : Script.GetExposedVersion().VersionGuid);
	}

	UNiagaraGraph* GetGraph(const UNiagaraScript& Script, const FGuid& Version = FGuid())
	{
		const FVersionedNiagaraScriptData* ScriptData = GetVersionData(Script, Version);
		// GetSource has no const overload; nothing is changed through it.
		const UNiagaraScriptSource* Source = ScriptData != nullptr ? Cast<UNiagaraScriptSource>(const_cast<FVersionedNiagaraScriptData*>(ScriptData)->GetSource()) : nullptr;
		return Source != nullptr ? Source->NodeGraph : nullptr;
	}

	bool IsModuleInput(const FNiagaraVariableBase& Variable)
	{
		return FNiagaraParameterHandle(Variable.GetName()).IsModuleHandle();
	}

	bool IsObjectType(const FNiagaraTypeDefinition& Type)
	{
		return Type.IsDataInterface() || Type.IsUObject();
	}

	/** In a namespace modules write. The rest, such as User, Engine, Module and Indices, are read only or external constants. */
	bool IsWritableNamespace(const FNiagaraVariableBase& Output)
	{
		const FName WritableNamespaces[] = { FNiagaraConstants::ParticleAttributeNamespace, FNiagaraConstants::EmitterNamespace, FNiagaraConstants::SystemNamespace, FNiagaraConstants::TransientNamespace, FNiagaraConstants::StackContextNamespace };
		return Algo::AnyOf(WritableNamespaces, [&Output](FName Namespace) { return Output.IsInNameSpace(Namespace); });
	}

	/**
	 * Why the translator would refuse writing the output in a stack of this usage, as FNiagaraHlslTranslator::IsWriteAllowedForNamespace does,
	 * or empty. Compiling the code alone does not catch these, and the module's own graph is only translated within a stack.
	 */
	FText GetOutputWriteError(const FNiagaraVariableBase& Output, ENiagaraScriptUsage Usage)
	{
		const bool bSystem = Output.IsInNameSpace(FNiagaraConstants::SystemNamespace);
		const bool bEmitter = Output.IsInNameSpace(FNiagaraConstants::EmitterNamespace);
		const bool bParticles = Output.IsInNameSpace(FNiagaraConstants::ParticleAttributeNamespace);
		// A simulation stage can write its iteration data interface's Emitter values, which only its stack knows, so that is left to the translator.
		const bool bSimulationStage = Usage == ENiagaraScriptUsage::ParticleSimulationStageScript;
		const bool bRefused = (UNiagaraScript::IsSystemScript(Usage) && (bEmitter || bParticles))
			|| (UNiagaraScript::IsEmitterScript(Usage) && (bSystem || bParticles))
			|| (UNiagaraScript::IsParticleScript(Usage) && (bSystem || (bEmitter && !bSimulationStage)));
		return bRefused
			? FText::Format(LOCTEXT("OutputNotWritable", "Output '{0}' cannot be written in a {1} stack, which the module lists."), FText::FromName(Output.GetName()), StaticEnum<ENiagaraScriptUsage>()->GetDisplayNameTextByValue(static_cast<int64>(Usage)))
			: FText::GetEmpty();
	}

	/** The emitter data whose graph holds Caller, of a system's emitter or an emitter asset, or null for a call in a system's own stacks. */
	FVersionedNiagaraEmitterData* FindCallingEmitterData(const UNiagaraNodeFunctionCall& Caller)
	{
		UNiagaraEmitter* Emitter = Caller.GetTypedOuter<UNiagaraEmitter>();
		if (Emitter == nullptr)
		{
			return nullptr;
		}
		const UNiagaraGraph* CallerGraph = Caller.GetNiagaraGraph();
		for (const FNiagaraAssetVersion& Version : Emitter->GetAllAvailableVersions())
		{
			FVersionedNiagaraEmitterData* EmitterData = Emitter->GetEmitterData(Version.VersionGuid);
			const UNiagaraScriptSource* EmitterSource = EmitterData != nullptr ? Cast<UNiagaraScriptSource>(EmitterData->GraphSource) : nullptr;
			if (EmitterSource != nullptr && EmitterSource->NodeGraph == CallerGraph)
			{
				return EmitterData;
			}
		}
		return nullptr;
	}

	/**
	 * Adds why the stage would not write the definition's Emitter outputs, as FNiagaraHlslTranslator::IsWriteAllowedForNamespace decides from what
	 * the stage iterates over. By default the translator only warns and drops the write, so the module would compile and change nothing.
	 */
	void GetStageWriteErrors(const FCodeModuleDefinition& Definition, const UNiagaraSimulationStageBase& Stage, TArray<FText>& OutErrors)
	{
		// Other stage classes describe what they iterate over themselves, so they are left to the translator.
		const UNiagaraSimulationStageGeneric* GenericStage = Cast<UNiagaraSimulationStageGeneric>(&Stage);
		if (GenericStage == nullptr)
		{
			return;
		}
		const FName IterationInterface = GenericStage->IterationSource == ENiagaraIterationSource::DataInterface ? GenericStage->DataInterface.BoundVariable.GetName() : FName();
		const UNiagaraEmitter* Emitter = Stage.GetTypedOuter<UNiagaraEmitter>();
		const FText StageName = FText::Format(LOCTEXT("StageName", "'{0}' of '{1}'"), FText::FromName(Stage.SimulationStageName), FText::FromString(Emitter != nullptr ? Emitter->GetUniqueEmitterName() : FString()));
		for (const FCodeModuleParameter& Output : Definition.Outputs)
		{
			if (!Output.Variable.IsInNameSpace(FNiagaraConstants::EmitterNamespace) || (!IterationInterface.IsNone() && Output.Variable.IsInNameSpace(IterationInterface)))
			{
				continue;
			}
			OutErrors.Add(IterationInterface.IsNone()
				? FText::Format(LOCTEXT("StageIteratesNoInterface", "Output '{0}' cannot be written in simulation stage {1}, which does not iterate over a data interface; a simulation stage writes only the Emitter values of the data interface it iterates over. Write it in an emitter stack instead."), FText::FromName(Output.Variable.GetName()), StageName)
				: FText::Format(LOCTEXT("StageIteratesOtherInterface", "Output '{0}' cannot be written in simulation stage {1}, which iterates over {2}; a simulation stage writes only that data interface's values, such as {2}.Value or StackContext.Value."), FText::FromName(Output.Variable.GetName()), StageName, FText::FromName(IterationInterface)));
		}
	}

	/** Whether Emitter is one of its system's emitters or an emitter asset, rather than a removed emitter or a transient copy such as a merge's. */
	bool IsLiveEmitter(const UNiagaraEmitter& Emitter)
	{
		if (const UNiagaraSystem* System = Cast<UNiagaraSystem>(Emitter.GetOuter()))
		{
			return System->GetEmitterHandles().ContainsByPredicate([&Emitter](const FNiagaraEmitterHandle& Handle) { return Handle.GetInstance().Emitter == &Emitter; });
		}
		return Emitter.GetOuter() == Emitter.GetPackage() && Emitter.GetPackage() != GetTransientPackage();
	}

	/**
	 * Adds why the simulation stages already calling Script's exposed version would not write the definition's outputs. Disabled stages count, as
	 * they can be enabled again. Only loaded stacks calling the module directly are found, as for the refresh that follows.
	 */
	void GetCallingStageWriteErrors(UNiagaraScript& Script, const FCodeModuleDefinition& Definition, TArray<FText>& OutErrors)
	{
		TArray<UNiagaraNodeFunctionCall*> Callers;
		FNiagaraEditorUtilities::GetReferencingFunctionCallNodes(&Script, Callers);
		const FGuid ExposedVersion = Script.GetExposedVersion().VersionGuid;
		TSet<const UNiagaraSimulationStageBase*> Stages;
		for (const UNiagaraNodeFunctionCall* Caller : Callers)
		{
			if (Caller->SelectedScriptVersion.IsValid() && Caller->SelectedScriptVersion != ExposedVersion)
			{
				continue;
			}
			const UNiagaraNodeOutput* OutputNode = FNiagaraStackGraphUtilities::GetEmitterOutputNodeForStackNode(*Caller);
			const FVersionedNiagaraEmitterData* EmitterData = OutputNode != nullptr && OutputNode->GetUsage() == ENiagaraScriptUsage::ParticleSimulationStageScript ? FindCallingEmitterData(*Caller) : nullptr;
			if (EmitterData != nullptr && !IsLiveEmitter(*Caller->GetTypedOuter<UNiagaraEmitter>()))
			{
				continue;
			}
			if (const UNiagaraSimulationStageBase* Stage = EmitterData != nullptr ? EmitterData->GetSimulationStageById(OutputNode->GetUsageId()) : nullptr)
			{
				Stages.Add(Stage);
			}
		}
		for (const UNiagaraSimulationStageBase* Stage : Stages)
		{
			GetStageWriteErrors(Definition, *Stage, OutErrors);
		}
	}

	/** Everything wrong with the definition that building it would not report, so nothing is built from one that is refused. */
	void Validate(const FCodeModuleDefinition& Definition, TArray<FText>& OutErrors)
	{
		TSet<FName> CodeNames;
		auto ValidateParameters = [&OutErrors, &CodeNames](TConstArrayView<FCodeModuleParameter> Parameters, EEdGraphPinDirection Direction)
		{
			const bool bIsInput = Direction == EGPD_Input;
			const FText What = bIsInput ? LOCTEXT("Input", "Input") : LOCTEXT("Output", "Output");
			TSet<FName> Variables;
			for (const FCodeModuleParameter& Parameter : Parameters)
			{
				const FName VariableName = Parameter.Variable.GetName();
				const FNiagaraTypeDefinition& Type = Parameter.Variable.GetType();
				if (VariableName.IsNone() || !Type.IsValid())
				{
					OutErrors.Add(FText::Format(LOCTEXT("NeedsVariable", "{0} '{1}' needs a parameter name and a type."), What, FText::FromName(VariableName)));
					continue;
				}

				bool bAlreadyListed = false;
				Variables.Add(VariableName, &bAlreadyListed);
				if (bAlreadyListed)
				{
					OutErrors.Add(FText::Format(LOCTEXT("DuplicateVariable", "{0} '{1}' is listed twice."), What, FText::FromName(VariableName)));
				}

				// A pin name the node would sanitize or make unique would leave the code naming nothing.
				const FName CodeName = GetCodeName(Parameter);
				const FString CodeNameString = CodeName.ToString();
				const bool bIsIdentifier = !CodeName.IsNone() && (FChar::IsAlpha(CodeNameString[0]) || CodeNameString[0] == TEXT('_')) && Algo::AllOf(CodeNameString, [](TCHAR Char) { return FChar::IsAlnum(Char) || Char == TEXT('_'); });
				if (!bIsIdentifier)
				{
					OutErrors.Add(FText::Format(LOCTEXT("BadCodeName", "'{0}', the code name of {1} '{2}', is not an identifier: use letters, digits and underscores, starting with a letter or underscore."), FText::FromName(CodeName), What, FText::FromName(VariableName)));
				}
				else if (CodeNameString.Contains(TEXT("__")))
				{
					OutErrors.Add(FText::Format(LOCTEXT("DoubleUnderscoreCodeName", "'{0}', the code name of {1} '{2}', has two underscores in a row, which the generated shader code reserves; give it another code_name."), FText::FromName(CodeName), What, FText::FromName(VariableName)));
				}
				else if (FNiagaraHlslTranslator::GetSanitizedSymbolName(CodeNameString) != CodeNameString)
				{
					OutErrors.Add(FText::Format(LOCTEXT("KeywordCodeName", "'{0}', the code name of {1} '{2}', is a reserved word in the generated shader code; give it another code_name."), FText::FromName(CodeName), What, FText::FromName(VariableName)));
				}
				else if (CodeName == MapInName || CodeName == MapOutName)
				{
					OutErrors.Add(FText::Format(LOCTEXT("ReservedCodeName", "'{0}', the code name of {1} '{2}', names the module's parameter map pins; give it another code_name."), FText::FromName(CodeName), What, FText::FromName(VariableName)));
				}
				else
				{
					bool bCodeNameTaken = false;
					CodeNames.Add(CodeName, &bCodeNameTaken);
					if (bCodeNameTaken)
					{
						OutErrors.Add(FText::Format(LOCTEXT("DuplicateCodeName", "The code name '{0}' of {1} '{2}' is already used; give one of them a code_name."), FText::FromName(CodeName), What, FText::FromName(VariableName)));
					}
				}

				if (!UE::Niagara::CustomCode::IsSupportedPinType(Type) || (!bIsInput && IsObjectType(Type)))
				{
					if (Type == FNiagaraTypeDefinition::GetIDDef())
					{
						OutErrors.Add(FText::Format(LOCTEXT("IdType", "{0} '{1}' cannot be a {2}: write an int instead, and set the ID in the stack with a Set Parameters module whose value is the MakeNiagaraIDFromInt dynamic input, reading that int."), What, FText::FromName(VariableName), Type.GetNameText()));
					}
					else
					{
						OutErrors.Add(FText::Format(LOCTEXT("BadType", "{0} '{1}' cannot be a {2}: code modules take float, int and bool values of one to four components{3}."), What, FText::FromName(VariableName), Type.GetNameText(), bIsInput ? LOCTEXT("AndInterfaces", ", and data interface inputs") : FText::GetEmpty()));
					}
				}
				if (!bIsInput && !IsWritableNamespace(Parameter.Variable))
				{
					OutErrors.Add(FText::Format(LOCTEXT("ReadOnlyOutput", "Output '{0}' is in a namespace a module cannot write; write Particles, Emitter, System, Transient or StackContext parameters."), FText::FromName(VariableName)));
				}
				if (!bIsInput && FNiagaraConstants::IsEngineManagedAttribute(Parameter.Variable))
				{
					OutErrors.Add(FText::Format(LOCTEXT("EngineManagedOutput", "Output '{0}' is a particle attribute the engine manages, which cannot be set."), FText::FromName(VariableName)));
				}

				if (Parameter.Variable.IsDataAllocated())
				{
					if (!bIsInput || !IsModuleInput(Parameter.Variable))
					{
						OutErrors.Add(FText::Format(LOCTEXT("DefaultNotModule", "{0} '{1}' has a default, which only inputs in the Module namespace take."), What, FText::FromName(VariableName)));
					}
					else if (IsObjectType(Type))
					{
						OutErrors.Add(FText::Format(LOCTEXT("DefaultObject", "Input '{0}' has a default, which data interface and object inputs do not take yet; the stack's default is used."), FText::FromName(VariableName)));
					}
				}
			}
		};
		ValidateParameters(Definition.Inputs, EGPD_Input);
		ValidateParameters(Definition.Outputs, EGPD_Output);
		for (ENiagaraScriptUsage Usage : UNiagaraScript::GetSupportedUsageContextsForBitmask(Definition.ModuleUsageBitmask, true))
		{
			for (const FCodeModuleParameter& Output : Definition.Outputs)
			{
				const FText WriteError = GetOutputWriteError(Output.Variable, Usage);
				if (!WriteError.IsEmpty())
				{
					OutErrors.Add(WriteError);
				}
			}
		}

		if (Definition.ModuleUsageBitmask == 0)
		{
			OutErrors.Add(LOCTEXT("NoUsage", "A module needs at least one stack usage."));
		}
	}

	bool IsSystemScratchPad(const UNiagaraSystem& System, const UNiagaraScript& Script)
	{
		return Script.GetOuter() == &System && System.ScratchPadScripts.Contains(&Script);
	}

	/** A Module input whose default the definition changes, with its old default in Old and its new one in New. */
	struct FDefaultChange
	{
		FNiagaraVariable Old;
		FNiagaraVariable New;
	};

	/** The kept inputs whose default changes, which modules in stacks hold as a rapid iteration value of their own. */
	TArray<FDefaultChange> GetDefaultChanges(const UNiagaraGraph& Graph, const FCodeModuleDefinition& Definition)
	{
		TArray<FDefaultChange> Changes;
		for (const FCodeModuleParameter& Input : Definition.Inputs)
		{
			const FNiagaraTypeDefinition& Type = Input.Variable.GetType();
			if (!IsModuleInput(Input.Variable) || IsObjectType(Type) || !FNiagaraStackGraphUtilities::IsRapidIterationType(Type))
			{
				continue;
			}
			const UNiagaraScriptVariable* ScriptVariable = Graph.GetScriptVariable(Input.Variable.GetName());
			if (ScriptVariable == nullptr || ScriptVariable->Variable.GetType() != Type || ScriptVariable->DefaultMode != ENiagaraDefaultMode::Value || ScriptVariable->GetDefaultValueVariant().GetNumBytes() != Type.GetSize())
			{
				continue;
			}
			FDefaultChange Change{ Input.Variable, Input.Variable };
			Change.Old.SetData(ScriptVariable->GetDefaultValueData());
			if (!Input.Variable.IsDataAllocated())
			{
				Change.New.AllocateData();
				FMemory::Memzero(Change.New.GetData(), Type.GetSize());
			}
			if (FMemory::Memcmp(Change.Old.GetData(), Change.New.GetData(), Type.GetSize()) != 0)
			{
				Changes.Add(MoveTemp(Change));
			}
		}
		return Changes;
	}

	/** Moves the inputs of modules calling Script that still hold an old default to the new one, leaving values changed in the stack. */
	void UpdatePlacedDefaults(UNiagaraScript& Script, TConstArrayView<FDefaultChange> Changes)
	{
		if (Changes.IsEmpty())
		{
			return;
		}
		TArray<UNiagaraNodeFunctionCall*> Callers;
		FNiagaraEditorUtilities::GetReferencingFunctionCallNodes(&Script, Callers);
		for (UNiagaraNodeFunctionCall* Caller : Callers)
		{
			// The scripts compiling the call's stack, e.g. a GPU emitter's compute script as well as its update script, each hold the value. A
			// call in an emitter's stacks is in the emitter, of a system or an emitter asset, and any other in a system's own stacks.
			TArray<UNiagaraScript*> Scripts;
			FString UniqueEmitterName;
			if (UNiagaraEmitter* Emitter = Caller->GetTypedOuter<UNiagaraEmitter>())
			{
				if (FVersionedNiagaraEmitterData* EmitterData = FindCallingEmitterData(*Caller))
				{
					EmitterData->GetScripts(Scripts, false);
					UniqueEmitterName = Emitter->GetUniqueEmitterName();
				}
			}
			else if (UNiagaraSystem* System = Caller->GetTypedOuter<UNiagaraSystem>())
			{
				FNiagaraEmitterHandle EmitterHandle;
				if (FindStackEmitterHandle(*System, *Caller, EmitterHandle) && !EmitterHandle.GetId().IsValid())
				{
					Scripts = { System->GetSystemSpawnScript(), System->GetSystemUpdateScript() };
				}
			}
			Scripts.Remove(nullptr);
			for (const FDefaultChange& Change : Changes)
			{
				const FNiagaraParameterHandle AliasedHandle = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(Change.Old.GetName()), Caller);
				for (UNiagaraScript* CompiledScript : Scripts)
				{
					const FNiagaraVariable Value = FNiagaraStackGraphUtilities::CreateRapidIterationParameter(UniqueEmitterName, CompiledScript->GetUsage(), AliasedHandle.GetParameterHandleString(), Change.Old.GetType());
					const uint8* Data = CompiledScript->RapidIterationParameters.GetParameterData(Value);
					if (Data != nullptr && FMemory::Memcmp(Data, Change.Old.GetData(), Change.Old.GetSizeInBytes()) == 0)
					{
						CompiledScript->Modify();
						CompiledScript->RapidIterationParameters.SetParameterData(Change.New.GetData(), Value, true);
					}
				}
			}
		}
	}

	/** Whether Name can name a code module scratch pad of the system: an identifier, as the module's function name, which no other scratch pad or object of the system has. */
	bool CanNameCodeModule(const UNiagaraSystem& System, FName Name, TArray<FText>& OutErrors)
	{
		const FString NameString = Name.ToString();
		if (Name.IsNone() || FNiagaraHlslTranslator::GetSanitizedSymbolName(NameString) != NameString)
		{
			OutErrors.Add(FText::Format(LOCTEXT("BadScratchName", "'{0}' cannot name a scratch pad: use letters, digits and underscores, starting with a letter."), FText::FromName(Name)));
			return false;
		}
		FText Reason;
		if (!CanNameScratchPad(System, System.ScratchPadScripts, Name, Reason))
		{
			OutErrors.Add(Reason);
			return false;
		}
		return true;
	}
}

FName GetCodeName(const FCodeModuleParameter& Parameter)
{
	if (!Parameter.CodeName.IsNone())
	{
		return Parameter.CodeName;
	}
	const FString VariableName = Parameter.Variable.GetName().ToString();
	int32 LastDot = INDEX_NONE;
	return VariableName.FindLastChar(TEXT('.'), LastDot) ? FName(*VariableName.RightChop(LastDot + 1)) : Parameter.Variable.GetName();
}

void BuildCodeModuleGraph(UNiagaraGraph& Graph, const FCodeModuleDefinition& Definition)
{
	Graph.Modify();
	const TArray<TObjectPtr<UEdGraphNode>> ExistingNodes = Graph.Nodes;
	for (UEdGraphNode* Node : ExistingNodes)
	{
		Node->Modify();
		Graph.RemoveNode(Node);
	}

	// Parameters it keeps, with the same type, keep their script variables; the others would be left listed in the graph.
	TSet<FNiagaraVariableBase> Kept;
	for (const FCodeModuleParameter& Parameter : Definition.Inputs)
	{
		Kept.Add(Parameter.Variable);
	}
	for (const FCodeModuleParameter& Parameter : Definition.Outputs)
	{
		Kept.Add(Parameter.Variable);
	}
	TArray<FNiagaraVariable> Removed;
	for (const TPair<FNiagaraVariable, TObjectPtr<UNiagaraScriptVariable>>& ScriptVariable : Graph.GetAllMetaData())
	{
		if (!Kept.Contains(ScriptVariable.Key))
		{
			Removed.Add(ScriptVariable.Key);
		}
	}
	for (const FNiagaraVariable& Parameter : Removed)
	{
		Graph.RemoveParameter(Parameter);
	}

	const UEdGraphSchema_Niagara* Schema = GetDefault<UEdGraphSchema_Niagara>();

	FGraphNodeCreator<UNiagaraNodeOutput> OutputNodeCreator(Graph);
	UNiagaraNodeOutput* OutputNode = OutputNodeCreator.CreateNode();
	OutputNode->SetUsage(ENiagaraScriptUsage::Module);
	OutputNode->Outputs.Add(FNiagaraVariable(FNiagaraTypeDefinition::GetParameterMapDef(), TEXT("Output")));
	OutputNodeCreator.Finalize();

	FGraphNodeCreator<UNiagaraNodeInput> InputNodeCreator(Graph);
	UNiagaraNodeInput* InputNode = InputNodeCreator.CreateNode();
	InputNode->Usage = ENiagaraInputNodeUsage::Parameter;
	InputNode->Input = FNiagaraVariable(FNiagaraTypeDefinition::GetParameterMapDef(), TEXT("MapIn"));
	InputNodeCreator.Finalize();

	FGraphNodeCreator<UNiagaraNodeParameterMapGet> GetNodeCreator(Graph);
	UNiagaraNodeParameterMapGet* GetNode = GetNodeCreator.CreateNode();
	GetNodeCreator.Finalize();

	FGraphNodeCreator<UNiagaraNodeCustomUsl> CodeNodeCreator(Graph);
	UNiagaraNodeCustomUsl* CodeNode = CodeNodeCreator.CreateNode();
	CodeNodeCreator.Finalize();

	FGraphNodeCreator<UNiagaraNodeParameterMapSet> SetNodeCreator(Graph);
	UNiagaraNodeParameterMapSet* SetNode = SetNodeCreator.CreateNode();
	SetNodeCreator.Finalize();

	UEdGraphPin* CodeMapIn = CodeNode->RequestNewTypedPin(EGPD_Input, FNiagaraTypeDefinition::GetParameterMapDef(), CodeModulePrivate::MapInName);
	UEdGraphPin* CodeMapOut = CodeNode->RequestNewTypedPin(EGPD_Output, FNiagaraTypeDefinition::GetParameterMapDef(), CodeModulePrivate::MapOutName);
	Schema->TryCreateConnection(InputNode->GetOutputPin(0), GetNode->GetInputPin(0));
	Schema->TryCreateConnection(InputNode->GetOutputPin(0), CodeMapIn);
	Schema->TryCreateConnection(CodeMapOut, SetNode->GetInputPin(0));
	Schema->TryCreateConnection(SetNode->GetOutputPin(0), OutputNode->GetInputPin(0));

	for (const FCodeModuleParameter& Input : Definition.Inputs)
	{
		UEdGraphPin* MapPin = GetNode->RequestNewTypedPin(EGPD_Output, Input.Variable.GetType(), Input.Variable.GetName());
		UEdGraphPin* CodePin = CodeNode->RequestNewTypedPin(EGPD_Input, Input.Variable.GetType(), GetCodeName(Input));
		if (MapPin != nullptr && CodePin != nullptr)
		{
			Schema->TryCreateConnection(MapPin, CodePin);
		}

		// Map Get registers the input's script variable, which holds its default. Set for every input, to zero when none is given, so an input
		// kept from the graph's previous definition does not keep its old default.
		UNiagaraScriptVariable* ScriptVariable = CodeModulePrivate::IsModuleInput(Input.Variable) && !CodeModulePrivate::IsObjectType(Input.Variable.GetType()) ? Graph.GetScriptVariable(Input.Variable.GetName()) : nullptr;
		if (ScriptVariable != nullptr)
		{
			TArray<uint8> ZeroDefault;
			ZeroDefault.SetNumZeroed(Input.Variable.GetType().GetSize());
			ScriptVariable->Modify();
			ScriptVariable->DefaultMode = ENiagaraDefaultMode::Value;
			ScriptVariable->SetDefaultValueData(Input.Variable.IsDataAllocated() ? Input.Variable.GetData() : ZeroDefault.GetData());
			Graph.ScriptVariableChanged(ScriptVariable->Variable);
		}
	}
	for (const FCodeModuleParameter& Output : Definition.Outputs)
	{
		UEdGraphPin* CodePin = CodeNode->RequestNewTypedPin(EGPD_Output, Output.Variable.GetType(), GetCodeName(Output));
		UEdGraphPin* MapPin = SetNode->RequestNewTypedPin(EGPD_Input, Output.Variable.GetType(), Output.Variable.GetName());
		if (MapPin != nullptr && CodePin != nullptr)
		{
			Schema->TryCreateConnection(CodePin, MapPin);
		}
	}

	CodeNode->SetCode(Definition.Code);

	// Left to right, spaced by each node's width, so the graph reads sensibly when someone does open it. Widths are estimated from the text the
	// nodes show at 100% zoom, as the editor cannot measure a node without its widget.
	auto TextWidth = [](int32 NumChars) { return NumChars * 8; };
	auto LongestName = [](TConstArrayView<FCodeModuleParameter> Parameters, bool bCodeName)
	{
		int32 Longest = 0;
		for (const FCodeModuleParameter& Parameter : Parameters)
		{
			Longest = FMath::Max(Longest, static_cast<int32>((bCodeName ? GetCodeName(Parameter) : Parameter.Variable.GetName()).GetStringLength()));
		}
		return Longest;
	};
	TArray<FString> CodeLines;
	Definition.Code.ParseIntoArrayLines(CodeLines, false);
	int32 LongestCodeLine = 0;
	for (const FString& Line : CodeLines)
	{
		LongestCodeLine = FMath::Max(LongestCodeLine, Line.Len());
	}
	// Map Get rows also hold each input's namespace badge and default value; the code node's inputs and outputs share rows above its code.
	const int32 NodeGap = 80;
	const int32 InputWidth = 160;
	const int32 GetWidth = 280 + TextWidth(LongestName(Definition.Inputs, false));
	const int32 CodeWidth = FMath::Max3(260, 40 + TextWidth(LongestCodeLine), 120 + TextWidth(LongestName(Definition.Inputs, true) + LongestName(Definition.Outputs, true)));
	const int32 SetWidth = 180 + TextWidth(LongestName(Definition.Outputs, false));
	InputNode->NodePosX = 0;
	GetNode->NodePosX = InputNode->NodePosX + InputWidth + NodeGap;
	CodeNode->NodePosX = GetNode->NodePosX + GetWidth + NodeGap;
	SetNode->NodePosX = CodeNode->NodePosX + CodeWidth + NodeGap;
	OutputNode->NodePosX = SetNode->NodePosX + SetWidth + NodeGap;

	Graph.NotifyGraphChanged();
}

bool CompileCodeModuleDefinition(const FCodeModuleDefinition& Definition, TArray<FText>& OutErrors)
{
	const int32 NumErrors = OutErrors.Num();
	CodeModulePrivate::Validate(Definition, OutErrors);
	if (OutErrors.Num() > NumErrors)
	{
		return false;
	}

	// The signature BuildCodeModuleGraph gives the code node, which its pins would rebuild.
	FNiagaraFunctionSignature Signature;
	Signature.Inputs.Add(FNiagaraVariable(FNiagaraTypeDefinition::GetParameterMapDef(), CodeModulePrivate::MapInName));
	Signature.Outputs.Add(FNiagaraVariable(FNiagaraTypeDefinition::GetParameterMapDef(), CodeModulePrivate::MapOutName));
	for (const FCodeModuleParameter& Input : Definition.Inputs)
	{
		Signature.Inputs.Add(FNiagaraVariable(Input.Variable.GetType(), GetCodeName(Input)));
	}
	for (const FCodeModuleParameter& Output : Definition.Outputs)
	{
		Signature.Outputs.Add(FNiagaraVariable(Output.Variable.GetType(), GetCodeName(Output)));
	}
	// Resolved as the code node will resolve them, so a call to an import is checked here as it is there.
	TArray<UE::Niagara::CustomCode::FImport> Imports;
	TArray<UE::Niagara::CustomCode::FImportedFunction> ImportedFunctions;
	FText ImportError;
	UE::Niagara::CustomCode::ParseImports(Definition.Code, Imports, ImportError);
	UNiagaraNodeCustomCode::ResolveImportedFunctions(Imports, ImportedFunctions);
	UE::Niagara::CustomCode::FCompileResult Result;
	if (!UE::Niagara::CustomCode::CompileUsl(Signature, Definition.Code, ImportedFunctions, Result))
	{
		OutErrors.Append(Result.Errors);
		return false;
	}
	return true;
}

bool GetCodeModuleDefinition(const UNiagaraScript& Script, FCodeModuleDefinition& OutDefinition, const FGuid& Version)
{
	using namespace CodeModulePrivate;

	OutDefinition = FCodeModuleDefinition();
	const UNiagaraGraph* Graph = GetGraph(Script, Version);
	const FVersionedNiagaraScriptData* ScriptData = GetVersionData(Script, Version);
	if (Script.GetUsage() != ENiagaraScriptUsage::Module || Graph == nullptr || ScriptData == nullptr)
	{
		return false;
	}

	// Exactly the nodes and wiring BuildCodeModuleGraph makes, so a graph edited by hand is not read as a definition it no longer is.
	TArray<UNiagaraNodeInput*> InputNodes;
	TArray<UNiagaraNodeOutput*> OutputNodes;
	TArray<UNiagaraNodeCustomUsl*> CodeNodes;
	TArray<UNiagaraNodeParameterMapGet*> GetNodes;
	TArray<UNiagaraNodeParameterMapSet*> SetNodes;
	Graph->GetNodesOfClass(InputNodes);
	Graph->GetNodesOfClass(OutputNodes);
	Graph->GetNodesOfClass(CodeNodes);
	Graph->GetNodesOfClass(GetNodes);
	Graph->GetNodesOfClass(SetNodes);
	if (Graph->Nodes.Num() != 5 || InputNodes.Num() != 1 || OutputNodes.Num() != 1 || CodeNodes.Num() != 1 || GetNodes.Num() != 1 || SetNodes.Num() != 1)
	{
		return false;
	}
	auto IsLinked = [](const UEdGraphPin* From, const UEdGraphPin* To) { return From != nullptr && To != nullptr && From->LinkedTo.Contains(To); };
	const UEdGraphPin* MapIn = InputNodes[0]->GetOutputPin(0);
	const UEdGraphPin* SetMapIn = SetNodes[0]->GetInputPin(0);
	if (!IsLinked(MapIn, GetNodes[0]->GetInputPin(0)) || !IsLinked(SetNodes[0]->GetOutputPin(0), OutputNodes[0]->GetInputPin(0)))
	{
		return false;
	}

	// Graphs built before the code node passed the map through link Map Set to the module input instead.
	const bool bMapSkipsCode = IsLinked(MapIn, SetMapIn);
	int32 NumCodeMapPins = 0;
	const UEdGraphSchema_Niagara* Schema = GetDefault<UEdGraphSchema_Niagara>();
	for (const UEdGraphPin* Pin : CodeNodes[0]->Pins)
	{
		if (UNiagaraNodeWithDynamicPins::IsAddPin(Pin))
		{
			continue;
		}
		if (Pin->LinkedTo.Num() != 1)
		{
			return false;
		}
		if (Schema->PinToTypeDefinition(Pin) == FNiagaraTypeDefinition::GetParameterMapDef())
		{
			const bool bIsMapIn = Pin->Direction == EGPD_Input;
			if (Pin->PinName != (bIsMapIn ? MapInName : MapOutName) || Pin->LinkedTo[0] != (bIsMapIn ? MapIn : SetMapIn))
			{
				return false;
			}
			++NumCodeMapPins;
			continue;
		}
		const UEdGraphPin* MapPin = Pin->LinkedTo[0];
		const bool bIsInput = Pin->Direction == EGPD_Input;
		if (MapPin->GetOwningNode() != (bIsInput ? static_cast<UEdGraphNode*>(GetNodes[0]) : static_cast<UEdGraphNode*>(SetNodes[0])))
		{
			return false;
		}

		FCodeModuleParameter Parameter;
		Parameter.Variable = FNiagaraVariable(Schema->PinToTypeDefinition(MapPin), MapPin->PinName);
		Parameter.CodeName = Pin->PinName;
		if (bIsInput && IsModuleInput(Parameter.Variable) && !IsObjectType(Parameter.Variable.GetType()))
		{
			const UNiagaraScriptVariable* ScriptVariable = Graph->GetScriptVariable(Parameter.Variable.GetName());
			const uint8* DefaultData = ScriptVariable != nullptr && ScriptVariable->DefaultMode == ENiagaraDefaultMode::Value ? ScriptVariable->GetDefaultValueData() : nullptr;
			if (DefaultData != nullptr && ScriptVariable->GetDefaultValueVariant().GetNumBytes() == Parameter.Variable.GetType().GetSize())
			{
				Parameter.Variable.SetData(DefaultData);
			}
		}
		(bIsInput ? OutDefinition.Inputs : OutDefinition.Outputs).Add(MoveTemp(Parameter));
	}
	if (NumCodeMapPins != (bMapSkipsCode ? 0 : 2))
	{
		OutDefinition = FCodeModuleDefinition();
		return false;
	}
	OutDefinition.Code = CodeNodes[0]->GetCode();
	OutDefinition.ModuleUsageBitmask = ScriptData->ModuleUsageBitmask;
	return true;
}

bool CanWriteCodeModuleOutputs(const UNiagaraSystem& System, const FNiagaraEmitterHandle& EmitterHandle, ENiagaraScriptUsage Usage, FGuid UsageId, const UNiagaraScript& Module, TArray<FText>& OutErrors, const FGuid& Version)
{
	using namespace CodeModulePrivate;

	FCodeModuleDefinition Definition;
	if (Usage != ENiagaraScriptUsage::ParticleSimulationStageScript || !GetCodeModuleDefinition(Module, Definition, Version))
	{
		return true;
	}
	const FGuid EmitterHandleId = EmitterHandle.GetId();
	const FNiagaraEmitterHandle* Handle = System.GetEmitterHandles().FindByPredicate([&EmitterHandleId](const FNiagaraEmitterHandle& Candidate) { return Candidate.GetId() == EmitterHandleId; });
	const FVersionedNiagaraEmitterData* EmitterData = Handle != nullptr ? Handle->GetEmitterData() : nullptr;
	const UNiagaraSimulationStageBase* Stage = EmitterData != nullptr ? EmitterData->GetSimulationStageById(UsageId) : nullptr;
	if (Stage == nullptr)
	{
		return true;
	}
	const int32 NumErrors = OutErrors.Num();
	GetStageWriteErrors(Definition, *Stage, OutErrors);
	return OutErrors.Num() == NumErrors;
}

UNiagaraScript* CreateScratchCodeModule(UNiagaraSystem& System, FName Name, const FCodeModuleDefinition& Definition, TArray<FText>& OutErrors, bool bShouldTransact)
{
	using namespace CodeModulePrivate;

	if (!CanNameCodeModule(System, Name, OutErrors) || !CompileCodeModuleDefinition(Definition, OutErrors))
	{
		return nullptr;
	}

	// An empty module script, added as a scratch pad and then built in place, so every graph edit is recorded on the system's own copy.
	UNiagaraScript* Empty = NewObject<UNiagaraScript>(GetTransientPackage(), NAME_None, RF_Transient);
	Empty->Usage = ENiagaraScriptUsage::Module;
	UNiagaraScriptSource* EmptySource = NewObject<UNiagaraScriptSource>(Empty, NAME_None);
	EmptySource->NodeGraph = NewObject<UNiagaraGraph>(EmptySource, NAME_None);
	Empty->SetLatestSource(EmptySource);

	// One transaction for the whole module, which adding each pin joins.
	const FScopedTransaction Transaction(FText::Format(LOCTEXT("CreateScratchModule", "Add scratch pad module {0}"), FText::FromName(Name)), bShouldTransact);
	UNiagaraScript* Script = AddScratchPad(System, System.ScratchPadScripts, *Empty, Name, false, false);
	UNiagaraScriptSource* Source = Script != nullptr ? Cast<UNiagaraScriptSource>(Script->GetLatestSource()) : nullptr;
	if (!ensure(Source != nullptr && Source->NodeGraph != nullptr))
	{
		return nullptr;
	}
	Script->GetLatestScriptData()->ModuleUsageBitmask = Definition.ModuleUsageBitmask;
	BuildCodeModuleGraph(*Source->NodeGraph, Definition);
	OnScratchPadListChanged().Broadcast(System);
	return Script;
}

bool SetCodeModule(UNiagaraScript& Script, const FCodeModuleDefinition& Definition, TArray<FText>& OutErrors, bool bShouldTransact)
{
	using namespace CodeModulePrivate;

	UNiagaraGraph* Graph = GetGraph(Script);
	if (Script.GetUsage() != ENiagaraScriptUsage::Module || Graph == nullptr)
	{
		OutErrors.Add(FText::Format(LOCTEXT("NotModule", "'{0}' is not a module script."), FText::FromString(Script.GetPathName())));
		return false;
	}
	UNiagaraSystem* OwningSystem = Cast<UNiagaraSystem>(Script.GetOuter());
	const bool bIsScratchPad = OwningSystem != nullptr && IsSystemScratchPad(*OwningSystem, Script);
	if (!bIsScratchPad && !Script.IsAsset())
	{
		OutErrors.Add(FText::Format(LOCTEXT("NotScratchPadOrAsset", "'{0}' is neither a scratch pad of a system nor a module asset; emitter scratch pads are not supported yet."), FText::FromString(Script.GetPathName())));
		return false;
	}
	if (!CompileCodeModuleDefinition(Definition, OutErrors))
	{
		return false;
	}
	const int32 NumErrors = OutErrors.Num();
	GetCallingStageWriteErrors(Script, Definition, OutErrors);
	if (OutErrors.Num() > NumErrors)
	{
		return false;
	}

	// One transaction for the whole module, which adding each pin joins. The graph is rebuilt in place, so its script variables carry over.
	const FScopedTransaction Transaction(FText::Format(LOCTEXT("SetCodeModule", "Set code module {0}"), FText::FromName(Script.GetFName())), bShouldTransact);
	Script.SetFlags(RF_Transactional);
	Script.Modify();
	Graph->SetFlags(RF_Transactional);
	Script.GetScriptData(Script.GetExposedVersion().VersionGuid)->ModuleUsageBitmask = Definition.ModuleUsageBitmask;
	const TArray<FDefaultChange> DefaultChanges = GetDefaultChanges(*Graph, Definition);
	BuildCodeModuleGraph(*Graph, Definition);
	RefreshScriptCallers(Script, TEXT("Code module set"), false);
	UpdatePlacedDefaults(Script, DefaultChanges);

	if (bIsScratchPad)
	{
		OwningSystem->RequestCompile(false);
		OnScratchPadChanged().Broadcast(Script);
	}
	else
	{
		// As the script editor's apply does: every loaded script calling it is refreshed, and the emitters using it recompile.
		FRefreshAllScriptsFromExternalChangesArgs Args;
		Args.OriginatingScript = &Script;
		Args.OriginatingGraph = Graph;
		FNiagaraEditorUtilities::RefreshAllScriptsFromExternalChanges(Args);
		// That recompiles systems through their emitters, which misses a system calling it from its own stacks with no emitter to go through.
		TArray<UNiagaraNodeFunctionCall*> Callers;
		FNiagaraEditorUtilities::GetReferencingFunctionCallNodes(&Script, Callers);
		TSet<UNiagaraSystem*> CallingSystems;
		for (const UNiagaraNodeFunctionCall* Caller : Callers)
		{
			if (UNiagaraSystem* CallingSystem = Caller->GetTypedOuter<UNiagaraSystem>())
			{
				CallingSystems.Add(CallingSystem);
			}
		}
		for (UNiagaraSystem* CallingSystem : CallingSystems)
		{
			CallingSystem->RequestCompile(false);
		}
	}
	return true;
}

bool RemoveScratchModule(UNiagaraSystem& System, UNiagaraScript& Script, TArray<FText>& OutErrors, bool bShouldTransact)
{
	using namespace CodeModulePrivate;

	if (!IsSystemScratchPad(System, Script))
	{
		OutErrors.Add(FText::Format(LOCTEXT("NotScratchPad", "'{0}' is not one of the scratch pads of '{1}'."), FText::FromString(Script.GetPathName()), FText::FromString(System.GetPathName())));
		return false;
	}

	const FScopedTransaction Transaction(FText::Format(LOCTEXT("RemoveScratchModule", "Remove scratch pad {0}"), FText::FromName(Script.GetFName())), bShouldTransact);
	RemoveScratchPadAndCallers(System, System, System.ScratchPadScripts, Script, false);
	return true;
}

}

#undef LOCTEXT_NAMESPACE
