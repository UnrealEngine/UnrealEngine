// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGComponentBase.h"
#include "PCGComponent.h"
#include "PCGComponentLite.h"
#include "PCGGraph.h"
#include "PCGManagedResource.h"
#include "PCGManagedActors.h"
#include "PCGManagedResourceContainer.h"
#include "PCGSubgraph.h"
#include "Elements/PCGActorSelector.h"
#include "Tests/PCGComponentBaseTestLeaf.h"
#include "Tests/PCGComponentTestCommon.h"
#include "Tests/PCGTestsCommon.h"

#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Serialization/CustomVersion.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "StructUtils/PropertyBag.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#if WITH_EDITOR

#include "Editor/Transactor.h"
#include "Misc/ScopeExit.h"
#include "Templates/UnrealTemplate.h"

/**
 * Editor behaviour of UPCGComponentBase (undo, preview save, tracking, dirty state, refresh), run on the minimal test leaf with a bare executor
 * hosted by a subsystem double. The behaviour available without the editor is covered by the PCGTests low-level tests.
 */
namespace PCGComponentBaseEditorTest
{
	using namespace PCGComponentTestCommon;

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

	/** The test leaf, executable on demand on a graph producing one point data. */
	struct FHarness : public FPCGComponentBaseTestLeafHarness
	{
		void MakeExecutable()
		{
			// The assignment is a graph change the component reacts to; it must find nothing to refresh with and leave no stale flag behind.
			Leaf->GetGraphInstance()->SetGraph(MakePointsGraph({ FTransform::Identity }));
			Leaf->bDirtyGenerated = false;

			AttachExecutor();
		}
	};

	FPCGSelectionKeyToSettingsMap MakeKeysToSettings(const FPCGSelectionKey& InKey, bool bIsCulled)
	{
		FPCGSelectionKeyToSettingsMap KeysToSettings;
		KeysToSettings.FindOrAdd(InKey).Emplace(/*Settings=*/nullptr, bIsCulled);
		return KeysToSettings;
	}
}

using FPCGComponentBaseEditorTest = PCGComponentTestCommon::FComponentAutomationTest;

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

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentUndoGraphCallbacksTest, FPCGComponentBaseEditorTest, "Plugins.PCG.ComponentBase.UndoGraphCallbacks", PCGTestsCommon::TestFlags)

