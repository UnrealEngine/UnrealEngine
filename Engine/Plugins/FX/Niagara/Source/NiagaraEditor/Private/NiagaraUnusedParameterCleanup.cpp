// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraUnusedParameterCleanup.h"

#if WITH_EDITORONLY_DATA

#include "NiagaraConstants.h"
#include "NiagaraDataInterface.h"
#include "NiagaraDataInterfaceUtilities.h"
#include "NiagaraEditorData.h"
#include "NiagaraEditorSettings.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeAssignment.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraNodeParameterMapGet.h"
#include "NiagaraNodeParameterMapSet.h"
#include "NiagaraParameterMapHistory.h"
#include "NiagaraParameterReferences.h"
#include "NiagaraRendererProperties.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraScriptVariable.h"
#include "NiagaraSimulationStageBase.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemEditorData.h"
#include "ScopedTransaction.h"
#include "Stateless/NiagaraStatelessEmitter.h"
#include "Stateless/NiagaraStatelessModule.h"
#include "ViewModels/Stack/NiagaraParameterHandle.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

#define LOCTEXT_NAMESPACE "NiagaraUnusedParameterCleanup"

namespace NiagaraUnusedParameterCleanupPrivate
{
	/** Unaliased and per emitter, so Emitter.X and a binding resolved to MyEmitter.X compare equal. */
	struct FParameterKey
	{
		FNiagaraVariableBase Parameter;
		FName OwningEmitterName;

		bool operator==(const FParameterKey& Other) const { return Parameter == Other.Parameter && OwningEmitterName == Other.OwningEmitterName; }
		friend uint32 GetTypeHash(const FParameterKey& Key) { return HashCombine(GetTypeHash(Key.Parameter), GetTypeHash(Key.OwningEmitterName)); }
	};

	struct FSystemReferences
	{
		TMap<FParameterKey, FText> Reads;
		TMap<FParameterKey, FText> Writes;
		TMap<FParameterKey, FText> Bindings;
	};

	struct FScannedGraph
	{
		UNiagaraGraph* Graph = nullptr;
		FGuid EmitterHandleId;
		FName EmitterName;
	};

	bool IsUserParameter(const FNiagaraVariableBase& Parameter)
	{
		return Parameter.IsInNameSpace(FNiagaraConstants::UserNamespaceString);
	}

	bool IsSystemParameter(const FNiagaraVariableBase& Parameter)
	{
		return Parameter.IsInNameSpace(FNiagaraConstants::SystemNamespaceString);
	}

	bool IsParticleParameter(const FNiagaraVariableBase& Parameter)
	{
		return Parameter.IsInNameSpace(FNiagaraConstants::ParticleAttributeNamespaceString);
	}

	/** Unaliased namespace only; a resolved MyEmitter.X must be normalized first. */
	bool IsEmitterParameter(const FNiagaraVariableBase& Parameter)
	{
		return Parameter.IsInNameSpace(FNiagaraConstants::EmitterNamespaceString);
	}

	bool IsEmitterScoped(const FNiagaraVariableBase& Parameter)
	{
		return IsEmitterParameter(Parameter) || IsParticleParameter(Parameter);
	}

	ENiagaraParameterCleanupScope GetScopeFor(const FNiagaraVariableBase& Parameter)
	{
		if (IsUserParameter(Parameter))
		{
			return ENiagaraParameterCleanupScope::UserParameters;
		}
		if (IsSystemParameter(Parameter))
		{
			return ENiagaraParameterCleanupScope::SystemParameters;
		}
		if (IsEmitterParameter(Parameter))
		{
			return ENiagaraParameterCleanupScope::EmitterParameters;
		}
		if (IsParticleParameter(Parameter))
		{
			return ENiagaraParameterCleanupScope::ParticleParameters;
		}

		return ENiagaraParameterCleanupScope::None;
	}

	bool IsInScope(const FNiagaraVariableBase& Parameter, ENiagaraParameterCleanupScope Scope)
	{
		const ENiagaraParameterCleanupScope ParameterScope = GetScopeFor(Parameter);
		return ParameterScope != ENiagaraParameterCleanupScope::None && EnumHasAnyFlags(Scope, ParameterScope);
	}

