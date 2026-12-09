// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGComponent.h"
#include "PCGComponentLite.h"
#include "PCGGraph.h"
#include "PCGGraphExecutionRegistry.h"
#include "PCGManagedResource.h"
#include "PCGManagedISMComponent.h"
#include "PCGManagedResourceContainer.h"
#include "PCGModule.h"
#include "Helpers/PCGHelpers.h"
#include "Tests/PCGComponentTestCommon.h"
#include "Tests/PCGTestsCommon.h"

#include "Algo/Count.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "UObject/UnrealType.h"

#if WITH_EDITOR

/** The editor actions shared by the PCG actor components, run on a Lite component sharing its actor with a legacy one. */
namespace PCGComponentLiteEditorActionsTest
{
	using namespace PCGComponentTestCommon;

	/** A Lite and a legacy component on one actor, each spawning a cube instance on it. */
	struct FHarness : public FWorldHarness
	{
		FHarness()
		{
			Actor = SpawnActor();
			Lite = AddComponent<UPCGComponentLite>(Actor, TEXT("PCGLite"));
			Legacy = AddComponent<UPCGComponent>(Actor, TEXT("PCGLegacy"));
			AssignGraph(Lite, MakeMeshGraph());
			AssignGraph(Legacy, MakeMeshGraph());
		}

		bool GenerateBoth()
		{
			return PCGComponentTestCommon::Generate(Lite) != InvalidPCGTaskId
				&& PCGComponentTestCommon::Generate(Legacy) != InvalidPCGTaskId
				&& TickUntilIdle();
		}

		AActor* Actor = nullptr;
		UPCGComponentLite* Lite = nullptr;
		UPCGComponent* Legacy = nullptr;
	};

	/** Switches the editing mode as the details panel does: the transient value is written, then the property change is notified. */
	void EditEditingMode(UPCGComponentBase* InComponent, EPCGEditorDirtyMode InEditingMode)
	{
		InComponent->SetEditingMode(InEditingMode, InComponent->GetSerializedEditingMode());
		FPropertyChangedEvent EditingModeChangedEvent(UPCGComponentBase::StaticClass()->FindPropertyByName(TEXT("CurrentEditingMode")));
		InComponent->PostEditChangeProperty(EditingModeChangedEvent);
	}

	int32 CountListings(const TArray<FPCGGraphExecutionSourceDescriptor>& InDescriptors, const IPCGGraphExecutionSource* InSource)
	{
		return Algo::CountIf(InDescriptors, [InSource](const FPCGGraphExecutionSourceDescriptor& Descriptor) { return Descriptor.ExecutionSource == InSource; });
	}
}

using FPCGComponentLiteEditorActionsTest = PCGComponentTestCommon::FComponentAutomationTest;

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentLiteDiscoveryTest, FPCGComponentLiteEditorActionsTest, "Plugins.PCG.ComponentLite.Discovery", PCGTestsCommon::TestFlags)

bool FPCGComponentLiteDiscoveryTest::RunTest(const FString& Parameters)
{
	using namespace PCGComponentLiteEditorActionsTest;
	FHarness Harness;
	UPCGComponentLite* WithoutGraph = Harness.AddComponent<UPCGComponentLite>(Harness.Actor, TEXT("PCGLiteWithoutGraph"));

	const TArray<FPCGGraphExecutionSourceDescriptor> Sources = FPCGModule::GetConstGraphExecutionRegistry().GatherExecutionSources();
	UTEST_EQUAL("Lite listed once", CountListings(Sources, Harness.Lite), 1);
	UTEST_EQUAL("Legacy listed once", CountListings(Sources, Harness.Legacy), 1);
	UTEST_EQUAL("Component without graph not listed", CountListings(Sources, WithoutGraph), 0);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentLiteClearPCGLinkTest, FPCGComponentLiteEditorActionsTest, "Plugins.PCG.ComponentLite.ClearPCGLink", PCGTestsCommon::TestFlags)

