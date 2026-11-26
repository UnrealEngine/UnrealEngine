// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassDebuggerEditorSubsystem.h"

#include "Engine/World.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "Mass/Debugger.h"
#include "Mass/EntityElementTypes.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityQuery.h"
#include "Mass/PhaseCoordinator.h"
#include "Mass/Processor.h"
#include "Mass/ProcessorDependencySolver.h"
#include "Mass/TypeManager.h"
#include "MassSystem.h"
#include "MassEntitySubsystem.h"
#include "MassProcessingPhaseManager.h"
#include "MassSimulationSubsystem.h"
#include "Misc/StringOutputDevice.h"
#include "UObject/StructOnScope.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassDebuggerEditorSubsystem)

namespace UE::MassDebuggerEditor::Private
{
	void RaiseScriptError(const FString& Message)
	{
		if (FFrame::GetThreadLocalTopStackFrame())
		{
			UKismetSystemLibrary::RaiseScriptError(Message);
		}
		else
		{
			FFrame::KismetExecutionMessage(*Message, ELogVerbosity::Warning);
		}
	}

	// The world's running phase coordinator, or null with a raised error
	const UE::Mass::FPhaseCoordinator* GetRunningPhaseCoordinator(const UWorld* World, const TCHAR* FunctionName)
	{
		if (World == nullptr)
		{
			RaiseScriptError(FString::Printf(TEXT("%s: needs a world"), FunctionName));
			return nullptr;
		}
		const UMassSimulationSubsystem* Simulation = World->GetSubsystem<UMassSimulationSubsystem>();
		if (Simulation == nullptr || !Simulation->GetPhaseManager().IsRunning())
		{
			RaiseScriptError(FString::Printf(TEXT("%s: %s runs no Mass simulation; Mass phases run in a game world, e.g. during PIE"),
				FunctionName, *World->GetName()));
			return nullptr;
		}
		const UE::Mass::FPhaseCoordinator& Coordinator = Simulation->GetPhaseManager().GetPhaseCoordinator();
		if (Coordinator.IsBusy())
		{
			RaiseScriptError(FString::Printf(TEXT("%s: %s is running a Mass phase; read between frames"), FunctionName, *World->GetName()));
			return nullptr;
		}
		return &Coordinator;
	}

	// The coordinator names a phase's host "<PhaseName> Group" and the object "ProcessingPhase_<PhaseName>"; neither is a contract,
	// so a candidate only counts when looking it up finds the same phase
	FName GetPhaseName(const UE::Mass::FPhaseCoordinator& Coordinator, const UE::Mass::FPhaseHandle Phase)
	{
		const UMassCompositeProcessor* PhaseProcessor = Coordinator.GetPhaseProcessor(Phase);
		if (PhaseProcessor == nullptr)
		{
			return NAME_None;
		}
		FString GroupName = PhaseProcessor->GetGroupName().ToString();
		FString ObjectName = PhaseProcessor->GetName();
		const bool bGroupNameMatched = GroupName.RemoveFromEnd(TEXT(" Group"));
		const bool bObjectNameMatched = ObjectName.RemoveFromStart(TEXT("ProcessingPhase_"));
		for (const FString* Candidate : { bGroupNameMatched ? &GroupName : nullptr, bObjectNameMatched ? &ObjectName : nullptr })
		{
			if (Candidate && Coordinator.FindPhaseByName(FName(**Candidate)) == Phase)
			{
				return FName(**Candidate);
			}
		}
		return NAME_None;
	}

	// Names systems as Mass's own access errors do: the subsystem's class name, or the system type's name for a system that is no subsystem
	void ExportSortedSystemNames(const FMassSystemBitSet& BitSet, const FMassEntityManager* EntityManager, TArray<FName>& OutNames)
	{
		TArray<const UScriptStruct*> Structs;
		BitSet.ExportTypes(Structs);
		for (const UScriptStruct* Struct : Structs)
		{
			// a type whose module unloaded has no struct any more
			if (Struct == nullptr)
			{
				continue;
			}
			const UClass* SubsystemClass = EntityManager ? EntityManager->GetTypeManager().FindSubsystemForSystemStruct(Struct) : nullptr;
			OutNames.AddUnique(SubsystemClass ? SubsystemClass->GetFName() : Struct->GetFName());
		}
		OutNames.Sort(FNameLexicalLess());
	}