	/** Rewrites a resolved MyEmitter.X into its authored Emitter.X form, and Particles.Initial.X / Previous.X into the X they read. */
	FNiagaraVariableBase NormalizeToAuthoredForm(const FNiagaraVariableBase& Parameter, FName EmitterName)
	{
		FNiagaraVariable Source(Parameter);
		if (FNiagaraParameterUtilities::IsInitialValue(Source))
		{
			Source = FNiagaraParameterUtilities::GetSourceForInitialValue(Source);
		}
		else if (FNiagaraParameterUtilities::IsPreviousValue(Source))
		{
			Source = FNiagaraParameterUtilities::GetSourceForPreviousValue(Source);
		}

		if (EmitterName.IsNone() || Source.IsInNameSpace(EmitterName.ToString()) == false)
		{
			return Source;
		}

		FNiagaraAliasContext AliasContext(FNiagaraAliasContext::ERapidIterationParameterMode::EmitterOrParticleScript);
		AliasContext.ChangeEmitterNameToEmitter(EmitterName.ToString());
		return FNiagaraUtilities::ResolveAliases(Source, AliasContext);
	}

	/** None when the object belongs to the system rather than an emitter. */
	FName FindOwningEmitterName(UNiagaraSystem& System, const UObject* Object)
	{
		const UNiagaraEmitterBase* OwningEmitter = Object != nullptr ? Object->GetTypedOuter<UNiagaraEmitterBase>() : nullptr;
		if (OwningEmitter == nullptr)
		{
			return FName();
		}

		for (const FNiagaraEmitterHandle& EmitterHandle : System.GetEmitterHandles())
		{
			if (EmitterHandle.GetEmitterBase() == OwningEmitter)
			{
				return FName(EmitterHandle.GetUniqueInstanceName());
			}
		}

		return FName();
	}

	FParameterKey MakeKey(const FNiagaraVariableBase& Parameter, FName EmitterName)
	{
		const FNiagaraVariableBase Authored = NormalizeToAuthoredForm(Parameter, EmitterName);
		return FParameterKey{ Authored, IsEmitterScoped(Authored) ? EmitterName : FName() };
	}

	/**
	 * A binding whose owning emitter could not be resolved is stored without one, so an
	 * emitter-scoped parameter also accepts the emitter-agnostic key. Keeping too much is the safe
	 * direction; matching only the exact key would delete a parameter such a binding still consumes.
	 */
	const FText* FindBinding(const FSystemReferences& References, const FParameterKey& Key)
	{
		if (const FText* Binding = References.Bindings.Find(Key))
		{
			return Binding;
		}

		return Key.OwningEmitterName.IsNone() ? nullptr : References.Bindings.Find(FParameterKey{ Key.Parameter, FName() });
	}

	/** The rule for the whole tool: a write produces a value, so it does not keep a parameter alive. */
	bool IsDead(const FSystemReferences& References, const FParameterKey& Key)
	{
		return References.Reads.Contains(Key) == false && FindBinding(References, Key) == nullptr;
	}

	/** Stock system modules author these in content, so FNiagaraConstants cannot recognise them. */
	bool IsReservedParameter(const FNiagaraVariableBase& Parameter)
	{
		if (FNiagaraConstants::IsNiagaraConstant(Parameter))
		{
			return true;
		}

		if (IsSystemParameter(Parameter) == false)
		{
			return false;
		}

		const UNiagaraEditorSettings* EditorSettings = GetDefault<UNiagaraEditorSettings>();
		return EditorSettings != nullptr && EditorSettings->IsReservedSystemParameterName(Parameter.GetName());
	}

