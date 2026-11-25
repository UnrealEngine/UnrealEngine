// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassDebuggerEditorSubsystem.h"

#include "Engine/World.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "Mass/Debugger.h"
#include "Mass/EntityElementTypes.h"
#include "Mass/EntityManager.h"
#include "Mass/PhaseCoordinator.h"
#include "Mass/Processor.h"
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

	void AppendProcessors(const UMassCompositeProcessor& Group, const FName GroupName, TArray<FMassPhaseProcessorInfo>& OutProcessors)
	{
		for (const UMassProcessor* Processor : Group.GetChildProcessorsView())
		{
			// an inactive processor (e.g. a one-shot one that has run) is skipped by phase execution
			if (Processor == nullptr || !Processor->IsActive())
			{
				continue;
			}
			if (const UMassCompositeProcessor* ChildGroup = Cast<UMassCompositeProcessor>(Processor))
			{
				AppendProcessors(*ChildGroup, ChildGroup->GetGroupName(), OutProcessors);
				continue;
			}
			FMassPhaseProcessorInfo& Info = OutProcessors.AddDefaulted_GetRef();
			Info.ProcessorName = Processor->GetProcessorName();
			Info.ProcessorClass = Processor->GetClass();
			Info.GroupName = GroupName;
		}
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
	void ExportSortedStructs(const FMassElementBitSet& BitSet, TArray<TObjectPtr<UScriptStruct>>& OutStructs)
	{
		TArray<const UScriptStruct*> Structs;
		BitSet.ExportTypes(Structs);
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
		ExportSortedStructs(FMassDebugger::GetArchetypeComposition(Archetype).GetElementsBitSet(), Elements);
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
		ExportSortedStructs(FMassDebugger::GetArchetypeSparseElementsBitset(Archetype), Info.SparseElements);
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
	AppendProcessors(*PhaseProcessor, NAME_None, Processors);
	return Processors;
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