	// Visits the processors a phase group holds, in order, and whether execution runs each: it skips an inactive one (e.g. a one-shot one that has run)
	void ForEachProcessor(const UMassCompositeProcessor& Group, const FName GroupName, TFunctionRef<void(UMassProcessor&, FName, bool)> Visit)
	{
		for (UMassProcessor* Processor : Group.GetChildProcessorsView())
		{
			if (Processor == nullptr)
			{
				continue;
			}
			if (const UMassCompositeProcessor* ChildGroup = Cast<UMassCompositeProcessor>(Processor))
			{
				if (ChildGroup->IsActive())
				{
					ForEachProcessor(*ChildGroup, ChildGroup->GetGroupName(), Visit);
				}
				continue;
			}
			Visit(*Processor, GroupName, Processor->IsActive());
		}
	}

#if WITH_MASSENTITY_DEBUG
	// Execution hands a skipped node's prerequisites on to the nodes waiting for it (UMassCompositeProcessor::DispatchProcessorTasks),
	// so a dependency on a processor that does not run is a dependency on what that one waits for
	void AppendRunDependencies(const TConstArrayView<UMassCompositeProcessor::FDependencyNode> Graph, const TSet<const UMassProcessor*>& RunProcessors,
		const int32 NodeIndex, TSet<int32>& Visited, TArray<FString>& OutNames)
	{
		for (const int32 DependencyIndex : Graph[NodeIndex].Dependencies)
		{
			bool bAlreadyVisited = false;
			Visited.Add(DependencyIndex, &bAlreadyVisited);
			if (bAlreadyVisited || !Graph.IsValidIndex(DependencyIndex))
			{
				continue;
			}
			if (RunProcessors.Contains(Graph[DependencyIndex].Processor))
			{
				OutNames.AddUnique(Graph[DependencyIndex].Processor->GetProcessorName());
			}
			else
			{
				AppendRunDependencies(Graph, RunProcessors, DependencyIndex, Visited, OutNames);
			}
		}
	}
#endif // WITH_MASSENTITY_DEBUG

	void AppendProcessors(const UMassCompositeProcessor& PhaseProcessor, const FMassEntityManager* EntityManager, TArray<FMassPhaseProcessorInfo>& OutProcessors)
	{
		TSet<const UMassProcessor*> RunProcessors;
		ForEachProcessor(PhaseProcessor, NAME_None, [&RunProcessors](UMassProcessor& Processor, FName, const bool bIsActive)
		{
			if (bIsActive)
			{
				RunProcessors.Add(&Processor);
			}
		});
#if WITH_MASSENTITY_DEBUG
		// the phase's flat graph holds every processor of the phase, those of its groups included; it is rebuilt at the next phase
		// boundary only, so it can still point at a processor the phase has dropped (e.g. on a module unload): only the pointers of
		// processors the phase runs are dereferenced
		const TConstArrayView<UMassCompositeProcessor::FDependencyNode> Graph = FMassDebugger::GetProcessingGraph(PhaseProcessor);
#endif // WITH_MASSENTITY_DEBUG
		ForEachProcessor(PhaseProcessor, NAME_None, [&OutProcessors, EntityManager
#if WITH_MASSENTITY_DEBUG
			, &Graph, &RunProcessors
#endif // WITH_MASSENTITY_DEBUG
			](UMassProcessor& Processor, const FName GroupName, const bool bIsActive)
		{
			if (!bIsActive)
			{
				return;
			}
			FMassPhaseProcessorInfo& Info = OutProcessors.AddDefaulted_GetRef();
			Info.ProcessorName = Processor.GetProcessorName();
			Info.ProcessorClass = Processor.GetClass();
			Info.GroupName = GroupName;
			ExportSortedSystemNames(Processor.GetProcessorRequirements().GetRequiredConstSystems(), EntityManager, Info.ReadSystems);
			ExportSortedSystemNames(Processor.GetProcessorRequirements().GetRequiredMutableSystems(), EntityManager, Info.WriteSystems);
#if WITH_MASSENTITY_DEBUG
			const int32 NodeIndex = Graph.IndexOfByPredicate([&Processor](const UMassCompositeProcessor::FDependencyNode& Node)
			{
				return Node.Processor == &Processor;
			});
			if (NodeIndex != INDEX_NONE)
			{
				TSet<int32> Visited;
				AppendRunDependencies(Graph, RunProcessors, NodeIndex, Visited, Info.Dependencies);
			}
#endif // WITH_MASSENTITY_DEBUG
		});
	}