bool FPCGComponentLiteClearPCGLinkTest::RunTest(const FString& Parameters)
{
	using namespace PCGComponentLiteEditorActionsTest;
	FHarness Harness;
	UTEST_TRUE("Both generated", Harness.GenerateBoth());
	UInstancedStaticMeshComponent* LiteMesh = FindSpawnedMeshComponent(Harness.Lite);
	UInstancedStaticMeshComponent* LegacyMesh = FindSpawnedMeshComponent(Harness.Legacy);
	UTEST_NOT_NULL("Lite mesh component", LiteMesh);
	UTEST_NOT_NULL("Legacy mesh component", LegacyMesh);

	AActor* StampActor = Harness.Lite->ClearPCGLink(FPCGMoveResourceParams());
	UTEST_NOT_NULL("Stamp actor", StampActor);
	UTEST_TRUE("Stamp actor is a new actor", StampActor != Harness.Actor);
	UTEST_TRUE("Lite mesh component moved to the stamp actor", IsValid(LiteMesh) && LiteMesh->GetOwner() == StampActor);
	UTEST_EQUAL("Lite released its resources", CountManagedResources(Harness.Lite), 0);
	UTEST_TRUE("Lite content is stale", Harness.Lite->bDirtyGenerated);

	// The other component on the actor keeps its content.
	UTEST_TRUE("Legacy mesh component stays on the actor", IsValid(LegacyMesh) && LegacyMesh->GetOwner() == Harness.Actor);
	UTEST_EQUAL("Legacy keeps its resource", CountManagedResources(Harness.Legacy), 1);

	UTEST_TRUE("Idle", Harness.TickUntilIdle());

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentLitePurgeUnlinkedResourcesTest, FPCGComponentLiteEditorActionsTest, "Plugins.PCG.ComponentLite.PurgeUnlinkedResources", PCGTestsCommon::TestFlags)

bool FPCGComponentLitePurgeUnlinkedResourcesTest::RunTest(const FString& Parameters)
{
	using namespace PCGComponentLiteEditorActionsTest;
	FHarness Harness;
	UTEST_TRUE("Both generated", Harness.GenerateBoth());
	UInstancedStaticMeshComponent* LiteMesh = FindSpawnedMeshComponent(Harness.Lite);
	UInstancedStaticMeshComponent* LegacyMesh = FindSpawnedMeshComponent(Harness.Legacy);
	UTEST_NOT_NULL("Lite mesh component", LiteMesh);
	UTEST_NOT_NULL("Legacy mesh component", LegacyMesh);

	// A component tagged as generated by PCG that no component manages anymore.
	UInstancedStaticMeshComponent* Orphan = NewObject<UInstancedStaticMeshComponent>(Harness.Actor, TEXT("PCGOrphan"), RF_Transient);
	Orphan->ComponentTags.Add(PCGHelpers::DefaultPCGTag);
	Orphan->RegisterComponent();
	Harness.Actor->AddInstanceComponent(Orphan);

	// The Lite purge deletes the orphan with its own content and leaves the legacy content alone.
	Harness.Lite->CleanupAndPurgeUnlinkedResources({});
	UTEST_TRUE("Lite cleanup scheduled", Harness.Lite->IsCleaningUp());
	UTEST_TRUE("Lite purge completed", Harness.TickUntilIdle());
	UTEST_FALSE("Orphan destroyed", IsValid(Orphan));
	UTEST_FALSE("Lite mesh component released", IsValid(LiteMesh));
	UTEST_EQUAL("Lite released its resources", CountManagedResources(Harness.Lite), 0);
	UTEST_TRUE("Legacy mesh component kept", IsValid(LegacyMesh) && LegacyMesh->GetOwner() == Harness.Actor);
	UTEST_EQUAL("Legacy keeps its resource", CountManagedResources(Harness.Legacy), 1);

	// The legacy purge leaves the Lite content alone.
	UTEST_TRUE("Lite generation accepted", Generate(Harness.Lite) != InvalidPCGTaskId);
	UTEST_TRUE("Lite regenerated", Harness.TickUntilIdle());
	LiteMesh = FindSpawnedMeshComponent(Harness.Lite);
	UTEST_NOT_NULL("Lite mesh component spawned again", LiteMesh);

	Harness.Legacy->CleanupLocalDeleteAllGeneratedObjects({});
	UTEST_TRUE("Legacy cleanup scheduled", Harness.Legacy->IsCleaningUp());
	UTEST_TRUE("Legacy purge completed", Harness.TickUntilIdle());
	UTEST_FALSE("Legacy mesh component released", IsValid(LegacyMesh));
	UTEST_TRUE("Lite mesh component kept", IsValid(LiteMesh) && LiteMesh->GetOwner() == Harness.Actor);
	UTEST_EQUAL("Lite keeps its resource", CountManagedResources(Harness.Lite), 1);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentLitePreviewModeTest, FPCGComponentLiteEditorActionsTest, "Plugins.PCG.ComponentLite.PreviewMode", PCGTestsCommon::TestFlags)

