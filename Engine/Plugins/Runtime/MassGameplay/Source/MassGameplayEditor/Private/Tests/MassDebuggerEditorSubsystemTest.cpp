// Copyright Epic Games, Inc. All Rights Reserved.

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
#include "Mass/Debugger.h"
#include "Mass/EntityManager.h"
#include "Mass/ProcessingTypes.h"
#include "Mass/Processor.h"
#include "MassDebuggerEditorSubsystem.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"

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
		TEXT("GetProcessorSkipReasons"), TEXT("SelectEntity"), TEXT("ClearSelectedEntity"), TEXT("GetSelectedEntity") })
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

	// Refusals
	AddExpectedErrorPlain(TEXT(": needs a world"), EAutomationExpectedErrorFlags::Contains, 11);
	AddExpectedErrorPlain(TEXT("runs no Mass simulation"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedErrorPlain(TEXT("has no Mass entities"), EAutomationExpectedErrorFlags::Contains, 2);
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

	FTestWorldWrapper PreviewWorld;
	if (PreviewWorld.CreateTestWorld(EWorldType::EditorPreview))
	{
		Subsystem->GetProcessingPhaseNames(PreviewWorld.GetTestWorld());
		Subsystem->GetArchetypes(PreviewWorld.GetTestWorld(), true);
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
	// an inactive world gets no Mass subsystems in any build, unlike an editor preview world on builds where the Mass core reaches it
	FTestWorldWrapper InactiveWorld;
	if (TestTrue(TEXT("An inactive world for the selection refusal"), InactiveWorld.CreateTestWorld(EWorldType::Inactive)))
	{
		Subsystem->GetSelectedEntity(InactiveWorld.GetTestWorld());
	}
	// a world whose entity manager the Mass debugger does not track
	FMassDebugger::UnregisterEntityManager(EntityManager);
	Subsystem->SelectEntity(World, PlainEntity);
	Subsystem->ClearSelectedEntity(World);
	Subsystem->GetSelectedEntity(World);
	FMassDebugger::RegisterEntityManager(EntityManager);
	Subsystem->GetEntityFragmentText(World, Entities[0], nullptr);
	Subsystem->GetEntityFragmentText(World, Entities[0], TagType);
	Subsystem->GetEntityFragmentText(World, Entities[0], TBaseStructure<FVector>::Get());
	TestTrue(TEXT("A fragment the entity lacks has no text"), Subsystem->GetEntityFragmentText(World, Entities[0], FTransformFragment::StaticStruct()).IsEmpty());
	TestTrue(TEXT("A sparse fragment the entity lacks has no text"), Subsystem->GetEntityFragmentText(World, PlainEntity, SparseType).IsEmpty());

	UE::Mass::Debug::SetDebugEntityRange(SavedDebugEntityBegin, SavedDebugEntityEnd);
	Simulation->UnregisterDynamicProcessor(*Writer);
	Simulation->UnregisterDynamicProcessor(*Reader);
	Simulation->UnregisterDynamicProcessor(*Last);
	EntityManager.BatchDestroyEntities(Entities);
	return true;
}

#endif // WITH_MASSENTITY_DEBUG
#endif // WITH_DEV_AUTOMATION_TESTS
