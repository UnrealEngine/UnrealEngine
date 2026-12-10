// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassDebuggerEditorTestTypes.h"

#include "Mass/EntityFragments.h"
#include "MassEntitySubsystem.h"
#include "MassSimulationSubsystem.h"

UMassDebuggerEditorTestWriterProcessor::UMassDebuggerEditorTestWriterProcessor()
	: EntityQuery(*this)
{
#if WITH_EDITORONLY_DATA
	bCanShowUpInSettings = false;
#endif // WITH_EDITORONLY_DATA
	bAutoRegisterWithProcessingPhases = false;
	ExecutionFlags = int32(EProcessorExecutionFlags::All);
	ProcessingPhase = EMassProcessingPhase::PrePhysics;
}

void UMassDebuggerEditorTestWriterProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FMassDebuggerEditorTestFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddTagRequirement<FMassDebuggerEditorTestTag>(EMassFragmentPresence::All);
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::None, EMassFragmentPresence::None);
	EntityQuery.AddSparseRequirement<FMassDebuggerEditorTestSparseTag>(EMassFragmentPresence::None);
	EntityQuery.AddConstSharedRequirement<FMassDebuggerEditorTestConstSharedFragment>();
	EntityQuery.AddSubsystemRequirement<UMassSimulationSubsystem>(EMassFragmentAccess::ReadOnly);
	ProcessorRequirements.AddSubsystemRequirement<UMassEntitySubsystem>(EMassFragmentAccess::ReadWrite);
}

UMassDebuggerEditorTestReaderProcessor::UMassDebuggerEditorTestReaderProcessor()
	: EntityQuery(*this)
{
#if WITH_EDITORONLY_DATA
	bCanShowUpInSettings = false;
#endif // WITH_EDITORONLY_DATA
	bAutoRegisterWithProcessingPhases = false;
	ExecutionFlags = int32(EProcessorExecutionFlags::All);
	ProcessingPhase = EMassProcessingPhase::PrePhysics;
	ExecutionOrder.ExecuteAfter.Add(UMassDebuggerEditorTestWriterProcessor::StaticClass()->GetFName());
}

void UMassDebuggerEditorTestReaderProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FMassDebuggerEditorTestFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassDebuggerEditorTestSecondFragment>(EMassFragmentAccess::ReadWrite);
}

UMassDebuggerEditorTestLastProcessor::UMassDebuggerEditorTestLastProcessor()
	: EntityQuery(*this)
	, OverriddenQuery(*this)
{
#if WITH_EDITORONLY_DATA
	bCanShowUpInSettings = false;
#endif // WITH_EDITORONLY_DATA
	bAutoRegisterWithProcessingPhases = false;
	ExecutionFlags = int32(EProcessorExecutionFlags::All);
	ProcessingPhase = EMassProcessingPhase::PrePhysics;
	ExecutionOrder.ExecuteAfter.Add(UMassDebuggerEditorTestReaderProcessor::StaticClass()->GetFName());
}

namespace UE::MassDebuggerEditor::Test
{
	struct FRejectEveryArchetype
	{
		bool Match(const FMassArchetypeCompositionDescriptor&) const
		{
			return false;
		}
	};
} // namespace UE::MassDebuggerEditor::Test

void UMassDebuggerEditorTestLastProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FMassDebuggerEditorTestSecondFragment>(EMassFragmentAccess::ReadOnly);
	OverriddenQuery.AddRequirement<FMassDebuggerEditorTestSecondFragment>(EMassFragmentAccess::ReadOnly);
#if WITH_ARCHETYPE_MATCH_OVERRIDE
	OverriddenQuery.SetArchetypeMatchOverride(UE::MassDebuggerEditor::Test::FRejectEveryArchetype());
#endif // WITH_ARCHETYPE_MATCH_OVERRIDE
}

#if WITH_DEV_AUTOMATION_TESTS

#include "Editor.h"
#include "Engine/World.h"
#include "Framework/Docking/TabManager.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "MassActorSubsystem.h"
#include "MassAgentComponent.h"
#include "MassAssortedFragmentsTrait.h"
#include "MassEntityConfigAsset.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/UnrealType.h"
#include "Mass/Debugger.h"
#include "Mass/EntityManager.h"
#include "Mass/ProcessingTypes.h"
#include "Mass/Processor.h"
#include "MassDebuggerEditorSubsystem.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Tests/AutomationCommon.h"
#include "Widgets/Docking/SDockTab.h"