bool FPCGComponentUndoGraphCallbacksTest::RunTest(const FString& Parameters)
{
	using namespace PCGComponentTestCommon;
	const FName InheritedName("Inherited");
	const FName OverrideName("Override");

	// Keep these transactions isolated from the editor's undo history.
	TGuardValue<ITransaction*> UndoGuard(GUndo, nullptr);
	const auto ApplyTransaction = [](FTransaction& Transaction)
	{
		TGuardValue<bool> TransactingGuard(GIsTransacting, true);
		Transaction.BeginOperation();
		Transaction.Apply();
		Transaction.EndOperation();
	};

	for (bool bLite : { false, true })
	{
		for (bool bNested : { false, true })
		{
			for (bool bRecordGraphInstance : { false, true })
			{
				FWorldHarness Harness;
				AActor* Actor = Harness.SpawnActor();
				Actor->SetFlags(RF_Transactional);
				UPCGComponentBase* Component = bLite
					? static_cast<UPCGComponentBase*>(Harness.AddComponent<UPCGComponentLite>(Actor))
					: static_cast<UPCGComponentBase*>(Harness.AddComponent<UPCGComponent>(Actor));
				Component->SetFlags(RF_Transactional);
				UPCGGraphInstance* Instance = Component->GetGraphInstance();
				Instance->SetFlags(RF_Transactional);

				UPCGGraph* Graph = MakePointsGraph(2);
				Graph->AddUserParameters({
					FPropertyBagPropertyDesc(InheritedName, EPropertyBagPropertyType::Int32),
					FPropertyBagPropertyDesc(OverrideName, EPropertyBagPropertyType::Int32) });
				Graph->SetGraphParameter<int32>(InheritedName, 7);
				UPCGGraphInterface* Parent = Graph;
				if (bNested)
				{
					UPCGGraphInstance* ParentInstance = NewObject<UPCGGraphInstance>();
					ParentInstance->SetGraph(Graph);
					UPCGGraphInstance* ChildInstance = NewObject<UPCGGraphInstance>();
					ChildInstance->SetGraph(ParentInstance);
					Parent = ChildInstance;
				}
				Component->SetGraphInterface(Parent);
				Instance->SetGraphParameter<int32>(OverrideName, 42);
				UTEST_TRUE("Initial graph assignment settled", Harness.TickUntilIdle());

				int32 NumNotifications = 0;
				int32 NumParameterNotifications = 0;
				const FDelegateHandle NotificationHandle = Instance->OnGraphChangedDelegate.AddLambda(
					[&NumNotifications](UPCGGraphInterface*, EPCGChangeType) { ++NumNotifications; });
				const FDelegateHandle ParameterNotificationHandle = Instance->OnGraphParametersChangedDelegate.AddLambda(
					[&NumParameterNotifications](UPCGGraphInterface*, EPCGGraphParameterEvent, FName) { ++NumParameterNotifications; });
				ON_SCOPE_EXIT
				{
					Instance->OnGraphChangedDelegate.Remove(NotificationHandle);
					Instance->OnGraphParametersChangedDelegate.Remove(ParameterNotificationHandle);
				};

				Graph->SetGraphParameter<int32>(InheritedName, 8);
				const int32 ExpectedNotifications = NumNotifications;
				UTEST_TRUE("Healthy graph receives change notifications", ExpectedNotifications > 0);
				UTEST_EQUAL("Healthy graph receives one parameter notification", NumParameterNotifications, 1);
				UTEST_TRUE("Baseline edit settled", Harness.TickUntilIdle());

				FTransaction Deletion(TEXT("PCGTest"), FText::FromString(TEXT("Delete PCG component")), true);
				Deletion.BeginOperation();
				{
					TGuardValue<ITransaction*> RecordingGuard(GUndo, &Deletion);
					Actor->Modify();
					Component->Modify();
					if (bRecordGraphInstance)
					{
						Instance->Modify();
					}
					Component->DestroyComponent();
				}
				Deletion.Finalize();
				Deletion.EndOperation();
				UTEST_EQUAL("Graph instance transaction participation", Deletion.ContainsObject(Instance), bRecordGraphInstance);
				UTEST_FALSE("Component deleted", IsValid(Component));

				for (int32 Cycle = 0; Cycle < 16; ++Cycle)
				{
					ApplyTransaction(Deletion);
					UTEST_TRUE("Undo restores component", IsValid(Component));
					UTEST_TRUE("Component listener restored", Instance->OnGraphChangedDelegate.IsBoundToObject(Component));
					UTEST_TRUE("Graph listener restored", Parent->OnGraphChangedDelegate.IsBoundToObject(Instance));
					UTEST_TRUE("Parameter listener restored", Parent->OnGraphParametersChangedDelegate.IsBoundToObject(Instance));
					UTEST_TRUE("Undo refresh settled", Harness.TickUntilIdle());

					// Graph changes also propagate through the parameter notification, so compare against the intact hierarchy.
					NumNotifications = 0;
					NumParameterNotifications = 0;
					Component->bDirtyGenerated = false;
					Graph->SetGraphParameter<int32>(InheritedName, 100 + Cycle);
					UTEST_EQUAL("Graph notification count unchanged", NumNotifications, ExpectedNotifications);
					UTEST_EQUAL("One parent parameter notification", NumParameterNotifications, 1);
					UTEST_TRUE("Component receives the notification", Component->bDirtyGenerated);
					const TValueOrError<int32, EPropertyBagResult> Inherited = Instance->GetGraphParameter<int32>(InheritedName);
					const TValueOrError<int32, EPropertyBagResult> Overridden = Instance->GetGraphParameter<int32>(OverrideName);
					UTEST_FALSE("Inherited value exists", Inherited.HasError());
					UTEST_FALSE("Override exists", Overridden.HasError());
					UTEST_EQUAL("Inherited value updated", Inherited.GetValue(), 100 + Cycle);
					UTEST_EQUAL("Local override retained", Overridden.GetValue(), 42);
					UTEST_TRUE("Parent edit settled", Harness.TickUntilIdle());
					UTEST_TRUE("Generation accepted", Generate(Component, true) != InvalidPCGTaskId);
					UTEST_TRUE("Generation finished", Harness.TickUntilIdle());
					UTEST_EQUAL("Restored graph produces its points", CountOutputPoints(Component), 2);

					ApplyTransaction(Deletion);
					UTEST_FALSE("Redo removes component", IsValid(Component));
					UTEST_FALSE("Redo removes graph listener", Parent->OnGraphChangedDelegate.IsBoundToObject(Instance));
					UTEST_FALSE("Redo removes parameter listener", Parent->OnGraphParametersChangedDelegate.IsBoundToObject(Instance));
					NumNotifications = 0;
					Graph->SetGraphParameter<int32>(InheritedName, 200 + Cycle);
					UTEST_EQUAL("Deleted component instance receives no parent notifications", NumNotifications, 0);
				}

				ApplyTransaction(Deletion);
				UTEST_TRUE("Leave component alive for cleanup", IsValid(Component));
				UTEST_TRUE("Final refresh settled", Harness.TickUntilIdle());
				UTEST_TRUE("Generate before reassignment", Generate(Component, true) != InvalidPCGTaskId);
				UTEST_TRUE("Generated before reassignment", Harness.TickUntilIdle());

				// Both objects participating must also tolerate parent reassignment in the same transaction.
				UPCGGraph* OtherGraph = MakePointsGraph(3);
				OtherGraph->AddUserParameters({
					FPropertyBagPropertyDesc(InheritedName, EPropertyBagPropertyType::Int32),
					FPropertyBagPropertyDesc(OverrideName, EPropertyBagPropertyType::Int32) });
				FTransaction Reassignment(TEXT("PCGTest"), FText::FromString(TEXT("Reassign PCG graph")), true);
				Reassignment.BeginOperation();
				{
					TGuardValue<ITransaction*> RecordingGuard(GUndo, &Reassignment);
					Component->Modify();
					Instance->SetGraph(OtherGraph);
				}
				Reassignment.Finalize();
				Reassignment.EndOperation();
				UTEST_TRUE("Reassignment settled", Harness.TickUntilIdle());
				UTEST_EQUAL("Reassignment regenerates automatically", CountOutputPoints(Component), 3);

				for (int32 Cycle = 0; Cycle < 8; ++Cycle)
				{
					ApplyTransaction(Reassignment);
					UTEST_TRUE("Original parent restored", Instance->Graph == Parent);
					UTEST_TRUE("Original parent bound", Parent->OnGraphChangedDelegate.IsBoundToObject(Instance));
					UTEST_FALSE("Other parent unbound", OtherGraph->OnGraphChangedDelegate.IsBoundToObject(Instance));
					UTEST_TRUE("Undo reassignment settled", Harness.TickUntilIdle());
					UTEST_EQUAL("Original graph output", CountOutputPoints(Component), 2);

					ApplyTransaction(Reassignment);
					UTEST_TRUE("Other parent restored", Instance->Graph == OtherGraph);
					UTEST_FALSE("Original parent unbound", Parent->OnGraphChangedDelegate.IsBoundToObject(Instance));
					UTEST_TRUE("Other parent bound", OtherGraph->OnGraphChangedDelegate.IsBoundToObject(Instance));
					UTEST_TRUE("Redo reassignment settled", Harness.TickUntilIdle());
					UTEST_EQUAL("Other graph output", CountOutputPoints(Component), 3);
				}
			}
		}
	}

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
	TestGenerationStatuses(TEXT("Two generations completed"), Harness.Subsystem->GenerationStatuses, { EPCGGenerationStatus::Completed, EPCGGenerationStatus::Completed });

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
		TestGenerationStatuses(TEXT("Fresh content did not regenerate"), Harness.Subsystem->GenerationStatuses, { EPCGGenerationStatus::Completed });

		Harness.Leaf->DirtyGenerated();
		Harness.Leaf->Refresh();
		Harness.Subsystem->TickUntilIdle();
		UTEST_EQUAL("Refresh of stale content ran", Harness.Leaf->NumRefreshes, 2);
		UTEST_FALSE("Regenerated content is not stale", Harness.Leaf->bDirtyGenerated);
		TestGenerationStatuses(TEXT("Stale content regenerated"), Harness.Subsystem->GenerationStatuses, { EPCGGenerationStatus::Completed, EPCGGenerationStatus::Completed });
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
		TestGenerationStatuses(TEXT("Aborted then completed"), Harness.Subsystem->GenerationStatuses, { EPCGGenerationStatus::Aborted, EPCGGenerationStatus::Completed });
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
		TestGenerationStatuses(TEXT("Completed, cancelled, then restarted"), Harness.Subsystem->GenerationStatuses,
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
		TestGenerationStatuses(TEXT("Aborted only"), Harness.Subsystem->GenerationStatuses, { EPCGGenerationStatus::Aborted });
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
		TestGenerationStatuses(TEXT("Generated once"), Harness.Subsystem->GenerationStatuses, { EPCGGenerationStatus::Completed });
	}

	// Cancelling a source that is not generating drops its queued refresh without reporting an aborted generation.
	{
		FHarness Harness;
		Harness.MakeExecutable();

		UTEST_TRUE("Generation accepted", Harness.Generate() != InvalidPCGTaskId);
		Harness.Subsystem->TickUntilIdle();

		Harness.Leaf->Refresh();
		UTEST_TRUE("Refresh pending", Harness.Leaf->IsRefreshInProgress());

		Harness.Subsystem->CancelAllGeneration();
		UTEST_FALSE("Queued refresh dropped", Harness.Leaf->IsRefreshInProgress());
		UTEST_TRUE("Generated content kept", Harness.Leaf->bGenerated);
		TestGenerationStatuses(TEXT("No aborted generation reported"), Harness.Subsystem->GenerationStatuses, { EPCGGenerationStatus::Completed });

		Harness.Leaf->Refresh();
		UTEST_TRUE("Refresh scheduled again", Harness.Leaf->IsRefreshInProgress());

		Harness.Subsystem->TickUntilIdle();
		UTEST_EQUAL("Only the second refresh ran", Harness.Leaf->NumRefreshes, 1);
		TestGenerationStatuses(TEXT("Fresh content did not regenerate"), Harness.Subsystem->GenerationStatuses, { EPCGGenerationStatus::Completed });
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