	TArray<FScannedGraph> GatherGraphs(UNiagaraSystem& System)
	{
		TArray<FScannedGraph> Graphs;

		if (UNiagaraScript* SystemSpawnScript = System.GetSystemSpawnScript())
		{
			if (UNiagaraScriptSource* Source = Cast<UNiagaraScriptSource>(SystemSpawnScript->GetLatestSource()))
			{
				if (Source->NodeGraph != nullptr)
				{
					Graphs.Add({ Source->NodeGraph, FGuid(), FName() });
				}
			}
		}

		for (const FNiagaraEmitterHandle& EmitterHandle : System.GetEmitterHandles())
		{
			if (FVersionedNiagaraEmitterData* EmitterData = EmitterHandle.GetEmitterData())
			{
				if (UNiagaraScriptSource* Source = Cast<UNiagaraScriptSource>(EmitterData->GraphSource))
				{
					if (Source->NodeGraph != nullptr)
					{
						Graphs.Add({ Source->NodeGraph, EmitterHandle.GetId(), FName(EmitterHandle.GetUniqueInstanceName()) });
					}
				}
			}
		}

		return Graphs;
	}

	/** An unscannable graph could be the only thing consuming a parameter, so refuse the scan. */
	bool ValidateScannable(UNiagaraSystem& System, TOptional<FText>& OutError)
	{
		if (UNiagaraScript* SystemSpawnScript = System.GetSystemSpawnScript())
		{
			const UNiagaraScriptSource* Source = Cast<UNiagaraScriptSource>(SystemSpawnScript->GetLatestSource());
			if (Source == nullptr || Source->NodeGraph == nullptr)
			{
				OutError = LOCTEXT("NoSystemGraph", "the system's own script graph could not be read");
				return false;
			}
		}

		for (const FNiagaraEmitterHandle& EmitterHandle : System.GetEmitterHandles())
		{
			if (EmitterHandle.GetEmitterMode() != ENiagaraEmitterMode::Standard)
			{
				continue;
			}

			const FVersionedNiagaraEmitterData* EmitterData = EmitterHandle.GetEmitterData();
			const UNiagaraScriptSource* Source = EmitterData != nullptr ? Cast<UNiagaraScriptSource>(EmitterData->GraphSource) : nullptr;
			if (Source == nullptr || Source->NodeGraph == nullptr)
			{
				OutError = FText::Format(LOCTEXT("NoEmitterGraph", "the script graph for emitter '{0}' could not be read"), FText::FromName(EmitterHandle.GetName()));
				return false;
			}
		}

		return true;
	}

	/** Disabled nodes included: a parameter only consumed by a disabled module still breaks if deleted. */
	void GatherGraphReferences(UNiagaraSystem& System, ENiagaraParameterCleanupScope Scope, FSystemReferences& OutReferences)
	{
		for (const FScannedGraph& ScannedGraph : GatherGraphs(System))
		{
			TArray<UNiagaraNodeOutput*> OutputNodes;
			ScannedGraph.Graph->GetNodesOfClass<UNiagaraNodeOutput>(OutputNodes);

			for (UNiagaraNodeOutput* OutputNode : OutputNodes)
			{
				const FVersionedNiagaraEmitter GraphOwningEmitter = ScannedGraph.Graph->GetOwningEmitter();
				FCompileConstantResolver ConstantResolver = GraphOwningEmitter.Emitter != nullptr
					? FCompileConstantResolver(GraphOwningEmitter, OutputNode->GetUsage())
					: FCompileConstantResolver();

				FName StageName;
				const ENiagaraScriptUsage StageUsage = OutputNode->GetUsage();
				if (StageUsage == ENiagaraScriptUsage::ParticleSimulationStageScript && GraphOwningEmitter.Emitter != nullptr)
				{
					if (UNiagaraSimulationStageBase* SimulationStage = GraphOwningEmitter.GetEmitterData()->GetSimulationStageById(OutputNode->GetUsageId()))
					{
						StageName = SimulationStage->GetStackContextReplacementName();
					}
				}

				FNiagaraParameterMapHistoryBuilder Builder;
				Builder.SetIgnoreDisabled(false);
				*Builder.ConstantResolver = ConstantResolver;
				Builder.BeginUsage(StageUsage, StageName);
				OutputNode->BuildParameterMapHistory(Builder, true, true);
				Builder.EndUsage();

				// No history means nothing is connected to the parameter map, not a failed scan.
				for (const FNiagaraParameterMapHistory& History : Builder.Histories)
				{
					for (int32 VariableIndex = 0; VariableIndex < History.Variables.Num(); ++VariableIndex)
					{
						const FNiagaraVariable& Variable = History.Variables[VariableIndex];
						if (IsInScope(NormalizeToAuthoredForm(Variable, ScannedGraph.EmitterName), Scope) == false)
						{
							continue;
						}

						const FParameterKey Key = MakeKey(Variable, ScannedGraph.EmitterName);

						for (const FNiagaraParameterMapHistory::FReadHistory& ReadHistory : History.PerVariableReadHistory[VariableIndex])
						{
							OutReferences.Reads.FindOrAdd(Key, FText::FromName(ReadHistory.ReadPin.ModuleName));
						}

						for (const FNiagaraParameterMapHistory::FModuleScopedPin& WritePin : History.PerVariableWriteHistory[VariableIndex])
						{
							// A map get's write side is only its default value pin, not a real write.
							if (Cast<UNiagaraNodeParameterMapGet>(WritePin.Pin->GetOwningNode()) != nullptr)
							{
								continue;
							}

							OutReferences.Writes.FindOrAdd(Key, FText::FromName(WritePin.ModuleName));
						}
					}
				}
			}
		}
	}

