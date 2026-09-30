// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGComponentBase.h"
#include "PCGGraph.h"
#include "PCGManagedResource.h"
#include "PCGManagedResourceContainer.h"
#include "PCGNode.h"
#include "PCGParamData.h"
#include "PCGSubgraph.h"
#include "Elements/PCGActorSelector.h"
#include "Tests/PCGComponentBaseTestLeaf.h"
#include "Tests/PCGTestsCommon.h"

#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Serialization/CustomVersion.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "UObject/Package.h"

#if WITH_EDITOR

/**
 * Editor behaviour of UPCGComponentBase (undo, preview save, tracking, dirty state, refresh), run on the minimal test leaf with a bare executor
 * hosted by a subsystem double. The behaviour available without the editor is covered by the PCGTests low-level tests.
 */
namespace PCGComponentBaseEditorTest
{
	/** Keeps a regeneration executing after its soft cleanup until the test cancels or releases it. */
	class FControlledInputElement : public FPCGInputForwardingElement
	{
	public:
		FControlledInputElement()
			: FPCGInputForwardingElement(FPCGDataCollection())
		{
		}

		virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override
		{
			return true;
		}

		bool bHoldExecution = true;
		mutable bool bWasExecuted = false;

	protected:
		virtual bool ExecuteInternal(FPCGContext* Context) const override
		{
			bWasExecuted = true;
			return !bHoldExecution && FPCGInputForwardingElement::ExecuteInternal(Context);
		}
	};

	/** One leaf on one actor, optionally executable; torn down with the case. */
	struct FHarness
	{
		FHarness()
		{
			Actor = NewObject<AActor>();
			Leaf = NewObject<UPCGComponentBaseTestLeaf>(Actor);
		}

		~FHarness()
		{
			if (Subsystem)
			{
				Subsystem->Shutdown();
			}
		}

		/** Gives the leaf a graph producing one point data, then an executor. */
		void MakeExecutable()
		{
			UPCGGraph* Graph = NewObject<UPCGGraph>();
			UPCGNode* Node = PCGTestsCommon::AddCreatePointsNode(Graph, { FTransform::Identity });
			Graph->AddEdge(Node, PCGPinConstants::DefaultOutputLabel, Graph->GetOutputNode(), PCGPinConstants::DefaultOutputLabel);

			// The assignment is a graph change the component reacts to; it must find nothing to refresh with and leave no stale flag behind.
			Leaf->GetGraphInstance()->SetGraph(Graph);
			Leaf->bDirtyGenerated = false;

			Subsystem = NewObject<UPCGComponentBaseTestSubsystem>();
			Subsystem->Initialize();
			Leaf->ExecutionSubsystem = Subsystem;
		}

		FPCGTaskId Generate(bool bForce = false)
		{
			IPCGGraphExecutionState::FGenerateParams Params;
			Params.bEvenIfAlreadyGenerated = bForce;
			return Leaf->GetExecutionState().Generate(Params);
		}

		FPCGTaskId Cleanup(bool bImmediate = false)
		{
			IPCGGraphExecutionState::FCleanupParams Params;
			Params.bImmediate = bImmediate;
			return Leaf->GetExecutionState().Cleanup(Params);
		}

		AActor* Actor = nullptr;
		UPCGComponentBaseTestLeaf* Leaf = nullptr;
		UPCGComponentBaseTestSubsystem* Subsystem = nullptr;
	};

	/** One output item owned by DataOuter, as the executor hands it to the component. */
	FPCGTaggedData MakeOutputData(UObject* DataOuter)
	{
		FPCGTaggedData TaggedData;
		TaggedData.Data = NewObject<UPCGParamData>(DataOuter);
		TaggedData.Pin = PCGPinConstants::DefaultOutputLabel;
		return TaggedData;
	}

	int32 CountManagedResources(const UPCGComponentBase* InComponent)
	{
		int32 Count = 0;
		InComponent->ForEachConstManagedResource([&Count](const UPCGManagedResource*) { ++Count; });
		return Count;
	}

	template <typename T>
	T* FindManagedResource(UPCGComponentBase* InComponent)
	{
		T* Found = nullptr;
		InComponent->ForEachManagedResource([&Found](UPCGManagedResource* Resource)
		{
			if (!Found)
			{
				Found = Cast<T>(Resource);
			}
		});

		return Found;
	}

	FPCGSelectionKeyToSettingsMap MakeKeysToSettings(const FPCGSelectionKey& InKey, bool bIsCulled)
	{
		FPCGSelectionKeyToSettingsMap KeysToSettings;
		KeysToSettings.FindOrAdd(InKey).Emplace(/*Settings=*/nullptr, bIsCulled);
		return KeysToSettings;
	}
}

class FPCGComponentBaseEditorTest : public FPCGTestBaseClass
{
public:
	using FPCGTestBaseClass::FPCGTestBaseClass;

