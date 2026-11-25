// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassDebuggerEditorTestTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Editor.h"
#include "Engine/World.h"
#include "Mass/EntityFragments.h"
#include "Mass/EntityManager.h"
#include "Mass/Processor.h"
#include "MassDebuggerEditorSubsystem.h"
#include "MassEntitySubsystem.h"
#include "MassSimulationSubsystem.h"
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
		TEXT("GetArchetypeEntities"), TEXT("GetEntityArchetype"), TEXT("GetEntityFragmentText") })
	{
		const UFunction* Function = UMassDebuggerEditorSubsystem::StaticClass()->FindFunctionByName(FunctionName);
		TestTrue(FString::Printf(TEXT("%s is Python only"), FunctionName),
			Function && Function->HasMetaData(TEXT("PythonCallable")) && !Function->HasAnyFunctionFlags(FUNC_BlueprintCallable));
	}
	TestTrue(TEXT("The result structs reach Python"), FMassPhaseProcessorInfo::StaticStruct()->HasMetaData(TEXT("PythonType"))
		&& FMassArchetypeInfo::StaticStruct()->HasMetaData(TEXT("PythonType")));
	for (const UScriptStruct* ResultStruct : { FMassPhaseProcessorInfo::StaticStruct(), FMassArchetypeInfo::StaticStruct() })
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

	const FMassArchetypeHandle Archetype = EntityManager.CreateArchetype({ FragmentType, TagType }, FMassArchetypeCreationParams(ArchetypeName));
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

	// An inactive processor is skipped by phase execution, so it is not listed
	const UE::Mass::FPhaseCoordinator& Coordinator = World->GetSubsystem<UMassSimulationSubsystem>()->GetPhaseManager().GetPhaseCoordinator();
	bool bMadeInactive = false;
	for (const FName PhaseName : PhaseNames)
	{
		const UMassCompositeProcessor* PhaseProcessor = Coordinator.GetPhaseProcessor(Coordinator.FindPhaseByName(PhaseName));
		UMassProcessor* FirstProcessor = PhaseProcessor && !PhaseProcessor->GetChildProcessorsView().IsEmpty() ? PhaseProcessor->GetChildProcessorsView()[0] : nullptr;
		if (FirstProcessor && !FirstProcessor->IsA<UMassCompositeProcessor>())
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
	AddExpectedErrorPlain(TEXT(": needs a world"), EAutomationExpectedErrorFlags::Contains, 6);
	AddExpectedErrorPlain(TEXT("runs no Mass simulation"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedErrorPlain(TEXT("has no Mass entities"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedErrorPlain(TEXT("runs no Mass phase 'PATT_NoSuchPhase'"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedErrorPlain(TEXT("runs no Mass phase 'None'"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedErrorPlain(TEXT("has no archetype named 'PATT_NoSuchArchetype'"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedErrorPlain(TEXT("is not an entity of this world"), EAutomationExpectedErrorFlags::Contains, 2);
	AddExpectedErrorPlain(TEXT("needs a fragment, shared fragment or const shared fragment struct"), EAutomationExpectedErrorFlags::Contains, 3);
	AddExpectedErrorPlain(TEXT("has no TransformFragment"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedErrorPlain(TEXT("has no MassDebuggerEditorTestSparseFragment"), EAutomationExpectedErrorFlags::Contains, 1);

	TestEqual(TEXT("No world, no phases"), Subsystem->GetProcessingPhaseNames(nullptr).Num(), 0);
	Subsystem->GetPhaseProcessorOrder(nullptr, TEXT("PrePhysics"));
	Subsystem->GetArchetypes(nullptr, true);
	Subsystem->GetArchetypeEntities(nullptr, ArchetypeName);
	Subsystem->GetEntityArchetype(nullptr, Entities[0]);
	Subsystem->GetEntityFragmentText(nullptr, Entities[0], FragmentType);

	FTestWorldWrapper PreviewWorld;
	if (PreviewWorld.CreateTestWorld(EWorldType::EditorPreview))
	{
		Subsystem->GetProcessingPhaseNames(PreviewWorld.GetTestWorld());
		Subsystem->GetArchetypes(PreviewWorld.GetTestWorld(), true);
	}
	TestEqual(TEXT("An unknown phase has no processors"), Subsystem->GetPhaseProcessorOrder(World, TEXT("PATT_NoSuchPhase")).Num(), 0);
	Subsystem->GetPhaseProcessorOrder(World, NAME_None);
	TestEqual(TEXT("An unknown archetype has no entities"), Subsystem->GetArchetypeEntities(World, TEXT("PATT_NoSuchArchetype")).Num(), 0);
	const FMassEntityHandle UnknownEntity(INT32_MAX - 1, 1);
	TestEqual(TEXT("An unknown entity has no archetype"), Subsystem->GetEntityArchetype(World, UnknownEntity).Names.Num(), 0);
	Subsystem->GetEntityFragmentText(World, UnknownEntity, FragmentType);
	Subsystem->GetEntityFragmentText(World, Entities[0], nullptr);
	Subsystem->GetEntityFragmentText(World, Entities[0], TagType);
	Subsystem->GetEntityFragmentText(World, Entities[0], TBaseStructure<FVector>::Get());
	TestTrue(TEXT("A fragment the entity lacks has no text"), Subsystem->GetEntityFragmentText(World, Entities[0], FTransformFragment::StaticStruct()).IsEmpty());
	TestTrue(TEXT("A sparse fragment the entity lacks has no text"), Subsystem->GetEntityFragmentText(World, PlainEntity, SparseType).IsEmpty());

	EntityManager.BatchDestroyEntities(Entities);
	return true;
}

#endif // WITH_MASSENTITY_DEBUG
#endif // WITH_DEV_AUTOMATION_TESTS