	void GatherBindingReferences(UNiagaraSystem& System, ENiagaraParameterCleanupScope Scope, FSystemReferences& OutReferences)
	{
		auto GatherFromHost = [&OutReferences, Scope](UObject* Host, FName EmitterName, const FText& HostName)
		{
			if (Host == nullptr)
			{
				return;
			}

			FNiagaraParameterReferenceWalk::ForEachReference(
				Host,
				[&OutReferences, Scope, EmitterName, &HostName](const FNiagaraParameterReference& Reference)
				{
					auto Record = [&OutReferences, Scope, EmitterName, &HostName](const FNiagaraVariableBase& Parameter)
					{
						if (Parameter.GetName().IsNone() || IsInScope(NormalizeToAuthoredForm(Parameter, EmitterName), Scope) == false)
						{
							return;
						}

						OutReferences.Bindings.FindOrAdd(MakeKey(Parameter, EmitterName), HostName);
					};

					Record(Reference.Parameter);
					Record(Reference.AliasedParameter);
				}
			);
		};

		FNiagaraDataInterfaceUtilities::ForEachDataInterface(
			&System,
			[&System, &GatherFromHost](const FNiagaraDataInterfaceUtilities::FDataInterfaceUsageContext& UsageContext)
			{
				FName EmitterName = FindOwningEmitterName(System, UsageContext.DataInterface);
				if (EmitterName.IsNone())
				{
					EmitterName = FindOwningEmitterName(System, UsageContext.OwnerObject);
				}

				GatherFromHost(UsageContext.DataInterface, EmitterName, FText::FromName(UsageContext.Variable.GetName()));
				return true;
			}
		);

		const FNiagaraParameterStore& UserParameterStore = System.GetExposedParameters();
		for (const FNiagaraVariableWithOffset& UserVariable : UserParameterStore.ReadParameterVariables())
		{
			if (UserVariable.GetType().IsDataInterface())
			{
				GatherFromHost(UserParameterStore.GetDataInterface(UserVariable.Offset), FName(), FText::FromName(UserVariable.GetName()));
			}
		}

		// Bound attributes are not stored as a binding struct, so the walk cannot see them. Shared
		// because lightweight emitters use the same renderer classes.
		auto GatherFromRenderer = [&OutReferences, Scope, &GatherFromHost](UNiagaraRendererProperties* Renderer, FName EmitterName, const FText& EmitterText)
		{
			if (Renderer == nullptr)
			{
				return;
			}

			const FText RendererText = FText::Format(LOCTEXT("RendererSource", "{0} - {1}"), EmitterText, Renderer->GetWidgetDisplayName());
			GatherFromHost(Renderer, EmitterName, RendererText);

			for (const FNiagaraVariable& BoundAttribute : Renderer->GetBoundAttributes())
			{
				if (BoundAttribute.IsValid() && IsInScope(NormalizeToAuthoredForm(BoundAttribute, EmitterName), Scope))
				{
					OutReferences.Bindings.FindOrAdd(MakeKey(BoundAttribute, EmitterName), RendererText);
				}
			}
		};

		for (const FNiagaraEmitterHandle& EmitterHandle : System.GetEmitterHandles())
		{
			const FName EmitterName(EmitterHandle.GetUniqueInstanceName());
			const FText EmitterText = FText::FromName(EmitterHandle.GetName());

			if (UNiagaraStatelessEmitter* StatelessEmitter = EmitterHandle.GetStatelessEmitter())
			{
				// Spawn info bindings live on the emitter.
				GatherFromHost(StatelessEmitter, EmitterName, EmitterText);

				// Disabled modules included on purpose; see the class comment.
				for (const TObjectPtr<UNiagaraStatelessModule>& Module : StatelessEmitter->GetModules())
				{
					GatherFromHost(Module, EmitterName, FText::Format(LOCTEXT("StatelessModuleSource", "{0} - {1}"), EmitterText, Module != nullptr ? Module->GetClass()->GetDisplayNameText() : FText::GetEmpty()));
				}

				for (UNiagaraRendererProperties* Renderer : StatelessEmitter->GetRenderers())
				{
					GatherFromRenderer(Renderer, EmitterName, EmitterText);
				}
			}

			if (const FVersionedNiagaraEmitterData* EmitterData = EmitterHandle.GetEmitterData())
			{
				for (UNiagaraRendererProperties* Renderer : EmitterData->GetRenderers())
				{
					GatherFromRenderer(Renderer, EmitterName, EmitterText);
				}

				for (UNiagaraSimulationStageBase* SimulationStage : EmitterData->GetSimulationStages())
				{
					GatherFromHost(SimulationStage, EmitterName, FText::Format(LOCTEXT("SimulationStageSource", "{0} - {1}"), EmitterText, SimulationStage != nullptr ? FText::FromName(SimulationStage->SimulationStageName) : FText::GetEmpty()));
				}
			}
		}
	}