	/** The mechanics under test must stay quiet; a case expecting a warning registers it. */
	virtual bool ElevateLogWarningsToErrors() override { return true; }

protected:
	bool TestGenerationStatuses(const TCHAR* What, const PCGComponentBaseEditorTest::FHarness& Harness, std::initializer_list<EPCGGenerationStatus> InExpected)
	{
		const TArray<EPCGGenerationStatus> Expected(InExpected);
		return TestTrue(What, Harness.Subsystem->GenerationStatuses == Expected);
	}
};

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentBaseUndoTest, FPCGComponentBaseEditorTest, "Plugins.PCG.ComponentBase.Undo", PCGTestsCommon::TestFlags)

bool FPCGComponentBaseUndoTest::RunTest(const FString& Parameters)
{
	using namespace PCGComponentBaseEditorTest;
	FHarness Harness;
	UPCGComponentBaseTestLeaf* Leaf = Harness.Leaf;

	const FBox BoundsBeforeUndo(FVector(-5.0), FVector(5.0));
	Leaf->LastGeneratedBounds = BoundsBeforeUndo;

	Leaf->PreEditUndo();

	// Stand in for the transaction buffer restoring an older snapshot: stale bounds, plus resources that died or belong to another component.
	UPCGManagedActors* KeptResource = NewObject<UPCGManagedActors>(Leaf);
	UPCGManagedActors* ForeignResource = NewObject<UPCGManagedActors>(NewObject<UPCGComponentBaseTestLeaf>(Harness.Actor));
	UPCGManagedActors* DeadResource = NewObject<UPCGManagedActors>(Leaf);
	DeadResource->MarkAsGarbage();
	Leaf->SetManagedResources({ KeptResource, ForeignResource, DeadResource });
	Leaf->LastGeneratedBounds = FBox(FVector(-100.0), FVector(100.0));

	Leaf->PostEditUndo();

	UTEST_TRUE("Pre-undo bounds win", Leaf->LastGeneratedBounds == BoundsBeforeUndo);
	UTEST_TRUE("Shared state is restored before the leaf reacts", Leaf->BoundsAtRestoreStateAfterUndo == BoundsBeforeUndo);
	UTEST_EQUAL("Dead and foreign resources are dropped", CountManagedResources(Leaf), 1);
	UTEST_TRUE("The live resource is kept", FindManagedResource<UPCGManagedActors>(Leaf) == KeptResource);
	UTEST_TRUE("Whatever the undo restored is stale", Leaf->bDirtyGenerated);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentBasePreviewSaveTest, FPCGComponentBaseEditorTest, "Plugins.PCG.ComponentBase.PreviewSave", PCGTestsCommon::TestFlags)

bool FPCGComponentBasePreviewSaveTest::RunTest(const FString& Parameters)
{
	using namespace PCGComponentBaseEditorTest;
	FHarness Harness;
	UPCGComponentBaseTestLeaf* Leaf = Harness.Leaf;

	// Loaded content: one resource and one output. Preview generation added a second resource and replaced the output.
	UPCGManagedActors* PersistentResource = NewObject<UPCGManagedActors>(Leaf);
	UPCGManagedActors* PreviewResource = NewObject<UPCGManagedActors>(Leaf);
	Leaf->AddToManagedResources(PersistentResource);
	Leaf->AddToManagedResources(PreviewResource);
	FPCGManagedResourceContainerHelper(Leaf).SetLoadedPreviewResourcesNoLock({ PersistentResource });

	const FPCGTaggedData PersistentOutput = MakeOutputData(Leaf);
	const FPCGTaggedData PreviewOutput = MakeOutputData(Leaf);
	Leaf->LoadedPreviewGeneratedGraphOutput.TaggedData.Add(PersistentOutput);
	Leaf->GetMutableGeneratedGraphOutput().TaggedData.Add(PreviewOutput);
	Leaf->bIsInPreviewMode = true;

	TArray<uint8> Bytes;
	FObjectWriter Writer(Leaf, Bytes);

	// The live component keeps its preview content.
	UTEST_EQUAL("Live resources", CountManagedResources(Leaf), 2);
	UTEST_EQUAL("Live output count", Leaf->GetGeneratedGraphOutput().TaggedData.Num(), 1);
	UTEST_TRUE("Live output is the preview output", Leaf->GetGeneratedGraphOutput().TaggedData[0].Data == PreviewOutput.Data);

	// What was written is the loaded content.
	UPCGComponentBaseTestLeaf* Loaded = NewObject<UPCGComponentBaseTestLeaf>(Harness.Actor);
	FObjectReader Reader(Loaded, Bytes);

	UTEST_EQUAL("Saved resources", CountManagedResources(Loaded), 1);
	UTEST_TRUE("Saved resource is the persistent one", FindManagedResource<UPCGManagedActors>(Loaded) == PersistentResource);
	UTEST_EQUAL("Saved output count", Loaded->GetGeneratedGraphOutput().TaggedData.Num(), 1);
	UTEST_TRUE("Saved output is the persistent output", Loaded->GetGeneratedGraphOutput().TaggedData[0].Data == PersistentOutput.Data);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentBaseReconstructionEditorStateTest, FPCGComponentBaseEditorTest, "Plugins.PCG.ComponentBase.ReconstructionEditorState", PCGTestsCommon::TestFlags)