	// The phase's running processor with that name, or null with a raised error
	UMassProcessor* FindPhaseProcessor(const UWorld* World, const FName PhaseName, const FString& ProcessorName, const TCHAR* FunctionName)
	{
		const UE::Mass::FPhaseCoordinator* Coordinator = GetRunningPhaseCoordinator(World, FunctionName);
		if (Coordinator == nullptr || World == nullptr)
		{
			return nullptr;
		}
		const UE::Mass::FPhaseHandle Phase = PhaseName.IsNone() ? UE::Mass::FPhaseHandle() : Coordinator->FindPhaseByName(PhaseName);
		const UMassCompositeProcessor* PhaseProcessor = Phase.IsValid() ? Coordinator->GetPhaseProcessor(Phase) : nullptr;
		if (PhaseProcessor == nullptr)
		{
			RaiseScriptError(FString::Printf(TEXT("%s: %s runs no Mass phase '%s' (GetProcessingPhaseNames lists them)"),
				FunctionName, *World->GetName(), *PhaseName.ToString()));
			return nullptr;
		}
		UMassProcessor* Found = nullptr;
		ForEachProcessor(*PhaseProcessor, NAME_None, [&Found, &ProcessorName](UMassProcessor& Processor, FName, const bool bIsActive)
		{
			if (Found == nullptr && bIsActive && Processor.GetProcessorName() == ProcessorName)
			{
				Found = &Processor;
			}
		});
		if (Found == nullptr)
		{
			RaiseScriptError(FString::Printf(TEXT("%s: the %s phase of %s runs no processor '%s' (GetPhaseProcessorOrder lists them)"),
				FunctionName, *PhaseName.ToString(), *World->GetName(), *ProcessorName));
		}
		return Found;
	}

	// The world's entity manager, or null with a raised error
	const FMassEntityManager* GetEntityManager(const UWorld* World, const TCHAR* FunctionName)
	{
		if (World == nullptr)
		{
			RaiseScriptError(FString::Printf(TEXT("%s: needs a world"), FunctionName));
			return nullptr;
		}
#if WITH_MASSENTITY_DEBUG
		const UMassEntitySubsystem* EntitySubsystem = World->GetSubsystem<UMassEntitySubsystem>();
		if (EntitySubsystem == nullptr)
		{
			RaiseScriptError(FString::Printf(TEXT("%s: %s has no Mass entities"), FunctionName, *World->GetName()));
			return nullptr;
		}
		return &EntitySubsystem->GetEntityManager();
#else
		RaiseScriptError(FString::Printf(TEXT("%s: needs a build with Mass debugging (WITH_MASSENTITY_DEBUG)"), FunctionName));
		return nullptr;
#endif // WITH_MASSENTITY_DEBUG
	}

	// Whether Entity is a built entity of EntityManager; raises when not
	bool IsBuiltEntityOrRaise(const FMassEntityManager& EntityManager, const FMassEntityHandle Entity, const TCHAR* FunctionName)
	{
		if (!EntityManager.IsEntityValid(Entity) || !EntityManager.IsEntityBuilt(Entity))
		{
			RaiseScriptError(FString::Printf(TEXT("%s: entity %s is not an entity of this world"), FunctionName, *Entity.DebugGetDescription()));
			return false;
		}
		return true;
	}

#if WITH_MASSENTITY_DEBUG
	template<typename TBitSet>
	void AppendUniqueTypes(const TBitSet& BitSet, TArray<const UScriptStruct*>& OutStructs)
	{
		TArray<const UScriptStruct*> Types;
		BitSet.ExportTypes(Types);
		for (const UScriptStruct* Type : Types)
		{
			// a type whose module unloaded has no struct any more
			if (Type)
			{
				OutStructs.AddUnique(Type);
			}
		}
	}