	struct FCandidate
	{
		FNiagaraVariableBase Parameter;
		FName EmitterName;

		bool operator==(const FCandidate& Other) const { return Parameter == Other.Parameter && EmitterName == Other.EmitterName; }
	};

	void GatherUserCandidates(UNiagaraSystem& System, TArray<FCandidate>& OutCandidates)
	{
		for (const FNiagaraVariableWithOffset& UserVariable : System.GetExposedParameters().ReadParameterVariables())
		{
			OutCandidates.AddUnique({ UserVariable, FName() });
		}
	}

	void GatherRegisteredSystemCandidates(UNiagaraSystem& System, TArray<FCandidate>& OutCandidates)
	{
		if (UNiagaraEditorParametersAdapter* EditorParameters = Cast<UNiagaraEditorParametersAdapter>(System.GetEditorParameters()))
		{
			for (const UNiagaraScriptVariable* ScriptVariable : EditorParameters->GetParameters())
			{
				if (ScriptVariable != nullptr && IsSystemParameter(ScriptVariable->Variable))
				{
					OutCandidates.AddUnique({ ScriptVariable->Variable, FName() });
				}
			}
		}
	}

	/** Only these are offered: an attribute a module script authors needs that module deleted. */
	void GatherAssignedCandidates(UNiagaraSystem& System, ENiagaraParameterCleanupScope Scope, TArray<FCandidate>& OutCandidates)
	{
		for (const FScannedGraph& ScannedGraph : GatherGraphs(System))
		{
			TArray<UNiagaraNodeAssignment*> AssignmentNodes;
			ScannedGraph.Graph->GetNodesOfClass<UNiagaraNodeAssignment>(AssignmentNodes);

			for (const UNiagaraNodeAssignment* AssignmentNode : AssignmentNodes)
			{
				for (const FNiagaraVariable& AssignmentTarget : AssignmentNode->GetAssignmentTargets())
				{
					const FNiagaraVariableBase Authored = NormalizeToAuthoredForm(AssignmentTarget, ScannedGraph.EmitterName);
					if (IsInScope(Authored, Scope) && IsUserParameter(Authored) == false)
					{
						OutCandidates.AddUnique({ Authored, IsEmitterScoped(Authored) ? ScannedGraph.EmitterName : FName() });
					}
				}
			}
		}
	}

