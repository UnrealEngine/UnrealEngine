// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InstancedActorsInjectedTestFixture.h"
#include "InstancedActorsIteration.h"
#include "InstancedActorsSettingsTypes.h"
#include "ActorPartition/ActorPartitionSubsystem.h"
#include "Components/SceneComponent.h"
#include "EditorWorldUtils.h"
#include "Engine/Level.h"
#include "Misc/ArchiveMD5.h"
#include "UObject/ObjectSaveContext.h"
#include "WorldPartition/DataLayer/DataLayerInstanceNames.h"
#include "WorldPartition/WorldPartitionRuntimeLevelStreamingCell.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

namespace UE::InstancedActorsTestSuite::Private
{
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FInstancedActorsInjectedCellOwnershipTest, "System.InstancedActors.Injected.CellOwnership", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FInstancedActorsInjectedCellOwnershipTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	for (const TCHAR* Name : { TEXT("Boundaries"), TEXT("TransformedLevel"), TEXT("MissingMetadata"), TEXT("MissingSavedGridName"), TEXT("Automatic"), TEXT("MixedCaseGrid"), TEXT("WrongGrid"),
		TEXT("WrongClass"), TEXT("Ambiguous"), TEXT("ExplicitBeforeRegistration"), TEXT("ExplicitOutsideCell"), TEXT("NonInvertibleScaleSkipped"),
		TEXT("InstanceActorAndPreSave") })
	{
		OutBeautifiedNames.Add(Name);
		OutTestCommands.Add(Name);
	}
	for (const TCHAR* Name : { TEXT("Persistent"), TEXT("MultiLevel"), TEXT("ExplicitSublevel"), TEXT("PreferCell"), TEXT("PreferDataLayer"),
		TEXT("PreferContentBundle"), TEXT("PreferContext"), TEXT("ContextTie"), TEXT("LowerTie"), TEXT("TopTie"),
		TEXT("WrongGridFallback"), TEXT("OutsideFallback"), TEXT("NoFallbackDuringIteration") })
	{
		const FString Forward = FString::Printf(TEXT("Selection.%s.Forward"), Name);
		OutBeautifiedNames.Add(Forward);
		OutTestCommands.Add(Forward);
	}
	// Verify registration-order independence on representative priority and tie cases
	for (const TCHAR* Name : { TEXT("PreferCell"), TEXT("PreferDataLayer"), TEXT("LowerTie") })
	{
		const FString Reverse = FString::Printf(TEXT("Selection.%s.Reverse"), Name);
		OutBeautifiedNames.Add(Reverse);
		OutTestCommands.Add(Reverse);
	}
}