	// The types of every bitset, without duplicates, sorted by name
	template<typename... TBitSets>
	void ExportSortedStructs(TArray<TObjectPtr<UScriptStruct>>& OutStructs, const TBitSets&... BitSets)
	{
		TArray<const UScriptStruct*> Structs;
		(AppendUniqueTypes(BitSets, Structs), ...);
		Structs.Sort([](const UScriptStruct& A, const UScriptStruct& B) { return A.GetName() < B.GetName(); });
		OutStructs.Reset(Structs.Num());
		for (const UScriptStruct* Struct : Structs)
		{
			OutStructs.Add(const_cast<UScriptStruct*>(Struct));
		}
	}

	FMassArchetypeInfo MakeArchetypeInfo(const FMassArchetypeHandle& Archetype, const UE::Mass::Debug::FArchetypeStats& Stats)
	{
		FMassArchetypeInfo Info;
		// for an unnamed archetype this is its "0x<hash>" identifier alone
		Info.Names = TArray<FName>(FMassDebugger::GetArchetypeDebugNames(Archetype));
		Info.EntityCount = Stats.EntitiesCount;
		Info.EntitiesPerChunk = Stats.EntitiesCountPerChunk;
		Info.ChunkCount = Stats.ChunksCount;
		Info.AllocatedBytes = static_cast<int64>(Stats.AllocatedSize);
		Info.BytesPerEntity = static_cast<int64>(Stats.BytesPerEntity);
		Info.WastedEntityBytes = static_cast<int64>(Stats.WastedEntityMemory);

		TArray<TObjectPtr<UScriptStruct>> Elements;
		ExportSortedStructs(Elements, FMassDebugger::GetArchetypeComposition(Archetype).GetElementsBitSet());
		for (UScriptStruct* Type : Elements)
		{
			if (Type->IsChildOf(FMassFragment::StaticStruct()))
			{
				Info.Fragments.Add(Type);
			}
			else if (Type->IsChildOf(FMassTag::StaticStruct()))
			{
				Info.Tags.Add(Type);
			}
			else if (Type->IsChildOf(FMassChunkFragment::StaticStruct()))
			{
				Info.ChunkFragments.Add(Type);
			}
			else if (Type->IsChildOf(FMassSharedFragment::StaticStruct()))
			{
				Info.SharedFragments.Add(Type);
			}
			else if (Type->IsChildOf(FMassConstSharedFragment::StaticStruct()))
			{
				Info.ConstSharedFragments.Add(Type);
			}
		}
		ExportSortedStructs(Info.SparseElements, FMassDebugger::GetArchetypeSparseElementsBitset(Archetype));
		return Info;
	}
#endif // WITH_MASSENTITY_DEBUG
} // namespace UE::MassDebuggerEditor::Private

TArray<FName> UMassDebuggerEditorSubsystem::GetProcessingPhaseNames(UWorld* World) const
{
	using namespace UE::MassDebuggerEditor::Private;

	TArray<FName> Names;
	if (const UE::Mass::FPhaseCoordinator* Coordinator = GetRunningPhaseCoordinator(World, TEXT("GetProcessingPhaseNames")))
	{
		for (int32 PhaseIndex = 0; PhaseIndex < Coordinator->GetNumPhases(); ++PhaseIndex)
		{
			const UE::Mass::FPhaseHandle Phase = Coordinator->GetPhaseHandle(PhaseIndex);
			const FName PhaseName = Phase.IsValid() ? GetPhaseName(*Coordinator, Phase) : NAME_None;
			if (!PhaseName.IsNone())
			{
				Names.Add(PhaseName);
			}
		}
	}
	return Names;
}