bool FPCGComponentLitePreviewModeTest::RunTest(const FString& Parameters)
{
	using namespace PCGComponentLiteEditorActionsTest;
	FHarness Harness;
	UPCGComponentLite* Lite = Harness.Lite;
	UTEST_TRUE("Generation accepted", Generate(Lite) != InvalidPCGTaskId);
	UTEST_TRUE("Generation completed", Harness.TickUntilIdle());
	UInstancedStaticMeshComponent* MeshComponent = FindSpawnedMeshComponent(Lite);
	UTEST_NOT_NULL("Spawned mesh component", MeshComponent);
	const UPCGManagedResource* Resource = FindManagedResource<UPCGManagedISMComponent>(Lite);
	UTEST_NOT_NULL("Managed resource", Resource);
	UTEST_FALSE("Normal content is persistent", MeshComponent->HasAnyFlags(RF_Transient));

	EditEditingMode(Lite, EPCGEditorDirtyMode::Preview);
	UTEST_TRUE("Preview mode", Lite->GetExecutionState().IsInPreviewMode());
	UTEST_TRUE("Serialized mode follows the edit", Lite->GetSerializedEditingMode() == EPCGEditorDirtyMode::Preview);
	UTEST_TRUE("Preview content is transient", MeshComponent->HasAnyFlags(RF_Transient));
	UTEST_TRUE("Resource is preview content", Resource->IsPreview());
	UTEST_TRUE("Idle", Harness.TickUntilIdle());

	// A save in preview mode writes the persistent result, which is nothing here, and keeps the live content.
	TArray<uint8> Bytes;
	FObjectWriter Writer(Lite, Bytes);
	UTEST_EQUAL("Live resources kept", CountManagedResources(Lite), 1);
	UTEST_EQUAL("Live output kept", Lite->GetGeneratedGraphOutput().TaggedData.Num(), 1);

	UPCGComponentLite* Loaded = NewObject<UPCGComponentLite>(Harness.Actor, TEXT("PCGLiteLoaded"), RF_Transient);
	FObjectReader Reader(Bytes);
	Reader.SetCustomVersions(Writer.GetCustomVersions());
	Loaded->Serialize(Reader);
	UTEST_EQUAL("Preview resources are not saved", CountManagedResources(Loaded), 0);
	UTEST_TRUE("Preview output is not saved", Loaded->GetGeneratedGraphOutput().TaggedData.IsEmpty());
	UTEST_TRUE("Editing mode is saved", Loaded->GetSerializedEditingMode() == EPCGEditorDirtyMode::Preview);

	EditEditingMode(Lite, EPCGEditorDirtyMode::Normal);
	UTEST_FALSE("Normal mode", Lite->GetExecutionState().IsInPreviewMode());
	UTEST_FALSE("Content is persistent again", MeshComponent->HasAnyFlags(RF_Transient));
	UTEST_FALSE("Resource is persistent again", Resource->IsPreview());
	UTEST_TRUE("Idle again", Harness.TickUntilIdle());

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentLegacyLoadAsPreviewTest, FPCGComponentLiteEditorActionsTest, "Plugins.PCG.ComponentLite.LegacyLoadAsPreview", PCGTestsCommon::TestFlags)

