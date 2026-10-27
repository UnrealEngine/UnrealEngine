// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetOperations/NiagaraParameterReferenceUtilities.h"

#include "EdGraph/EdGraphPin.h"
#include "NiagaraEditorCommon.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraNodeEmitter.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraParameterMapHistory.h"
#include "NiagaraSimulationStageBase.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraSystem.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

namespace UE::Niagara::AssetOperations::Parameters
{
	static TArray<FNiagaraGraphParameterReference> GetReferencesFromGraphs(TConstArrayView<UNiagaraGraph*> Graphs, const FNiagaraVariable& Parameter)
	{
		TArray<FNiagaraGraphParameterReference> GraphParameterReferences;
		for (const UNiagaraGraph* Graph : Graphs)
		{
			TArray<UNiagaraNodeOutput*> OutputNodes;
			Graph->GetNodesOfClass<UNiagaraNodeOutput>(OutputNodes);
			for (UNiagaraNodeOutput* OutputNode : OutputNodes)
			{
				UNiagaraNode* NodeToTraverse = OutputNode;
				if (OutputNode->GetUsage() == ENiagaraScriptUsage::SystemSpawnScript || OutputNode->GetUsage() == ENiagaraScriptUsage::SystemUpdateScript)
				{
					// System histories must not traverse into emitter and particle scripts.
					UEdGraphPin* InputPin = FNiagaraStackGraphUtilities::GetParameterMapInputPin(*NodeToTraverse);
					while (NodeToTraverse != nullptr && InputPin != nullptr && InputPin->LinkedTo.Num() == 1 &&
						(NodeToTraverse->IsA<UNiagaraNodeOutput>() || NodeToTraverse->IsA<UNiagaraNodeEmitter>()))
					{
						NodeToTraverse = Cast<UNiagaraNode>(InputPin->LinkedTo[0]->GetOwningNode());
						InputPin = NodeToTraverse != nullptr ? FNiagaraStackGraphUtilities::GetParameterMapInputPin(*NodeToTraverse) : nullptr;
					}
				}

				if (NodeToTraverse == nullptr)
				{
					continue;
				}

				FNiagaraParameterMapHistoryBuilder Builder;
				FVersionedNiagaraEmitter GraphOwningEmitter = Graph->GetOwningEmitter();
				FCompileConstantResolver ConstantResolver = GraphOwningEmitter.Emitter != nullptr
					? FCompileConstantResolver(GraphOwningEmitter, OutputNode->GetUsage())
					: FCompileConstantResolver();

				Builder.SetIgnoreDisabled(true);
				*Builder.ConstantResolver = ConstantResolver;
				FName StageName;
				ENiagaraScriptUsage StageUsage = OutputNode->GetUsage();
				if (StageUsage == ENiagaraScriptUsage::ParticleSimulationStageScript && GraphOwningEmitter.Emitter)
				{
					UNiagaraSimulationStageBase* Stage = GraphOwningEmitter.GetEmitterData()->GetSimulationStageById(OutputNode->GetUsageId());
					if (Stage)
					{
						StageName = Stage->GetStackContextReplacementName();
					}
				}

				Builder.BeginUsage(StageUsage, StageName);
				NodeToTraverse->BuildParameterMapHistory(Builder, true, false);
				Builder.EndUsage();

				if (Builder.Histories.Num() != 1)
				{
					UE_LOGF(LogNiagaraEditor, Warning, "Encountered more than one parameter map history when collecting graph parameter reference collections for system parameter panel view model!");
				}

				if (Builder.Histories.Num() == 0)
				{
					continue;
				}

				for (int32 VariableIndex = 0; VariableIndex < Builder.Histories[0].Variables.Num(); ++VariableIndex)
				{
					if (Parameter == Builder.Histories[0].Variables[VariableIndex])
					{
						for (const FNiagaraParameterMapHistory::FReadHistory& ReadHistory : Builder.Histories[0].PerVariableReadHistory[VariableIndex])
						{
							if (ReadHistory.ReadPin.Pin->GetOwningNode() != nullptr)
							{
								GraphParameterReferences.Add(FNiagaraGraphParameterReference(ReadHistory.ReadPin.Pin->PersistentGuid, ReadHistory.ReadPin.Pin->GetOwningNode()));
							}
						}

						for (const FNiagaraParameterMapHistory::FModuleScopedPin& Write : Builder.Histories[0].PerVariableWriteHistory[VariableIndex])
						{
							if (Write.Pin->GetOwningNode() != nullptr)
							{
								GraphParameterReferences.Add(FNiagaraGraphParameterReference(Write.Pin->PersistentGuid, Write.Pin->GetOwningNode()));
							}
						}
					}
				}
			}
		}

		return GraphParameterReferences;
	}

	static UNiagaraGraph* GetScriptGraph(const UNiagaraScript* Script, const FGuid& Version)
	{
		const UNiagaraScriptSource* Source = Script ? Cast<UNiagaraScriptSource>(Script->GetSource(Version)) : nullptr;
		return Source ? Source->NodeGraph.Get() : nullptr;
	}

	static UNiagaraGraph* GetEmitterGraph(const FVersionedNiagaraEmitter& Emitter)
	{
		const FVersionedNiagaraEmitterData* EmitterData = Emitter.GetEmitterData();
		const UNiagaraScriptSource* Source = EmitterData ? Cast<UNiagaraScriptSource>(EmitterData->GraphSource) : nullptr;
		return Source ? Source->NodeGraph.Get() : nullptr;
	}

	TArray<FNiagaraGraphParameterReference> GetGraphParameterReferences(const UNiagaraSystem& System, const FNiagaraVariable& Parameter, const FNiagaraScriptScope& Scope)
	{
		TArray<UNiagaraGraph*> Graphs;
		if (Scope.IncludesSystemScripts())
		{
			if (UNiagaraGraph* Graph = GetScriptGraph(System.GetSystemSpawnScript(), FGuid()))
			{
				Graphs.Add(Graph);
			}
		}

		for (const FNiagaraEmitterHandle& Handle : System.GetEmitterHandles())
		{
			if (Scope.IncludesEmitter(Handle.GetId()) && Handle.GetEmitterData() != nullptr)
			{
				if (UNiagaraGraph* Graph = GetEmitterGraph(Handle.GetInstance()))
				{
					Graphs.Add(Graph);
				}
			}
		}

		return GetReferencesFromGraphs(Graphs, Parameter);
	}

	TArray<FNiagaraGraphParameterReference> GetGraphParameterReferences(const FVersionedNiagaraEmitter& Emitter, const FNiagaraVariable& Parameter)
	{
		UNiagaraGraph* Graph = GetEmitterGraph(Emitter);
		return Graph ? GetReferencesFromGraphs(MakeArrayView(&Graph, 1), Parameter) : TArray<FNiagaraGraphParameterReference>();
	}

	TArray<FNiagaraGraphParameterReference> GetGraphParameterReferences(const FVersionedNiagaraScript& Script, const FNiagaraVariable& Parameter)
	{
		UNiagaraGraph* Graph = GetScriptGraph(Script.Script, Script.Version);
		return Graph ? GetReferencesFromGraphs(MakeArrayView(&Graph, 1), Parameter) : TArray<FNiagaraGraphParameterReference>();
	}
}