	/** Removes the Set Parameters assignments that write Parameter, along with any module left empty. */
	void RemoveAssignmentsForParameter(UNiagaraSystem& System, TConstArrayView<FScannedGraph> Graphs, const FCandidate& Candidate)
	{
		for (const FScannedGraph& ScannedGraph : Graphs)
		{
			if (IsEmitterScoped(Candidate.Parameter) && ScannedGraph.EmitterName != Candidate.EmitterName)
			{
				continue;
			}

			TArray<UNiagaraNodeAssignment*> AssignmentNodes;
			ScannedGraph.Graph->GetNodesOfClass<UNiagaraNodeAssignment>(AssignmentNodes);

			for (UNiagaraNodeAssignment* AssignmentNode : AssignmentNodes)
			{
				const FNiagaraVariable* AssignmentTarget = AssignmentNode->GetAssignmentTargets().FindByPredicate(
					[&ScannedGraph, &Candidate](const FNiagaraVariable& Target)
					{
						return NormalizeToAuthoredForm(Target, ScannedGraph.EmitterName) == Candidate.Parameter;
					});

				if (AssignmentTarget == nullptr)
				{
					continue;
				}

				const FNiagaraVariable TargetToRemove = *AssignmentTarget;

				// Dropped before the assignment, or the orphaned value graph survives and a full
				// compile can recreate the parameter from it.
				const FNiagaraParameterHandle ModuleHandle = FNiagaraParameterHandle::CreateModuleParameterHandle(TargetToRemove.GetName());
				const FNiagaraParameterHandle AliasedHandle = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(ModuleHandle, AssignmentNode);
				if (UEdGraphPin* OverridePin = FNiagaraStackGraphUtilities::GetStackFunctionInputOverridePin(*AssignmentNode, AliasedHandle))
				{
					UNiagaraNode* OverrideNode = CastChecked<UNiagaraNode>(OverridePin->GetOwningNode());
					FNiagaraStackGraphUtilities::RemoveNodesForStackFunctionInputOverridePin(*OverridePin);
					OverrideNode->Modify();
					OverrideNode->RemovePin(OverridePin);
				}

				AssignmentNode->RemoveParameter(TargetToRemove);

				if (AssignmentNode->NumTargets() > 0)
				{
					continue;
				}

				if (ScannedGraph.EmitterHandleId.IsValid())
				{
					FNiagaraStackGraphUtilities::RemoveModuleFromStack(System, ScannedGraph.EmitterHandleId, *AssignmentNode);
				}
				else if (UNiagaraNodeOutput* OutputNode = FNiagaraStackGraphUtilities::GetEmitterOutputNodeForStackNode(*AssignmentNode))
				{
					UNiagaraScript* OwningScript = System.GetSystemSpawnScript()->GetUsage() == OutputNode->GetUsage() ? System.GetSystemSpawnScript() : System.GetSystemUpdateScript();
					FNiagaraStackGraphUtilities::RemoveModuleFromStack(*OwningScript, *AssignmentNode);
				}
			}
		}
	}

	// Not RemoveUserParameterFromSystem: that builds a system view model to repair references a dead
	// parameter has none of, which also asserts headlessly.
	void RemoveUserParameter(UNiagaraSystem& System, const FNiagaraVariableBase& Parameter)
	{
		System.GetExposedParameters().RemoveParameter(Parameter);

		if (UNiagaraSystemEditorData* EditorData = Cast<UNiagaraSystemEditorData>(System.GetEditorData()))
		{
			EditorData->RemoveUserScriptVariable(FNiagaraVariable(Parameter));
		}
	}

