// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationObjectResolver.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "ActorTreeItem.h"
#include "Components/SceneComponent.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "ISceneOutliner.h"
#include "Layout/Geometry.h"
#include "LevelTreeItem.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "SceneOutlinerFilters.h"
#include "SceneOutlinerModule.h"
#include "SceneOutlinerPublicTypes.h"
#include "UObject/ObjectKey.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/Views/STreeView.h"
#include "WorldTreeItem.h"

static UWorld* CreateResolverTestWorld()
{
	// Entity streaming keys editor worlds by name even when the worlds are in different packages.
	const FName WorldName = MakeUniqueObjectName(
		nullptr, UWorld::StaticClass(), FName("NavigationResolverTest"), EUniqueObjectNameOptions::GloballyUnique);
	return UWorld::CreateWorld(EWorldType::Editor, false, WorldName);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationRecordedObjectIdentityTest,
	"System.Navigation.Insights.Rewind.Objects.RecordedPIEIdentity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationRecordedObjectIdentityTest::RunTest(const FString& Parameters)
{
	UWorld* const World = CreateResolverTestWorld();
	if (!TestNotNull(TEXT("An isolated editor world is available"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
	};
	FActorSpawnParameters Spawn;
	Spawn.ObjectFlags = RF_Transient;
	Spawn.Name = FName("Target");
	AActor* const PlainActor = World->SpawnActor<AActor>(Spawn);
	Spawn.Name = FName("UEDPIE_7_Target");
	AActor* const PrefixedActor = World->SpawnActor<AActor>(Spawn);
	Spawn.Name = FName("Missing");
	AActor* const PlainMissingActor = World->SpawnActor<AActor>(Spawn);
	if (!TestNotNull(TEXT("Plain actor exists"), PlainActor)
		|| !TestNotNull(TEXT("PIE-like actor name exists"), PrefixedActor)
		|| !TestNotNull(TEXT("Missing-name collision control exists"), PlainMissingActor))
	{
		return false;
	}
	USceneComponent* const PlainComponent = NewObject<USceneComponent>(PrefixedActor, FName("Component"));
	USceneComponent* const PrefixedComponent = NewObject<USceneComponent>(PrefixedActor, FName("UEDPIE_7_Component"));
	NewObject<USceneComponent>(PlainActor, FName("Component"));
	const FString PackageName = World->GetOutermost()->GetName();
	int32 LastSlash = INDEX_NONE;
	PackageName.FindLastChar(TEXT('/'), LastSlash);
	const FString RecordedPackage = PackageName.Left(LastSlash + 1) + TEXT("UEDPIE_0_") + PackageName.Mid(LastSlash + 1);
	const auto RecordedPath = [&World, &RecordedPackage](const UObject* Object)
	{
		return RecordedPackage + TEXT(".RecordedWorld:") + Object->GetPathName(World);
	};
	const FString ActorPath = RecordedPath(PrefixedActor);
	TestNull(TEXT("The recorded PIE actor is unavailable"), FindObject<UObject>(nullptr, *ActorPath));
	TestEqual(TEXT("Fallback preserves the prefixed actor instead of selecting Target"),
		FNavigationObjectResolver::Resolve(ActorPath, World), static_cast<UObject*>(PrefixedActor));
	TestNull(TEXT("Disabling fallback rejects an otherwise resolvable placed actor"),
		FNavigationObjectResolver::Resolve(ActorPath, World, false));
	TestEqual(TEXT("Ordinary actor fallback still resolves"),
		FNavigationObjectResolver::Resolve(RecordedPath(PlainActor), World), static_cast<UObject*>(PlainActor));
	TestEqual(TEXT("Fallback preserves both actor and component PIE-like tokens"),
		FNavigationObjectResolver::Resolve(RecordedPath(PrefixedComponent), World), static_cast<UObject*>(PrefixedComponent));
	TestEqual(TEXT("The plain component remains a distinct identity"),
		FNavigationObjectResolver::Resolve(RecordedPath(PlainComponent), World), static_cast<UObject*>(PlainComponent));
	const FString MissingPath = RecordedPath(PlainMissingActor).Replace(TEXT(".Missing"), TEXT(".UEDPIE_7_Missing"));
	TestNull(TEXT("A missing prefixed actor never resolves to the plain collision"), FNavigationObjectResolver::Resolve(MissingPath, World));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationRecordedActorNameTest,
	"System.Navigation.Insights.Rewind.Objects.ActorNameFallback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationRecordedActorNameTest::RunTest(const FString& Parameters)
{
	UWorld* const World = CreateResolverTestWorld();
	if (!TestNotNull(TEXT("An isolated editor world is available"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
	};
	FActorSpawnParameters Spawn;
	Spawn.ObjectFlags = RF_Transient;
	Spawn.Name = FName("Elevator");
	AActor* const Actor = World->SpawnActor<AActor>(Spawn);
	if (!TestNotNull(TEXT("The editor actor exists"), Actor))
	{
		return false;
	}
	USceneComponent* const Component = NewObject<USceneComponent>(Actor, FName("Platform"));

	const FString CellPath = World->GetOutermost()->GetName() + TEXT("/_Generated_/UEDPIE_0_Cell_12.Cell_12:PersistentLevel.Elevator");
	TestNull(TEXT("The recorded cell is not loaded"), FindObject<UObject>(nullptr, *CellPath));
	TestEqual(TEXT("An exact authored actor path still resolves"),
		FNavigationObjectResolver::Resolve(Actor->GetPathName(), World), static_cast<UObject*>(Actor));
	TestEqual(TEXT("An exact authored component path still resolves"),
		FNavigationObjectResolver::Resolve(Component->GetPathName(), World), static_cast<UObject*>(Component));
	TestNull(TEXT("A generated cell without a descriptor cannot borrow a persistent actor's name"),
		FNavigationObjectResolver::Resolve(CellPath, World));
	TestNull(TEXT("A generated cell cannot borrow a component under the persistent actor"),
		FNavigationObjectResolver::Resolve(CellPath + TEXT(".Platform"), World));
	TestNull(TEXT("Runtime-spawned sources cannot use editor fallback"),
		FNavigationObjectResolver::Resolve(CellPath, World, false));
	TestNull(TEXT("An actor missing from the editor world does not resolve"),
		FNavigationObjectResolver::Resolve(CellPath + TEXT("2"), World));
	TestNull(TEXT("A missing component does not fall back to its actor"),
		FNavigationObjectResolver::Resolve(CellPath + TEXT(".Missing"), World));
	TestNull(TEXT("An unrelated map's uniquely named actor is never selected"),
		FNavigationObjectResolver::Resolve(TEXT("/Game/UnloadedMap.UnloadedMap:PersistentLevel.Elevator"), World));
	TestNull(TEXT("A generated cell from another map cannot select a same-named actor"),
		FNavigationObjectResolver::Resolve(TEXT("/Game/UnloadedMap/_Generated_/Cell.Cell:PersistentLevel.Elevator.Platform"), World));
	TestNull(TEXT("A different recorded level cannot select the persistent-level actor"),
		FNavigationObjectResolver::Resolve(CellPath.Replace(TEXT(":PersistentLevel."), TEXT(":OtherLevel.")), World));
	FString ShortPackage;
	World->GetOutermost()->GetName().Split(TEXT("/"), nullptr, &ShortPackage, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
	TestNull(TEXT("A memory cell's short map name cannot establish full map identity"),
		FNavigationObjectResolver::Resolve(TEXT("/Memory/") + ShortPackage + TEXT("_Cell.Cell:PersistentLevel.Elevator"), World));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationFilteredOutlinerWorldTest,
	"System.Navigation.Insights.Rewind.Objects.FilteredOutlinerWorld",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationFilteredOutlinerWorldTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("The editor owns world contexts"), GEditor))
	{
		return false;
	}
	UWorld* const World = CreateResolverTestWorld();
	if (!TestNotNull(TEXT("An isolated Outliner world exists"), World))
	{
		return false;
	}
	bool bHasWorldContext = true;
	GEditor->CreateNewWorldContext(EWorldType::Editor).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		if (bHasWorldContext)
		{
			GEditor->DestroyWorldContext(World);
		}
		World->DestroyWorld(false);
	};
	FActorSpawnParameters Spawn;
	Spawn.ObjectFlags = RF_NoFlags;
	AActor* const Actor = World->SpawnActor<AActor>(Spawn);
	if (!TestNotNull(TEXT("The isolated world contains a visible actor"), Actor))
	{
		return false;
	}
	Actor->SetRootComponent(NewObject<USceneComponent>(Actor));
	FSceneOutlinerInitializationOptions Options;
	Options.bShowParentTree = false;
	Options.bShowTransient = true;
	Options.Filters->AddFilterPredicate<FWorldTreeItem>(FWorldTreeItem::FFilterPredicate::CreateLambda([](const UWorld*)
	{
		return false;
	}));
	FSceneOutlinerModule& Module = FModuleManager::LoadModuleChecked<FSceneOutlinerModule>("SceneOutliner");
	const TSharedRef<ISceneOutliner> Outliner = Module.CreateActorBrowser(Options, World);
	Outliner->Tick(FGeometry(), 0., 0.f);
	Outliner->Tick(FGeometry(), 0., 0.f);
	TestFalse(TEXT("The fixture excludes the chosen world's tree item"), Outliner->GetTreeItem(FObjectKey(World), true).IsValid());
	TestTrue(TEXT("The filtered Outliner retains visible actor roots"), !Outliner->GetTree().GetRootItems().IsEmpty());
	TestTrue(TEXT("The source actor remains in the filtered Outliner"), Outliner->GetTreeItem(FObjectKey(Actor)).IsValid());
	TestEqual(TEXT("The actor-only Outliner still identifies its chosen world"),
		FNavigationObjectResolver::GetOutlinerWorld(*Outliner), World);

	FSceneOutlinerInitializationOptions PlainOptions = Options;
	PlainOptions.Filters = MakeShared<FSceneOutlinerFilters>();
	const TSharedRef<ISceneOutliner> PlainOutliner = Module.CreateActorBrowser(PlainOptions, World);
	PlainOutliner->Tick(FGeometry(), 0., 0.f);
	PlainOutliner->Tick(FGeometry(), 0., 0.f);
	TestTrue(TEXT("The unfiltered control contains its world item"), PlainOutliner->GetTreeItem(FObjectKey(World), true).IsValid());
	TestEqual(TEXT("The existing world-item route still identifies the chosen world"),
		FNavigationObjectResolver::GetOutlinerWorld(*PlainOutliner), World);

	FSceneOutlinerInitializationOptions EmptyOptions = Options;
	EmptyOptions.Filters = MakeShared<FSceneOutlinerFilters>();
	EmptyOptions.Filters->AddFilterPredicate<FWorldTreeItem>(FWorldTreeItem::FFilterPredicate::CreateLambda([](const UWorld*)
	{
		return false;
	}));
	EmptyOptions.Filters->AddFilterPredicate<FActorTreeItem>(FActorTreeItem::FFilterPredicate::CreateLambda([](const AActor*)
	{
		return false;
	}));
	const TSharedRef<ISceneOutliner> EmptyOutliner = Module.CreateActorBrowser(EmptyOptions, World);
	EmptyOutliner->Tick(FGeometry(), 0., 0.f);
	EmptyOutliner->Tick(FGeometry(), 0., 0.f);
	TestTrue(TEXT("The empty-tree control has no visible roots"), EmptyOutliner->GetTree().GetRootItems().IsEmpty());
	TestNull(TEXT("An empty Outliner cannot select an automatic different world"),
		FNavigationObjectResolver::GetOutlinerWorld(*EmptyOutliner));

	TArray<FSceneOutlinerTreeItemPtr> ModeRoots;
	ModeRoots.Add(MakeShared<FLevelTreeItem>(World->PersistentLevel));
	const TSharedRef<ISceneOutliner> ModeOutliner = Module.CreateActorBrowser(EmptyOptions, World);
	ModeOutliner->Tick(FGeometry(), 0., 0.f);
	ModeOutliner->Tick(FGeometry(), 0., 0.f);
	const_cast<STreeView<FSceneOutlinerTreeItemPtr>&>(ModeOutliner->GetTree()).SetRootItemsSource(&ModeRoots);
	TestFalse(TEXT("The mode-only fixture has no world tree item"),
		ModeOutliner->GetTreeItem(FObjectKey(World), true).IsValid());
	TestEqual(TEXT("The mode root identifies the world without actor hierarchy item types"),
		FNavigationObjectResolver::GetOutlinerWorld(*ModeOutliner), World);
	GEditor->DestroyWorldContext(World);
	bHasWorldContext = false;
	TestNull(TEXT("A visible item's world must still belong to an editor context"),
		FNavigationObjectResolver::GetOutlinerWorld(*Outliner));
	TestNull(TEXT("A mode root must still belong to an editor world context"),
		FNavigationObjectResolver::GetOutlinerWorld(*ModeOutliner));
	return !HasAnyErrors();
}


#endif