TArray<FMassPhaseProcessorInfo> UMassDebuggerEditorSubsystem::GetPhaseProcessorOrder(UWorld* World, const FName PhaseName) const
{
	using namespace UE::MassDebuggerEditor::Private;

	TArray<FMassPhaseProcessorInfo> Processors;
	const UE::Mass::FPhaseCoordinator* Coordinator = GetRunningPhaseCoordinator(World, TEXT("GetPhaseProcessorOrder"));
	if (Coordinator == nullptr || World == nullptr)
	{
		return Processors;
	}
	const UE::Mass::FPhaseHandle Phase = PhaseName.IsNone() ? UE::Mass::FPhaseHandle() : Coordinator->FindPhaseByName(PhaseName);
	const UMassCompositeProcessor* PhaseProcessor = Phase.IsValid() ? Coordinator->GetPhaseProcessor(Phase) : nullptr;
	if (PhaseProcessor == nullptr)
	{
		RaiseScriptError(FString::Printf(TEXT("GetPhaseProcessorOrder: %s runs no Mass phase '%s' (GetProcessingPhaseNames lists them)"),
			*World->GetName(), *PhaseName.ToString()));
		return Processors;
	}
	const UMassEntitySubsystem* EntitySubsystem = World->GetSubsystem<UMassEntitySubsystem>();
	AppendProcessors(*PhaseProcessor, EntitySubsystem ? &EntitySubsystem->GetEntityManager() : nullptr, Processors);
	return Processors;
}

TArray<FMassProcessorQueryInfo> UMassDebuggerEditorSubsystem::GetProcessorQueries(UWorld* World, const FName PhaseName, const FString& ProcessorName) const
{
	using namespace UE::MassDebuggerEditor::Private;

	TArray<FMassProcessorQueryInfo> Queries;
#if WITH_MASSENTITY_DEBUG
	const FMassEntityManager* EntityManager = GetEntityManager(World, TEXT("GetProcessorQueries"));
	UMassProcessor* Processor = EntityManager ? FindPhaseProcessor(World, PhaseName, ProcessorName, TEXT("GetProcessorQueries")) : nullptr;
	if (Processor == nullptr)
	{
		return Queries;
	}
	for (const FMassEntityQuery* Query : FMassDebugger::GetUpToDateProcessorQueries(*EntityManager, *Processor))
	{
		if (Query == nullptr)
		{
			continue;
		}
		FMassExecutionRequirements Requirements;
		FMassDebugger::GetQueryExecutionRequirements(*Query, Requirements);

		FMassProcessorQueryInfo& Info = Queries.AddDefaulted_GetRef();
		ExportSortedStructs(Info.ReadElements, Requirements.Fragments.Read, Requirements.IndirectFragments.Read, Requirements.ChunkFragments.Read,
			Requirements.SharedFragments.Read, Requirements.ConstSharedFragments.Read, Requirements.SparseElements.Read);
		ExportSortedStructs(Info.WriteElements, Requirements.Fragments.Write, Requirements.IndirectFragments.Write, Requirements.ChunkFragments.Write,
			Requirements.SharedFragments.Write, Requirements.SparseElements.Write);
		ExportSortedStructs(Info.AllTags, Requirements.RequiredAllTags);
		ExportSortedStructs(Info.AnyTags, Requirements.RequiredAnyTags);
		ExportSortedStructs(Info.NoneTags, Requirements.RequiredNoneTags);
		ExportSortedStructs(Info.AllSparseElements, Query->GetRequiredAllSparseElements());
		ExportSortedStructs(Info.AnySparseElements, Query->GetRequiredAnySparseElements());
		ExportSortedStructs(Info.NoneSparseElements, Query->GetRequiredNoneSparseElements());
		ExportSortedSystemNames(Requirements.RequiredSubsystems.Read, EntityManager, Info.ReadSystems);
		ExportSortedSystemNames(Requirements.RequiredSubsystems.Write, EntityManager, Info.WriteSystems);

		for (const FMassArchetypeHandle& Archetype : Query->GetArchetypes())
		{
			for (const FName Name : FMassDebugger::GetArchetypeDebugNames(Archetype))
			{
				Info.MatchingArchetypes.AddUnique(Name);
			}
			UE::Mass::Debug::FArchetypeStats Stats;
			FMassDebugger::GetArchetypeEntityStats(Archetype, Stats);
			Info.MatchingEntityCount += Stats.EntitiesCount;
		}
	}
#else
	GetEntityManager(World, TEXT("GetProcessorQueries"));
#endif // WITH_MASSENTITY_DEBUG
	return Queries;
}