bool FPCGComponentBaseReconstructionEditorStateTest::RunTest(const FString& Parameters)
{
	using namespace PCGComponentBaseEditorTest;
	FHarness Harness;
	UPCGComponentBaseTestLeaf* Leaf = Harness.Leaf;

	UPCGGraph* Graph = NewObject<UPCGGraph>();
	Leaf->GetGraphInstance()->SetGraph(Graph);

	Leaf->AddActorsToManagedResources({ NewObject<AActor>() });
	UPCGManagedActors* SourceActorsResource = FindManagedResource<UPCGManagedActors>(Leaf);
	UTEST_NOT_NULL("Source resource", SourceActorsResource);

	Leaf->bWasGeneratedThisSession = true;
	Leaf->bDirtyGenerated = true;
	FPCGManagedResourceContainerHelper(Leaf).SetLoadedPreviewResourcesNoLock({ SourceActorsResource });
	const FPCGTaggedData SourcePreviewOutput = MakeOutputData(Leaf);
	Leaf->LoadedPreviewGeneratedGraphOutput.TaggedData.Add(SourcePreviewOutput);

	UPCGComponentBaseTestLeaf* Replacement = NewObject<UPCGComponentBaseTestLeaf>(Harness.Actor);
	Replacement->GetGraphInstance()->SetGraph(Graph);
	Replacement->bDirtyGenerated = false;
	Replacement->TrackingPriority = 1.23456;

	Replacement->RestoreConstructionScriptEditorState(Leaf);
	UTEST_TRUE("Stale state is restored before resource reconstruction", Replacement->bDirtyGenerated);
	UTEST_TRUE("Tracking priority is normalized before resource reconstruction", Replacement->TrackingPriority == 1.2346);

	Replacement->CompleteReconstruction(Leaf);

	// A loaded preview resource that is also generated maps onto the same duplicate instead of a second copy.
	const TArray<TObjectPtr<UPCGManagedResource>>& LoadedPreviewResources = FPCGManagedResourceConstContainerHelper(Replacement).GetConstLoadedPreviewResourcesNoLock();
	UTEST_EQUAL("Loaded preview resources", LoadedPreviewResources.Num(), 1);
	UTEST_TRUE("Loaded preview resource is the duplicated generated resource", LoadedPreviewResources[0].Get() == FindManagedResource<UPCGManagedActors>(Replacement));

	UTEST_EQUAL("Loaded preview output count", Replacement->LoadedPreviewGeneratedGraphOutput.TaggedData.Num(), 1);
	const UPCGData* PreviewOutput = Replacement->LoadedPreviewGeneratedGraphOutput.TaggedData[0].Data;
	UTEST_NOT_NULL("Loaded preview output", PreviewOutput);
	UTEST_TRUE("Loaded preview output is a duplicate", PreviewOutput != SourcePreviewOutput.Data);
	UTEST_TRUE("Loaded preview output is owned by the replacement", PreviewOutput->GetOuter() == Replacement);

	UTEST_TRUE("Session flag travels", Replacement->GetExecutionState().WasGeneratedThisSession());
	UTEST_TRUE("Stale state travels", Replacement->bDirtyGenerated);
	UTEST_TRUE("Tracking priority is normalized to the compared precision", Replacement->TrackingPriority == 1.2346);

	// Graph notifications now reach the replacement, exactly once despite the rebinding, and no longer reach the replaced instance.
	UTEST_TRUE("Replacement is bound to the graph", Graph->OnGraphChangedDelegate.IsBoundToObject(Replacement->GetGraphInstance()));
	UTEST_FALSE("Replaced instance is unbound from the graph", Graph->OnGraphChangedDelegate.IsBoundToObject(Leaf->GetGraphInstance()));

	Replacement->NumGraphChangedNotifications = 0;
	Replacement->GetGraphInstance()->OnGraphChangedDelegate.Broadcast(Replacement->GetGraphInstance(), EPCGChangeType::Structural);
	UTEST_EQUAL("Notification count", Replacement->NumGraphChangedNotifications, 1);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentBaseGraphChangeTest, FPCGComponentBaseEditorTest, "Plugins.PCG.ComponentBase.GraphChange", PCGTestsCommon::TestFlags)