#if WITH_MASSENTITY_DEBUG

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassDebuggerEditorSubsystemTest, "System.Mass.Editor.DebuggerSubsystem",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMassDebuggerEditorSubsystemTest::RunTest(const FString& Parameters)
{
	UMassDebuggerEditorSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UMassDebuggerEditorSubsystem>() : nullptr;
	if (!TestNotNull(TEXT("Subsystem"), Subsystem))
	{
		return false;
	}
	for (const TCHAR* FunctionName : { TEXT("GetProcessingPhaseNames"), TEXT("GetPhaseProcessorOrder"), TEXT("GetArchetypes"),
		TEXT("GetArchetypeEntities"), TEXT("GetEntityArchetype"), TEXT("GetEntityFragmentText"), TEXT("GetProcessorQueries"),
		TEXT("GetProcessorSkipReasons"), TEXT("SelectEntity"), TEXT("ClearSelectedEntity"), TEXT("GetSelectedEntity"), TEXT("OpenDebuggerWindow"),
		TEXT("GetDebuggerWindowWorld"), TEXT("GetSavedQueries"), TEXT("GetSavedQuery"), TEXT("SaveQuery"), TEXT("RemoveSavedQuery"), TEXT("GetQueryEntities") })
	{
		const UFunction* Function = UMassDebuggerEditorSubsystem::StaticClass()->FindFunctionByName(FunctionName);
		TestTrue(FString::Printf(TEXT("%s is Python only"), FunctionName),
			Function && Function->HasMetaData(TEXT("PythonCallable")) && !Function->HasAnyFunctionFlags(FUNC_BlueprintCallable));
	}
	TestTrue(TEXT("The result structs reach Python"), FMassPhaseProcessorInfo::StaticStruct()->HasMetaData(TEXT("PythonType"))
		&& FMassArchetypeInfo::StaticStruct()->HasMetaData(TEXT("PythonType")) && FMassProcessorQueryInfo::StaticStruct()->HasMetaData(TEXT("PythonType")));
	for (const UScriptStruct* ResultStruct : { FMassPhaseProcessorInfo::StaticStruct(), FMassArchetypeInfo::StaticStruct(), FMassProcessorQueryInfo::StaticStruct() })
	{
		for (TFieldIterator<FProperty> It(ResultStruct); It; ++It)
		{
			TestTrue(FString::Printf(TEXT("%s.%s is a read-only Python attribute, not an editor or Blueprint property"), *ResultStruct->GetName(), *It->GetName()),
				It->HasMetaData(TEXT("PythonReadOnly")) && !It->HasAnyPropertyFlags(CPF_Edit | CPF_BlueprintVisible));
		}
	}
	for (const UScriptStruct* QueryStruct : { FMassDebuggerQuery::StaticStruct(), FMassDebuggerQueryRequirement::StaticStruct() })
	{
		TestTrue(FString::Printf(TEXT("%s reaches Python"), *QueryStruct->GetName()), QueryStruct->HasMetaData(TEXT("PythonType")));
		for (TFieldIterator<FProperty> It(QueryStruct); It; ++It)
		{
			TestTrue(FString::Printf(TEXT("%s.%s is a writable Python attribute, not an editor or Blueprint property"), *QueryStruct->GetName(), *It->GetName()),
				It->HasMetaData(TEXT("PythonReadWrite")) && !It->HasAnyPropertyFlags(CPF_Edit | CPF_BlueprintVisible));
		}
	}

	// Whether the Mass Debugger window is open before the test world registers with the debugger: a window someone already uses is left
	// alone, so the window checks run only when the test opens the window itself, as in automation runs. The project's saved queries
	// file is kept beside it and moved back at the end.
	const FName DebuggerTabName(TEXT("MassDebugger"));
	const bool bTestOwnsDebuggerWindow = !FGlobalTabmanager::Get()->FindExistingLiveTab(DebuggerTabName).IsValid();
	if (!bTestOwnsDebuggerWindow)
	{
		AddInfo(TEXT("The Mass Debugger window is open, so the window checks are skipped to leave it as it is; close it to run them."));
	}
	const FString QueriesPath = FPaths::ProjectSavedDir() / TEXT("MassDebugger") / TEXT("Queries.json");
	const FString QueriesBackupPath = QueriesPath + TEXT(".PATT_TestBackup");
	// a backup left by an interrupted run is the project's file
	if (IFileManager::Get().FileExists(*QueriesBackupPath)
		&& !TestTrue(TEXT("An earlier run's backup of the saved queries is moved back"), IFileManager::Get().Move(*QueriesPath, *QueriesBackupPath, /*Replace=*/true, /*EvenIfReadOnly=*/true)))
	{
		return false;
	}
	const bool bHadQueriesFile = IFileManager::Get().FileExists(*QueriesPath);
	if (bHadQueriesFile && !TestEqual(TEXT("The project's saved queries are kept aside"), IFileManager::Get().Copy(*QueriesBackupPath, *QueriesPath), static_cast<uint32>(COPY_OK)))
	{
		// a partial copy would be taken for the project's file by the next run
		IFileManager::Get().Delete(*QueriesBackupPath, /*RequireExists=*/false, /*EvenReadOnly=*/true);
		return false;
	}

	// A game world runs the Mass simulation once play begins
	FTestWorldWrapper GameWorld;
	if (!GameWorld.CreateTestWorld(EWorldType::Game) || !GameWorld.BeginPlayInTestWorld())
	{
		GameWorld.ForwardErrorMessages(this);
		return false;
	}
	UWorld* World = GameWorld.GetTestWorld();
	UMassEntitySubsystem* EntitySubsystem = World->GetSubsystem<UMassEntitySubsystem>();
	if (!TestNotNull(TEXT("The game world has Mass entities"), EntitySubsystem))
	{
		return false;
	}
	FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();

	// Names no project defines
	const FName ArchetypeName(*(TEXT("PATT_TestArchetype_") + FGuid::NewGuid().ToString()));
	const FName EmptyArchetypeName(*(TEXT("PATT_TestEmptyArchetype_") + FGuid::NewGuid().ToString()));
	UScriptStruct* FragmentType = FMassDebuggerEditorTestFragment::StaticStruct();
	UScriptStruct* TagType = FMassDebuggerEditorTestTag::StaticStruct();
	UScriptStruct* SharedType = FMassDebuggerEditorTestSharedFragment::StaticStruct();
	UScriptStruct* ConstSharedType = FMassDebuggerEditorTestConstSharedFragment::StaticStruct();
	UScriptStruct* SparseType = FMassDebuggerEditorTestSparseFragment::StaticStruct();

	const FMassArchetypeHandle Archetype = EntityManager.CreateArchetype({ FragmentType, FMassDebuggerEditorTestSecondFragment::StaticStruct(), TagType }, FMassArchetypeCreationParams(ArchetypeName));
	EntityManager.CreateArchetype({ FragmentType }, FMassArchetypeCreationParams(EmptyArchetypeName));
	TArray<FMassEntityHandle> Entities = { EntityManager.CreateEntity(Archetype), EntityManager.CreateEntity(Archetype) };
	FMassDebuggerEditorTestSharedFragment Shared;
	Shared.SharedValue = 11;
	FMassDebuggerEditorTestConstSharedFragment ConstShared;
	ConstShared.ConstSharedValue = 12;
	for (const FMassEntityHandle Entity : Entities)
	{
		EntityManager.AddSharedFragmentToEntity(Entity, EntityManager.GetOrCreateSharedFragment(Shared));
		EntityManager.AddConstSharedFragmentToEntity(Entity, EntityManager.GetOrCreateConstSharedFragment(ConstShared));
	}
	const FMassEntityHandle ChangedEntity = Entities[0];
	EntityManager.GetFragmentDataChecked<FMassDebuggerEditorTestFragment>(ChangedEntity).Value = 5;
	EntityManager.GetFragmentDataChecked<FMassDebuggerEditorTestFragment>(ChangedEntity).TransientValue = 7;
	// a sparse element doesn't change the entity's archetype
	EntityManager.AddSparseElementToEntity(ChangedEntity, SparseType).Get<FMassDebuggerEditorTestSparseFragment>().SparseValue = 13;
	const FMassEntityHandle PlainEntity = Entities[1];

	// Processors with known queries; registration takes effect at the next phase boundary
	UMassSimulationSubsystem* Simulation = World->GetSubsystem<UMassSimulationSubsystem>();
	UMassDebuggerEditorTestWriterProcessor* Writer = NewObject<UMassDebuggerEditorTestWriterProcessor>(Simulation);
	UMassDebuggerEditorTestReaderProcessor* Reader = NewObject<UMassDebuggerEditorTestReaderProcessor>(Simulation);
	UMassDebuggerEditorTestLastProcessor* Last = NewObject<UMassDebuggerEditorTestLastProcessor>(Simulation);
	for (UMassProcessor* Processor : TArray<UMassProcessor*>{ Writer, Reader, Last })
	{
		Processor->CallInitialize(Simulation, EntityManager.AsShared());
		Simulation->RegisterDynamicProcessor(*Processor);
	}
	GameWorld.TickTestWorld();
	GameWorld.TickTestWorld();

	// An archetype with no name gets an identifier GetArchetypeEntities can take
	const FMassArchetypeHandle UnnamedArchetype = EntityManager.CreateArchetype({ FTransformFragment::StaticStruct(), TagType });
	const FMassEntityHandle UnnamedEntity = EntityManager.CreateEntity(UnnamedArchetype);

	// Processing phases
	const TArray<FName> PhaseNames = Subsystem->GetProcessingPhaseNames(World);
	TestTrue(TEXT("The canonical phases are listed"), PhaseNames.Contains(TEXT("PrePhysics")) && PhaseNames.Contains(TEXT("FrameEnd")));
	for (const FName PhaseName : PhaseNames)
	{
		for (const FMassPhaseProcessorInfo& Processor : Subsystem->GetPhaseProcessorOrder(World, PhaseName))
		{
			TestTrue(FString::Printf(TEXT("%s lists processors, not groups"), *PhaseName.ToString()),
				Processor.ProcessorClass && !Processor.ProcessorClass->IsChildOf(UMassCompositeProcessor::StaticClass()) && !Processor.ProcessorName.IsEmpty());
		}
	}

	// The processors' dependencies and declared systems
	const TArray<FMassPhaseProcessorInfo> PrePhysicsOrder = Subsystem->GetPhaseProcessorOrder(World, TEXT("PrePhysics"));
	const FMassPhaseProcessorInfo* WriterInfo = PrePhysicsOrder.FindByPredicate([Writer](const FMassPhaseProcessorInfo& Info) { return Info.ProcessorName == Writer->GetProcessorName(); });
	const FMassPhaseProcessorInfo* ReaderInfo = PrePhysicsOrder.FindByPredicate([Reader](const FMassPhaseProcessorInfo& Info) { return Info.ProcessorName == Reader->GetProcessorName(); });
	if (TestNotNull(TEXT("The writer runs in PrePhysics"), WriterInfo) && TestNotNull(TEXT("The reader runs in PrePhysics"), ReaderInfo))
	{
#if MASS_DO_PARALLEL
		TestTrue(TEXT("The reader waits for the writer"), ReaderInfo->Dependencies.Contains(Writer->GetProcessorName()));
#endif // MASS_DO_PARALLEL
		TestFalse(TEXT("The writer does not wait for the reader"), WriterInfo->Dependencies.Contains(Reader->GetProcessorName()));
		TestTrue(TEXT("Processor-declared written systems, by subsystem class name"), WriterInfo->WriteSystems.Contains(UMassEntitySubsystem::StaticClass()->GetFName()));
		TestEqual(TEXT("No processor-declared read systems"), WriterInfo->ReadSystems.Num(), 0);
	}

	// Processor queries
	const TArray<FMassProcessorQueryInfo> WriterQueries = Subsystem->GetProcessorQueries(World, TEXT("PrePhysics"), Writer->GetProcessorName());
	if (TestEqual(TEXT("The writer has one query"), WriterQueries.Num(), 1))
	{
		const FMassProcessorQueryInfo& Query = WriterQueries[0];
		TestTrue(TEXT("Written fragment"), Query.WriteElements.Contains(FragmentType) && !Query.ReadElements.Contains(FragmentType));
		TestTrue(TEXT("Read const shared fragment"), Query.ReadElements.Contains(ConstSharedType));
		TestTrue(TEXT("A fragment the query excludes is neither read nor written"),
			!Query.ReadElements.Contains(FTransformFragment::StaticStruct()) && !Query.WriteElements.Contains(FTransformFragment::StaticStruct()));
		TestTrue(TEXT("Required tag"), Query.AllTags.Contains(TagType) && Query.AnyTags.IsEmpty() && Query.NoneTags.IsEmpty());
		TestTrue(TEXT("Excluded sparse tag"), Query.AllSparseElements.IsEmpty() && Query.AnySparseElements.IsEmpty()
			&& Query.NoneSparseElements.Num() == 1 && Query.NoneSparseElements.Contains(FMassDebuggerEditorTestSparseTag::StaticStruct()));
		TestTrue(TEXT("Query-read systems, by subsystem class name"), Query.ReadSystems.Contains(UMassSimulationSubsystem::StaticClass()->GetFName()));
		TestTrue(TEXT("Matching archetypes"), Query.MatchingArchetypes.Contains(ArchetypeName));
		TestEqual(TEXT("Matching entities"), Query.MatchingEntityCount, 2);
	}
	const TArray<FMassProcessorQueryInfo> ReaderQueries = Subsystem->GetProcessorQueries(World, TEXT("PrePhysics"), Reader->GetProcessorName());
	TestTrue(TEXT("Read fragment"), ReaderQueries.Num() == 1 && ReaderQueries[0].ReadElements.Contains(FragmentType) && !ReaderQueries[0].WriteElements.Contains(FragmentType));
	TestFalse(TEXT("The last processor waits for the writer only through the reader"), Subsystem->GetPhaseProcessorOrder(World, TEXT("PrePhysics")).ContainsByPredicate(
		[Last, Writer](const FMassPhaseProcessorInfo& Info) { return Info.ProcessorName == Last->GetProcessorName() && Info.Dependencies.Contains(Writer->GetProcessorName()); }));

	// Why a processor skips an entity
	const TArray<FString> SkipReasons = Subsystem->GetProcessorSkipReasons(World, TEXT("PrePhysics"), Writer->GetProcessorName(), UnnamedEntity);
	TestTrue(TEXT("An entity without the fragment is skipped, and the reason names the query and the fragment"),
		SkipReasons.Num() == 1 && SkipReasons[0].StartsWith(TEXT("Query 0:")) && SkipReasons[0].Contains(FragmentType->GetName()));
	TestEqual(TEXT("An entity every query matches has no skip reason"), Subsystem->GetProcessorSkipReasons(World, TEXT("PrePhysics"), Writer->GetProcessorName(), ChangedEntity).Num(), 0);

#if WITH_ARCHETYPE_MATCH_OVERRIDE
	const TArray<FString> OverrideReasons = Subsystem->GetProcessorSkipReasons(World, TEXT("PrePhysics"), Last->GetProcessorName(), ChangedEntity);
	TestTrue(TEXT("A query whose archetype match override rejects the entity says so"),
		OverrideReasons.Num() == 1 && OverrideReasons[0].StartsWith(TEXT("Query 1:")) && OverrideReasons[0].Contains(TEXT("match override")));
	const TArray<FString> BothReasons = Subsystem->GetProcessorSkipReasons(World, TEXT("PrePhysics"), Last->GetProcessorName(), UnnamedEntity);
	TestTrue(TEXT("A match override that rejects the entity is the reason, even when the query's requirements fail too"),
		BothReasons.Num() == 2 && BothReasons[0].StartsWith(TEXT("Query 0:")) && BothReasons[0].Contains(FMassDebuggerEditorTestSecondFragment::StaticStruct()->GetName())
		&& BothReasons[1].StartsWith(TEXT("Query 1:")) && BothReasons[1].Contains(TEXT("match override")));
#endif // WITH_ARCHETYPE_MATCH_OVERRIDE

	// A processor that does not run passes on what it waits for; single-threaded Mass links no dependencies
#if MASS_DO_PARALLEL
	const auto FindLast = [Last](const TArray<FMassPhaseProcessorInfo>& Order) { return Order.FindByPredicate([Last](const FMassPhaseProcessorInfo& Info) { return Info.ProcessorName == Last->GetProcessorName(); }); };
	const TArray<FMassPhaseProcessorInfo> OrderWithReader = Subsystem->GetPhaseProcessorOrder(World, TEXT("PrePhysics"));
	const FMassPhaseProcessorInfo* LastInfo = FindLast(OrderWithReader);
	TestTrue(TEXT("The last processor waits for the reader"), LastInfo && LastInfo->Dependencies.Contains(Reader->GetProcessorName()));
	Reader->MakeInactive();
	const TArray<FMassPhaseProcessorInfo> OrderWithoutReader = Subsystem->GetPhaseProcessorOrder(World, TEXT("PrePhysics"));
	LastInfo = FindLast(OrderWithoutReader);
	TestTrue(TEXT("With the reader inactive, the last processor waits for the writer instead"), LastInfo
		&& LastInfo->Dependencies.Contains(Writer->GetProcessorName()) && !LastInfo->Dependencies.Contains(Reader->GetProcessorName()));
#else
	Reader->MakeInactive();
#endif // MASS_DO_PARALLEL

	// The selected entity; selecting sets a debugged entity range shared by every world, restored at the end
	int32 SavedDebugEntityBegin = INDEX_NONE;
	int32 SavedDebugEntityEnd = INDEX_NONE;
	UE::Mass::Debug::GetDebugEntitiesRange(SavedDebugEntityBegin, SavedDebugEntityEnd);
	Subsystem->SelectEntity(World, PlainEntity);
	TestEqual(TEXT("The selected entity"), Subsystem->GetSelectedEntity(World), PlainEntity);

	// An inactive processor is skipped by phase execution, so it is not listed
	const UE::Mass::FPhaseCoordinator& Coordinator = World->GetSubsystem<UMassSimulationSubsystem>()->GetPhaseManager().GetPhaseCoordinator();
	bool bMadeInactive = false;
	for (const FName PhaseName : PhaseNames)
	{
		const UMassCompositeProcessor* PhaseProcessor = Coordinator.GetPhaseProcessor(Coordinator.FindPhaseByName(PhaseName));
		UMassProcessor* const* Found = PhaseProcessor ? PhaseProcessor->GetChildProcessorsView().FindByPredicate([](const UMassProcessor* Child)
		{
			return Child && Child->IsActive() && !Child->IsA<UMassCompositeProcessor>();
		}) : nullptr;
		UMassProcessor* FirstProcessor = Found ? *Found : nullptr;
		if (FirstProcessor)
		{
			const int32 CountBefore = Subsystem->GetPhaseProcessorOrder(World, PhaseName).Num();
			FirstProcessor->MakeInactive();
			TestEqual(TEXT("An inactive processor is left out"), Subsystem->GetPhaseProcessorOrder(World, PhaseName).Num(), CountBefore - 1);
			bMadeInactive = true;
			break;
		}
	}
	TestTrue(TEXT("A phase runs a processor the test can make inactive"), bMadeInactive);

	// Archetypes
	const TArray<FMassArchetypeInfo> Archetypes = Subsystem->GetArchetypes(World, /*bIncludeEmpty=*/false);
	const FMassArchetypeInfo* Info = Archetypes.FindByPredicate([ArchetypeName](const FMassArchetypeInfo& Candidate)
	{
		return Candidate.Names.Contains(ArchetypeName);
	});
	if (TestNotNull(TEXT("The entities' archetype is listed"), Info))
	{
		TestEqual(TEXT("Entity count"), Info->EntityCount, 2);
		TestTrue(TEXT("Chunks"), Info->ChunkCount >= 1 && Info->EntitiesPerChunk > 0);
		TestTrue(TEXT("Memory"), Info->AllocatedBytes > 0 && Info->BytesPerEntity > 0);
		TestTrue(TEXT("Fragments"), Info->Fragments.Contains(FragmentType));
		TestTrue(TEXT("Tags"), Info->Tags.Contains(TagType));
		TestTrue(TEXT("Shared fragments"), Info->SharedFragments.Contains(SharedType));
		TestTrue(TEXT("Const shared fragments"), Info->ConstSharedFragments.Contains(ConstSharedType));
		TestTrue(TEXT("Sparse elements some entity carries"), Info->SparseElements.Contains(SparseType));
	}
	const auto HasName = [](const TArray<FMassArchetypeInfo>& List, const FName Name)
	{
		return List.ContainsByPredicate([Name](const FMassArchetypeInfo& Candidate) { return Candidate.Names.Contains(Name); });
	};
	TestFalse(TEXT("An empty archetype is left out"), HasName(Archetypes, EmptyArchetypeName));
	TestFalse(TEXT("None is not listed as a name"), HasName(Archetypes, NAME_None));
	const TArray<FName> UnnamedNames = Subsystem->GetEntityArchetype(World, UnnamedEntity).Names;
	if (TestEqual(TEXT("An unnamed archetype has one name"), UnnamedNames.Num(), 1))
	{
		TestTrue(TEXT("An unnamed archetype is listed by its identifier"), UnnamedNames[0].ToString().StartsWith(TEXT("0x")));
		TestTrue(TEXT("The identifier finds the archetype's entities"), Subsystem->GetArchetypeEntities(World, UnnamedNames[0]).Contains(UnnamedEntity));
	}
	TestTrue(TEXT("An empty archetype is listed on request"), HasName(Subsystem->GetArchetypes(World, /*bIncludeEmpty=*/true), EmptyArchetypeName));

	// Entities
	TArray<FMassEntityHandle> Found = Subsystem->GetArchetypeEntities(World, ArchetypeName);
	Found.Sort();
	Entities.Sort();
	TestEqual(TEXT("The archetype's entities"), Found, Entities);
	TestTrue(TEXT("An entity's archetype"), Subsystem->GetEntityArchetype(World, Entities[0]).Names.Contains(ArchetypeName));
	TestTrue(TEXT("Fragment values"), Subsystem->GetEntityFragmentText(World, ChangedEntity, FragmentType).Contains(TEXT("Value=5")));
	TestTrue(TEXT("Transient fragment values, as mass.PrintEntityFragments shows them"),
		Subsystem->GetEntityFragmentText(World, ChangedEntity, FragmentType).Contains(TEXT("TransientValue=7")));
	TestTrue(TEXT("Sparse fragment values"), Subsystem->GetEntityFragmentText(World, ChangedEntity, SparseType).Contains(TEXT("SparseValue=13")));
	TestTrue(TEXT("The entity's own sparse elements"), Subsystem->GetEntityArchetype(World, ChangedEntity).SparseElements.Contains(SparseType));
	TestFalse(TEXT("Another entity's sparse elements are its own"), Subsystem->GetEntityArchetype(World, PlainEntity).SparseElements.Contains(SparseType));
	TestTrue(TEXT("Shared fragment values"), Subsystem->GetEntityFragmentText(World, Entities[0], SharedType).Contains(TEXT("SharedValue=11")));
	TestTrue(TEXT("Const shared fragment values"), Subsystem->GetEntityFragmentText(World, Entities[0], ConstSharedType).Contains(TEXT("ConstSharedValue=12")));

	// The Mass Debugger window, closed again at the end
	if (bTestOwnsDebuggerWindow)
	{
		TestNull(TEXT("A closed window shows no world"), Subsystem->GetDebuggerWindowWorld());
		Subsystem->OpenDebuggerWindow(World);
		TestTrue(TEXT("The window opens"), FGlobalTabmanager::Get()->FindExistingLiveTab(DebuggerTabName).IsValid());
		TestTrue(TEXT("The window shows the world"), Subsystem->GetDebuggerWindowWorld() == World);
	}

	// The Query Editor's saved queries
	IFileManager::Get().Delete(*QueriesPath, /*RequireExists=*/false, /*EvenReadOnly=*/true);
	TestEqual(TEXT("No saved queries file, no saved queries"), Subsystem->GetSavedQueries().Num(), 0);

	const auto MakeRequirement = [](UScriptStruct* Type, const FName Access, const FName Presence)
	{
		FMassDebuggerQueryRequirement Requirement;
		Requirement.StructType = Type;
		Requirement.Access = Access;
		Requirement.Presence = Presence;
		return Requirement;
	};
	const FString QueryName = TEXT("PATT_TestQuery_") + FGuid::NewGuid().ToString();
	FMassDebuggerQuery Query;
	Query.Name = QueryName;
	Query.Fragments = { MakeRequirement(FragmentType, TEXT("ReadWrite"), TEXT("All")), MakeRequirement(FTransformFragment::StaticStruct(), TEXT("None"), TEXT("None")) };
	Query.Tags = { MakeRequirement(TagType, TEXT("ReadOnly"), TEXT("All")) };
	Subsystem->SaveQuery(Query);
	const FMassDebuggerQuery ReadBack = Subsystem->GetSavedQuery(QueryName.ToLower());
	TestTrue(TEXT("A saved query reads back, found by its name ignoring case"), ReadBack.Name == QueryName
		&& ReadBack.Fragments.Num() == 2 && ReadBack.Tags.Num() == 1
		&& ReadBack.Fragments[0].StructType == FragmentType && ReadBack.Fragments[0].Access == TEXT("ReadWrite") && ReadBack.Fragments[0].Presence == TEXT("All")
		&& ReadBack.Fragments[1].StructType == FTransformFragment::StaticStruct() && ReadBack.Fragments[1].Access == TEXT("None") && ReadBack.Fragments[1].Presence == TEXT("None")
		&& ReadBack.Tags[0].StructType == TagType && ReadBack.Tags[0].Presence == TEXT("All"));
	TArray<FMassEntityHandle> QueryMatches = Subsystem->GetQueryEntities(World, ReadBack);
	QueryMatches.Sort();
	TestEqual(TEXT("The entities the saved query matches"), QueryMatches, Entities);
	FMassDebuggerQuery SparseQuery;
	SparseQuery.Fragments = { MakeRequirement(FragmentType, TEXT("ReadOnly"), TEXT("All")), MakeRequirement(SparseType, TEXT("ReadOnly"), TEXT("All")) };
	TestEqual(TEXT("A required sparse fragment keeps only the entities that carry it"), Subsystem->GetQueryEntities(World, SparseQuery), TArray<FMassEntityHandle>{ ChangedEntity });
	SparseQuery.Fragments[1].Presence = TEXT("None");
	TestEqual(TEXT("An excluded sparse fragment drops the entities that carry it"), Subsystem->GetQueryEntities(World, SparseQuery), TArray<FMassEntityHandle>{ PlainEntity });
	const auto CountNamed = [](const TArray<FMassDebuggerQuery>& Queries, const FString& Name)
	{
		return Queries.FilterByPredicate([&Name](const FMassDebuggerQuery& Candidate) { return Candidate.Name == Name; }).Num();
	};

	Query.Name = TEXT(" ") + QueryName.ToUpper() + TEXT(" ");
	Query.Fragments = { MakeRequirement(FragmentType, TEXT("ReadOnly"), TEXT("Optional")) };
	Subsystem->SaveQuery(Query);
	const TArray<FMassDebuggerQuery> AfterReplace = Subsystem->GetSavedQueries();
	const FMassDebuggerQuery* Replaced = AfterReplace.FindByPredicate([&QueryName](const FMassDebuggerQuery& Candidate) { return Candidate.Name == QueryName; });
	TestTrue(TEXT("Saving under the same name, ignoring case and surrounding spaces, replaces the query"), CountNamed(AfterReplace, QueryName) == 1
		&& Replaced && Replaced->Fragments.Num() == 1 && Replaced->Fragments[0].Presence == TEXT("Optional"));
	Subsystem->RemoveSavedQuery(QueryName);
	TestEqual(TEXT("A removed query is no longer saved"), CountNamed(Subsystem->GetSavedQueries(), QueryName), 0);

	// Refusals
	AddExpectedErrorPlain(TEXT(": needs a world"), EAutomationExpectedErrorFlags::Contains, 13);
	AddExpectedErrorPlain(TEXT("runs no Mass simulation"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedErrorPlain(TEXT("has no Mass entities"), EAutomationExpectedErrorFlags::Contains, 4);
	AddExpectedErrorPlain(TEXT("the Mass Debugger does not list"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedErrorPlain(TEXT("cannot read the saved queries"), EAutomationExpectedErrorFlags::Contains, 3);
	AddExpectedErrorPlain(TEXT("the query needs a name"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedErrorPlain(TEXT("Fragments needs a fragment struct"), EAutomationExpectedErrorFlags::Contains, 3);
	AddExpectedErrorPlain(TEXT("Tags needs a tag struct"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedErrorPlain(TEXT("has access 'Write'"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedErrorPlain(TEXT("has presence 'Some'"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedErrorPlain(TEXT("no saved query is named 'PATT_NoSuchQuery'"), EAutomationExpectedErrorFlags::Contains, 2);
	AddExpectedErrorPlain(TEXT("runs no Mass phase 'PATT_NoSuchPhase'"), EAutomationExpectedErrorFlags::Contains, 3);
	AddExpectedErrorPlain(TEXT("runs no processor 'PATT_NoSuchProcessor'"), EAutomationExpectedErrorFlags::Contains, 2);
	AddExpectedErrorPlain(TEXT("the Mass debugger does not track"), EAutomationExpectedErrorFlags::Contains, 3);
	AddExpectedErrorPlain(TEXT("runs no Mass phase 'None'"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedErrorPlain(TEXT("has no archetype named 'PATT_NoSuchArchetype'"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedErrorPlain(TEXT("is not an entity of this world"), EAutomationExpectedErrorFlags::Contains, 4);
	AddExpectedErrorPlain(TEXT("needs a fragment, shared fragment or const shared fragment struct"), EAutomationExpectedErrorFlags::Contains, 3);
	AddExpectedErrorPlain(TEXT("has no TransformFragment"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedErrorPlain(TEXT("has no MassDebuggerEditorTestSparseFragment"), EAutomationExpectedErrorFlags::Contains, 1);

	TestEqual(TEXT("No world, no phases"), Subsystem->GetProcessingPhaseNames(nullptr).Num(), 0);
	Subsystem->GetPhaseProcessorOrder(nullptr, TEXT("PrePhysics"));
	Subsystem->GetArchetypes(nullptr, true);
	Subsystem->GetArchetypeEntities(nullptr, ArchetypeName);
	Subsystem->GetEntityArchetype(nullptr, Entities[0]);
	Subsystem->GetEntityFragmentText(nullptr, Entities[0], FragmentType);
	Subsystem->GetProcessorQueries(nullptr, TEXT("PrePhysics"), Writer->GetProcessorName());
	Subsystem->GetProcessorSkipReasons(nullptr, TEXT("PrePhysics"), Writer->GetProcessorName(), Entities[0]);
	Subsystem->SelectEntity(nullptr, Entities[0]);
	TestFalse(TEXT("No world, no selected entity"), Subsystem->GetSelectedEntity(nullptr).IsSet());
	Subsystem->OpenDebuggerWindow(nullptr);
	TestEqual(TEXT("No world, no query entities"), Subsystem->GetQueryEntities(nullptr, ReadBack).Num(), 0);

	FMassDebuggerQuery BadQuery;
	Subsystem->SaveQuery(BadQuery);
	BadQuery.Name = TEXT("PATT_TestBadQuery_") + FGuid::NewGuid().ToString();
	BadQuery.Fragments = { MakeRequirement(TagType, TEXT("ReadOnly"), TEXT("All")) };
	Subsystem->SaveQuery(BadQuery);
	TestEqual(TEXT("A query with a tag among its fragments matches nothing"), Subsystem->GetQueryEntities(World, BadQuery).Num(), 0);
	BadQuery.Fragments = { MakeRequirement(nullptr, TEXT("ReadOnly"), TEXT("All")) };
	Subsystem->SaveQuery(BadQuery);
	BadQuery.Fragments.Reset();
	BadQuery.Tags = { MakeRequirement(FragmentType, TEXT("ReadOnly"), TEXT("All")) };
	Subsystem->SaveQuery(BadQuery);
	BadQuery.Tags.Reset();
	BadQuery.Fragments = { MakeRequirement(FragmentType, TEXT("Write"), TEXT("All")) };
	Subsystem->SaveQuery(BadQuery);
	BadQuery.Fragments = { MakeRequirement(FragmentType, TEXT("ReadOnly"), TEXT("Some")) };
	Subsystem->SaveQuery(BadQuery);
	TestEqual(TEXT("Refused queries are not saved"), CountNamed(Subsystem->GetSavedQueries(), BadQuery.Name), 0);
	BadQuery.Fragments = { MakeRequirement(FragmentType, TEXT("ReadOnly"), TEXT("All")), MakeRequirement(FragmentType, TEXT("ReadWrite"), TEXT("None")) };
	Subsystem->SaveQuery(BadQuery);
	const FMassDebuggerQuery Deduplicated = Subsystem->GetSavedQuery(BadQuery.Name);
	TestTrue(TEXT("A type required twice counts once, by its first requirement, as in the Query Editor"),
		Deduplicated.Fragments.Num() == 1 && Deduplicated.Fragments[0].Presence == TEXT("All"));
	TArray<FMassEntityHandle> DeduplicatedMatches = Subsystem->GetQueryEntities(World, BadQuery);
	DeduplicatedMatches.Sort();
	TestEqual(TEXT("A query with a repeated type matches by its first requirement"), DeduplicatedMatches, Entities);
	Subsystem->RemoveSavedQuery(BadQuery.Name);
	BadQuery.Name = TEXT("PATT_TestRepeatQuery_") + FGuid::NewGuid().ToString();
	BadQuery.Fragments.Add(MakeRequirement(FragmentType, TEXT("Write"), TEXT("Some")));
	Subsystem->SaveQuery(BadQuery);
	TestEqual(TEXT("A repeated type is skipped unread, as the Query Editor skips it"), CountNamed(Subsystem->GetSavedQueries(), BadQuery.Name), 1);
	Subsystem->RemoveSavedQuery(BadQuery.Name);
	Subsystem->GetSavedQuery(TEXT("PATT_NoSuchQuery"));
	Subsystem->RemoveSavedQuery(TEXT("PATT_NoSuchQuery"));
	// a file the Query Editor cannot read is refused, not overwritten
	const FString UnreadableFile = TEXT("not json");
	FFileHelper::SaveStringToFile(UnreadableFile, *QueriesPath);
	Subsystem->GetSavedQueries();
	Subsystem->SaveQuery(Query);
	FString FileAfterRefusal;
	FFileHelper::LoadFileToString(FileAfterRefusal, *QueriesPath);
	TestEqual(TEXT("An unreadable queries file is left as it was"), FileAfterRefusal, UnreadableFile);
	const FString ForeignFile = TEXT("{ \"Settings\": 1 }");
	FFileHelper::SaveStringToFile(ForeignFile, *QueriesPath);
	Subsystem->SaveQuery(Query);
	FFileHelper::LoadFileToString(FileAfterRefusal, *QueriesPath);
	TestEqual(TEXT("A Json file without the Queries array is left as it was"), FileAfterRefusal, ForeignFile);
	IFileManager::Get().Delete(*QueriesPath, /*RequireExists=*/false, /*EvenReadOnly=*/true);

	// an inactive world gets no Mass subsystems in any build, unlike an editor preview world on builds where the Mass core reaches it
	FTestWorldWrapper InactiveWorld;
	const bool bHasInactiveWorld = TestTrue(TEXT("An inactive world for the refusals"), InactiveWorld.CreateTestWorld(EWorldType::Inactive));
	if (bHasInactiveWorld)
	{
		Subsystem->GetProcessingPhaseNames(InactiveWorld.GetTestWorld());
		Subsystem->GetArchetypes(InactiveWorld.GetTestWorld(), true);
	}
	TestEqual(TEXT("An unknown phase has no processors"), Subsystem->GetPhaseProcessorOrder(World, TEXT("PATT_NoSuchPhase")).Num(), 0);
	Subsystem->GetPhaseProcessorOrder(World, NAME_None);
	TestEqual(TEXT("An unknown phase has no queries"), Subsystem->GetProcessorQueries(World, TEXT("PATT_NoSuchPhase"), Writer->GetProcessorName()).Num(), 0);
	Subsystem->GetProcessorSkipReasons(World, TEXT("PATT_NoSuchPhase"), Writer->GetProcessorName(), Entities[0]);
	TestEqual(TEXT("An unknown processor has no queries"), Subsystem->GetProcessorQueries(World, TEXT("PrePhysics"), TEXT("PATT_NoSuchProcessor")).Num(), 0);
	Subsystem->GetProcessorSkipReasons(World, TEXT("PrePhysics"), TEXT("PATT_NoSuchProcessor"), Entities[0]);
	TestEqual(TEXT("An unknown archetype has no entities"), Subsystem->GetArchetypeEntities(World, TEXT("PATT_NoSuchArchetype")).Num(), 0);
	const FMassEntityHandle UnknownEntity(INT32_MAX - 1, 1);
	TestEqual(TEXT("An unknown entity has no archetype"), Subsystem->GetEntityArchetype(World, UnknownEntity).Names.Num(), 0);
	Subsystem->GetEntityFragmentText(World, UnknownEntity, FragmentType);
	TestEqual(TEXT("An unknown entity has no skip reasons"), Subsystem->GetProcessorSkipReasons(World, TEXT("PrePhysics"), Writer->GetProcessorName(), UnknownEntity).Num(), 0);
	Subsystem->SelectEntity(World, UnknownEntity);
	TestEqual(TEXT("An unknown entity is not selected"), Subsystem->GetSelectedEntity(World), PlainEntity);
	Subsystem->ClearSelectedEntity(World);
	int32 DebugEntityBegin = INDEX_NONE;
	int32 DebugEntityEnd = INDEX_NONE;
	TestTrue(TEXT("Clearing clears the selection and the debugged entity range"),
		!Subsystem->GetSelectedEntity(World).IsSet() && !UE::Mass::Debug::GetDebugEntitiesRange(DebugEntityBegin, DebugEntityEnd));
	Subsystem->SelectEntity(World, UnnamedEntity);
	EntityManager.DestroyEntity(UnnamedEntity);
	TestFalse(TEXT("A destroyed entity is not reported as selected"), Subsystem->GetSelectedEntity(World).IsSet());
	Subsystem->ClearSelectedEntity(nullptr);
	if (bHasInactiveWorld)
	{
		Subsystem->GetSelectedEntity(InactiveWorld.GetTestWorld());
		Subsystem->OpenDebuggerWindow(InactiveWorld.GetTestWorld());
		Subsystem->GetQueryEntities(InactiveWorld.GetTestWorld(), ReadBack);
	}
	// a world whose entity manager the Mass debugger does not track
	FMassDebugger::UnregisterEntityManager(EntityManager);
	Subsystem->SelectEntity(World, PlainEntity);
	Subsystem->ClearSelectedEntity(World);
	Subsystem->GetSelectedEntity(World);
	Subsystem->OpenDebuggerWindow(World);
	if (bTestOwnsDebuggerWindow)
	{
		TestNull(TEXT("The window shows no world once the world's entity manager goes away"), Subsystem->GetDebuggerWindowWorld());
	}
	FMassDebugger::RegisterEntityManager(EntityManager);
	if (bTestOwnsDebuggerWindow)
	{
		Subsystem->OpenDebuggerWindow(World);
		TestTrue(TEXT("The window shows the world again once it is listed again"), Subsystem->GetDebuggerWindowWorld() == World);
	}
	Subsystem->GetEntityFragmentText(World, Entities[0], nullptr);
	Subsystem->GetEntityFragmentText(World, Entities[0], TagType);
	Subsystem->GetEntityFragmentText(World, Entities[0], TBaseStructure<FVector>::Get());
	TestTrue(TEXT("A fragment the entity lacks has no text"), Subsystem->GetEntityFragmentText(World, Entities[0], FTransformFragment::StaticStruct()).IsEmpty());
	TestTrue(TEXT("A sparse fragment the entity lacks has no text"), Subsystem->GetEntityFragmentText(World, PlainEntity, SparseType).IsEmpty());

	UE::Mass::Debug::SetDebugEntityRange(SavedDebugEntityBegin, SavedDebugEntityEnd);
	if (bHadQueriesFile)
	{
		TestTrue(TEXT("The project's saved queries are moved back"), IFileManager::Get().Move(*QueriesPath, *QueriesBackupPath, /*Replace=*/true, /*EvenIfReadOnly=*/true));
	}
	else
	{
		IFileManager::Get().Delete(*QueriesPath, /*RequireExists=*/false, /*EvenReadOnly=*/true);
	}
	if (bTestOwnsDebuggerWindow)
	{
		if (const TSharedPtr<SDockTab> DebuggerTab = FGlobalTabmanager::Get()->FindExistingLiveTab(DebuggerTabName))
		{
			DebuggerTab->RequestCloseTab();
		}
		TestNull(TEXT("The window shows no world once it is closed"), Subsystem->GetDebuggerWindowWorld());
	}
	Simulation->UnregisterDynamicProcessor(*Writer);
	Simulation->UnregisterDynamicProcessor(*Reader);
	Simulation->UnregisterDynamicProcessor(*Last);
	EntityManager.BatchDestroyEntities(Entities);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassDebuggerEditorSubsystemDebugLoggingTest, "System.Mass.Editor.DebugLoggingSwitches",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMassDebuggerEditorSubsystemDebugLoggingTest::RunTest(const FString& Parameters)
{
	UMassDebuggerEditorSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UMassDebuggerEditorSubsystem>() : nullptr;
	if (!TestNotNull(TEXT("Subsystem"), Subsystem))
	{
		return false;
	}
	for (const TCHAR* FunctionName : { TEXT("SetDebugEntityRange"), TEXT("ClearDebugEntityRange"), TEXT("GetDebugEntityRange"),
		TEXT("SetLogEverythingWhenRecording"), TEXT("GetLogEverythingWhenRecording") })
	{
		const UFunction* Function = UMassDebuggerEditorSubsystem::StaticClass()->FindFunctionByName(FunctionName);
		TestTrue(FString::Printf(TEXT("%s is Python only"), FunctionName),
			Function && Function->HasMetaData(TEXT("PythonCallable")) && !Function->HasAnyFunctionFlags(FUNC_BlueprintCallable));
	}

	// The debugged entity range is process-wide; the one set before the test is put back at the end
	int32 SavedDebugEntityBegin = INDEX_NONE;
	int32 SavedDebugEntityEnd = INDEX_NONE;
	UE::Mass::Debug::GetDebugEntitiesRange(SavedDebugEntityBegin, SavedDebugEntityEnd);
	int32 FirstIndex = INDEX_NONE;
	int32 LastIndex = INDEX_NONE;
	Subsystem->SetDebugEntityRange(3, 7);
	TestTrue(TEXT("A set range reads back"), Subsystem->GetDebugEntityRange(FirstIndex, LastIndex) && FirstIndex == 3 && LastIndex == 7);
	TestTrue(TEXT("The range marks the entities in it, and only those, for Mass debugging"), UE::Mass::Debug::IsDebuggingEntity(FMassEntityHandle(5, 1))
		&& UE::Mass::Debug::IsDebuggingEntity(FMassEntityHandle(7, 1)) && !UE::Mass::Debug::IsDebuggingEntity(FMassEntityHandle(8, 1)));
	Subsystem->SetDebugEntityRange(4, 4);
	TestTrue(TEXT("A range of one entity reads back"), Subsystem->GetDebugEntityRange(FirstIndex, LastIndex) && FirstIndex == 4 && LastIndex == 4);
	constexpr int32 MaxSize = UMassDebuggerEditorSubsystem::MaxDebugEntityRangeSize;
	Subsystem->SetDebugEntityRange(10, 10 + MaxSize - 1);
	TestTrue(TEXT("A range of the most indices allowed reads back"), Subsystem->GetDebugEntityRange(FirstIndex, LastIndex)
		&& FirstIndex == 10 && LastIndex == 10 + MaxSize - 1);
	Subsystem->SetDebugEntityRange(MAX_int32 - 11, MAX_int32 - 1);
	TestTrue(TEXT("A range ending just below MAX_int32 reads back"), Subsystem->GetDebugEntityRange(FirstIndex, LastIndex)
		&& FirstIndex == MAX_int32 - 11 && LastIndex == MAX_int32 - 1);
	Subsystem->SetDebugEntityRange(4, 4);
	AddExpectedErrorPlain(TEXT("SetDebugEntityRange: needs 0 <= FirstIndex <= LastIndex"), EAutomationExpectedErrorFlags::Contains, 2);
	AddExpectedErrorPlain(TEXT("SetDebugEntityRange: a range covers at most"), EAutomationExpectedErrorFlags::Contains, 2);
	AddExpectedErrorPlain(TEXT("SetDebugEntityRange: LastIndex must be below"), EAutomationExpectedErrorFlags::Contains, 2);
	Subsystem->SetDebugEntityRange(-1, 2);
	Subsystem->SetDebugEntityRange(6, 5);
	Subsystem->SetDebugEntityRange(10, 10 + MaxSize);
	Subsystem->SetDebugEntityRange(0, MAX_int32 - 1);
	// the Mass Gameplay Debugger's inclusive walk of a range ending at MAX_int32 would never end
	Subsystem->SetDebugEntityRange(MAX_int32 - 10, MAX_int32);
	Subsystem->SetDebugEntityRange(MAX_int32, MAX_int32);
	TestTrue(TEXT("A refused range leaves the range as it was"), Subsystem->GetDebugEntityRange(FirstIndex, LastIndex) && FirstIndex == 4 && LastIndex == 4);
	Subsystem->ClearDebugEntityRange();
	TestFalse(TEXT("A cleared range is not set"), Subsystem->GetDebugEntityRange(FirstIndex, LastIndex));
	TestFalse(TEXT("A cleared range marks no entity"), UE::Mass::Debug::HasDebugEntities());
	UE::Mass::Debug::SetDebugEntityRange(SavedDebugEntityBegin, SavedDebugEntityEnd);

	// Log everything when recording; its value before the test is put back at the end
	IConsoleVariable* LogEverything = IConsoleManager::Get().FindConsoleVariable(TEXT("ai.mass.debug.LogEverythingWhenRecording"));
	if (LogEverything == nullptr)
	{
		AddInfo(TEXT("ai.mass.debug.LogEverythingWhenRecording is not registered (MassAI not loaded); only the refusals are checked."));
		AddExpectedErrorPlain(TEXT("needs the MassAI plugin"), EAutomationExpectedErrorFlags::Contains, 2);
		Subsystem->SetLogEverythingWhenRecording(true);
		TestFalse(TEXT("Without the switch, log everything reads as off"), Subsystem->GetLogEverythingWhenRecording());
		return true;
	}
	const bool bSavedLogEverything = LogEverything->GetBool();
	const uint32 SavedSetBy = LogEverything->GetFlags() & ECVF_SetByMask;
	const bool bSavedSetByConsole = SavedSetBy == ECVF_SetByConsole;
	Subsystem->SetLogEverythingWhenRecording(true);
	TestTrue(TEXT("Turning log everything on sets the switch"), LogEverything->GetBool());
	TestTrue(TEXT("Log everything reads back on"), Subsystem->GetLogEverythingWhenRecording());
	Subsystem->SetLogEverythingWhenRecording(false);
	TestFalse(TEXT("Turning log everything off sets the switch"), LogEverything->GetBool());
	TestFalse(TEXT("Log everything reads back off"), Subsystem->GetLogEverythingWhenRecording());
	LogEverything->Set(true, ECVF_SetByConsole);
	Subsystem->SetLogEverythingWhenRecording(false);
	TestFalse(TEXT("A value typed at the console does not win over the call"), LogEverything->GetBool());
	if (bSavedSetByConsole)
	{
		LogEverything->Set(bSavedLogEverything, ECVF_SetByConsole);
	}
	else
	{
		// drops the console-level setting the test made, so the value and its priority come from the remaining history
		LogEverything->Unset(ECVF_SetByConsole);
		if (LogEverything->GetBool() != bSavedLogEverything)
		{
			// without console variable history, Unset cannot recover the old value
			LogEverything->Set(bSavedLogEverything, ECVF_SetByCode);
		}
	}
	TestTrue(TEXT("The switch's value and priority are put back"), LogEverything->GetBool() == bSavedLogEverything
		&& (bSavedSetByConsole ? (LogEverything->GetFlags() & ECVF_SetByMask) == SavedSetBy : (LogEverything->GetFlags() & ECVF_SetByMask) != ECVF_SetByConsole));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassDebuggerEditorSubsystemAgentComponentTest, "System.Mass.Editor.AgentComponentInfo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMassDebuggerEditorSubsystemAgentComponentTest::RunTest(const FString& Parameters)
{
	UMassDebuggerEditorSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UMassDebuggerEditorSubsystem>() : nullptr;
	if (!TestNotNull(TEXT("Subsystem"), Subsystem))
	{
		return false;
	}
	const UFunction* Function = UMassDebuggerEditorSubsystem::StaticClass()->FindFunctionByName(TEXT("GetAgentComponentInfo"));
	TestTrue(TEXT("GetAgentComponentInfo is Python only"),
		Function && Function->HasMetaData(TEXT("PythonCallable")) && !Function->HasAnyFunctionFlags(FUNC_BlueprintCallable));
	TestTrue(TEXT("FMassAgentComponentInfo reaches Python"), FMassAgentComponentInfo::StaticStruct()->HasMetaData(TEXT("PythonType")));
	for (TFieldIterator<FProperty> It(FMassAgentComponentInfo::StaticStruct()); It; ++It)
	{
		TestTrue(FString::Printf(TEXT("FMassAgentComponentInfo.%s is a read-only Python attribute, not an editor or Blueprint property"), *It->GetName()),
			It->HasMetaData(TEXT("PythonReadOnly")) && !It->HasAnyPropertyFlags(CPF_Edit | CPF_BlueprintVisible));
	}

	FTestWorldWrapper GameWorld;
	if (!GameWorld.CreateTestWorld(EWorldType::Game) || !GameWorld.BeginPlayInTestWorld())
	{
		GameWorld.ForwardErrorMessages(this);
		return false;
	}
	UWorld* World = GameWorld.GetTestWorld();
	UMassEntitySubsystem* EntitySubsystem = World->GetSubsystem<UMassEntitySubsystem>();
	if (!TestNotNull(TEXT("The game world has Mass entities"), EntitySubsystem))
	{
		return false;
	}
	FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();

	// An actor with a Mass agent component whose embedded entity config adds one fragment
	FArrayProperty* FragmentsProperty = FindFProperty<FArrayProperty>(UMassAssortedFragmentsTrait::StaticClass(), TEXT("Fragments"));
	if (!TestNotNull(TEXT("The assorted fragments trait lists its fragments"), FragmentsProperty))
	{
		return false;
	}
	const auto MakeAgentComponent = [World, FragmentsProperty]()
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UMassAgentComponent* Component = NewObject<UMassAgentComponent>(Actor);
		UMassAssortedFragmentsTrait* Trait = NewObject<UMassAssortedFragmentsTrait>(Component);
		FragmentsProperty->ContainerPtrToValuePtr<TArray<FInstancedStruct>>(Trait)->Add(FInstancedStruct::Make<FMassDebuggerEditorTestFragment>());
		FMassEntityConfig Config(*Component);
		Config.AddTrait(*Trait);
		Component->SetEntityConfig(Config);
		return Component;
	};

	// An agent creates its own entity on the next Mass frame
	UMassAgentComponent* Agent = MakeAgentComponent();
	FMassAgentComponentInfo Info = Subsystem->GetAgentComponentInfo(Agent);
	TestTrue(TEXT("An unregistered component has no entity and is no puppet"),
		Info.State == TEXT("None") && !Info.Entity.IsSet() && !Info.bHasEntity && !Info.bIsPuppet);
	Agent->RegisterComponent();
	Info = Subsystem->GetAgentComponentInfo(Agent);
	TestTrue(TEXT("A registered agent waits for its entity"), Info.State == TEXT("EntityPendingCreation") && !Info.bHasEntity && !Info.bIsPuppet);
	GameWorld.TickTestWorld();
	Info = Subsystem->GetAgentComponentInfo(Agent);
	TestTrue(TEXT("An agent has its entity after a Mass frame"), Info.State == TEXT("EntityCreated") && Info.bHasEntity && !Info.bIsPuppet
		&& Info.Entity == Agent->GetEntityHandle() && EntityManager.GetFragmentDataPtr<FMassDebuggerEditorTestFragment>(Info.Entity) != nullptr);

	// A puppet is handed an existing entity, as Mass representation does for an actor it spawns, and gets the config's fragments on it
	UMassAgentComponent* Puppet = MakeAgentComponent();
	Puppet->RegisterComponent();
	// a representation entity carries the actor fragment that ties it to its actor
	const FMassEntityHandle PuppetEntity = EntityManager.CreateEntity(EntityManager.CreateArchetype({ FTransformFragment::StaticStruct(), FMassActorFragment::StaticStruct() }));
	Puppet->SetPuppetHandle(PuppetEntity);
	Info = Subsystem->GetAgentComponentInfo(Puppet);
	TestTrue(TEXT("A puppet waits for its entity's fragments"), Info.State == TEXT("PuppetPendingInitialization") && Info.bIsPuppet
		&& Info.bHasEntity && Info.Entity == PuppetEntity);
	GameWorld.TickTestWorld();
	Info = Subsystem->GetAgentComponentInfo(Puppet);
	TestTrue(TEXT("A puppet is initialized after a Mass frame"), Info.State == TEXT("PuppetInitialized") && Info.bIsPuppet && Info.bHasEntity
		&& Info.Entity == PuppetEntity && EntityManager.GetFragmentDataPtr<FMassDebuggerEditorTestFragment>(PuppetEntity) != nullptr);

	// A destroyed entity is reported gone while the component still holds its handle
	const FMassEntityHandle AgentEntity = Agent->GetEntityHandle();
	EntityManager.DestroyEntity(AgentEntity);
	Info = Subsystem->GetAgentComponentInfo(Agent);
	TestTrue(TEXT("A destroyed entity is not reported as the component's entity"), Info.Entity == AgentEntity && !Info.bHasEntity);

	AddExpectedErrorPlain(TEXT("GetAgentComponentInfo: needs a Mass agent component"), EAutomationExpectedErrorFlags::Contains, 1);
	Info = Subsystem->GetAgentComponentInfo(nullptr);
	TestTrue(TEXT("No component, no state"), Info.State.IsNone() && !Info.Entity.IsSet());

	Puppet->GetOwner()->Destroy();
	EntityManager.DestroyEntity(PuppetEntity);
	return true;
}

#endif // WITH_MASSENTITY_DEBUG
#endif // WITH_DEV_AUTOMATION_TESTS