TArray<FString> UMassDebuggerEditorSubsystem::GetProcessorSkipReasons(UWorld* World, const FName PhaseName, const FString& ProcessorName, const FMassEntityHandle Entity) const
{
	using namespace UE::MassDebuggerEditor::Private;

	TArray<FString> Reasons;
#if WITH_MASSENTITY_DEBUG
	const FMassEntityManager* EntityManager = GetEntityManager(World, TEXT("GetProcessorSkipReasons"));
	if (EntityManager == nullptr || !IsBuiltEntityOrRaise(*EntityManager, Entity, TEXT("GetProcessorSkipReasons")))
	{
		return Reasons;
	}
	UMassProcessor* Processor = FindPhaseProcessor(World, PhaseName, ProcessorName, TEXT("GetProcessorSkipReasons"));
	if (Processor == nullptr)
	{
		return Reasons;
	}
	const FMassArchetypeHandle Archetype = EntityManager->GetArchetypeForEntity(Entity);
	// numbered as GetProcessorQueries lists the queries
	int32 QueryIndex = 0;
	for (const FMassEntityQuery* Query : FMassDebugger::GetUpToDateProcessorQueries(*EntityManager, *Processor))
	{
		if (Query == nullptr)
		{
			continue;
		}
		const int32 ThisQueryIndex = QueryIndex++;
		if (Query->GetArchetypes().Contains(Archetype))
		{
			continue;
		}
#if WITH_ARCHETYPE_MATCH_OVERRIDE
		// a query with a match override matches archetypes by the override alone, not by its requirements
		if (Query->HasArchetypeMatchOverride())
		{
			Reasons.Add(FString::Printf(TEXT("Query %d: the query's archetype match override rejects the archetype"), ThisQueryIndex));
			continue;
		}
#endif // WITH_ARCHETYPE_MATCH_OVERRIDE
		FStringOutputDevice Justification;
		Justification.SetAutoEmitLineTerminator(true);
		if (!FMassDebugger::DoesArchetypeMatchRequirements(Archetype, *Query, Justification))
		{
			Reasons.Add(FString::Printf(TEXT("Query %d: %s"), ThisQueryIndex, *FString(Justification).TrimStartAndEnd()));
		}
	}
#else
	GetEntityManager(World, TEXT("GetProcessorSkipReasons"));
#endif // WITH_MASSENTITY_DEBUG
	return Reasons;
}

void UMassDebuggerEditorSubsystem::SelectEntity(UWorld* World, const FMassEntityHandle Entity) const
{
	using namespace UE::MassDebuggerEditor::Private;

#if WITH_MASSENTITY_DEBUG
	const FMassEntityManager* EntityManager = GetEntityManager(World, TEXT("SelectEntity"));
	if (EntityManager == nullptr || !IsBuiltEntityOrRaise(*EntityManager, Entity, TEXT("SelectEntity")))
	{
		return;
	}
	// FMassDebugger::SelectEntity asserts when the world's entity manager has no debugger environment
	if (FMassDebugger::FindEnvironmentForEntityManager(*EntityManager) == nullptr)
	{
		RaiseScriptError(FString::Printf(TEXT("SelectEntity: the Mass debugger does not track %s"), *GetNameSafe(World)));
		return;
	}
	FMassDebugger::SelectEntity(*EntityManager, Entity);
#else
	GetEntityManager(World, TEXT("SelectEntity"));
#endif // WITH_MASSENTITY_DEBUG
}