bool FPCGComponentBaseGraphChangeTest::RunTest(const FString& Parameters)
{
	using namespace PCGComponentBaseEditorTest;
	FHarness Harness;
	UPCGComponentBaseTestLeaf* Leaf = Harness.Leaf;
	Harness.MakeExecutable();
	UPCGGraphInstance* GraphInstance = Leaf->GetGraphInstance();

	// Trivial changes and changes of another graph instance are dropped.
	Leaf->OnGraphChanged(GraphInstance, EPCGChangeType::Cosmetic | EPCGChangeType::GraphCustomization);
	Leaf->OnGraphChanged(NewObject<UPCGGraphInstance>(), EPCGChangeType::Structural);
	UTEST_FALSE("Dropped changes do not dirty", Leaf->bDirtyGenerated);
	UTEST_FALSE("Dropped changes do not refresh", Leaf->IsRefreshInProgress());

	// The rest dirties and refreshes, without reaching the runtime reaction.
	Leaf->OnGraphChanged(GraphInstance, EPCGChangeType::Settings);
	UTEST_TRUE("Settings change dirties", Leaf->bDirtyGenerated);
	UTEST_TRUE("Settings change refreshes", Leaf->IsRefreshInProgress());
	UTEST_TRUE("Editor handles the change itself", Leaf->RuntimeGraphChanges.IsEmpty());

	Harness.Subsystem->TickUntilIdle();
	UTEST_EQUAL("One refresh ran", Leaf->NumRefreshes, 1);

	// Losing the graph cleans up instead of refreshing.
	UTEST_TRUE("Generation accepted", Harness.Generate() != InvalidPCGTaskId);
	Harness.Subsystem->TickUntilIdle();
	UTEST_TRUE("Generated", Leaf->GetExecutionState().IsGenerated());

	GraphInstance->SetGraph(nullptr);
	UTEST_TRUE("Cleanup scheduled", Leaf->IsCleaningUp());

	Harness.Subsystem->TickUntilIdle();
	UTEST_FALSE("Cleaned up", Leaf->GetExecutionState().IsGenerated());
	UTEST_TRUE("Output released", Leaf->GetGeneratedGraphOutput().TaggedData.IsEmpty());
	UTEST_EQUAL("No further refresh", Leaf->NumRefreshes, 1);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentBaseTrackingStaticKeysTest, FPCGComponentBaseEditorTest, "Plugins.PCG.ComponentBase.Tracking.StaticKeys", PCGTestsCommon::TestFlags)

bool FPCGComponentBaseTrackingStaticKeysTest::RunTest(const FString& Parameters)
{
	using namespace PCGComponentBaseEditorTest;
	FHarness Harness;
	UPCGComponentBaseTestLeaf* Leaf = Harness.Leaf;

	const FPCGSelectionKey TrackedKey(FName(TEXT("Tracked")));
	const FPCGSelectionKey ExtraKey(FName(TEXT("Extra")));
	const FPCGSelectionKey UntrackedKey(FName(TEXT("Untracked")));

	UPCGGraph* Graph = NewObject<UPCGGraph>();
	UPCGComponentBaseTestTrackingSettings* Settings = nullptr;
	Graph->AddNodeOfType<UPCGComponentBaseTestTrackingSettings>(Settings);
	Settings->TrackedKey = TrackedKey;
	Leaf->GetGraphInstance()->SetGraph(Graph);
	Leaf->ExtraTrackedKey = ExtraKey;

	// A component without an owner is a template: it tracks nothing.
	UPCGComponentBaseTestLeaf* Template = NewObject<UPCGComponentBaseTestLeaf>();
	Template->GetGraphInstance()->SetGraph(Graph);
	UTEST_FALSE("Template cache update", Template->UpdateTrackingCache());
	UTEST_TRUE("Template tracks nothing", Template->GetExecutionState().GatherTrackingKeys().IsEmpty());

	const IPCGGraphExecutionState& State = Leaf->GetExecutionState();
	TArray<FPCGSelectionKey> ChangedKeys;
	bool bIsCulled = false;

	UTEST_TRUE("First cache update reports a change", Leaf->UpdateTrackingCache(&ChangedKeys));
	UTEST_EQUAL("Changed keys", ChangedKeys.Num(), 2);
	UTEST_TRUE("Graph key changed", ChangedKeys.Contains(TrackedKey));
	UTEST_TRUE("Extra key changed", ChangedKeys.Contains(ExtraKey));

	const TArray<FPCGSelectionKey> TrackedKeys = State.GatherTrackingKeys();
	UTEST_EQUAL("Tracked keys", TrackedKeys.Num(), 2);
	UTEST_TRUE("Graph key tracked", TrackedKeys.Contains(TrackedKey));
	UTEST_TRUE("Extra key tracked", TrackedKeys.Contains(ExtraKey));

	UTEST_TRUE("Graph key tracked and culled", State.IsKeyTrackedAndCulled(TrackedKey, bIsCulled) && bIsCulled);
	UTEST_TRUE("Extra key tracked and culled", State.IsKeyTrackedAndCulled(ExtraKey, bIsCulled) && bIsCulled);
	UTEST_FALSE("Unknown key untracked", State.IsKeyTrackedAndCulled(UntrackedKey, bIsCulled));

	// Nothing changed since.
	ChangedKeys.Reset();
	UTEST_FALSE("Second cache update reports no change", Leaf->UpdateTrackingCache(&ChangedKeys));
	UTEST_TRUE("No changed key", ChangedKeys.IsEmpty());

	// A culling change on the node is a change of that key only.
	Settings->bCullTracking = false;
	UTEST_TRUE("Culling change is a change", Leaf->UpdateTrackingCache(&ChangedKeys));
	UTEST_EQUAL("One changed key", ChangedKeys.Num(), 1);
	UTEST_TRUE("The graph key changed", ChangedKeys[0] == TrackedKey);
	UTEST_TRUE("Graph key tracked and not culled", State.IsKeyTrackedAndCulled(TrackedKey, bIsCulled) && !bIsCulled);

	// Without a graph nothing is tracked anymore, the extra key included, and every key is reported as changed.
	Leaf->GetGraphInstance()->SetGraph(nullptr);
	ChangedKeys.Reset();
	UTEST_TRUE("Graph removal is a change", Leaf->UpdateTrackingCache(&ChangedKeys));
	UTEST_EQUAL("Every key changed", ChangedKeys.Num(), 2);
	UTEST_TRUE("Nothing tracked", State.GatherTrackingKeys().IsEmpty());

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentBaseTrackingDynamicKeysTest, FPCGComponentBaseEditorTest, "Plugins.PCG.ComponentBase.Tracking.DynamicKeys", PCGTestsCommon::TestFlags)