bool FPCGComponentLegacyLoadAsPreviewTest::RunTest(const FString& Parameters)
{
	using namespace PCGComponentLiteEditorActionsTest;
	FHarness Harness;
	UPCGComponent* Legacy = Harness.Legacy;
	UTEST_TRUE("Generation accepted", Generate(Legacy) != InvalidPCGTaskId);
	UTEST_TRUE("Generation completed", Harness.TickUntilIdle());
	UPCGManagedISMComponent* Resource = FindManagedResource<UPCGManagedISMComponent>(Legacy);
	UTEST_NOT_NULL("Managed resource", Resource);

	// Recreate the resource storage of an asset saved before the shared resource container existed.
	const FArrayProperty* DeprecatedResourcesProperty = FindFProperty<FArrayProperty>(UPCGComponent::StaticClass(), "GeneratedResources");
	UTEST_NOT_NULL("Deprecated resource property", DeprecatedResourcesProperty);
	TArray<TObjectPtr<UPCGManagedResource>>& DeprecatedResources = *DeprecatedResourcesProperty->ContainerPtrToValuePtr<TArray<TObjectPtr<UPCGManagedResource>>>(Legacy);
	DeprecatedResources.Add(Resource);
	FPCGManagedResourceContainerHelper ContainerHelper(Legacy);
	ContainerHelper.ForgetAll();
	Resource->Rename(nullptr, Legacy, REN_DoNotDirty | REN_DontCreateRedirectors | REN_NonTransactional);
	Legacy->SetEditingMode(EPCGEditorDirtyMode::LoadAsPreview, EPCGEditorDirtyMode::LoadAsPreview);

	Legacy->PostLoad();

	UTEST_TRUE("Loaded as preview", Legacy->IsInPreviewMode());
	UTEST_TRUE("Deprecated resources migrated", DeprecatedResources.IsEmpty());
	UTEST_EQUAL("Migrated resource retained", FindManagedResource<UPCGManagedISMComponent>(Legacy), Resource);
	UTEST_TRUE("Migrated resource protected from preview changes", Resource->IsMarkedTransientOnLoad());
	UTEST_TRUE("Migrated resource included in persistent snapshot", ContainerHelper.GetConstLoadedPreviewResourcesNoLock().Contains(Resource));

	TArray<uint8> Bytes;
	FObjectWriter Writer(Legacy, Bytes);
	UPCGComponent* Loaded = NewObject<UPCGComponent>(Harness.Actor, "PCGLegacyLoaded", RF_Transient);
	FObjectReader Reader(Bytes);
	Reader.SetCustomVersions(Writer.GetCustomVersions());
	Loaded->Serialize(Reader);
	UTEST_EQUAL("Preview save preserves migrated resources", CountManagedResources(Loaded), 1);
	UTEST_EQUAL("Preview save preserves the persistent resource", FindManagedResource<UPCGManagedISMComponent>(Loaded), Resource);
	UTEST_EQUAL("Live resources survive preview save", CountManagedResources(Legacy), 1);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGComponentLitePreviewModeUndoTest, FPCGComponentLiteEditorActionsTest, "Plugins.PCG.ComponentLite.PreviewModeUndo", PCGTestsCommon::TestFlags)

bool FPCGComponentLitePreviewModeUndoTest::RunTest(const FString& Parameters)
{
	using namespace PCGComponentLiteEditorActionsTest;
	FHarness Harness;
	UPCGComponentLite* Lite = Harness.Lite;
	UTEST_TRUE("Generation accepted", Generate(Lite) != InvalidPCGTaskId);
	UTEST_TRUE("Generation completed", Harness.TickUntilIdle());
	UInstancedStaticMeshComponent* MeshComponent = FindSpawnedMeshComponent(Lite);
	UTEST_NOT_NULL("Spawned mesh component", MeshComponent);

	EditEditingMode(Lite, EPCGEditorDirtyMode::Preview);
	UTEST_TRUE("Preview content is transient", MeshComponent->HasAnyFlags(RF_Transient));
	UTEST_TRUE("Idle", Harness.TickUntilIdle());

	// Stands in for the transaction buffer, which restores the editing mode between the two calls.
	Lite->PreEditUndo();
	Lite->SetEditingMode(EPCGEditorDirtyMode::Normal, EPCGEditorDirtyMode::Normal);
	Lite->PostEditUndo();
	UTEST_FALSE("Undo restored persistent content", MeshComponent->HasAnyFlags(RF_Transient));
	UTEST_TRUE("Refresh pending", Lite->IsRefreshInProgress());
	UTEST_TRUE("Refresh completed", Harness.TickUntilIdle());
	UTEST_TRUE("Mesh component reused", IsValid(MeshComponent) && FindSpawnedMeshComponent(Lite) == MeshComponent);
	UTEST_FALSE("Regenerated content is persistent", MeshComponent->HasAnyFlags(RF_Transient));

	return true;
}

#endif // WITH_EDITOR