void UMassDebuggerEditorSubsystem::ClearSelectedEntity(UWorld* World) const
{
	using namespace UE::MassDebuggerEditor::Private;

#if WITH_MASSENTITY_DEBUG
	const FMassEntityManager* EntityManager = GetEntityManager(World, TEXT("ClearSelectedEntity"));
	if (EntityManager == nullptr)
	{
		return;
	}
	FMassDebugger::FEnvironment* Environment = FMassDebugger::FindEnvironmentForEntityManager(*EntityManager);
	if (Environment == nullptr)
	{
		RaiseScriptError(FString::Printf(TEXT("ClearSelectedEntity: the Mass debugger does not track %s"), *GetNameSafe(World)));
		return;
	}
	// as mass.debug.ResetDebugEntity does, then what FMassDebugger::SelectEntity sets for one entity
	UE::Mass::Debug::SetDebugEntityRange(INDEX_NONE, INDEX_NONE);
	Environment->SelectedEntity = FMassEntityHandle();
	FMassDebugger::OnEntitySelectedDelegate.Broadcast(*EntityManager, FMassEntityHandle());
#else
	GetEntityManager(World, TEXT("ClearSelectedEntity"));
#endif // WITH_MASSENTITY_DEBUG
}

FMassEntityHandle UMassDebuggerEditorSubsystem::GetSelectedEntity(UWorld* World) const
{
	using namespace UE::MassDebuggerEditor::Private;

#if WITH_MASSENTITY_DEBUG
	if (const FMassEntityManager* EntityManager = GetEntityManager(World, TEXT("GetSelectedEntity")))
	{
		if (const FMassDebugger::FEnvironment* Environment = FMassDebugger::FindEnvironmentForEntityManager(*EntityManager))
		{
			// the selection outlives a destroyed entity
			return EntityManager->IsEntityValid(Environment->SelectedEntity) ? Environment->SelectedEntity : FMassEntityHandle();
		}
		RaiseScriptError(FString::Printf(TEXT("GetSelectedEntity: the Mass debugger does not track %s"), *GetNameSafe(World)));
	}
#else
	GetEntityManager(World, TEXT("GetSelectedEntity"));
#endif // WITH_MASSENTITY_DEBUG
	return FMassEntityHandle();
}

TArray<FMassArchetypeInfo> UMassDebuggerEditorSubsystem::GetArchetypes(UWorld* World, const bool bIncludeEmpty) const
{
	using namespace UE::MassDebuggerEditor::Private;

	TArray<FMassArchetypeInfo> Archetypes;
#if WITH_MASSENTITY_DEBUG
	if (const FMassEntityManager* EntityManager = GetEntityManager(World, TEXT("GetArchetypes")))
	{
		for (const FMassArchetypeHandle& Archetype : FMassDebugger::GetAllArchetypes(*EntityManager))
		{
			UE::Mass::Debug::FArchetypeStats Stats;
			FMassDebugger::GetArchetypeEntityStats(Archetype, Stats);
			if (bIncludeEmpty || Stats.EntitiesCount > 0)
			{
				Archetypes.Add(MakeArchetypeInfo(Archetype, Stats));
			}
		}
	}
#else
	GetEntityManager(World, TEXT("GetArchetypes"));
#endif // WITH_MASSENTITY_DEBUG
	return Archetypes;
}

TArray<FMassEntityHandle> UMassDebuggerEditorSubsystem::GetArchetypeEntities(UWorld* World, const FName ArchetypeName) const
{
	using namespace UE::MassDebuggerEditor::Private;

	TArray<FMassEntityHandle> Entities;
#if WITH_MASSENTITY_DEBUG
	const FMassEntityManager* EntityManager = GetEntityManager(World, TEXT("GetArchetypeEntities"));
	if (EntityManager == nullptr || World == nullptr)
	{
		return Entities;
	}
	bool bFound = false;
	if (!ArchetypeName.IsNone())
	{
		for (const FMassArchetypeHandle& Archetype : FMassDebugger::GetAllArchetypes(*EntityManager))
		{
			if (FMassDebugger::GetArchetypeDebugNames(Archetype).Contains(ArchetypeName))
			{
				bFound = true;
				Entities.Append(FMassDebugger::GetEntitiesOfArchetype(Archetype));
			}
		}
	}
	if (!bFound)
	{
		RaiseScriptError(FString::Printf(TEXT("GetArchetypeEntities: %s has no archetype named '%s' (GetArchetypes lists them)"),
			*World->GetName(), *ArchetypeName.ToString()));
	}
#else
	GetEntityManager(World, TEXT("GetArchetypeEntities"));
#endif // WITH_MASSENTITY_DEBUG
	return Entities;
}

