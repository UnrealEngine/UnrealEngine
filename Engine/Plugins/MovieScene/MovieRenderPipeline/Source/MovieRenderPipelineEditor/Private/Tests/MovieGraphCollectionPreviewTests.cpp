// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Graph/MovieGraphCollectionPreviewSubsystem.h"
#include "Graph/MovieEdGraph.h"
#include "Graph/MovieEdGraphNode.h"
#include "Graph/MovieGraphConfig.h"
#include "Graph/MovieGraphConfigFactory.h"
#include "Graph/MovieGraphRenderLayerSubsystem.h"
#include "Graph/Nodes/MovieGraphCollectionNode.h"
#include "Graph/Nodes/MovieGraphRenderLayerNode.h"

#include "AssetToolsModule.h"
#include "Components/StaticMeshComponent.h"
#include "EdGraph/EdGraphNode.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Editor/Transactor.h"
#include "EditorActorFolders.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Folder.h"
#include "IAssetTools.h"
#include "LevelEditorViewport.h"
#include "Math/PerspectiveMatrix.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "ObjectTools.h"
#include "SceneView.h"
#include "SceneViewExtension.h"
#include "SceneViewExtensionContext.h"
#include "Selection.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Templates/Function.h"
#include "ToolMenu.h"
#include "ToolMenuSection.h"
#include "ToolMenus.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "ShowFlags/LightingShowFlags.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MovieGraph::CollectionPreview::Tests
{
	/** Accesses internal preview state for the subsystem's automation tests. */
	struct FSubsystemTestAccessor
	{
		static const TSet<FPrimitiveComponentId>& GetPreviewPrimitiveIds(const UMovieGraphCollectionPreviewSubsystem& InSubsystem)
		{
			return InSubsystem.GetPreviewPrimitiveIds();
		}

		static void GetLastEvaluationCounts(const UMovieGraphCollectionPreviewSubsystem& InSubsystem, int32& OutNumActors, int32& OutNumComponents)
		{
			InSubsystem.GetLastEvaluationCounts(OutNumActors, OutNumComponents);
		}

		static UWorld* GetPreviewWorld(const UMovieGraphCollectionPreviewSubsystem& InSubsystem)
		{
			return InSubsystem.GetPreviewWorld();
		}

		static TSharedPtr<ISceneViewExtension, ESPMode::ThreadSafe> GetViewExtension(const UMovieGraphCollectionPreviewSubsystem& InSubsystem)
		{
			return InSubsystem.GetViewExtension();
		}

	};

	/**
	 * Spawns uniquely labelled, transient static mesh actors into the editor world. On destruction, stops any preview, destroys the actors, and
	 * restores the world package's dirty flag.
	 */
	class FScopedPreviewTestScene
	{
	public:
		FScopedPreviewTestScene()
		{
			World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
			Subsystem = GEditor ? GEditor->GetEditorSubsystem<UMovieGraphCollectionPreviewSubsystem>() : nullptr;
			LabelPrefix = FString::Printf(TEXT("CollectionPreviewTest_%s_"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));

			if (World)
			{
				bWasWorldDirty = World->GetPackage()->IsDirty();
			}

		}

		~FScopedPreviewTestScene()
		{
			if (Subsystem)
			{
				Subsystem->StopPreview();
			}

			if (World)
			{
				for (const TWeakObjectPtr<AActor>& Actor : SpawnedActors)
				{
					if (Actor.IsValid())
					{
						World->DestroyActor(Actor.Get());
					}
				}

				World->GetPackage()->SetDirtyFlag(bWasWorldDirty);
			}
		}

		bool IsValid() const
		{
			return World && Subsystem;
		}

		AStaticMeshActor* SpawnActor(const FString& InLabelSuffix)
		{
			FActorSpawnParameters SpawnParameters;
			SpawnParameters.ObjectFlags = RF_Transient;
			AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(SpawnParameters);
			constexpr bool bMarkDirty = false;
			Actor->SetActorLabel(GetLabel(InLabelSuffix), bMarkDirty);
			if (UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")))
			{
				Actor->GetStaticMeshComponent()->SetStaticMesh(Cube);
			}

			SpawnedActors.Add(Actor);
			return Actor;
		}

		FString GetLabel(const FString& InLabelSuffix) const
		{
			return LabelPrefix + InLabelSuffix;
		}

	public:
		UWorld* World = nullptr;
		UMovieGraphCollectionPreviewSubsystem* Subsystem = nullptr;

	private:
		FString LabelPrefix;
		TArray<TWeakObjectPtr<AActor>> SpawnedActors;
		bool bWasWorldDirty = false;
	};

	/** Creates a collection with one condition group containing an Actor Name query. */
	UMovieGraphCollection* CreateActorNameCollection(const FString& InWildcardSearch, UMovieGraphCollection* InCollection = nullptr)
	{
		UMovieGraphCollection* Collection = InCollection ? InCollection : NewObject<UMovieGraphCollection>(GetTransientPackage());
		UMovieGraphConditionGroup* ConditionGroup = Collection->AddConditionGroup();
		UMovieGraphConditionGroupQuery_ActorName* ActorNameQuery =
			Cast<UMovieGraphConditionGroupQuery_ActorName>(ConditionGroup->AddQuery(UMovieGraphConditionGroupQuery_ActorName::StaticClass()));
		ActorNameQuery->WildcardSearch = InWildcardSearch;
		return Collection;
	}

	/** Gets the first Actor Name query in the collection. */
	UMovieGraphConditionGroupQuery_ActorName* GetActorNameQuery(const UMovieGraphCollection* InCollection)
	{
		for (const UMovieGraphConditionGroup* ConditionGroup : InCollection->GetConditionGroups())
		{
			for (UMovieGraphConditionGroupQueryBase* Query : ConditionGroup->GetQueries())
			{
				if (UMovieGraphConditionGroupQuery_ActorName* ActorNameQuery = Cast<UMovieGraphConditionGroupQuery_ActorName>(Query))
				{
					return ActorNameQuery;
				}
			}
		}

		return nullptr;
	}

	TSet<FPrimitiveComponentId> GetPrimitiveIds(const TArray<const UPrimitiveComponent*>& InComponents)
	{
		TSet<FPrimitiveComponentId> PrimitiveIds;
		for (const UPrimitiveComponent* Component : InComponents)
		{
			PrimitiveIds.Add(Component->GetPrimitiveSceneId());
		}

		return PrimitiveIds;
	}

	bool AreSetsEqual(const TSet<FPrimitiveComponentId>& InA, const TSet<FPrimitiveComponentId>& InB)
	{
		return (InA.Num() == InB.Num()) && InA.Includes(InB);
	}

	/** Finds the viewport of a level editor viewport client, if the level editor has one. */
	FViewport* FindLevelEditorViewport()
	{
		for (const FLevelEditorViewportClient* LevelViewportClient : GEditor->GetLevelViewportClients())
		{
			if (LevelViewportClient && LevelViewportClient->Viewport)
			{
				return LevelViewportClient->Viewport;
			}
		}

		return nullptr;
	}

	/** A view family and a single view of a scene, set up the way a level editor viewport would before view extensions run. */
	class FTestSceneView
	{
	public:
		explicit FTestSceneView(FSceneInterface* InScene)
			: ViewFamily(FSceneViewFamily::ConstructionValues(nullptr, InScene, FEngineShowFlags(ESFIM_Editor)))
		{
			FSceneViewInitOptions ViewInitOptions;
			ViewInitOptions.ViewFamily = &ViewFamily;
			ViewInitOptions.SetViewRectangle(FIntRect(0, 0, 64, 64));
			ViewInitOptions.ViewOrigin = FVector::ZeroVector;
			ViewInitOptions.ViewRotationMatrix = FMatrix::Identity;
			ViewInitOptions.ProjectionMatrix = FReversedZPerspectiveMatrix(UE_HALF_PI * 0.5f, 1.f, 1.f, 10.f);

			View = new FSceneView(ViewInitOptions);
			ViewFamily.Views.Add(View);
		}

		FSceneViewFamilyContext ViewFamily;

		/** Owned by ViewFamily. */
		FSceneView* View = nullptr;
	};
}

/**
 * Evaluation produces the right primitive ids:
 * 1) An actor query matches all of the matched actor's primitives, and none of the other actor's
 * 2) A component-only query adds just the matched component, not its actor's other primitives
 * 3) Evaluation counts are reported
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphCollectionPreviewEvaluationTest, "VirtualProduction.MovieGraph.CollectionPreview.EvaluationToPrimitiveIds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMovieGraphCollectionPreviewEvaluationTest::RunTest(const FString& Parameters)
{
	using namespace UE::MovieGraph::CollectionPreview::Tests;

	FScopedPreviewTestScene Scene;
	if (!Scene.IsValid())
	{
		AddError(TEXT("No editor world or collection preview subsystem."));
		return false;
	}

	AStaticMeshActor* ActorA = Scene.SpawnActor(TEXT("A"));
	AStaticMeshActor* ActorB = Scene.SpawnActor(TEXT("B"));

	const FName ExtraComponentName = *FString::Printf(TEXT("CollectionPreviewTestComponent_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	UStaticMeshComponent* ExtraComponentOnB = NewObject<UStaticMeshComponent>(ActorB, ExtraComponentName, RF_Transient);
	ExtraComponentOnB->SetupAttachment(ActorB->GetRootComponent());
	ExtraComponentOnB->RegisterComponent();

	UMovieGraphCollection* Collection = CreateActorNameCollection(Scene.GetLabel(TEXT("A")));
	Scene.Subsystem->StartPreview(Collection, EMovieGraphCollectionPreviewMode::Isolate);

	TestEqual(TEXT("The collection is previewed"), Scene.Subsystem->GetPreviewedCollection(), Collection);
	TestEqual(TEXT("The preview mode is Isolate"), Scene.Subsystem->GetPreviewMode(), EMovieGraphCollectionPreviewMode::Isolate);
	TestEqual(TEXT("The preview is evaluated against the editor world"), FSubsystemTestAccessor::GetPreviewWorld(*Scene.Subsystem), Scene.World);
	TestTrue(TEXT("Only the matched actor's primitive is previewed"),
		AreSetsEqual(FSubsystemTestAccessor::GetPreviewPrimitiveIds(*Scene.Subsystem), GetPrimitiveIds({ ActorA->GetStaticMeshComponent() })));

	int32 NumActors = 0;
	int32 NumComponents = 0;
	FSubsystemTestAccessor::GetLastEvaluationCounts(*Scene.Subsystem, NumActors, NumComponents);
	TestEqual(TEXT("One actor matched"), NumActors, 1);
	TestEqual(TEXT("No components matched"), NumComponents, 0);

	const FMovieGraphEvaluationResult EvaluationResult = Scene.Subsystem->GetPreviewEvaluationResult();
	TestTrue(TEXT("The evaluation result has the matched actor"), (EvaluationResult.MatchingActors.Num() == 1) && EvaluationResult.MatchingActors.Contains(ActorA));

	// Add a component-only condition group: the extra component on B matches, but B's own mesh doesn't
	UMovieGraphConditionGroup* ComponentGroup = Collection->AddConditionGroup();
	UMovieGraphConditionGroupQuery_ComponentName* ComponentNameQuery =
		Cast<UMovieGraphConditionGroupQuery_ComponentName>(ComponentGroup->AddQuery(UMovieGraphConditionGroupQuery_ComponentName::StaticClass()));
	ComponentNameQuery->ComponentNames = ExtraComponentName.ToString();
	ComponentNameQuery->bOnlyMatchComponents = true;

	// Re-starting the preview evaluates immediately
	Scene.Subsystem->StartPreview(Collection, EMovieGraphCollectionPreviewMode::Isolate);
	TestTrue(TEXT("A matched component is previewed without the rest of its actor"),
		AreSetsEqual(FSubsystemTestAccessor::GetPreviewPrimitiveIds(*Scene.Subsystem), GetPrimitiveIds({ ActorA->GetStaticMeshComponent(), ExtraComponentOnB })));
	TestFalse(TEXT("The unmatched mesh of the component's actor is not previewed"),
		FSubsystemTestAccessor::GetPreviewPrimitiveIds(*Scene.Subsystem).Contains(ActorB->GetStaticMeshComponent()->GetPrimitiveSceneId()));

	FSubsystemTestAccessor::GetLastEvaluationCounts(*Scene.Subsystem, NumActors, NumComponents);
	TestEqual(TEXT("One actor matched after adding the component group"), NumActors, 1);
	TestEqual(TEXT("One component matched after adding the component group"), NumComponents, 1);

	Scene.Subsystem->StopPreview();
	TestNull(TEXT("No collection is previewed after stopping"), Scene.Subsystem->GetPreviewedCollection());
	TestTrue(TEXT("No primitive ids are kept after stopping"), FSubsystemTestAccessor::GetPreviewPrimitiveIds(*Scene.Subsystem).IsEmpty());
	TestTrue(TEXT("The evaluation result is empty after stopping"), Scene.Subsystem->GetPreviewEvaluationResult().MatchingActors.IsEmpty());

	return true;
}

/**
 * Previewing never modifies the level: hidden flags, the world package's dirty state, and the undo buffer are the same before and after
 * starting, re-evaluating, switching, and stopping previews.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphCollectionPreviewNonDestructiveTest, "VirtualProduction.MovieGraph.CollectionPreview.NonDestructive",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMovieGraphCollectionPreviewNonDestructiveTest::RunTest(const FString& Parameters)
{
	using namespace UE::MovieGraph::CollectionPreview::Tests;

	FScopedPreviewTestScene Scene;
	if (!Scene.IsValid() || !GEditor->Trans)
	{
		AddError(TEXT("No editor world, collection preview subsystem, or transaction buffer."));
		return false;
	}

	Scene.SpawnActor(TEXT("A"));
	Scene.SpawnActor(TEXT("B"));
	UMovieGraphCollection* Collection = CreateActorNameCollection(Scene.GetLabel(TEXT("A")));

	struct FActorState
	{
		bool bHidden = false;
		bool bTemporarilyHiddenInEditor = false;
		bool bHiddenInEditor = false;
		TArray<bool> ComponentsHiddenInGame;
		TArray<bool> ComponentsVisible;

		bool operator==(const FActorState& InOther) const
		{
			return (bHidden == InOther.bHidden)
				&& (bTemporarilyHiddenInEditor == InOther.bTemporarilyHiddenInEditor)
				&& (bHiddenInEditor == InOther.bHiddenInEditor)
				&& (ComponentsHiddenInGame == InOther.ComponentsHiddenInGame)
				&& (ComponentsVisible == InOther.ComponentsVisible);
		}
	};

	auto CaptureState = [&Scene]()
	{
		TMap<const AActor*, FActorState> States;
		for (TActorIterator<AActor> ActorIt(Scene.World); ActorIt; ++ActorIt)
		{
			const AActor* Actor = *ActorIt;
			FActorState& State = States.Add(Actor);
			State.bHidden = Actor->IsHidden();
			State.bTemporarilyHiddenInEditor = Actor->IsTemporarilyHiddenInEditor();
			State.bHiddenInEditor = Actor->IsHiddenEd();

			const TInlineComponentArray<UPrimitiveComponent*> PrimitiveComponents(Actor);
			for (const UPrimitiveComponent* PrimitiveComponent : PrimitiveComponents)
			{
				State.ComponentsHiddenInGame.Add(PrimitiveComponent->bHiddenInGame);
				State.ComponentsVisible.Add(PrimitiveComponent->GetVisibleFlag());
			}
		}

		return States;
	};

	const TMap<const AActor*, FActorState> StatesBefore = CaptureState();
	const bool bWasDirty = Scene.World->GetPackage()->IsDirty();
	const int32 UndoQueueLengthBefore = GEditor->Trans->GetQueueLength();

	for (const EMovieGraphCollectionPreviewMode Mode : { EMovieGraphCollectionPreviewMode::Isolate, EMovieGraphCollectionPreviewMode::Hide })
	{
		Scene.Subsystem->StartPreview(Collection, Mode);
		Scene.Subsystem->RefreshPreview();
		TestFalse(TEXT("The refreshed snapshot is up to date"), Scene.Subsystem->IsPreviewOutOfDate());
		TestEqual(TEXT("The previewed collection has one primitive"), FSubsystemTestAccessor::GetPreviewPrimitiveIds(*Scene.Subsystem).Num(), 1);
	}

	Scene.Subsystem->StopPreview();

	const TMap<const AActor*, FActorState> StatesAfter = CaptureState();
	TestEqual(TEXT("No actors were added or removed"), StatesAfter.Num(), StatesBefore.Num());
	for (const TPair<const AActor*, FActorState>& StateBefore : StatesBefore)
	{
		const FActorState* StateAfter = StatesAfter.Find(StateBefore.Key);
		TestTrue(FString::Printf(TEXT("Visibility state of '%s' is unchanged"), *StateBefore.Key->GetActorLabel()), StateAfter && (*StateAfter == StateBefore.Value));
	}

	TestEqual(TEXT("The world package's dirty state is unchanged"), Scene.World->GetPackage()->IsDirty(), bWasDirty);
	TestEqual(TEXT("No transactions were recorded"), GEditor->Trans->GetQueueLength(), UndoQueueLengthBefore);

	return true;
}

/**
 * The view extension:
 * 1) Is never active for scene-only contexts (MRG/MRQ renders), or for viewports that aren't level editor viewports
 * 2) Is active for level editor viewports while a preview is active, and inactive once it stops
 * 3) Isolate sets (or intersects) ShowOnlyPrimitives; Hide appends to HiddenPrimitives; neither touches views of other scenes
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphCollectionPreviewViewExtensionTest, "VirtualProduction.MovieGraph.CollectionPreview.ViewExtension",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMovieGraphCollectionPreviewViewExtensionTest::RunTest(const FString& Parameters)
{
	using namespace UE::MovieGraph::CollectionPreview::Tests;

	FScopedPreviewTestScene Scene;
	if (!Scene.IsValid() || !Scene.World->Scene)
	{
		AddError(TEXT("No editor world (with a scene) or collection preview subsystem."));
		return false;
	}

	const TSharedPtr<ISceneViewExtension, ESPMode::ThreadSafe> ViewExtension = FSubsystemTestAccessor::GetViewExtension(*Scene.Subsystem);
	if (!ViewExtension.IsValid())
	{
		AddError(TEXT("The subsystem has no view extension."));
		return false;
	}

	AStaticMeshActor* ActorA = Scene.SpawnActor(TEXT("A"));
	AStaticMeshActor* ActorB = Scene.SpawnActor(TEXT("B"));
	UMovieGraphCollection* Collection = CreateActorNameCollection(Scene.GetLabel(TEXT("A")));
	const FPrimitiveComponentId IdA = ActorA->GetStaticMeshComponent()->GetPrimitiveSceneId();
	const FPrimitiveComponentId IdB = ActorB->GetStaticMeshComponent()->GetPrimitiveSceneId();

	FViewport* LevelViewport = FindLevelEditorViewport();

	TestFalse(TEXT("Inactive for a level viewport when there's no preview"), LevelViewport && ViewExtension->IsActiveThisFrame(FSceneViewExtensionContext(LevelViewport)));

	Scene.Subsystem->StartPreview(Collection, EMovieGraphCollectionPreviewMode::Isolate);

	TestFalse(TEXT("Inactive for a scene-only context (how MRG and MRQ gather extensions)"), ViewExtension->IsActiveThisFrame(FSceneViewExtensionContext(Scene.World->Scene)));
	TestFalse(TEXT("Inactive for an empty context"), ViewExtension->IsActiveThisFrame(FSceneViewExtensionContext()));
	if (LevelViewport)
	{
		TestTrue(TEXT("Active for a level editor viewport while previewing"), ViewExtension->IsActiveThisFrame(FSceneViewExtensionContext(LevelViewport)));
	}
	else
	{
		AddInfo(TEXT("No level editor viewport exists; skipping the level viewport activation check."));
	}

	// Isolate
	{
		FTestSceneView TestView(Scene.World->Scene);
		ViewExtension->SetupView(TestView.ViewFamily, *TestView.View);
		TestTrue(TEXT("Isolate sets ShowOnlyPrimitives"), TestView.View->ShowOnlyPrimitives.IsSet());
		TestTrue(TEXT("Isolate shows only the matched primitive"),
			TestView.View->ShowOnlyPrimitives.IsSet() && AreSetsEqual(TestView.View->ShowOnlyPrimitives.GetValue(), { IdA }));
		TestTrue(TEXT("Isolate doesn't hide anything"), TestView.View->HiddenPrimitives.IsEmpty());
	}

	// Isolate intersects with an isolation that's already set up for the view
	{
		FTestSceneView TestView(Scene.World->Scene);
		TestView.View->ShowOnlyPrimitives = TSet<FPrimitiveComponentId>({ IdB });
		ViewExtension->SetupView(TestView.ViewFamily, *TestView.View);
		TestTrue(TEXT("Isolate intersects an existing ShowOnlyPrimitives"),
			TestView.View->ShowOnlyPrimitives.IsSet() && TestView.View->ShowOnlyPrimitives->IsEmpty());
	}

	// A view of a different scene (eg, PIE in a level viewport) is left alone
	{
		FTestSceneView TestView(Scene.World->Scene);
		FSceneInterface* PreviewScene = TestView.ViewFamily.Scene;
		TestView.ViewFamily.Scene = nullptr;
		ViewExtension->SetupView(TestView.ViewFamily, *TestView.View);
		TestView.ViewFamily.Scene = PreviewScene;
		TestFalse(TEXT("Views of other scenes aren't isolated"), TestView.View->ShowOnlyPrimitives.IsSet());
		TestTrue(TEXT("Views of other scenes aren't hidden"), TestView.View->HiddenPrimitives.IsEmpty());
	}

	// Hide
	Scene.Subsystem->StartPreview(Collection, EMovieGraphCollectionPreviewMode::Hide);
	{
		FTestSceneView TestView(Scene.World->Scene);
		TestView.View->HiddenPrimitives.Add(IdB);
		ViewExtension->SetupView(TestView.ViewFamily, *TestView.View);
		TestTrue(TEXT("Hide appends to the existing hidden primitives"), AreSetsEqual(TestView.View->HiddenPrimitives, { IdA, IdB }));
		TestFalse(TEXT("Hide doesn't isolate"), TestView.View->ShowOnlyPrimitives.IsSet());
	}

	Scene.Subsystem->StopPreview();
	TestFalse(TEXT("Inactive for a level viewport after the preview stops"), LevelViewport && ViewExtension->IsActiveThisFrame(FSceneViewExtensionContext(LevelViewport)));
	{
		FTestSceneView TestView(Scene.World->Scene);
		ViewExtension->SetupView(TestView.ViewFamily, *TestView.View);
		TestFalse(TEXT("A stopped preview doesn't isolate"), TestView.View->ShowOnlyPrimitives.IsSet());
		TestTrue(TEXT("A stopped preview doesn't hide"), TestView.View->HiddenPrimitives.IsEmpty());
	}

	return true;
}

/**
 * The preview clears itself:
 * 1) When the collection is destroyed
 * 2) When the collection's node is removed from its graph
 * 3) On a new map (but not on a map rebuild), or when the previewed world is cleaned up
 * 4) When a matched actor is deleted, its primitive id is dropped on manual refresh
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphCollectionPreviewLifetimeTest, "VirtualProduction.MovieGraph.CollectionPreview.Lifetime",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMovieGraphCollectionPreviewLifetimeTest::RunTest(const FString& Parameters)
{
	using namespace UE::MovieGraph::CollectionPreview::Tests;

	FScopedPreviewTestScene Scene;
	if (!Scene.IsValid())
	{
		AddError(TEXT("No editor world or collection preview subsystem."));
		return false;
	}

	AStaticMeshActor* ActorA = Scene.SpawnActor(TEXT("A"));
	const FString LabelA = Scene.GetLabel(TEXT("A"));

	// Destroyed collection
	{
		UMovieGraphCollection* Collection = CreateActorNameCollection(LabelA);
		Scene.Subsystem->StartPreview(Collection, EMovieGraphCollectionPreviewMode::Isolate);
		Scene.Subsystem->Tick(0.f);
		TestEqual(TEXT("A valid collection keeps previewing"), Scene.Subsystem->GetPreviewedCollection(), Collection);

		Collection->MarkAsGarbage();
		Scene.Subsystem->Tick(0.f);
		TestNull(TEXT("A destroyed collection is no longer previewed"), Scene.Subsystem->GetPreviewedCollection());
		TestTrue(TEXT("A destroyed collection's primitive ids are dropped"), FSubsystemTestAccessor::GetPreviewPrimitiveIds(*Scene.Subsystem).IsEmpty());
		TestFalse(TEXT("The subsystem stops ticking once the preview is cleared"), Scene.Subsystem->IsTickable());
	}

	// Node removed from its graph
	{
		UMovieGraphConfig* Graph = NewObject<UMovieGraphConfig>(GetTransientPackage(), NAME_None, RF_Transient);
		UMovieGraphCollectionNode* CollectionNode = Graph->ConstructRuntimeNode<UMovieGraphCollectionNode>();
		CreateActorNameCollection(LabelA, CollectionNode->Collection);

		Scene.Subsystem->StartPreview(CollectionNode->Collection, EMovieGraphCollectionPreviewMode::Hide);
		Scene.Subsystem->Tick(0.f);
		TestEqual(TEXT("A node's collection keeps previewing while the node is in its graph"), Scene.Subsystem->GetPreviewedCollection(), CollectionNode->Collection.Get());
		TestEqual(TEXT("The node's collection previews one primitive"), FSubsystemTestAccessor::GetPreviewPrimitiveIds(*Scene.Subsystem).Num(), 1);

		Graph->RemoveNode(CollectionNode);
		Scene.Subsystem->Tick(0.f);
		TestNull(TEXT("A deleted node's collection is no longer previewed"), Scene.Subsystem->GetPreviewedCollection());
		TestTrue(TEXT("A deleted node's primitive ids are dropped"), FSubsystemTestAccessor::GetPreviewPrimitiveIds(*Scene.Subsystem).IsEmpty());
	}

	// Map changes
	{
		UMovieGraphCollection* Collection = CreateActorNameCollection(LabelA);
		Scene.Subsystem->StartPreview(Collection, EMovieGraphCollectionPreviewMode::Isolate);

		Scene.Subsystem->HandleMapChange(MapChangeEventFlags::MapRebuild);
		TestEqual(TEXT("A map rebuild keeps the preview"), Scene.Subsystem->GetPreviewedCollection(), Collection);
		TestTrue(TEXT("A map rebuild marks the preview out of date"), Scene.Subsystem->IsPreviewOutOfDate());

		Scene.Subsystem->HandleMapChange(MapChangeEventFlags::NewMap);
		TestNull(TEXT("A new map clears the preview"), Scene.Subsystem->GetPreviewedCollection());
		TestTrue(TEXT("A new map drops the primitive ids"), FSubsystemTestAccessor::GetPreviewPrimitiveIds(*Scene.Subsystem).IsEmpty());

		Scene.Subsystem->StartPreview(Collection, EMovieGraphCollectionPreviewMode::Isolate);
		Scene.Subsystem->HandleWorldCleanup(nullptr, false, true);
		TestEqual(TEXT("Cleaning up another world keeps the preview"), Scene.Subsystem->GetPreviewedCollection(), Collection);
		Scene.Subsystem->HandleWorldCleanup(Scene.World, false, true);
		TestNull(TEXT("Cleaning up the previewed world clears the preview"), Scene.Subsystem->GetPreviewedCollection());
	}

	// Deleted actor
	{
		UMovieGraphCollection* Collection = CreateActorNameCollection(LabelA);
		Scene.Subsystem->StartPreview(Collection, EMovieGraphCollectionPreviewMode::Isolate);
		const FPrimitiveComponentId IdA = ActorA->GetStaticMeshComponent()->GetPrimitiveSceneId();
		TestTrue(TEXT("The matched actor's primitive is previewed"), FSubsystemTestAccessor::GetPreviewPrimitiveIds(*Scene.Subsystem).Contains(IdA));

		Scene.World->DestroyActor(ActorA);
		TestTrue(TEXT("Deleting an actor marks the preview out of date"), Scene.Subsystem->IsPreviewOutOfDate());
		Scene.Subsystem->Tick(0.f);
		TestTrue(TEXT("Tick keeps the deleted actor's cached id until refresh"), FSubsystemTestAccessor::GetPreviewPrimitiveIds(*Scene.Subsystem).Contains(IdA));
		Scene.Subsystem->RefreshPreview();
		TestFalse(TEXT("Refresh clears the out-of-date indicator"), Scene.Subsystem->IsPreviewOutOfDate());
		TestFalse(TEXT("A deleted actor's primitive id is dropped"), FSubsystemTestAccessor::GetPreviewPrimitiveIds(*Scene.Subsystem).Contains(IdA));

		int32 NumActors = 0;
		int32 NumComponents = 0;
		FSubsystemTestAccessor::GetLastEvaluationCounts(*Scene.Subsystem, NumActors, NumComponents);
		TestEqual(TEXT("No actors match after the matched actor is deleted"), NumActors, 0);
		TestEqual(TEXT("The collection keeps previewing (now matching nothing)"), Scene.Subsystem->GetPreviewedCollection(), Collection);
	}

	return true;
}

/**
 * Evaluating a collection doesn't leave references to the evaluated world's actors or components in the collection. A loaded collection (eg, in
 * an open graph editor) would otherwise keep the world alive, and the editor would fail with a world leak on the next map change.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphCollectionPreviewNoWorldReferencesTest, "VirtualProduction.MovieGraph.CollectionPreview.NoWorldReferences",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMovieGraphCollectionPreviewNoWorldReferencesTest::RunTest(const FString& Parameters)
{
	using namespace UE::MovieGraph::CollectionPreview::Tests;

	FScopedPreviewTestScene Scene;
	if (!Scene.IsValid())
	{
		AddError(TEXT("No editor world or collection preview subsystem."));
		return false;
	}

	AStaticMeshActor* ActorA = Scene.SpawnActor(TEXT("A"));
	AStaticMeshActor* ActorB = Scene.SpawnActor(TEXT("B"));

	const FName ExtraComponentName = *FString::Printf(TEXT("CollectionPreviewTestComponent_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	UStaticMeshComponent* ExtraComponentOnB = NewObject<UStaticMeshComponent>(ActorB, ExtraComponentName, RF_Transient);
	ExtraComponentOnB->SetupAttachment(ActorB->GetRootComponent());
	ExtraComponentOnB->RegisterComponent();

	// One condition group matches an actor, another matches only a component, so both the actor and component caches are exercised
	UMovieGraphConfig* Graph = NewObject<UMovieGraphConfig>(GetTransientPackage(), NAME_None, RF_Transient);
	UMovieGraphCollectionNode* CollectionNode = Graph->ConstructRuntimeNode<UMovieGraphCollectionNode>();
	UMovieGraphCollection* Collection = CreateActorNameCollection(Scene.GetLabel(TEXT("A")), CollectionNode->Collection);

	UMovieGraphConditionGroup* ComponentGroup = Collection->AddConditionGroup();
	UMovieGraphConditionGroupQuery_ComponentName* ComponentNameQuery =
		Cast<UMovieGraphConditionGroupQuery_ComponentName>(ComponentGroup->AddQuery(UMovieGraphConditionGroupQuery_ComponentName::StaticClass()));
	ComponentNameQuery->ComponentNames = ExtraComponentName.ToString();
	ComponentNameQuery->bOnlyMatchComponents = true;

	// Gets the objects in the editor world that the collection, its condition groups, or its queries reference
	auto GetReferencedWorldObjects = [&Scene, Collection]()
	{
		TArray<UObject*> ReferencedObjects;
		FReferenceFinder ReferenceFinder(ReferencedObjects);
		ReferenceFinder.FindReferences(Collection);
		for (UMovieGraphConditionGroup* ConditionGroup : Collection->GetConditionGroups())
		{
			ReferenceFinder.FindReferences(ConditionGroup);
			for (UMovieGraphConditionGroupQueryBase* Query : ConditionGroup->GetQueries())
			{
				ReferenceFinder.FindReferences(Query);
			}
		}

		TArray<FString> WorldObjectNames;
		// ReferenceFinder fills ReferencedObjects through the reference it stores
		for (const UObject* ReferencedObject : ReferencedObjects) //-V1078
		{
			if (!ReferencedObject)
			{
				continue;
			}

			// Actors in a streaming level aren't outered to the editor world, so check the world they belong to as well
			const bool bIsActorOrComponentInWorld = (ReferencedObject->IsA<AActor>() || ReferencedObject->IsA<UActorComponent>())
				&& (ReferencedObject->GetWorld() == Scene.World);
			if (bIsActorOrComponentInWorld || (ReferencedObject == Scene.World) || ReferencedObject->IsIn(Scene.World))
			{
				WorldObjectNames.Add(ReferencedObject->GetPathName());
			}
		}

		return FString::Join(WorldObjectNames, TEXT(", "));
	};

	Scene.Subsystem->StartPreview(Collection, EMovieGraphCollectionPreviewMode::Isolate);
	TestEqual(TEXT("The preview matched the actor and the component"), FSubsystemTestAccessor::GetPreviewPrimitiveIds(*Scene.Subsystem).Num(), 2);
	TestEqual(TEXT("The collection doesn't reference world objects after starting a preview"), GetReferencedWorldObjects(), FString());

	Scene.Subsystem->RefreshPreview();
	TestEqual(TEXT("The collection doesn't reference world objects after refreshing a preview"), GetReferencedWorldObjects(), FString());

	const FMovieGraphEvaluationResult EvaluationResult = Collection->EvaluateActorsAndComponents(Scene.World);
	TestTrue(TEXT("The returned result still has the matched actor"), EvaluationResult.MatchingActors.Contains(ActorA));
	TestTrue(TEXT("The returned result still has the matched component"), EvaluationResult.MatchingComponents.Contains(ExtraComponentOnB));
	TestEqual(TEXT("The collection doesn't reference world objects after a direct evaluation"), GetReferencedWorldObjects(), FString());

	Scene.Subsystem->StopPreview();
	TestEqual(TEXT("The collection doesn't reference world objects after stopping a preview"), GetReferencedWorldObjects(), FString());

	return true;
}

/**
 * Relevant edits mark the snapshot out of date without changing the viewport filter. Only an explicit refresh updates the snapshot.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphCollectionPreviewManualRefreshTest, "VirtualProduction.MovieGraph.CollectionPreview.ManualRefresh",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMovieGraphCollectionPreviewManualRefreshTest::RunTest(const FString& Parameters)
{
	using namespace UE::MovieGraph::CollectionPreview::Tests;

	FScopedPreviewTestScene Scene;
	if (!Scene.IsValid())
	{
		AddError(TEXT("No editor world or collection preview subsystem."));
		return false;
	}

	Scene.Subsystem->StopPreview();
	Scene.Subsystem->RefreshPreview();
	TestNull(TEXT("Refreshing an inactive preview does nothing"), Scene.Subsystem->GetPreviewedCollection());
	TestFalse(TEXT("An inactive preview is not out of date"), Scene.Subsystem->IsPreviewOutOfDate());

	AStaticMeshActor* ActorA = Scene.SpawnActor(TEXT("A"));
	AStaticMeshActor* ActorB = Scene.SpawnActor(TEXT("B"));
	const FPrimitiveComponentId IdA = ActorA->GetStaticMeshComponent()->GetPrimitiveSceneId();
	const FPrimitiveComponentId IdB = ActorB->GetStaticMeshComponent()->GetPrimitiveSceneId();

	UMovieGraphCollection* Collection = CreateActorNameCollection(Scene.GetLabel(TEXT("A")));
	Scene.Subsystem->StartPreview(Collection, EMovieGraphCollectionPreviewMode::Isolate);
	TestTrue(TEXT("Initially previews A"), AreSetsEqual(FSubsystemTestAccessor::GetPreviewPrimitiveIds(*Scene.Subsystem), { IdA }));
	TestFalse(TEXT("A new preview is up to date"), Scene.Subsystem->IsPreviewOutOfDate());

	UMovieGraphConditionGroupQuery_ActorName* ActorNameQuery = GetActorNameQuery(Collection);
	if (!ActorNameQuery)
	{
		AddError(TEXT("The collection has no Actor Name query."));
		return false;
	}

	ActorNameQuery->Modify();
	ActorNameQuery->WildcardSearch = Scene.GetLabel(TEXT("B"));
	FProperty* WildcardSearchProperty = FindFProperty<FProperty>(UMovieGraphConditionGroupQuery_ActorName::StaticClass(), GET_MEMBER_NAME_CHECKED(UMovieGraphConditionGroupQuery_ActorName, WildcardSearch));
	FPropertyChangedEvent PropertyChangedEvent(WildcardSearchProperty);
	ActorNameQuery->PostEditChangeProperty(PropertyChangedEvent);

	TestTrue(TEXT("Editing a query marks the preview out of date"), Scene.Subsystem->IsPreviewOutOfDate());
	for (int32 TickIndex = 0; TickIndex < 3; ++TickIndex)
	{
		Scene.Subsystem->Tick(1000.f);
	}
	TestTrue(TEXT("Tick never refreshes an out-of-date preview"), Scene.Subsystem->IsPreviewOutOfDate());
	TestTrue(TEXT("The viewport snapshot still previews A"), AreSetsEqual(FSubsystemTestAccessor::GetPreviewPrimitiveIds(*Scene.Subsystem), { IdA }));

	const FMovieGraphEvaluationResult FreshResult = Scene.Subsystem->GetPreviewEvaluationResult();
	TestTrue(TEXT("The evaluation API independently reflects the edited query"), FreshResult.MatchingActors.Contains(ActorB) && !FreshResult.MatchingActors.Contains(ActorA));
	TestTrue(TEXT("The evaluation API leaves the snapshot out of date"), Scene.Subsystem->IsPreviewOutOfDate());
	TestTrue(TEXT("The evaluation API leaves the viewport snapshot unchanged"), AreSetsEqual(FSubsystemTestAccessor::GetPreviewPrimitiveIds(*Scene.Subsystem), { IdA }));

	Scene.Subsystem->RefreshPreview();
	TestFalse(TEXT("Manual refresh clears the out-of-date indicator"), Scene.Subsystem->IsPreviewOutOfDate());
	TestTrue(TEXT("Manual refresh applies the edited query"), AreSetsEqual(FSubsystemTestAccessor::GetPreviewPrimitiveIds(*Scene.Subsystem), { IdB }));

	ActorNameQuery->WildcardSearch = Scene.GetLabel(TEXT("*"));
	ActorNameQuery->PostEditChangeProperty(PropertyChangedEvent);
	TestTrue(TEXT("A later edit marks the refreshed snapshot out of date again"), Scene.Subsystem->IsPreviewOutOfDate());
	Scene.Subsystem->RefreshPreview();
	TestTrue(TEXT("A wildcard matches both actors"), AreSetsEqual(FSubsystemTestAccessor::GetPreviewPrimitiveIds(*Scene.Subsystem), { IdA, IdB }));

	AStaticMeshActor* ActorC = Scene.SpawnActor(TEXT("C"));
	TestTrue(TEXT("Spawning an actor marks the preview out of date"), Scene.Subsystem->IsPreviewOutOfDate());
	Scene.Subsystem->Tick(1000.f);
	TestTrue(TEXT("Spawning leaves the cached snapshot unchanged"), AreSetsEqual(FSubsystemTestAccessor::GetPreviewPrimitiveIds(*Scene.Subsystem), { IdA, IdB }));
	Scene.Subsystem->RefreshPreview();
	TestTrue(TEXT("Manual refresh includes the spawned actor"), FSubsystemTestAccessor::GetPreviewPrimitiveIds(*Scene.Subsystem).Contains(ActorC->GetStaticMeshComponent()->GetPrimitiveSceneId()));
	TestFalse(TEXT("The spawned actor's refresh clears the indicator"), Scene.Subsystem->IsPreviewOutOfDate());

	UMovieGraphCollection* UnrelatedCollection = CreateActorNameCollection(TEXT("Unrelated"));
	UnrelatedCollection->Modify();
	TestFalse(TEXT("Modifying an unrelated object does not mark the preview out of date"), Scene.Subsystem->IsPreviewOutOfDate());

	ActorNameQuery->PostEditChangeProperty(PropertyChangedEvent);
	TestTrue(TEXT("A relevant property edit marks the preview out of date"), Scene.Subsystem->IsPreviewOutOfDate());
	Scene.Subsystem->StartPreview(Collection, EMovieGraphCollectionPreviewMode::Hide);
	TestFalse(TEXT("Starting another preview clears the out-of-date indicator"), Scene.Subsystem->IsPreviewOutOfDate());
	ActorNameQuery->PostEditChangeProperty(PropertyChangedEvent);
	TestTrue(TEXT("The replacement snapshot can become out of date"), Scene.Subsystem->IsPreviewOutOfDate());
	Scene.Subsystem->StopPreview();
	TestFalse(TEXT("Stopping clears the out-of-date indicator"), Scene.Subsystem->IsPreviewOutOfDate());

	return true;
}

/**
 * Mode switching and the shared menu entries:
 * 1) The menu always has Select/Isolate/Hide/Refresh/Stop; Refresh and Stop enable and disable as the preview changes without rebuilding the menu
 * 2) Isolate/Hide are toggles that reflect (and switch) the preview mode
 * 3) Previewing another collection replaces the preview
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphCollectionPreviewModesTest, "VirtualProduction.MovieGraph.CollectionPreview.ModesAndMenu",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMovieGraphCollectionPreviewModesTest::RunTest(const FString& Parameters)
{
	using namespace UE::MovieGraph::CollectionPreview;
	using namespace UE::MovieGraph::CollectionPreview::Tests;

	FScopedPreviewTestScene Scene;
	if (!Scene.IsValid())
	{
		AddError(TEXT("No editor world or collection preview subsystem."));
		return false;
	}

	Scene.SpawnActor(TEXT("A"));
	AStaticMeshActor* ActorB = Scene.SpawnActor(TEXT("B"));
	UMovieGraphCollection* CollectionA = CreateActorNameCollection(Scene.GetLabel(TEXT("A")));
	UMovieGraphCollection* CollectionB = CreateActorNameCollection(Scene.GetLabel(TEXT("B")));

	auto FindEntry = [](const TArray<FMenuEntry>& InEntries, const FName InName) -> const FMenuEntry*
	{
		return InEntries.FindByPredicate([InName](const FMenuEntry& InEntry) { return InEntry.Name == InName; });
	};

	const TArray<FMenuEntry> InitialEntries = GetMenuEntries(CollectionA);
	TestEqual(TEXT("Five entries without an active preview"), InitialEntries.Num(), 5);
	const FMenuEntry* IsolateEntry = FindEntry(InitialEntries, TEXT("IsolateInViewport"));
	const FMenuEntry* HideEntry = FindEntry(InitialEntries, TEXT("HideInViewport"));
	const FMenuEntry* RefreshEntry = FindEntry(InitialEntries, "RefreshPreview");
	const FMenuEntry* StopEntry = FindEntry(InitialEntries, TEXT("StopPreview"));
	if (!FindEntry(InitialEntries, TEXT("SelectInOutliner")) || !IsolateEntry || !HideEntry || !RefreshEntry || !StopEntry)
	{
		AddError(TEXT("The Select, Isolate, Hide, Refresh, or Stop menu entry is missing."));
		return false;
	}
	TestFalse(TEXT("Refresh is disabled without a preview"), RefreshEntry->Action.CanExecute());
	TestFalse(TEXT("Stop is disabled without a preview"), StopEntry->Action.CanExecute());
	TestTrue(TEXT("Isolate is a toggle"), IsolateEntry->ActionType == EUserInterfaceActionType::ToggleButton);
	TestTrue(TEXT("Isolate is unchecked without a preview"), IsolateEntry->Action.GetCheckState() == ECheckBoxState::Unchecked);

	IsolateEntry->Action.Execute();
	TestTrue(TEXT("The Isolate entry starts an Isolate preview"), Scene.Subsystem->IsPreviewing(CollectionA, EMovieGraphCollectionPreviewMode::Isolate));
	TestTrue(TEXT("Isolate is checked while isolating"), IsolateEntry->Action.GetCheckState() == ECheckBoxState::Checked);
	TestTrue(TEXT("Hide is unchecked while isolating"), HideEntry->Action.GetCheckState() == ECheckBoxState::Unchecked);
	const TSet<FPrimitiveComponentId> IsolateIds = FSubsystemTestAccessor::GetPreviewPrimitiveIds(*Scene.Subsystem);

	TestTrue(TEXT("The existing Stop entry enables after starting Isolate"), StopEntry->Action.CanExecute());
	TestTrue(TEXT("The existing Refresh entry enables after starting Isolate"), RefreshEntry->Action.CanExecute());
	UMovieGraphConditionGroupQuery_ActorName* ActorNameQuery = GetActorNameQuery(CollectionA);
	ActorNameQuery->Modify();
	ActorNameQuery->WildcardSearch = Scene.GetLabel(TEXT("B"));
	TestTrue(TEXT("The active preview becomes out of date"), Scene.Subsystem->IsPreviewOutOfDate());
	RefreshEntry->Action.Execute();
	TestFalse(TEXT("The existing Refresh entry clears the indicator"), Scene.Subsystem->IsPreviewOutOfDate());
	TestTrue(TEXT("The existing Refresh entry updates the viewport snapshot"),
		AreSetsEqual(FSubsystemTestAccessor::GetPreviewPrimitiveIds(*Scene.Subsystem), { ActorB->GetStaticMeshComponent()->GetPrimitiveSceneId() }));
	ActorNameQuery->WildcardSearch = Scene.GetLabel(TEXT("A"));

	HideEntry->Action.Execute();
	TestTrue(TEXT("The Hide entry switches the preview to Hide"), Scene.Subsystem->IsPreviewing(CollectionA, EMovieGraphCollectionPreviewMode::Hide));
	TestTrue(TEXT("Stop stays enabled while switching to Hide"), StopEntry->Action.CanExecute());
	TestFalse(TEXT("Switching modes leaves Isolate unchecked"), Scene.Subsystem->IsPreviewing(CollectionA, EMovieGraphCollectionPreviewMode::Isolate));
	TestTrue(TEXT("Switching modes previews the same primitives"), AreSetsEqual(FSubsystemTestAccessor::GetPreviewPrimitiveIds(*Scene.Subsystem), IsolateIds));

	HideEntry->Action.Execute();
	TestNull(TEXT("Toggling the active mode stops the preview"), Scene.Subsystem->GetPreviewedCollection());
	TestFalse(TEXT("The existing Stop entry disables when the preview stops"), StopEntry->Action.CanExecute());
	TestFalse(TEXT("The existing Refresh entry disables when the preview stops"), RefreshEntry->Action.CanExecute());

	TogglePreview(CollectionA, EMovieGraphCollectionPreviewMode::Isolate);
	TogglePreview(CollectionB, EMovieGraphCollectionPreviewMode::Isolate);
	TestEqual(TEXT("Previewing another collection replaces the preview"), Scene.Subsystem->GetPreviewedCollection(), CollectionB);
	TestTrue(TEXT("The replacement previews the other collection's primitives"),
		AreSetsEqual(FSubsystemTestAccessor::GetPreviewPrimitiveIds(*Scene.Subsystem), { ActorB->GetStaticMeshComponent()->GetPrimitiveSceneId() }));
	TestTrue(TEXT("The first collection's entries show it as not previewed"),
		FindEntry(GetMenuEntries(CollectionA), TEXT("IsolateInViewport"))->Action.GetCheckState() == ECheckBoxState::Unchecked);

	TestTrue(TEXT("The existing Stop entry enables for another collection's preview"), StopEntry->Action.CanExecute());
	TestTrue(TEXT("The existing Refresh entry enables for another collection's preview"), RefreshEntry->Action.CanExecute());
	GetActorNameQuery(CollectionB)->Modify();
	RefreshEntry->Action.Execute();
	TestFalse(TEXT("Refresh updates another collection's preview"), Scene.Subsystem->IsPreviewOutOfDate());
	TestEqual(TEXT("Refresh keeps the other collection active"), Scene.Subsystem->GetPreviewedCollection(), CollectionB);
	StopEntry->Action.Execute();
	TestNull(TEXT("The Stop Preview entry stops any preview"), Scene.Subsystem->GetPreviewedCollection());
	TestFalse(TEXT("The existing Stop entry disables after executing Stop"), StopEntry->Action.CanExecute());
	TestFalse(TEXT("The existing Refresh entry disables after executing Stop"), RefreshEntry->Action.CanExecute());

	TestFalse(TEXT("Preview entries can't execute without a collection"), FindEntry(GetMenuEntries(nullptr), TEXT("IsolateInViewport"))->Action.CanExecute());

	return true;
}

/** The registered menu extension adds collection actions without making the generic editor node depend on collection nodes. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphCollectionPreviewContextMenuTest, "VirtualProduction.MovieGraph.CollectionPreview.ContextMenuExtension",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMovieGraphCollectionPreviewContextMenuTest::RunTest(const FString& Parameters)
{
	using namespace UE::MovieGraph::CollectionPreview::Tests;

	FScopedPreviewTestScene Scene;
	if (!Scene.IsValid())
	{
		AddError(TEXT("No editor world or collection preview subsystem."));
		return false;
	}

	UToolMenus* ToolMenus = UToolMenus::Get();
	const FName MenuName("GraphEditor.GraphNodeContextMenu.MoviePipelineEdGraphNode");
	UToolMenu* RegisteredMenu = ToolMenus->FindMenu(MenuName);
	if (!RegisteredMenu || !RegisteredMenu->FindSection("MovieGraphCollectionPreview"))
	{
		AddError(TEXT("The collection preview menu extension was not registered."));
		return false;
	}
	TestTrue(TEXT("The subsystem owns the menu extension"), RegisteredMenu->FindSection("MovieGraphCollectionPreview")->Owner == FToolMenuOwner(Scene.Subsystem));

	UMovieGraphConfig* Graph = NewObject<UMovieGraphConfig>(GetTransientPackage());
	UMovieGraphCollectionNode* CollectionNode = Graph->ConstructRuntimeNode<UMovieGraphCollectionNode>();
	UMovieGraphRenderLayerNode* LayerNode = Graph->ConstructRuntimeNode<UMovieGraphRenderLayerNode>();
	Scene.SpawnActor(TEXT("A"));
	CreateActorNameCollection(Scene.GetLabel(TEXT("A")), CollectionNode->Collection);
	UMoviePipelineEdGraph* EditorGraph = UMoviePipelineEdGraph::GetOrCreateEditorGraph(Graph);
	const UMoviePipelineEdGraphNode* CollectionGraphNode = CastChecked<UMoviePipelineEdGraphNode>(CollectionNode->GraphNode);
	const UMoviePipelineEdGraphNode* LayerGraphNode = CastChecked<UMoviePipelineEdGraphNode>(LayerNode->GraphNode);

	auto GenerateMenu = [ToolMenus, MenuName, EditorGraph](const UMoviePipelineEdGraphNode* InGraphNode)
	{
		UGraphNodeContextMenuContext* Context = NewObject<UGraphNodeContextMenuContext>(GetTransientPackage());
		Context->Init(EditorGraph, InGraphNode, nullptr, false);
		UToolMenu* Builder = NewObject<UToolMenu>(GetTransientPackage());
		Builder->InitMenu(FToolMenuOwner(), MenuName);
		InGraphNode->GetNodeContextMenuActions(Builder, Context);
		return ToolMenus->GenerateMenuAsBuilder(Builder, FToolMenuContext(Context));
	};
	auto FindMenuEntry = [](UToolMenu* InMenu, const FName InEntryName) -> const FToolMenuEntry*
	{
		const FToolMenuSection* Section = InMenu->FindSection("MovieGraphCollectionPreview");
		return Section ? Section->FindEntry(InEntryName) : nullptr;
	};

	UToolMenu* Menu = GenerateMenu(CollectionGraphNode);
	TestNotNull(TEXT("Collection nodes have Select in Outliner"), FindMenuEntry(Menu, "SelectInOutliner"));
	TestNotNull(TEXT("Collection nodes have Hide in Viewport"), FindMenuEntry(Menu, "HideInViewport"));
	const FToolMenuEntry* RefreshEntry = FindMenuEntry(Menu, "RefreshPreview");
	const FToolMenuEntry* StopEntry = FindMenuEntry(Menu, "StopPreview");
	const FToolMenuEntry* IsolateEntry = FindMenuEntry(Menu, "IsolateInViewport");
	if (!IsolateEntry || !RefreshEntry || !StopEntry)
	{
		AddError(TEXT("The Isolate in Viewport, Refresh Preview, or Stop Preview menu entry is missing."));
		return false;
	}
	const FUIAction RefreshAction = UToolMenus::ConvertUIAction(*RefreshEntry, Menu->Context);
	TestFalse(TEXT("The generated Refresh action is disabled without a preview"), RefreshAction.CanExecute());
	const FUIAction StopAction = UToolMenus::ConvertUIAction(*StopEntry, Menu->Context);
	TestFalse(TEXT("The generated Stop action is disabled without a preview"), StopAction.CanExecute());
	UToolMenus::ConvertUIAction(*IsolateEntry, Menu->Context).Execute();
	TestTrue(TEXT("The generated Isolate action starts a preview"), Scene.Subsystem->IsPreviewing(CollectionNode->Collection, EMovieGraphCollectionPreviewMode::Isolate));

	TestTrue(TEXT("The existing menu reflects the active preview"),
		UToolMenus::ConvertUIAction(*IsolateEntry, Menu->Context).GetCheckState() == ECheckBoxState::Checked);
	TestTrue(TEXT("The existing generated Stop action enables after starting a preview"), StopAction.CanExecute());
	TestTrue(TEXT("The existing generated Refresh action enables after starting a preview"), RefreshAction.CanExecute());
	UMovieGraphConditionGroupQuery_ActorName* ActorNameQuery = GetActorNameQuery(CollectionNode->Collection);
	ActorNameQuery->Modify();
	ActorNameQuery->WildcardSearch = Scene.GetLabel(TEXT("Missing"));
	RefreshAction.Execute();
	TestFalse(TEXT("The generated Refresh action clears the indicator"), Scene.Subsystem->IsPreviewOutOfDate());
	TestTrue(TEXT("The generated Refresh action updates the snapshot"), FSubsystemTestAccessor::GetPreviewPrimitiveIds(*Scene.Subsystem).IsEmpty());
	StopAction.Execute();
	TestNull(TEXT("The generated Stop action stops the preview"), Scene.Subsystem->GetPreviewedCollection());
	TestFalse(TEXT("The existing generated Stop action disables after stopping"), StopAction.CanExecute());
	TestFalse(TEXT("The existing generated Refresh action disables after stopping"), RefreshAction.CanExecute());

	Menu = GenerateMenu(LayerGraphNode);
	TestNull(TEXT("Other runtime node types have no collection preview section"), Menu->FindSection("MovieGraphCollectionPreview"));
	const UMoviePipelineEdGraphNode* MissingRuntimeNode = NewObject<UMoviePipelineEdGraphNode>(EditorGraph);
	Menu = GenerateMenu(MissingRuntimeNode);
	TestNull(TEXT("Missing runtime nodes have no collection preview section"), Menu->FindSection("MovieGraphCollectionPreview"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphCollectionPreviewPathTracingResetTest, "VirtualProduction.MovieGraph.CollectionPreview.PathTracingReset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMovieGraphCollectionPreviewPathTracingResetTest::RunTest(const FString& Parameters)
{
	using namespace UE::MovieGraph::CollectionPreview::Tests;

	FScopedPreviewTestScene Scene;
	if (!Scene.IsValid())
	{
		AddError(TEXT("No editor world or collection preview subsystem."));
		return false;
	}

	// Fresh clients let each operation be checked without ticking a viewport that has no backing window.
	auto TestViewportReset = [this](const TCHAR* InDescription, TFunctionRef<void()> InOperation, const bool bInExpectedReset)
	{
		FLevelEditorViewportClient PathTracingViewport(nullptr);
		PathTracingViewport.EngineShowFlags.AsMutable<FLightingShowFlags>().SetPathTracing(true);
		FLevelEditorViewportClient LitViewport(nullptr);
		LitViewport.EngineShowFlags.AsMutable<FLightingShowFlags>().SetPathTracing(false);
		InOperation();
		TestEqual(InDescription, PathTracingViewport.GetIsCameraCut(), bInExpectedReset);
		TestFalse(TEXT("Lit viewports do not reset temporal history"), LitViewport.GetIsCameraCut());
	};

	Scene.SpawnActor(TEXT("A"));
	UMovieGraphCollection* Collection = CreateActorNameCollection(Scene.GetLabel(TEXT("A")));
	TestViewportReset(TEXT("Starting a preview resets path tracing"), [&Scene, Collection]()
	{
		Scene.Subsystem->StartPreview(Collection, EMovieGraphCollectionPreviewMode::Isolate);
	}, true);
	TestViewportReset(TEXT("A stable preview does not keep resetting accumulation"), [&Scene]()
	{
		Scene.Subsystem->Tick(0.f);
	}, false);
	TestViewportReset(TEXT("Marking a preview out of date does not reset accumulation"), [&Scene, Collection]()
	{
		GetActorNameQuery(Collection)->Modify();
		GetActorNameQuery(Collection)->Modify();
		Scene.Subsystem->Tick(1000.f);
	}, false);
	TestTrue(TEXT("The preview remains out of date after tick"), Scene.Subsystem->IsPreviewOutOfDate());
	TestViewportReset(TEXT("Refreshing a preview resets path tracing"), [&Scene]()
	{
		Scene.Subsystem->RefreshPreview();
	}, true);
	TestViewportReset(TEXT("Switching modes resets path tracing"), [&Scene, Collection]()
	{
		Scene.Subsystem->StartPreview(Collection, EMovieGraphCollectionPreviewMode::Hide);
	}, true);
	TestViewportReset(TEXT("Stopping a preview resets path tracing"), [&Scene]()
	{
		Scene.Subsystem->StopPreview();
	}, true);
	TestViewportReset(TEXT("Stopping an inactive preview does not reset accumulation"), [&Scene]()
	{
		Scene.Subsystem->StopPreview();
	}, false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphCollectionPreviewFolderChangesTest, "VirtualProduction.MovieGraph.CollectionPreview.FolderChanges",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMovieGraphCollectionPreviewFolderChangesTest::RunTest(const FString& Parameters)
{
	using namespace UE::MovieGraph::CollectionPreview::Tests;

	FScopedPreviewTestScene Scene;
	if (!Scene.IsValid())
	{
		AddError(TEXT("No editor world or collection preview subsystem."));
		return false;
	}
	if (!Scene.World->PersistentLevel->IsUsingActorFolders())
	{
		AddInfo(TEXT("The editor world does not use actor folders; skipping persistent folder changes."));
		return true;
	}

	AStaticMeshActor* Actor = Scene.SpawnActor(TEXT("A"));
	const FFolder OriginalFolder(Actor->GetFolderRootObject(), FName(Scene.GetLabel(TEXT("Folder"))));
	const FFolder RenamedFolder(Actor->GetFolderRootObject(), FName(Scene.GetLabel(TEXT("RenamedFolder"))));
	FActorFolders::Get().CreateFolder(*Scene.World, OriginalFolder);
	Actor->SetFolderPath(OriginalFolder.GetPath());
	ON_SCOPE_EXIT
	{
		Scene.Subsystem->StopPreview();
		Actor->SetFolderPath(NAME_None);
		FActorFolders::Get().DeleteFolder(*Scene.World, OriginalFolder);
		FActorFolders::Get().DeleteFolder(*Scene.World, RenamedFolder);
	};

	UMovieGraphCollection* Collection = NewObject<UMovieGraphCollection>(GetTransientPackage());
	UMovieGraphConditionGroup* ConditionGroup = Collection->AddConditionGroup();
	UMovieGraphConditionGroupQuery_EditorFolder* FolderQuery = CastChecked<UMovieGraphConditionGroupQuery_EditorFolder>(
		ConditionGroup->AddQuery(UMovieGraphConditionGroupQuery_EditorFolder::StaticClass()));
	FolderQuery->FolderPaths.Add(OriginalFolder.GetPath());
	Scene.Subsystem->StartPreview(Collection, EMovieGraphCollectionPreviewMode::Isolate);
	TestEqual(TEXT("The original folder matches one primitive"), FSubsystemTestAccessor::GetPreviewPrimitiveIds(*Scene.Subsystem).Num(), 1);

	TestTrue(TEXT("The folder is renamed"), FActorFolders::Get().RenameFolderInWorld(*Scene.World, OriginalFolder, RenamedFolder));
	TestTrue(TEXT("Renaming marks the preview out of date without modifying the actor"), Scene.Subsystem->IsPreviewOutOfDate());
	Scene.Subsystem->Tick(0.f);
	TestEqual(TEXT("Tick preserves the original folder snapshot"), FSubsystemTestAccessor::GetPreviewPrimitiveIds(*Scene.Subsystem).Num(), 1);
	Scene.Subsystem->RefreshPreview();
	TestFalse(TEXT("Refreshing the renamed folder clears the indicator"), Scene.Subsystem->IsPreviewOutOfDate());
	TestTrue(TEXT("The original folder no longer matches"), FSubsystemTestAccessor::GetPreviewPrimitiveIds(*Scene.Subsystem).IsEmpty());

	FolderQuery->FolderPaths.Reset();
	FolderQuery->FolderPaths.Add(RenamedFolder.GetPath());
	Scene.Subsystem->StartPreview(Collection, EMovieGraphCollectionPreviewMode::Hide);
	TestEqual(TEXT("The renamed folder matches one primitive"), FSubsystemTestAccessor::GetPreviewPrimitiveIds(*Scene.Subsystem).Num(), 1);
	FActorFolders::Get().DeleteFolder(*Scene.World, RenamedFolder);
	TestTrue(TEXT("Deleting a folder marks the preview out of date"), Scene.Subsystem->IsPreviewOutOfDate());
	Scene.Subsystem->Tick(0.f);
	TestEqual(TEXT("Tick preserves the deleted folder snapshot"), FSubsystemTestAccessor::GetPreviewPrimitiveIds(*Scene.Subsystem).Num(), 1);
	Scene.Subsystem->RefreshPreview();
	TestTrue(TEXT("The deleted folder no longer matches"), FSubsystemTestAccessor::GetPreviewPrimitiveIds(*Scene.Subsystem).IsEmpty());
	return true;
}

/** Select in Outliner selects matched actors and the owners of matched components, as a single undoable transaction. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphCollectionPreviewSelectTest, "VirtualProduction.MovieGraph.CollectionPreview.SelectInOutliner",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMovieGraphCollectionPreviewSelectTest::RunTest(const FString& Parameters)
{
	using namespace UE::MovieGraph::CollectionPreview::Tests;

	FScopedPreviewTestScene Scene;
	if (!Scene.IsValid() || !GEditor->Trans)
	{
		AddError(TEXT("No editor world, collection preview subsystem, or transaction buffer."));
		return false;
	}

	USelection* ActorSelection = GEditor->GetSelectedActors();
	USelection* ComponentSelection = GEditor->GetSelectedComponents();
	const TStrongObjectPtr<UTypedElementSelectionSet> PreviousActorSelectionSet(ActorSelection->GetElementSelectionSet());
	const TStrongObjectPtr<UTypedElementSelectionSet> PreviousComponentSelectionSet(ComponentSelection->GetElementSelectionSet());
	const TStrongObjectPtr<UTypedElementSelectionSet> TestSelectionSet(NewObject<UTypedElementSelectionSet>(GetTransientPackage(), NAME_None, RF_Transactional));
	ActorSelection->SetElementSelectionSet(TestSelectionSet.Get());
	ComponentSelection->SetElementSelectionSet(TestSelectionSet.Get());
	ON_SCOPE_EXIT
	{
		ActorSelection->SetElementSelectionSet(PreviousActorSelectionSet.Get());
		ComponentSelection->SetElementSelectionSet(PreviousComponentSelectionSet.Get());
	};

	AStaticMeshActor* ActorA = Scene.SpawnActor(TEXT("A"));
	AStaticMeshActor* ActorB = Scene.SpawnActor(TEXT("B"));
	AStaticMeshActor* ActorC = Scene.SpawnActor(TEXT("C"));

	// A uniquely named component on B, matched by a component-only query
	const FName ComponentName = *FString::Printf(TEXT("CollectionPreviewTestComponent_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	UStaticMeshComponent* ComponentOnB = NewObject<UStaticMeshComponent>(ActorB, ComponentName, RF_Transient);
	ComponentOnB->SetupAttachment(ActorB->GetRootComponent());
	ComponentOnB->RegisterComponent();

	UMovieGraphCollection* Collection = CreateActorNameCollection(Scene.GetLabel(TEXT("A")));
	UMovieGraphConditionGroup* ComponentGroup = Collection->AddConditionGroup();
	UMovieGraphConditionGroupQuery_ComponentName* ComponentNameQuery =
		Cast<UMovieGraphConditionGroupQuery_ComponentName>(ComponentGroup->AddQuery(UMovieGraphConditionGroupQuery_ComponentName::StaticClass()));
	ComponentNameQuery->ComponentNames = ComponentName.ToString();
	ComponentNameQuery->bOnlyMatchComponents = true;

	const FMovieGraphEvaluationResult EvaluationResult = Collection->EvaluateActorsAndComponents(Scene.World);
	TestTrue(TEXT("The collection matches only actor A"), (EvaluationResult.MatchingActors.Num() == 1) && EvaluationResult.MatchingActors.Contains(ActorA));
	TestTrue(TEXT("The collection matches only B's component"), (EvaluationResult.MatchingComponents.Num() == 1) && EvaluationResult.MatchingComponents.Contains(ComponentOnB));

	GEditor->SelectNone(false, true);
	GEditor->SelectActor(ActorC, true, false, true);
	GEditor->NoteSelectionChange();

	const int32 UndoQueueLengthBefore = GEditor->Trans->GetQueueLength();
	UE::MovieGraph::CollectionPreview::SelectInOutliner(Collection);

	USelection* SelectedActors = GEditor->GetSelectedActors();
	TestTrue(TEXT("The matched actor is selected"), SelectedActors->IsSelected(ActorA));
	TestTrue(TEXT("The owner of the matched component is selected"), SelectedActors->IsSelected(ActorB));
	TestFalse(TEXT("The previous selection is replaced"), SelectedActors->IsSelected(ActorC));
	TestEqual(TEXT("Selecting records one transaction"), GEditor->Trans->GetQueueLength(), UndoQueueLengthBefore + 1);

	if (GEditor->Trans->GetQueueLength() == UndoQueueLengthBefore + 1)
	{
		TestTrue(TEXT("The selection can be undone"), GEditor->UndoTransaction());
		TestFalse(TEXT("Undo deselects the matched actor"), SelectedActors->IsSelected(ActorA));
		TestFalse(TEXT("Undo deselects the component's owner"), SelectedActors->IsSelected(ActorB));
		TestTrue(TEXT("Undo restores the previous selection"), SelectedActors->IsSelected(ActorC));
	}

	GEditor->SelectNone(false, true);
	return true;
}

/** Closing the graph editor stops a preview of a collection in that graph, and only that graph. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphCollectionPreviewGraphCloseTest, "VirtualProduction.MovieGraph.CollectionPreview.GraphEditorClose",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMovieGraphCollectionPreviewGraphCloseTest::RunTest(const FString& Parameters)
{
	using namespace UE::MovieGraph::CollectionPreview::Tests;

	FScopedPreviewTestScene Scene;
	UAssetEditorSubsystem* AssetEditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
	if (!Scene.IsValid() || !AssetEditorSubsystem)
	{
		AddError(TEXT("No editor world, collection preview subsystem, or asset editor subsystem."));
		return false;
	}

	Scene.SpawnActor(TEXT("A"));

	IAssetTools& AssetTools = FModuleManager::GetModuleChecked<FAssetToolsModule>("AssetTools").Get();
	FString PackageName;
	FString AssetName;
	AssetTools.CreateUniqueAssetName(TEXT("/Game/MovieGraphCollectionPreviewTest"), FString(), PackageName, AssetName);
	UMovieGraphConfig* GraphConfig = Cast<UMovieGraphConfig>(AssetTools.CreateAsset(
		AssetName, FPackageName::GetLongPackagePath(PackageName), UMovieGraphConfig::StaticClass(), NewObject<UMovieGraphConfigFactory>()));
	if (!GraphConfig)
	{
		AddError(TEXT("Unable to create the graph config."));
		return false;
	}

	ON_SCOPE_EXIT
	{
		AssetEditorSubsystem->CloseAllEditorsForAsset(GraphConfig);
		constexpr bool bShowConfirmation = false;
		ObjectTools::ForceDeleteObjects({ GraphConfig }, bShowConfirmation);
	};

	UMovieGraphCollectionNode* CollectionNode = GraphConfig->ConstructRuntimeNode<UMovieGraphCollectionNode>();
	CreateActorNameCollection(Scene.GetLabel(TEXT("A")), CollectionNode->Collection);

	AssetEditorSubsystem->OpenEditorForAsset(GraphConfig);
	if (!AssetEditorSubsystem->FindEditorForAsset(GraphConfig, false))
	{
		AddError(TEXT("The graph isn't open in an editor."));
		return false;
	}

	// A preview of a collection from elsewhere survives the graph editor closing
	UMovieGraphCollection* OtherCollection = CreateActorNameCollection(Scene.GetLabel(TEXT("A")));
	Scene.Subsystem->StartPreview(OtherCollection, EMovieGraphCollectionPreviewMode::Isolate);
	AssetEditorSubsystem->CloseAllEditorsForAsset(GraphConfig);
	TestEqual(TEXT("Closing a graph editor keeps previews of collections from other graphs"), Scene.Subsystem->GetPreviewedCollection(), OtherCollection);

	AssetEditorSubsystem->OpenEditorForAsset(GraphConfig);
	Scene.Subsystem->StartPreview(CollectionNode->Collection, EMovieGraphCollectionPreviewMode::Hide);
	TestEqual(TEXT("The graph's collection is previewed"), Scene.Subsystem->GetPreviewedCollection(), CollectionNode->Collection.Get());

	AssetEditorSubsystem->CloseAllEditorsForAsset(GraphConfig);
	TestNull(TEXT("Closing the graph editor stops the preview of its collection"), Scene.Subsystem->GetPreviewedCollection());
	TestTrue(TEXT("Closing the graph editor drops the primitive ids"), FSubsystemTestAccessor::GetPreviewPrimitiveIds(*Scene.Subsystem).IsEmpty());

	return true;
}

/** Starting a preview of a null collection reports an error and doesn't start a preview. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphCollectionPreviewScriptErrorTest, "VirtualProduction.MovieGraph.CollectionPreview.ScriptError",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMovieGraphCollectionPreviewScriptErrorTest::RunTest(const FString& Parameters)
{
	using namespace UE::MovieGraph::CollectionPreview::Tests;

	FScopedPreviewTestScene Scene;
	if (!Scene.IsValid())
	{
		AddError(TEXT("No editor world or collection preview subsystem."));
		return false;
	}

	AddExpectedError(TEXT("StartPreview: Collection is null."), EAutomationExpectedErrorFlags::Contains, 1);
	Scene.Subsystem->StartPreview(nullptr, EMovieGraphCollectionPreviewMode::Isolate);
	TestNull(TEXT("No preview starts for a null collection"), Scene.Subsystem->GetPreviewedCollection());
	TestFalse(TEXT("The subsystem doesn't tick without a preview"), Scene.Subsystem->IsTickable());

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