bool FPCGComponentBaseTrackingDynamicKeysTest::RunTest(const FString& Parameters)
{
	using namespace PCGComponentBaseEditorTest;
	FHarness Harness;
	UPCGComponentBaseTestLeaf* Leaf = Harness.Leaf;
	Harness.MakeExecutable();

	const FPCGSelectionKey StaticKey(FName(TEXT("Static")));
	const FPCGSelectionKey DynamicKey(FName(TEXT("Dynamic")));
	Leaf->ChangeTracker.RestoreTrackedKeysToSettings(MakeKeysToSettings(StaticKey, /*bIsCulled=*/true), MakeKeysToSettings(DynamicKey, /*bIsCulled=*/false));

	const IPCGGraphExecutionState& State = Leaf->GetExecutionState();
	UTEST_EQUAL("Restored keys", State.GatherTrackingKeys().Num(), 2);

	// Scheduling a generation resets the keys gathered by the running execution, not the persistent ones.
	UTEST_TRUE("Generation accepted", Harness.Generate() != InvalidPCGTaskId);
	Harness.Subsystem->TickUntilIdle();
	UTEST_EQUAL("Keys survive a generation", State.GatherTrackingKeys().Num(), 2);

	// A hard cleanup drops the dynamic keys, gathered for content that is now gone; the graph's keys stay.
	Harness.Cleanup(/*bImmediate=*/true);
	const TArray<FPCGSelectionKey> RemainingKeys = State.GatherTrackingKeys();
	UTEST_EQUAL("Remaining keys", RemainingKeys.Num(), 1);
	UTEST_TRUE("The static key remains", RemainingKeys[0] == StaticKey);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentBaseTrackingSerializationTest, FPCGComponentBaseEditorTest, "Plugins.PCG.ComponentBase.Tracking.Serialization", PCGTestsCommon::TestFlags)

bool FPCGComponentBaseTrackingSerializationTest::RunTest(const FString& Parameters)
{
	using namespace PCGComponentBaseEditorTest;
	FHarness Harness;
	UPCGComponentBaseTestLeaf* Leaf = Harness.Leaf;

	const FPCGSelectionKey DynamicKey(FName(TEXT("Dynamic")));
	Leaf->ChangeTracker.RestoreTrackedKeysToSettings({}, MakeKeysToSettings(DynamicKey, /*bIsCulled=*/false));

	TArray<uint8> Bytes;
	FObjectWriter Writer(Leaf, Bytes);

	// A package carries the custom versions the writer registered; a memory reader has to be handed them.
	UPCGComponentBaseTestLeaf* Loaded = NewObject<UPCGComponentBaseTestLeaf>(Harness.Actor);
	FObjectReader Reader(Bytes);
	Reader.SetCustomVersions(Writer.GetCustomVersions());
	Loaded->Serialize(Reader);

	const TArray<FPCGSelectionKey> LoadedKeys = Loaded->GetExecutionState().GatherTrackingKeys();
	UTEST_EQUAL("Loaded keys", LoadedKeys.Num(), 1);
	UTEST_TRUE("The dynamic key was loaded", LoadedKeys[0] == DynamicKey);

	bool bIsCulled = true;
	UTEST_TRUE("Loaded key tracked and not culled", Loaded->GetExecutionState().IsKeyTrackedAndCulled(DynamicKey, bIsCulled) && !bIsCulled);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentBaseTrackingPriorityTest, FPCGComponentBaseEditorTest, "Plugins.PCG.ComponentBase.Tracking.Priority", PCGTestsCommon::TestFlags)

bool FPCGComponentBaseTrackingPriorityTest::RunTest(const FString& Parameters)
{
	using namespace PCGComponentBaseEditorTest;
	FHarness Harness;
	UPCGComponentBaseTestLeaf* Leaf = Harness.Leaf;
	const IPCGGraphExecutionState& State = Leaf->GetExecutionState();
	constexpr double HashRange = 1.0 / 16384.0;

	Leaf->TrackingPriority = 0.0;
	const double HashFraction = State.GetDynamicTrackingPriority();
	UTEST_TRUE("Hash fraction is positive", HashFraction >= 0.0);
	UTEST_TRUE("Hash fraction stays below the compared precision", HashFraction < HashRange);

	// The user value is kept, the hash only orders components of equal priority.
	Leaf->TrackingPriority = 5.0;
	UTEST_EQUAL_TOLERANCE("Positive priority", State.GetDynamicTrackingPriority(), 5.0 + HashFraction, UE_DOUBLE_SMALL_NUMBER);

	Leaf->TrackingPriority = -5.0;
	UTEST_EQUAL_TOLERANCE("Negative priority", State.GetDynamicTrackingPriority(), -5.0 - HashFraction, UE_DOUBLE_SMALL_NUMBER);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentBaseIgnoredChangeOriginsTest, FPCGComponentBaseEditorTest, "Plugins.PCG.ComponentBase.IgnoredChangeOrigins", PCGTestsCommon::TestFlags)