	/** Still declared or assigned. Far cheaper than re-analysing, which rebuilds every map history. */
	bool IsParameterPresent(UNiagaraSystem& System, TConstArrayView<FScannedGraph> Graphs, const FCandidate& Candidate)
	{
		if (IsUserParameter(Candidate.Parameter) && System.GetExposedParameters().IndexOf(Candidate.Parameter) != INDEX_NONE)
		{
			return true;
		}

		if (IsSystemParameter(Candidate.Parameter))
		{
			if (UNiagaraEditorParametersAdapter* EditorParameters = Cast<UNiagaraEditorParametersAdapter>(System.GetEditorParameters()))
			{
				const bool bRegistered = EditorParameters->GetParameters().ContainsByPredicate(
					[&Candidate](const UNiagaraScriptVariable* ScriptVariable) { return ScriptVariable != nullptr && ScriptVariable->Variable.IsEquivalent(Candidate.Parameter); });

				if (bRegistered)
				{
					return true;
				}
			}
		}

		for (const FScannedGraph& ScannedGraph : Graphs)
		{
			if (IsEmitterScoped(Candidate.Parameter) && ScannedGraph.EmitterName != Candidate.EmitterName)
			{
				continue;
			}

			TArray<UNiagaraNodeAssignment*> AssignmentNodes;
			ScannedGraph.Graph->GetNodesOfClass<UNiagaraNodeAssignment>(AssignmentNodes);

			for (const UNiagaraNodeAssignment* AssignmentNode : AssignmentNodes)
			{
				for (const FNiagaraVariable& AssignmentTarget : AssignmentNode->GetAssignmentTargets())
				{
					if (NormalizeToAuthoredForm(AssignmentTarget, ScannedGraph.EmitterName) == Candidate.Parameter)
					{
						return true;
					}
				}
			}
		}

		return false;
	}

	/** Without this the parameter stays visible in the Parameters panel. */
	void RemoveSystemParameterRegistration(UNiagaraSystem& System, const FNiagaraVariableBase& Parameter)
	{
		UNiagaraEditorParametersAdapter* EditorParameters = Cast<UNiagaraEditorParametersAdapter>(System.GetEditorParameters());
		if (EditorParameters == nullptr)
		{
			return;
		}

		auto Matches = [&Parameter](const UNiagaraScriptVariable* ScriptVariable)
		{
			return ScriptVariable != nullptr && ScriptVariable->Variable.IsEquivalent(Parameter);
		};

		if (EditorParameters->GetParameters().ContainsByPredicate(Matches))
		{
			EditorParameters->Modify();
			EditorParameters->GetParameters().RemoveAll(Matches);
		}
	}
}

FText FNiagaraParameterUsage::GetGroupDisplayName() const
{
	using namespace NiagaraUnusedParameterCleanupPrivate;

	if (OwningEmitterName.IsNone() == false)
	{
		return FText::FromName(OwningEmitterName);
	}

	return IsUserParameter(Parameter) ? FText::FromString(FNiagaraConstants::UserNamespaceString) : FText::FromString(FNiagaraConstants::SystemNamespaceString);
}

FNiagaraUnusedParameterAnalysis FNiagaraUnusedParameterCleanup::Analyze(UNiagaraSystem& System, ENiagaraParameterCleanupScope Scope)
{
	using namespace NiagaraUnusedParameterCleanupPrivate;

	FNiagaraUnusedParameterAnalysis Analysis;
	if (Scope == ENiagaraParameterCleanupScope::None)
	{
		return Analysis;
	}

	if (ValidateScannable(System, Analysis.Error) == false)
	{
		return Analysis;
	}

	FSystemReferences References;
	GatherGraphReferences(System, Scope, References);
	GatherBindingReferences(System, Scope, References);

	TArray<FCandidate> Candidates;
	if (EnumHasAnyFlags(Scope, ENiagaraParameterCleanupScope::UserParameters))
	{
		GatherUserCandidates(System, Candidates);
	}
	if (EnumHasAnyFlags(Scope, ENiagaraParameterCleanupScope::SystemParameters))
	{
		GatherRegisteredSystemCandidates(System, Candidates);
	}
	GatherAssignedCandidates(System, Scope, Candidates);

	for (const FCandidate& Candidate : Candidates)
	{
		const FParameterKey Key = MakeKey(Candidate.Parameter, Candidate.EmitterName);

		FNiagaraParameterUsage& Usage = Analysis.Usages.AddDefaulted_GetRef();
		Usage.Parameter = Candidate.Parameter;
		Usage.OwningEmitterName = Candidate.EmitterName;

		if (IsReservedParameter(Candidate.Parameter))
		{
			Usage.Verdict = ENiagaraParameterUsageVerdict::Reserved;
			Usage.ReferencedBy = LOCTEXT("ReservedParameter", "Engine defined parameter");
			continue;
		}

		if (const FText* Read = References.Reads.Find(Key))
		{
			Usage.Verdict = ENiagaraParameterUsageVerdict::Referenced;
			Usage.ReferencedBy = FText::Format(LOCTEXT("ReadBy", "Read by {0}"), *Read);
			continue;
		}

		if (const FText* Binding = FindBinding(References, Key))
		{
			Usage.Verdict = ENiagaraParameterUsageVerdict::Referenced;
			Usage.ReferencedBy = FText::Format(LOCTEXT("BoundBy", "Bound by {0}"), *Binding);
			continue;
		}

		checkSlow(IsDead(References, Key));
		Usage.Verdict = ENiagaraParameterUsageVerdict::Unused;

		if (const FText* Write = References.Writes.Find(Key))
		{
			Usage.ReferencedBy = FText::Format(LOCTEXT("WrittenByOnly", "Written by {0}, never consumed"), *Write);
		}
	}

	return Analysis;
}