FMassArchetypeInfo UMassDebuggerEditorSubsystem::GetEntityArchetype(UWorld* World, const FMassEntityHandle Entity) const
{
	using namespace UE::MassDebuggerEditor::Private;

#if WITH_MASSENTITY_DEBUG
	const FMassEntityManager* EntityManager = GetEntityManager(World, TEXT("GetEntityArchetype"));
	if (EntityManager && IsBuiltEntityOrRaise(*EntityManager, Entity, TEXT("GetEntityArchetype")))
	{
		const FMassArchetypeHandle Archetype = EntityManager->GetArchetypeForEntity(Entity);
		UE::Mass::Debug::FArchetypeStats Stats;
		FMassDebugger::GetArchetypeEntityStats(Archetype, Stats);
		FMassArchetypeInfo Info = MakeArchetypeInfo(Archetype, Stats);
		// the archetype lists every sparse element some entity carries; keep the ones this entity carries
		Info.SparseElements.RemoveAll([EntityManager, Entity](const TObjectPtr<UScriptStruct>& Type)
		{
			return !EntityManager->DoesEntityHaveElement(Entity, Type.Get());
		});
		return Info;
	}
#else
	GetEntityManager(World, TEXT("GetEntityArchetype"));
#endif // WITH_MASSENTITY_DEBUG
	return FMassArchetypeInfo();
}

FString UMassDebuggerEditorSubsystem::GetEntityFragmentText(UWorld* World, const FMassEntityHandle Entity, UScriptStruct* FragmentType) const
{
	using namespace UE::MassDebuggerEditor::Private;

	FString Text;
#if WITH_MASSENTITY_DEBUG
	const FMassEntityManager* EntityManager = GetEntityManager(World, TEXT("GetEntityFragmentText"));
	if (EntityManager == nullptr || !IsBuiltEntityOrRaise(*EntityManager, Entity, TEXT("GetEntityFragmentText")))
	{
		return Text;
	}
	if (FragmentType == nullptr || !(FragmentType->IsChildOf(FMassFragment::StaticStruct()) || FragmentType->IsChildOf(FMassSharedFragment::StaticStruct())
		|| FragmentType->IsChildOf(FMassConstSharedFragment::StaticStruct())))
	{
		RaiseScriptError(FString::Printf(TEXT("GetEntityFragmentText: needs a fragment, shared fragment or const shared fragment struct; got %s"),
			*GetPathNameSafe(FragmentType)));
		return Text;
	}

	TSharedPtr<FStructOnScope> Data = MakeShared<FStructOnScope>(FragmentType);
	bool bHasFragment = false;
	if (FragmentType->IsChildOf(FMassFragment::StaticStruct()))
	{
		bHasFragment = FMassDebugger::GetFragmentData(*EntityManager, FragmentType, Entity, Data);
	}
	else if (FragmentType->IsChildOf(FMassSharedFragment::StaticStruct()))
	{
		bHasFragment = FMassDebugger::GetSharedFragmentData(*EntityManager, FragmentType, Entity, Data);
	}
	else
	{
		bHasFragment = FMassDebugger::GetConstSharedFragmentData(*EntityManager, FragmentType, Entity, Data);
	}
	if (!bHasFragment || !Data.IsValid() || Data->GetStructMemory() == nullptr)
	{
		RaiseScriptError(FString::Printf(TEXT("GetEntityFragmentText: entity %s has no %s (GetEntityArchetype lists its fragments)"),
			*Entity.DebugGetDescription(), *FragmentType->GetName()));
		return Text;
	}
	// transient properties too, as mass.PrintEntityFragments shows them
	FragmentType->ExportText(Text, Data->GetStructMemory(), /*Defaults=*/nullptr, /*OwnerObject=*/nullptr, PPF_IncludeTransient, /*ExportRootScope=*/nullptr);
#else
	GetEntityManager(World, TEXT("GetEntityFragmentText"));
#endif // WITH_MASSENTITY_DEBUG
	return Text;
}