bool FPCGComponentBaseIgnoredChangeOriginsTest::RunTest(const FString& Parameters)
{
	using namespace PCGComponentBaseEditorTest;
	FHarness Harness;
	UPCGComponentBaseTestLeaf* Leaf = Harness.Leaf;

	AActor* ChangeOrigin = NewObject<AActor>();
	AActor* OtherOrigin = NewObject<AActor>();
	const UObject* FoundOrigin = nullptr;
	EPCGIgnoreChangeOriginReason Reason = EPCGIgnoreChangeOriginReason::None;

	UTEST_FALSE("Nothing ignored initially", Leaf->IsIgnoringChangeOrigin(ChangeOrigin));

	// Scopes are counted and the origin is ignored until the last one ends.
	Leaf->StartIgnoringChangeOriginDuringGeneration(ChangeOrigin);
	Leaf->StartIgnoringChangeOriginDuringGeneration(ChangeOrigin);

	TArray<const UObject*> Origins{ OtherOrigin, ChangeOrigin };
	UTEST_TRUE("Origin ignored among others", Leaf->IsIgnoringAnyChangeOrigins(Origins, FoundOrigin, Reason));
	UTEST_TRUE("Ignored origin reported", FoundOrigin == ChangeOrigin);
	UTEST_TRUE("Generation scope reason", Reason == EPCGIgnoreChangeOriginReason::GenerationIgnoredObject);
	UTEST_FALSE("Other origin not ignored", Leaf->IsIgnoringChangeOrigin(OtherOrigin));

	Leaf->StopIgnoringChangeOriginDuringGeneration(ChangeOrigin);
	UTEST_TRUE("Still ignored after one of two scopes ends", Leaf->IsIgnoringChangeOrigin(ChangeOrigin));
	Leaf->StopIgnoringChangeOriginDuringGeneration(ChangeOrigin);
	UTEST_FALSE("Not ignored after the last scope ends", Leaf->IsIgnoringChangeOrigin(ChangeOrigin));

	// The scoped helper ignores the origin for the duration of the call.
	bool bIgnoredInScope = false;
	Leaf->IgnoreChangeOriginDuringGenerationWithScope(ChangeOrigin, [Leaf, ChangeOrigin, &bIgnoredInScope]()
	{
		bIgnoredInScope = Leaf->IsIgnoringChangeOrigin(ChangeOrigin);
	});
	UTEST_TRUE("Ignored within the scope", bIgnoredInScope);
	UTEST_FALSE("Not ignored after the scope", Leaf->IsIgnoringChangeOrigin(ChangeOrigin));

	// The leaf policy is consulted before the scopes.
	Leaf->PolicyIgnoredChangeOrigin = OtherOrigin;
	TArray<const UObject*> PolicyOrigins{ ChangeOrigin, OtherOrigin };
	UTEST_TRUE("Policy ignores", Leaf->IsIgnoringAnyChangeOrigins(PolicyOrigins, FoundOrigin, Reason));
	UTEST_TRUE("Policy origin reported", FoundOrigin == OtherOrigin);
	UTEST_TRUE("Policy reason", Reason == EPCGIgnoreChangeOriginReason::ComponentDisabledLandscapeTracking);
	Leaf->PolicyIgnoredChangeOrigin = nullptr;

	// A completed generation purges leftover scopes with a warning, a cancelled one silently.
	Harness.MakeExecutable();
	AddExpectedMessage(TEXT("ResetIgnoredChangeOrigins: IgnoredChangeOrigins should be empty"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, /*Occurrences=*/1, /*IsRegex=*/false);

	Leaf->StartIgnoringChangeOriginDuringGeneration(ChangeOrigin);
	UTEST_TRUE("Generation accepted", Harness.Generate() != InvalidPCGTaskId);
	Harness.Subsystem->TickUntilIdle();
	UTEST_FALSE("Completion purged the scope", Leaf->IsIgnoringChangeOrigin(ChangeOrigin));

	Leaf->StartIgnoringChangeOriginDuringGeneration(ChangeOrigin);
	UTEST_TRUE("Regeneration accepted", Harness.Generate(/*bForce=*/true) != InvalidPCGTaskId);
	Leaf->GetExecutionState().Cancel();
	UTEST_FALSE("Cancellation purged the scope", Leaf->IsIgnoringChangeOrigin(ChangeOrigin));

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentBaseDirtyTest, FPCGComponentBaseEditorTest, "Plugins.PCG.ComponentBase.Dirty", PCGTestsCommon::TestFlags)

bool FPCGComponentBaseDirtyTest::RunTest(const FString& Parameters)
{
	using namespace PCGComponentBaseEditorTest;
	FHarness Harness;
	UPCGComponentBaseTestLeaf* Leaf = Harness.Leaf;
	Harness.MakeExecutable();

	UTEST_TRUE("Generation accepted", Harness.Generate() != InvalidPCGTaskId);
	Harness.Subsystem->TickUntilIdle();
	UTEST_FALSE("Fresh content is not stale", Leaf->bDirtyGenerated);
	UTEST_TRUE("Generated this session", Leaf->GetExecutionState().WasGeneratedThisSession());
	UTEST_TRUE("Fresh content refuses a plain request", Harness.Generate() == InvalidPCGTaskId);

	// Stale content accepts a plain request and comes back clean.
	Leaf->DirtyGenerated();
	UTEST_TRUE("Dirtied", Leaf->bDirtyGenerated);
	UTEST_TRUE("Stale content accepts a plain request", Harness.Generate() != InvalidPCGTaskId);
	Harness.Subsystem->TickUntilIdle();
	UTEST_FALSE("Regenerated content is not stale", Leaf->bDirtyGenerated);
	TestGenerationStatuses(TEXT("Two generations completed"), Harness, { EPCGGenerationStatus::Completed, EPCGGenerationStatus::Completed });

	// Nothing is stale once the content is gone.
	Leaf->DirtyGenerated();
	Harness.Cleanup(/*bImmediate=*/true);
	UTEST_FALSE("Cleaned content is not stale", Leaf->bDirtyGenerated);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentBaseRefreshTest, FPCGComponentBaseEditorTest, "Plugins.PCG.ComponentBase.Refresh", PCGTestsCommon::TestFlags)

bool FPCGComponentBaseRefreshTest::RunTest(const FString& Parameters)
{
	using namespace PCGComponentBaseEditorTest;

	// Requests coalesce into one refresh, which leaves a never generated component alone.
	{
		FHarness Harness;
		Harness.MakeExecutable();

		Harness.Leaf->Refresh();
		Harness.Leaf->Refresh();
		UTEST_TRUE("Refresh pending", Harness.Leaf->IsRefreshInProgress());

		Harness.Subsystem->TickUntilIdle();

		UTEST_EQUAL("Coalesced refreshes", Harness.Leaf->NumRefreshes, 1);
		UTEST_FALSE("Refresh done", Harness.Leaf->IsRefreshInProgress());
		UTEST_FALSE("Never generated stays ungenerated", Harness.Leaf->GetExecutionState().IsGenerated());
		UTEST_TRUE("No generation ran", Harness.Subsystem->GenerationStatuses.IsEmpty());
	}

	// Only stale content regenerates.
	{
		FHarness Harness;
		Harness.MakeExecutable();

		UTEST_TRUE("Generation accepted", Harness.Generate() != InvalidPCGTaskId);
		Harness.Subsystem->TickUntilIdle();

		Harness.Leaf->Refresh();
		Harness.Subsystem->TickUntilIdle();
		UTEST_EQUAL("Refresh of fresh content ran", Harness.Leaf->NumRefreshes, 1);
		TestGenerationStatuses(TEXT("Fresh content did not regenerate"), Harness, { EPCGGenerationStatus::Completed });

		Harness.Leaf->DirtyGenerated();
		Harness.Leaf->Refresh();
		Harness.Subsystem->TickUntilIdle();
		UTEST_EQUAL("Refresh of stale content ran", Harness.Leaf->NumRefreshes, 2);
		UTEST_FALSE("Regenerated content is not stale", Harness.Leaf->bDirtyGenerated);
		TestGenerationStatuses(TEXT("Stale content regenerated"), Harness, { EPCGGenerationStatus::Completed, EPCGGenerationStatus::Completed });
	}

	// A generation that started executing is cancelled and restarted.
	{
		FHarness Harness;
		Harness.MakeExecutable();

		UTEST_TRUE("Generation accepted", Harness.Generate() != InvalidPCGTaskId);
		// Stands in for the pre-graph task, which the executor may or may not have run yet.
		Harness.Leaf->StartGenerationInProgress();

		Harness.Leaf->Refresh();
		UTEST_FALSE("Started generation cancelled", Harness.Leaf->IsGenerating());
		UTEST_FALSE("In-progress flag cleared", Harness.Leaf->IsGenerationInProgress());

		Harness.Subsystem->TickUntilIdle();
		UTEST_TRUE("Regenerated", Harness.Leaf->GetExecutionState().IsGenerated());
		TestGenerationStatuses(TEXT("Aborted then completed"), Harness, { EPCGGenerationStatus::Aborted, EPCGGenerationStatus::Completed });
	}

	// A clean component must restart a forced regeneration cancelled by a refresh that did not dirty it.
	{
		FHarness Harness;
		Harness.MakeExecutable();
		UPCGGraph* Graph = Harness.Leaf->GetGraph();
		Graph->AddEdge(Graph->GetInputNode(), PCGPinConstants::DefaultInputLabel, Graph->GetOutputNode(), PCGPinConstants::DefaultOutputLabel);
		Harness.Subsystem->TickUntilIdle();

		// The initial generation runs on the default input element, which warns that the graph reads the input pin it leaves empty.
		AddExpectedMessage(TEXT("reads the implicit input pins (In)"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, /*Occurrences=*/1, /*IsRegex=*/false);

		UTEST_TRUE("Initial generation accepted", Harness.Generate() != InvalidPCGTaskId);
		Harness.Subsystem->TickUntilIdle();
		UTEST_TRUE("Previously generated", Harness.Leaf->bGenerated);
		UTEST_FALSE("Previously generated content is clean", Harness.Leaf->bDirtyGenerated);

		const TSharedRef<FControlledInputElement> InputElement = MakeShared<FControlledInputElement>();
		Harness.Leaf->InputElementOverride = InputElement;
		UTEST_TRUE("Forced regeneration accepted", Harness.Generate(/*bForce=*/true) != InvalidPCGTaskId);

		for (int32 Tick = 0; Tick < 1000 && !InputElement->bWasExecuted; ++Tick)
		{
			Harness.Subsystem->Tick();
		}

		UTEST_TRUE("Regeneration reached the input element", InputElement->bWasExecuted);
		UTEST_TRUE("Regeneration is executing", Harness.Leaf->IsGenerationInProgress());
		UTEST_FALSE("Preceding soft cleanup completed", Harness.Leaf->IsCleaningUp());
		UTEST_TRUE("Soft cleanup preserved generated state", Harness.Leaf->bGenerated);
		UTEST_FALSE("Regeneration did not dirty the component", Harness.Leaf->bDirtyGenerated);

		Harness.Leaf->Refresh();
		UTEST_FALSE("Regeneration cancelled", Harness.Leaf->IsGenerating());
		UTEST_TRUE("Restart refresh scheduled", Harness.Leaf->IsRefreshInProgress());
		UTEST_FALSE("Cancellation did not dirty the component", Harness.Leaf->bDirtyGenerated);

		InputElement->bHoldExecution = false;
		Harness.Subsystem->TickUntilIdle();
		TestGenerationStatuses(TEXT("Completed, cancelled, then restarted"), Harness,
			{ EPCGGenerationStatus::Completed, EPCGGenerationStatus::Aborted, EPCGGenerationStatus::Completed });
		UTEST_TRUE("Restart retained output", !Harness.Leaf->GetGeneratedGraphOutput().TaggedData.IsEmpty());
		UTEST_FALSE("Restarted content is clean", Harness.Leaf->bDirtyGenerated);
		UTEST_FALSE("Restart refresh finished", Harness.Leaf->IsRefreshInProgress());
	}

	// A structural change cancels a generation that has not started; the refresh does not regenerate a component that never was.
	{
		FHarness Harness;
		Harness.MakeExecutable();

		UTEST_TRUE("Generation accepted", Harness.Generate() != InvalidPCGTaskId);

		Harness.Leaf->Refresh(EPCGChangeType::Structural);
		UTEST_FALSE("Scheduled generation cancelled", Harness.Leaf->IsGenerating());
		UTEST_TRUE("Refresh pending", Harness.Leaf->IsRefreshInProgress());

		Harness.Subsystem->TickUntilIdle();
		UTEST_EQUAL("Refresh ran", Harness.Leaf->NumRefreshes, 1);
		UTEST_FALSE("Never generated stays ungenerated", Harness.Leaf->GetExecutionState().IsGenerated());
		TestGenerationStatuses(TEXT("Aborted only"), Harness, { EPCGGenerationStatus::Aborted });
	}

	// A non structural change lets a generation that has not started run.
	{
		FHarness Harness;
		Harness.MakeExecutable();

		UTEST_TRUE("Generation accepted", Harness.Generate() != InvalidPCGTaskId);

		Harness.Leaf->Refresh();
		UTEST_TRUE("Scheduled generation kept", Harness.Leaf->IsGenerating());

		Harness.Subsystem->TickUntilIdle();
		UTEST_EQUAL("Refresh ran", Harness.Leaf->NumRefreshes, 1);
		TestGenerationStatuses(TEXT("Generated once"), Harness, { EPCGGenerationStatus::Completed });
	}

	// Rejected and handled requests must not reach shared scheduling.
	for (EPCGRefreshRequestResult RequestResult : { EPCGRefreshRequestResult::Rejected, EPCGRefreshRequestResult::Handled })
	{
		FHarness Harness;
		Harness.MakeExecutable();
		Harness.Leaf->RefreshRequestResult = RequestResult;

		Harness.Leaf->Refresh();
		UTEST_FALSE("Rejected or handled request schedules nothing", Harness.Leaf->IsRefreshInProgress());

		Harness.Subsystem->TickUntilIdle();
		UTEST_EQUAL("No refresh ran", Harness.Leaf->NumRefreshes, 0);
	}

	return true;
}

#endif // WITH_EDITOR