bool FInstancedActorsInjectedCellOwnershipTest::RunTest(const FString& Parameters)
{
	FTestConsoleVariable EnableAdds(TEXT("IA.EnableExperimentalInstanceInjection"));
	EnableAdds.Set(TEXT("1"));
	FTestConsoleVariable DeferSpawning(TEXT("IA.DeferSpawnEntities"));
	DeferSpawning.Set(TEXT("1"));

	if (Parameters == TEXT("InstanceActorAndPreSave"))
	{
		// Author a real manager in a partitioned editor world via InstanceActor and exercise PreSave + PIE duplication
		FTestConsoleVariable SettingsPresence(TEXT("IA.EditorEnforceActorClassSettingsPresence"));
		SettingsPresence.Set(TEXT("0"));
		const UWorld::InitializationValues InitValues = UWorld::InitializationValues().CreateWorldPartition(true);
		const FName WorldName = MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), TEXT("InstancedActorsInjectedPreSaveWorld"));
		UWorld* RawEditorWorld = UWorld::CreateWorld(EWorldType::Editor, false, WorldName, nullptr, false, SP_NumPlatforms, &InitValues, true);
		FScopedEditorWorld EditorScope(RawEditorWorld, InitValues);
		UWorld* EditorWorld = EditorScope.GetWorld();
		if (!TestNotNull(TEXT("Partitioned editor world created"), EditorWorld) || !TestTrue(TEXT("Editor world is partitioned"), EditorWorld->IsPartitionedWorld())) { return false; }
		UInstancedActorsSubsystem* EditorSubsystem = UInstancedActorsSubsystem::Get(EditorWorld);
		if (!TestNotNull(TEXT("Editor InstancedActorsSubsystem exists"), EditorSubsystem)) { return false; }

		const TSubclassOf<AActor> SourceClass = AInstancedActorsInjectedTestSourceActor::StaticClass();
		const FVector SeedLocation(100.0, 200.0, 50.0);
		const FInstancedActorsInstanceHandle SeedHandle = EditorSubsystem->InstanceActor(SourceClass, FTransform(SeedLocation), EditorWorld->PersistentLevel, FGameplayTagContainer(), AInstancedActorsManager::StaticClass());
		AInstancedActorsManager* AuthoredManager = SeedHandle.GetManager();
		if (!TestTrue(TEXT("InstanceActor created a valid handle"), SeedHandle.IsValid()) || !TestNotNull(TEXT("InstanceActor spawned a real manager"), AuthoredManager)) { return false; }
		TestTrue(TEXT("InstanceActor populated a real grid GUID"), AuthoredManager->GetGridGuid().IsValid());

		// Trigger real PreSave (non-cooking) so UpdateManagerCellBounds captures cell bounds, transform and runtime grid
		FObjectSaveContextData SaveData;
		static_cast<UObject*>(AuthoredManager)->PreSave(FObjectPreSaveContext(SaveData));

		const UActorPartitionSubsystem::FCellCoord CellCoord = UActorPartitionSubsystem::FCellCoord::GetCellCoord(AuthoredManager->GetActorLocation(), AuthoredManager->GetLevel(), AuthoredManager->GetGridSize());
		const FBox ExpectedCellBounds = UActorPartitionSubsystem::FCellCoord::GetCellBounds(CellCoord, AuthoredManager->GetGridSize());
		const FBox SavedCellBounds = AuthoredManager->GetManagerCellBoundsInWorldSpace();
		TestTrue(TEXT("PreSave populated valid cell bounds"), SavedCellBounds.IsValid != 0);
		TestTrue(TEXT("Saved cell bounds match the actor partition cell"), SavedCellBounds.Equals(ExpectedCellBounds));
		TestTrue(TEXT("Seed location is inside the saved cell"), AuthoredManager->IsInsideManagerCell(SeedLocation));
		const FVector OutsideLocation = ExpectedCellBounds.Max + FVector(1000.0, 0.0, 0.0);
		TestFalse(TEXT("Location outside the partition cell is rejected"), AuthoredManager->IsInsideManagerCell(OutsideLocation));

		// Duplicate the authored manager into a runtime game world with PPF_DuplicateForPIE to verify production routing end to end
		FInjectedTestWorld GameTestWorld(*this);
		if (!GameTestWorld.Create()) { return false; }
		UWorld* GameWorld = GameTestWorld.GetWorld();
		FObjectDuplicationParameters DupParams(AuthoredManager, GameWorld->PersistentLevel);
		DupParams.PortFlags |= PPF_DuplicateForPIE;
		auto* RuntimeManager = Cast<AInstancedActorsManager>(StaticDuplicateObjectEx(DupParams));
		if (!TestNotNull(TEXT("PIE duplication created a runtime manager"), RuntimeManager)) { return false; }
		GameWorld->PersistentLevel->Actors.Add(RuntimeManager);
		RuntimeManager->RegisterAllComponents();
		RuntimeManager->SetupLoadedInstances();
		if (!GameTestWorld.BeginPlay()) { return false; }
		UInstancedActorsSubsystem* GameSubsystem = UInstancedActorsSubsystem::Get(GameWorld);
		if (!TestNotNull(TEXT("Game InstancedActorsSubsystem exists"), GameSubsystem)) { return false; }
		SetSubsystemManagerClass(*GameSubsystem, AInstancedActorsManager::StaticClass());
		GameSubsystem->Tick(0.0f);
		if (!TestTrue(TEXT("Runtime manager registered and spawned its cooked seed"), RuntimeManager->HasSpawnedEntities())) { return false; }

		const FTransform InjectTransform(SeedLocation + FVector(50.0, 50.0, 0.0));
		const FInstancedActorsInstanceHandle InjectedHandle = GameSubsystem->InjectActorInstance(SourceClass, InjectTransform);
		if (!TestTrue(TEXT("Automatic routing accepted an inside-cell injection using PreSave metadata"), InjectedHandle.IsValid())) { return false; }
		TestTrue(TEXT("Automatic routing selected the authored manager"), InjectedHandle.GetManager() == RuntimeManager);
		TestFalse(TEXT("Automatic routing rejected an out-of-cell injection"), GameSubsystem->InjectActorInstance(SourceClass, FTransform(OutsideLocation)).IsValid());
		GameSubsystem->Tick(0.0f);
		TestTrue(TEXT("The routed instance materialized"), InjectedHandle.GetInstanceActorDataChecked().IsValidInstance(InjectedHandle));
		return !HasAnyErrors();
	}

	FInjectedTestWorld TestWorld(*this);
	if (!TestWorld.Create()) { return false; }
	UWorld* World = TestWorld.GetWorld();
	auto* Manager = World->SpawnActor<AInstancedActorsInjectedTestManager>();
	if (!TestNotNull(TEXT("The manager exists"), Manager)) { return false; }
	Manager->SetupLoadedInstances();
	if (!TestWorld.BeginPlay()) { return false; }
	UInstancedActorsSubsystem* Subsystem = UInstancedActorsSubsystem::Get(World);
	if (!TestNotNull(TEXT("The subsystem exists"), Subsystem)) { return false; }
	SetSubsystemManagerClass(*Subsystem, Manager->GetClass());

	const TSubclassOf<AActor> SourceClass = AInstancedActorsInjectedTestSourceActor::StaticClass();
	const FSharedStruct SharedSettings = Subsystem->GetOrCompileSettingsForActorClass(SourceClass);
	const FInstancedActorsSettings& Settings = SharedSettings.Get<FInstancedActorsSettings>();
	FName Grid = Settings.bOverride_OverrideWorldPartitionGrid ? Settings.OverrideWorldPartitionGrid : NAME_None;
	FArchiveMD5 ArMD5;
	ArMD5 << Grid;
	const FGuid GridGuid = ArMD5.GetGuidFromHash();
	const FBox Cell(FVector(-100), FVector(100));
	Manager->SetTestCell(Cell, FTransform::Identity, GridGuid, Grid);
	const FTransform Inside(FVector(10, 20, 30));

	if (Parameters.StartsWith(TEXT("Selection.")))
	{
		Manager->Destroy();
		enum class EOwnerKind { Persistent, Sublevel, Ordinary, DataLayer, ContentBundle, WrongGrid, Outside };
		TArray<EOwnerKind> Kinds;
		int32 ExpectedOwner = 0;
		if (Parameters.Contains(TEXT(".Persistent."))) { Kinds = { EOwnerKind::Persistent }; }
		else if (Parameters.Contains(TEXT(".MultiLevel."))) { Kinds = { EOwnerKind::Persistent, EOwnerKind::Sublevel }; }
		else if (Parameters.Contains(TEXT(".ExplicitSublevel."))) { Kinds = { EOwnerKind::Sublevel }; ExpectedOwner = INDEX_NONE; }
		else if (Parameters.Contains(TEXT(".PreferCell."))) { Kinds = { EOwnerKind::Persistent, EOwnerKind::Ordinary }; ExpectedOwner = 1; }
		else if (Parameters.Contains(TEXT(".PreferDataLayer."))) { Kinds = { EOwnerKind::DataLayer, EOwnerKind::Ordinary }; ExpectedOwner = 1; }
		else if (Parameters.Contains(TEXT(".PreferContentBundle."))) { Kinds = { EOwnerKind::ContentBundle, EOwnerKind::Ordinary }; ExpectedOwner = 1; }
		else if (Parameters.Contains(TEXT(".PreferContext."))) { Kinds = { EOwnerKind::Persistent, EOwnerKind::DataLayer }; ExpectedOwner = 1; }
		else if (Parameters.Contains(TEXT(".ContextTie."))) { Kinds = { EOwnerKind::DataLayer, EOwnerKind::ContentBundle }; ExpectedOwner = INDEX_NONE; }
		else if (Parameters.Contains(TEXT(".LowerTie."))) { Kinds = { EOwnerKind::DataLayer, EOwnerKind::ContentBundle, EOwnerKind::Ordinary }; ExpectedOwner = 2; }
		else if (Parameters.Contains(TEXT(".TopTie."))) { Kinds = { EOwnerKind::Ordinary, EOwnerKind::Ordinary, EOwnerKind::DataLayer }; ExpectedOwner = INDEX_NONE; }
		else if (Parameters.Contains(TEXT(".WrongGridFallback."))) { Kinds = { EOwnerKind::WrongGrid, EOwnerKind::Persistent }; ExpectedOwner = 1; }
		else if (Parameters.Contains(TEXT(".OutsideFallback."))) { Kinds = { EOwnerKind::Outside, EOwnerKind::DataLayer }; ExpectedOwner = 1; }
		else { Kinds = { EOwnerKind::DataLayer, EOwnerKind::Ordinary }; ExpectedOwner = 1; }

		TArray<TStrongObjectPtr<ULevel>> Levels;
		TArray<TStrongObjectPtr<UWorldPartitionRuntimeLevelStreamingCell>> RuntimeCells;
		TArray<AInstancedActorsInjectedTestManager*> Owners;
		Owners.SetNumZeroed(Kinds.Num());
		ON_SCOPE_EXIT
		{
			for (AInstancedActorsManager* Owner : Owners)
			{
				if (IsValid(Owner)) { Owner->Destroy(); }
			}
		};
		for (int32 Step = 0; Step < Kinds.Num(); ++Step)
		{
			const int32 Index = Parameters.EndsWith(TEXT(".Reverse")) ? Kinds.Num() - Step - 1 : Step;
			const EOwnerKind Kind = Kinds[Index];
			const bool bHasGrid = Kind != EOwnerKind::Persistent && Kind != EOwnerKind::Sublevel;
			ULevel* Level = World->PersistentLevel;
			if (Kind != EOwnerKind::Persistent)
			{
				Level = NewObject<ULevel>(World);
				Level->OwningWorld = World;
				Levels.Emplace(Level);
			}
			FActorSpawnParameters SpawnParameters;
			SpawnParameters.OverrideLevel = Level;
			auto* Owner = World->SpawnActor<AInstancedActorsInjectedTestManager>(SpawnParameters);
			if (!TestNotNull(TEXT("Candidate exists"), Owner)) { return false; }
			Owners[Index] = Owner;
			Owner->SetupLoadedInstances();
			const FGuid OwnerGrid = Kind == EOwnerKind::WrongGrid ? FGuid(GridGuid.A ^ 1u, GridGuid.B, GridGuid.C, GridGuid.D) : GridGuid;
			const FName OwnerRuntimeGrid = Kind == EOwnerKind::WrongGrid ? FName(TEXT("OtherGrid")) : Grid;
			const FBox OwnerCell = Kind == EOwnerKind::Outside ? FBox(FVector(500), FVector(700)) : Cell;
			Owner->SetTestCell(bHasGrid ? OwnerCell : FBox(FVector(-HALF_WORLD_MAX), FVector(HALF_WORLD_MAX)), FTransform::Identity, bHasGrid ? OwnerGrid : FGuid(), bHasGrid ? OwnerRuntimeGrid : NAME_None);
			if (bHasGrid)
			{
				auto* RuntimeCell = NewObject<UWorldPartitionRuntimeLevelStreamingCell>(World);
				RuntimeCells.Emplace(RuntimeCell);
				if (Kind == EOwnerKind::DataLayer)
				{
					*FindFieldChecked<FStructProperty>(UWorldPartitionRuntimeCell::StaticClass(), TEXT("DataLayers"))->ContainerPtrToValuePtr<FDataLayerInstanceNames>(RuntimeCell) = FDataLayerInstanceNames(TArray<FName>{ TEXT("OwnerSelectionLayer") }, false);
				}
				if (Kind == EOwnerKind::ContentBundle) { RuntimeCell->SetContentBundleUID(FGuid(1, 2, 3, 4)); }
				FindFieldChecked<FSoftObjectProperty>(ULevel::StaticClass(), TEXT("WorldPartitionRuntimeCell"))->SetPropertyValue_InContainer(Level, FSoftObjectPtr(RuntimeCell));
				TestTrue(TEXT("The actor level exposes runtime cell metadata"), Owner->GetLevel()->GetWorldPartitionRuntimeCell() == RuntimeCell);
			}
			TestEqual(TEXT("Runtime data layer metadata matches the candidate"), Owner->HasDataLayers(), Kind == EOwnerKind::DataLayer);
			TestEqual(TEXT("Runtime content bundle metadata matches the candidate"), Owner->HasContentBundle(), Kind == EOwnerKind::ContentBundle);
			Owner->RequestRegistration();
			TestTrue(TEXT("Candidate is registered"), Owner->GetInstancedActorSubsystem() == Subsystem);
		}
		const bool bExplicitSublevel = Parameters.Contains(TEXT(".ExplicitSublevel."));
		if (ExpectedOwner == INDEX_NONE && !bExplicitSublevel) { AddExpectedError(TEXT("Ambiguous injection"), EAutomationExpectedErrorFlags::Contains, 1); }
		const FInstancedActorsInstanceHandle Handle = Subsystem->InjectActorInstance(SourceClass, Inside);
		if (ExpectedOwner == INDEX_NONE) { TestFalse(TEXT("No automatic owner is selected"), Handle.IsValid()); }
		else
		{
			if (!TestTrue(TEXT("The preferred owner accepts injection"), Handle.IsValid())) { return false; }
			TestTrue(TEXT("The exact preferred manager was selected"), Handle.GetManager() == Owners[ExpectedOwner]);
		}
		for (int32 Index = 0; Index < Owners.Num(); ++Index)
		{
			if (Index != ExpectedOwner) { TestTrue(TEXT("Other owners remain unchanged"), Owners[Index]->GetAllInstanceData().IsEmpty()); }
		}
		if (bExplicitSublevel)
		{
			const FInstancedActorsInstanceHandle Explicit = Subsystem->InjectActorInstance(SourceClass, Inside, FInstancedActorsTagSet(), Owners[0]);
			TestTrue(TEXT("Explicit targeting accepts the streamed level owner"), Explicit.IsValid() && Explicit.GetManager() == Owners[0]);
		}
		else if (ExpectedOwner != INDEX_NONE)
		{
			Subsystem->Tick(0.0f);
			TestTrue(TEXT("The selected instance spawns"), Handle.GetInstanceActorDataChecked().IsValidInstance(Handle));
			if (Parameters.Contains(TEXT(".NoFallbackDuringIteration.")))
			{
				int32 Visits = 0;
				Owners[ExpectedOwner]->ForEachInstance([&](const FInstancedActorsInstanceHandle&, const FTransform&, FInstancedActorsIterationContext&)
				{
					++Visits;
					TestFalse(TEXT("A rejected preferred owner does not trigger fallback"), Subsystem->InjectActorInstance(SourceClass, Inside).IsValid());
					return true;
				});
				TestEqual(TEXT("The rejection path ran"), Visits, 1);
				TestTrue(TEXT("The context owner received no fallback injection"), Owners[0]->GetAllInstanceData().IsEmpty());
			}
		}
		return !HasAnyErrors();
	}

	if (Parameters == TEXT("Boundaries"))
	{
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			FVector Position = FVector::ZeroVector;
			Position[Axis] = -100;
			TestTrue(TEXT("The minimum face belongs to this cell"), Manager->IsInsideManagerCell(Position));
			Position[Axis] = 100;
			TestFalse(TEXT("The maximum face belongs to the next cell"), Manager->IsInsideManagerCell(Position));
			Position[Axis] = -101;
			TestFalse(TEXT("Positions below the minimum are outside"), Manager->IsInsideManagerCell(Position));
		}
		return !HasAnyErrors();
	}
	if (Parameters == TEXT("TransformedLevel"))
	{
		const FTransform SourceFrame(FRotator(0, 35, 0), FVector(1000, -2000, 300), FVector(2));
		const FTransform LevelTransform(FRotator(0, 90, 0), FVector(-3000, 5000, 100));
		const FBox SourceCell(FVector(900, -2100, 200), FVector(1100, -1900, 400));
		Manager->SetTestCell(SourceCell, SourceFrame, GridGuid, Grid);
		Manager->SetActorTransform(SourceFrame * LevelTransform);
		Manager->RequestRegistration();
		const FTransform WorldTransform = Inside * Manager->GetActorTransform();
		const FInstancedActorsInstanceHandle Handle = Subsystem->InjectActorInstance(SourceClass, WorldTransform);
		if (!TestTrue(TEXT("Routing uses the saved frame after level placement"), Handle.IsValid())) { return false; }
		TestTrue(TEXT("The accepted record stays manager local"), Handle.GetInstanceActorDataChecked().GetInjectedLocalTransforms()[0].Equals(Inside));
		TestFalse(TEXT("The saved frame rejects a local point outside the source cell"), Manager->IsInsideManagerCell(FVector(200, 0, 0)));
		return !HasAnyErrors();
	}
	if (Parameters == TEXT("MissingMetadata"))
	{
		Manager->SetTestCell(FBox(ForceInit));
		AddExpectedError(TEXT("has no saved manager cell bounds"), EAutomationExpectedErrorFlags::Contains, 1);
		TestFalse(TEXT("Missing metadata rejects explicit injection"), Subsystem->InjectActorInstance(SourceClass, Inside, FInstancedActorsTagSet(), Manager).IsValid());
		TestTrue(TEXT("Rejection creates no source"), Manager->GetAllInstanceData().IsEmpty());
		return !HasAnyErrors();
	}
	if (Parameters == TEXT("ExplicitBeforeRegistration") || Parameters == TEXT("ExplicitOutsideCell"))
	{
		Manager->SetTestCell(Cell);
		TestFalse(TEXT("Automatic routing cannot find an unregistered manager"), Subsystem->InjectActorInstance(SourceClass, Inside).IsValid());
		const bool bOutside = Parameters == TEXT("ExplicitOutsideCell");
		const FInstancedActorsInstanceHandle Handle = Subsystem->InjectActorInstance(SourceClass, bOutside ? FTransform(FVector(100, 0, 0)) : Inside, FInstancedActorsTagSet(), Manager);
		TestEqual(TEXT("An explicit target bypasses routing but not bounds"), Handle.IsValid(), !bOutside);
		TestFalse(TEXT("Explicit injection does not request registration"), Manager->HasRegistrationRequest());
		if (bOutside)
		{
			TestTrue(TEXT("An out of cell request creates no source"), Manager->GetAllInstanceData().IsEmpty());
		}
		else
		{
			Manager->RequestRegistration();
			Subsystem->Tick(0.0f);
			TestTrue(TEXT("The accepted request spawns after registration"), Handle.GetInstanceActorDataChecked().IsValidInstance(Handle));
		}
		return !HasAnyErrors();
	}
	if (Parameters == TEXT("MissingSavedGridName"))
	{
		// A partitioned manager saved before ManagerRuntimeGrid existed must not silently match NAME_None
		Manager->SetTestCell(Cell, FTransform::Identity, GridGuid, NAME_None, false);
		Manager->RequestRegistration();
		TestFalse(TEXT("Missing saved runtime grid rejects automatic routing"), Subsystem->InjectActorInstance(SourceClass, Inside).IsValid());
		TestTrue(TEXT("Rejected routing creates no source"), Manager->GetAllInstanceData().IsEmpty());
		return !HasAnyErrors();
	}
	if (Parameters == TEXT("MixedCaseGrid"))
	{
		FSharedStruct MutableSettings = Subsystem->GetOrCompileSettingsForActorClass(SourceClass);
		FInstancedActorsSettings& EditableSettings = MutableSettings.Get<FInstancedActorsSettings>();
		EditableSettings.bOverride_OverrideWorldPartitionGrid = true;
		EditableSettings.OverrideWorldPartitionGrid = FName(TEXT("MixedCaseGrid"));
		// Set a distinct non-matching GUID and a different casing of the same grid name to prove routing compares FNames case insensitively
		const FGuid DistinctGuid(0x11223344, 0x55667788, 0x99AABBCC, 0xDDEEFF00);
		Manager->SetTestCell(Cell, FTransform::Identity, DistinctGuid, FName(TEXT("mixedcasegrid")));
		Manager->RequestRegistration();
		const FInstancedActorsInstanceHandle Handle = Subsystem->InjectActorInstance(SourceClass, Inside);
		if (!TestTrue(TEXT("Mixed case grid routing matches the saved manager"), Handle.IsValid())) { return false; }
		TestTrue(TEXT("The mixed case grid manager was selected"), Handle.GetManager() == Manager);
		return !HasAnyErrors();
	}
	if (Parameters == TEXT("NonInvertibleScaleSkipped"))
	{
		// A zero-scaled manager registered in the same cell must be skipped by auto-routing so a valid candidate wins cleanly
		Manager->GetRootComponent()->SetMobility(EComponentMobility::Movable);
		Manager->SetActorScale3D(FVector(0, 1, 1));
		Manager->RequestRegistration();
		auto* ValidManager = World->SpawnActor<AInstancedActorsInjectedTestManager>();
		if (!TestNotNull(TEXT("The valid candidate exists"), ValidManager)) { return false; }
		ValidManager->SetupLoadedInstances();
		ValidManager->SetTestCell(Cell, FTransform::Identity, GridGuid, Grid);
		ValidManager->RequestRegistration();
		const FInstancedActorsInstanceHandle Handle = Subsystem->InjectActorInstance(SourceClass, Inside);
		TestTrue(TEXT("Routing skips the noninvertible manager and selects the valid candidate"), Handle.IsValid() && Handle.GetManager() == ValidManager);
		TestTrue(TEXT("The noninvertible manager receives no data"), Manager->GetAllInstanceData().IsEmpty());
		return !HasAnyErrors();
	}

	Manager->RequestRegistration();
	if (Parameters == TEXT("WrongGrid")) { Manager->SetTestCell(Cell, FTransform::Identity, FGuid(GridGuid.A ^ 1u, GridGuid.B, GridGuid.C, GridGuid.D), FName(TEXT("OtherGrid"))); }
	if (Parameters == TEXT("WrongClass"))
	{
		SetSubsystemManagerClass(*Subsystem, AInstancedActorsManager::StaticClass());
	}
	AInstancedActorsInjectedTestManager* Other = nullptr;
	if (Parameters == TEXT("Ambiguous"))
	{
		Other = World->SpawnActor<AInstancedActorsInjectedTestManager>();
		if (!TestNotNull(TEXT("The overlapping manager exists"), Other)) { return false; }
		Other->SetupLoadedInstances();
		Other->SetTestCell(Cell, FTransform::Identity, GridGuid, Grid);
		Other->RequestRegistration();
		AddExpectedError(TEXT("Ambiguous injection"), EAutomationExpectedErrorFlags::Contains, 1);
	}
	const FInstancedActorsInstanceHandle Handle = Subsystem->InjectActorInstance(SourceClass, Inside);
	if (Parameters == TEXT("Automatic"))
	{
		if (!TestTrue(TEXT("An empty registered owner accepts injection"), Handle.IsValid())) { return false; }
		TestTrue(TEXT("Routing selects the cell owner"), Handle.GetManager() == Manager);
		Subsystem->Tick(0.0f);
		TestTrue(TEXT("The routed request spawns"), Handle.GetInstanceActorDataChecked().IsValidInstance(Handle));
	}
	else
	{
		TestFalse(TEXT("Routing rejects missing or ambiguous ownership"), Handle.IsValid());
		TestTrue(TEXT("Rejected routing creates no source"), Manager->GetAllInstanceData().IsEmpty());
		if (Other) { TestTrue(TEXT("Neither overlapping manager is modified"), Other->GetAllInstanceData().IsEmpty()); }
	}
	return !HasAnyErrors();
}
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
