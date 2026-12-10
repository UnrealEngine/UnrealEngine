// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "Containers/Ticker.h"
#include "DataStorage/Features.h"
#include "Editor.h"
#include "EditorActorFolders.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Factories/TedsEditorHierarchyFactory.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "ScopedTransaction.h"
#include "WorldPartition/WorldPartition.h"
#include "WorldPartition/WorldPartitionEditorLoaderAdapter.h"

/**
 * Scripted editor workflows against the live EditorObjectHierarchy, for the Legacy vs. Relations A/B (start the editor with
 * TEDS.Feature.ObjectHierarchy.UseRelationsBackend=0 and =1 and diff the "WF|" lines of the two runs). Every step mutates the editor
 * world the way a user would, waits for TEDS to sync, then dumps the part of the hierarchy that the workflow touched as
 * "WF|<step>|<parent> > <child>" lines, sorted, so sibling order doesn't matter. Uses whatever map is open; the World Partition step only
 * runs on a partitioned world.
 */
namespace UE::Editor::DataStorage::Tests::ObjectHierarchyWorkflow
{
	static const TCHAR* Prefix = TEXT("TedsWF_");

	// Lets a recorded run hold each step on screen longer. Steps never wait fewer frames than they ask for.
	static TAutoConsoleVariable<int32> CVarFramesPerStep(TEXT("TEDS.Test.ObjectHierarchyWorkflow.FramesPerStep"), 6,
		TEXT("Minimum number of frames TEDS.Hierarchy.ObjectHierarchy.Workflow waits after each step before dumping the hierarchy."));

	static FString RowLabel(const ICoreProvider& Storage, RowHandle Row)
	{
		if (Row == InvalidRowHandle)
		{
			return TEXT("<none>");
		}
		if (const FTypedElementLabelColumn* Label = Storage.GetColumn<FTypedElementLabelColumn>(Row))
		{
			return Label->Label;
		}
		if (const FTypedElementUObjectColumn* Object = Storage.GetColumn<FTypedElementUObjectColumn>(Row); Object && Object->Object.IsValid())
		{
			return Object->Object->GetName();
		}
		return TEXT("<unlabelled>");
	}

	struct FStep
	{
		FString Name;
		TFunction<void()> Run;
		int32 FramesAfter = 6;
	};
}

namespace UE::Editor::DataStorage::Tests
{
	using namespace UE::Editor::DataStorage::Tests::ObjectHierarchyWorkflow;

	// Only logs the hierarchy for diffing a run with the cvar at 0 against one at 1, and changes the open map (actors, folders, undo/redo,
	// PIE), so it isn't part of regular automation passes. Run it with "Automation SetFilter Stress" followed by
	// "Automation RunTests TEDS.Hierarchy.ObjectHierarchy.Workflow".
	BEGIN_DEFINE_SPEC(TedsObjectHierarchyWorkflowFixture, "TEDS.Hierarchy.ObjectHierarchy.Workflow", EAutomationTestFlags::EditorContext | EAutomationTestFlags::StressFilter)
		ICoreProvider* Storage = nullptr;
		ICompatibilityProvider* Compat = nullptr;
		FHierarchyHandle Hierarchy;
		TWeakObjectPtr<UWorld> World;
		TMap<FString, TWeakObjectPtr<AActor>> Actors;
		UWorldPartitionEditorLoaderAdapter* LoaderAdapter = nullptr;