TArray<FNiagaraParameterUsage> FNiagaraUnusedParameterCleanup::Remove(UNiagaraSystem& System, TConstArrayView<FNiagaraParameterUsage> Usages)
{
	using namespace NiagaraUnusedParameterCleanupPrivate;

	TArray<FNiagaraParameterUsage> Removed;
	if (Usages.IsEmpty())
	{
		return Removed;
	}

	// Re-analysed here so a stale caller cannot delete a parameter that has since been consumed.
	const FNiagaraUnusedParameterAnalysis Analysis = Analyze(System, ENiagaraParameterCleanupScope::All);
	if (Analysis.Error.IsSet())
	{
		return Removed;
	}

	// Emitter included, so one emitter's parameter is not removed for sharing another's name.
	TArray<FNiagaraParameterUsage> ToRemove;
	for (const FNiagaraParameterUsage& Usage : Analysis.Usages)
	{
		if (Usage.Verdict == ENiagaraParameterUsageVerdict::Unused && Usages.Contains(Usage))
		{
			ToRemove.AddUnique(Usage);
		}
	}

	if (ToRemove.IsEmpty())
	{
		return Removed;
	}

	FScopedTransaction Transaction(LOCTEXT("RemoveUnusedParameters", "Remove unused Niagara parameters"));
	System.Modify();

	// Gathered once: removal drops nodes, never graphs.
	const TArray<FScannedGraph> Graphs = GatherGraphs(System);

	for (const FNiagaraParameterUsage& Usage : ToRemove)
	{
		if (IsUserParameter(Usage.Parameter))
		{
			RemoveUserParameter(System, Usage.Parameter);
		}

		RemoveAssignmentsForParameter(System, Graphs, FCandidate{ Usage.Parameter, Usage.OwningEmitterName });

		if (IsSystemParameter(Usage.Parameter))
		{
			RemoveSystemParameterRegistration(System, Usage.Parameter);
		}

		const FNiagaraEmitterHandle* OwningHandle = Usage.OwningEmitterName.IsNone() ? nullptr : System.GetEmitterHandles().FindByPredicate([&Usage](const FNiagaraEmitterHandle& Handle) { return FName(Handle.GetUniqueInstanceName()) == Usage.OwningEmitterName; });
		UNiagaraEmitterBase* OwningEmitter = OwningHandle != nullptr ? OwningHandle->GetEmitterBase() : nullptr;
		if (OwningEmitter != nullptr && (Usage.Parameter.IsInNameSpace(FNiagaraConstants::ParticleAttributeNamespaceString) || Usage.Parameter.IsInNameSpace(FNiagaraConstants::EmitterNamespaceString)))
		{
			OwningEmitter->HandleVariableRemoved(FNiagaraVariable(Usage.Parameter), true, OwningHandle->GetInstance().Version);
		}
		else
		{
			System.HandleVariableRemoved(Usage.Parameter, true);
		}
	}

	for (const FNiagaraParameterUsage& Usage : ToRemove)
	{
		if (IsParameterPresent(System, Graphs, FCandidate{ Usage.Parameter, Usage.OwningEmitterName }) == false)
		{
			Removed.Add(Usage);
		}
	}

	if (Removed.IsEmpty())
	{
		Transaction.Cancel();
	}

	return Removed;
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_EDITORONLY_DATA