		AActor* Spawn(const FString& Name)
		{
			FActorSpawnParameters Params;
			Params.Name = MakeUniqueObjectName(World->PersistentLevel, AStaticMeshActor::StaticClass(), FName(*(FString(Prefix) + Name)));
			AActor* Actor = World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FTransform::Identity, Params);
			Actor->SetActorLabel(FString(Prefix) + Name);
			Actors.Add(Name, Actor);
			return Actor;
		}

		AActor* Get(const FString& Name) const
		{
			const TWeakObjectPtr<AActor>* Found = Actors.Find(Name);
			return Found ? Found->Get() : nullptr;
		}

		/** Dumps every hierarchy edge below the world that involves a workflow actor or a workflow folder. */
		void Dump(const FString& Step, UWorld* InWorld, bool bOnlyWorkflowRows = true)
		{
			TArray<FString> Lines;
			int32 Total = 0;
			const RowHandle WorldRow = Compat->FindRowWithCompatibleObject(InWorld);
			if (WorldRow == InvalidRowHandle)
			{
				AddInfo(FString::Printf(TEXT("WF|%s|<world has no row>"), *Step));
				return;
			}
			Storage->WalkDepthFirst(Hierarchy, WorldRow, [this, &Lines, &Total, bOnlyWorkflowRows](const ICoreProvider& Context, RowHandle Owner, RowHandle Target)
				{
					++Total;
					const FString OwnerLabel = RowLabel(Context, Owner);
					const FString TargetLabel = RowLabel(Context, Target);
					if (!bOnlyWorkflowRows || OwnerLabel.Contains(TEXT("TedsWF")) || TargetLabel.Contains(TEXT("TedsWF")))
					{
						Lines.Add(FString::Printf(TEXT("%s > %s"), *OwnerLabel, *TargetLabel));
					}
				});
			Lines.Sort();
			for (const FString& Line : Lines)
			{
				AddInfo(FString::Printf(TEXT("WF|%s|%s"), *Step, *Line));
			}
			// The total includes the map's own content; it's compared between backends on the same map.
			AddInfo(FString::Printf(TEXT("WF|%s|#workflow-edges=%d total-rows-under-world=%d"), *Step, Lines.Num(), Total));
		}

		void DumpParents(const FString& Step)
		{
			TArray<FString> Lines;
			for (const TPair<FString, TWeakObjectPtr<AActor>>& Pair : Actors)
			{
				if (AActor* Actor = Pair.Value.Get())
				{
					const RowHandle Row = Compat->FindRowWithCompatibleObject(Actor);
					Lines.Add(FString::Printf(TEXT("parent(%s)=%s"), *Pair.Key, *RowLabel(*Storage, Storage->GetParentRow(Hierarchy, Row))));
				}
			}
			Lines.Sort();
			for (const FString& Line : Lines)
			{
				AddInfo(FString::Printf(TEXT("WF|%s|%s"), *Step, *Line));
			}
		}

		void RunSteps(TSharedRef<TArray<FStep>> Steps, const FDoneDelegate& Done)
		{
			struct FState { int32 Index = 0; int32 Wait = 0; bool bRan = false; double Start = 0.0; };
			TSharedRef<FState> State = MakeShared<FState>();
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this, Steps, State, Done](float)
			{
				if (!Steps->IsValidIndex(State->Index))
				{
					Done.Execute();
					return false;
				}
				FStep& Step = (*Steps)[State->Index];
				if (!State->bRan)
				{
					State->Start = FPlatformTime::Seconds();
					Step.Run();
					State->bRan = true;
					State->Wait = FMath::Max(Step.FramesAfter, CVarFramesPerStep.GetValueOnGameThread());
					return true;
				}
				if (--State->Wait > 0)
				{
					return true;
				}
				AddInfo(FString::Printf(TEXT("WF|%s|#step-wall-ms=%.1f"), *Step.Name, (FPlatformTime::Seconds() - State->Start) * 1000.0));
				Dump(Step.Name, World.Get());
				DumpParents(Step.Name);
				State->bRan = false;
				++State->Index;
				return true;
			}), 0.0f);
		}

	END_DEFINE_SPEC(TedsObjectHierarchyWorkflowFixture)

	void TedsObjectHierarchyWorkflowFixture::Define()
	{
		BeforeEach([this]()
		{
			Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
			Compat = GetMutableDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
			Hierarchy = Storage->FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName);
			World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
			const IConsoleVariable* Backend = IConsoleManager::Get().FindConsoleVariable(TEXT("TEDS.Feature.ObjectHierarchy.UseRelationsBackend"));
			AddInfo(FString::Printf(TEXT("WF|config|backend=%s map=%s"), (Backend && Backend->GetBool()) ? TEXT("Relations") : TEXT("Legacy"),
				World.IsValid() ? *World->GetMapName() : TEXT("<none>")));
		});

		LatentIt("Outliner workflows: folders, attach, delete, undo/redo, PIE, World Partition", EAsyncExecution::TaskGraphMainTick, [this](const FDoneDelegate& Done)
		{
			if (!World.IsValid() || !Storage->IsValidHierarchyHandle(Hierarchy))
			{
				AddError(TEXT("No editor world or EditorObjectHierarchy."));
				Done.Execute();
				return;
			}
			TSharedRef<TArray<FStep>> Steps = MakeShared<TArray<FStep>>();
			auto Add = [Steps](const TCHAR* Name, TFunction<void()> Run, int32 Frames = 6) { Steps->Add({ Name, MoveTemp(Run), Frames }); };

			Add(TEXT("00-baseline"), [] {});
			Add(TEXT("01-spawn"), [this]
			{
				FScopedTransaction Transaction(NSLOCTEXT("TedsWF", "Spawn", "TedsWF spawn"));
				for (const TCHAR* Name : { TEXT("A"), TEXT("B"), TEXT("C"), TEXT("D"), TEXT("E") })
				{
					Spawn(Name);
				}
			});
			Add(TEXT("02-folders"), [this]
			{
				FScopedTransaction Transaction(NSLOCTEXT("TedsWF", "Folders", "TedsWF folders"));
				Get(TEXT("A"))->SetFolderPath(TEXT("TedsWF_F1"));
				Get(TEXT("B"))->SetFolderPath(TEXT("TedsWF_F1/TedsWF_F2"));
				Get(TEXT("C"))->SetFolderPath(TEXT("TedsWF_F1/TedsWF_F2"));
			});
			Add(TEXT("03-rename-folder"), [this]
			{
				const FFolder::FRootObject Root = Get(TEXT("A"))->GetFolderRootObject();
				FScopedTransaction Transaction(NSLOCTEXT("TedsWF", "Rename", "TedsWF rename"));
				FActorFolders::Get().RenameFolderInWorld(*World, FFolder(Root, TEXT("TedsWF_F1")), FFolder(Root, TEXT("TedsWF_F3")));
			});
			Add(TEXT("04-attach"), [this]
			{
				FScopedTransaction Transaction(NSLOCTEXT("TedsWF", "Attach", "TedsWF attach"));
				GEditor->ParentActors(Get(TEXT("A")), Get(TEXT("D")), NAME_None);
				GEditor->ParentActors(Get(TEXT("D")), Get(TEXT("E")), NAME_None);
			});
			Add(TEXT("05-detach"), [this]
			{
				FScopedTransaction Transaction(NSLOCTEXT("TedsWF", "Detach", "TedsWF detach"));
				Get(TEXT("E"))->DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
			});
			Add(TEXT("06-undo-detach"), [] { GEditor->UndoTransaction(); });
			Add(TEXT("07-redo-detach"), [] { GEditor->RedoTransaction(); });
			Add(TEXT("08-move-to-folder"), [this]
			{
				FScopedTransaction Transaction(NSLOCTEXT("TedsWF", "Move", "TedsWF move"));
				Get(TEXT("E"))->SetFolderPath(TEXT("TedsWF_F3/TedsWF_F2"));
			});
			Add(TEXT("09-undo-move"), [] { GEditor->UndoTransaction(); });
			Add(TEXT("10-delete-folder"), [this]
			{
				const FFolder::FRootObject Root = Get(TEXT("A"))->GetFolderRootObject();
				FScopedTransaction Transaction(NSLOCTEXT("TedsWF", "DeleteFolder", "TedsWF delete folder"));
				FActorFolders::Get().DeleteFolder(*World, FFolder(Root, TEXT("TedsWF_F3/TedsWF_F2")));
			});
			Add(TEXT("11-undo-delete-folder"), [] { GEditor->UndoTransaction(); });
			Add(TEXT("12-delete-parent-with-children"), [this]
			{
				FScopedTransaction Transaction(NSLOCTEXT("TedsWF", "DeleteParent", "TedsWF delete parent"));
				World->EditorDestroyActor(Get(TEXT("A")), true);
			});
			Add(TEXT("13-undo-delete-parent"), [] { GEditor->UndoTransaction(); });
			Add(TEXT("14-redo-delete-parent"), [] { GEditor->RedoTransaction(); });
			Add(TEXT("15-undo-delete-parent-again"), [] { GEditor->UndoTransaction(); });
			Add(TEXT("16-pie-start"), [this]
			{
				FRequestPlaySessionParams Params;
				Params.WorldType = EPlaySessionWorldType::PlayInEditor;
				GEditor->RequestPlaySession(Params);
			}, 90);
			Add(TEXT("17-pie-dump"), [this]
			{
				if (UWorld* PlayWorld = GEditor->PlayWorld)
				{
					Dump(TEXT("17-pie-world"), PlayWorld);
				}
				else
				{
					AddWarning(TEXT("PIE didn't start; PIE steps skipped."));
				}
			}, 2);
			Add(TEXT("18-pie-stop"), [] { GEditor->RequestEndPlayMap(); }, 60);
			Add(TEXT("19-wp-load-region"), [this]
			{
				if (UWorldPartition* WorldPartition = World->GetWorldPartition())
				{
					LoaderAdapter = WorldPartition->CreateLoadedEditorRegion(FBox(FVector(-25600.0), FVector(25600.0)), /*bInUserCreated*/ false,
						NSLOCTEXT("TedsWF", "Region", "TedsWF region"));
				}
				else
				{
					AddInfo(TEXT("WF|19-wp-load-region|not a World Partition map, skipped"));
				}
			}, 30);
			Add(TEXT("20-wp-unload-region"), [this]
			{
				if (UWorldPartition* WorldPartition = World->GetWorldPartition(); WorldPartition && LoaderAdapter)
				{
					LoaderAdapter->GetLoaderAdapter()->Unload();
					WorldPartition->ReleaseEditorLoaderAdapter(LoaderAdapter);
					LoaderAdapter = nullptr;
				}
			}, 30);
			Add(TEXT("21-cleanup"), [this]
			{
				for (const TPair<FString, TWeakObjectPtr<AActor>>& Pair : Actors)
				{
					if (AActor* Actor = Pair.Value.Get())
					{
						World->EditorDestroyActor(Actor, true);
					}
				}
			});
			RunSteps(Steps, Done);
		});
	}
}

#endif // WITH_TESTS
