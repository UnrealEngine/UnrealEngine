// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS
#if WITH_EDITOR

#include "CQTest.h"
#include "Test/MeshPartitionTestUtils.h"
#include "EditorWorldUtils.h"
#include "MeshPartition.h"
#include "MeshPartitionEditorComponent.h"
#include "MeshPartitionPreviewSection.h"
#include "Engine/World.h"
#include "Tests/AutomationCommon.h"
#include "Tests/AutomationEditorCommon.h"

using namespace UE::MeshPartition;

/**
 * Tests for MegaMesh Patch modifier
 */
TEST_CLASS_WITH_FLAGS(Patch, "MeshPartition.Modifier", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
{
private:
	// Test environment and core objects
	TUniquePtr<FScopedEditorWorld> ScopedEditorWorld;
	// CVars
	TSharedPtr<FScopedTestEnvironment> TestEnvironment;

	// Core test objects
	UWorld* World = nullptr;
	AMeshPartition* MegaMesh = nullptr;
	UMeshPartitionEditorComponent* MegaMeshEditorComponent = nullptr;

	// Test constants
	static constexpr int32 MeshWidth = 20000;
	static constexpr int32 MeshHeight = 20000;
	static constexpr int32 MeshWidthVertexCount = 100;
	static constexpr int32 MeshHeightVertexCount = 100;
	static constexpr int32 ExpectedPreviewSectionCount = 1;
	static inline const FString LevelPath = TEXT("/MeshPartition/UnitTests/MeshPartitionUnitTests");

public:
	BEFORE_EACH()
	{
		// Configure minimal editor world
		FWorldInitializationValues InitializationValues;
		InitializationValues.RequiresHitProxies(false);
		InitializationValues.ShouldSimulatePhysics(false);
		InitializationValues.EnableTraceCollision(false);
		InitializationValues.CreateNavigation(false);
		InitializationValues.CreateAISystem(false);
		InitializationValues.AllowAudioPlayback(false);
		InitializationValues.CreatePhysicsScene(true);

		// Spawn world
		ScopedEditorWorld = FAutomationEditorCommonUtils::CreateScopedEditorWorld(LevelPath, InitializationValues);
		ASSERT_THAT(IsNotNull(ScopedEditorWorld.Get(), TEXT("Failed to create scoped editor world")));

		World = ScopedEditorWorld->GetWorld();
		ASSERT_THAT(IsNotNull(World, TEXT("Failed to create valid test world")));

		// Need to disable DDC read/write, so that generated preview sections aren't written to DDC
		TestEnvironment = FScopedTestEnvironment::Get();
		ASSERT_THAT(IsNotNull(TestEnvironment.Get(), TEXT("Failed to get scoped test environment")));

		TestEnvironment->SetConsoleVariableValue(TEXT("MegaMesh.Preview.EnableDDCWrite"), TEXT("0"));
		TestEnvironment->SetConsoleVariableValue(TEXT("MegaMesh.Preview.EnableDDCRead"), TEXT("0"));
	}

	/**
	 * Verifies that when two patch modifiers with overlapping areas are applied, 
	 * the modifier with higher priority takes precedence over the lower one.
	 */
	TEST_METHOD(Verify_PatchModifier_Priority_System_Applies_Higher_Priority_First)
	{
		TestCommandBuilder
			.Do(TEXT("Create MegaMesh with test dimensions"), [this]()
			{
				// Create MegaMesh
				MegaMesh = TestUtils::CreateTestMesh(
					World, MeshWidth, MeshHeight, MeshWidthVertexCount, MeshHeightVertexCount);
				ASSERT_THAT(IsNotNull(MegaMesh, TEXT("Failed to create MegaMesh")));

				MegaMeshEditorComponent = Cast<UMeshPartitionEditorComponent>(MegaMesh->GetMeshPartitionComponent());
				ASSERT_THAT(IsNotNull(MegaMeshEditorComponent,
					TEXT("Failed to get MegaMeshEditorComponent from MegaMesh")));
			})
			.Then(TEXT("Create overlapping patch modifiers with different priorities"), [this]()
			{
				// Create high priority patch modifier
				{
					const FVector ModifierWorldLocation = FVector(0.0, 2000.0, 1500.0);
					constexpr double HighPriority = 1.0;
					AActor* HighPriorityPatchActor = World->SpawnActor<AActor>(AActor::StaticClass(),
						FTransform::Identity);
					ASSERT_THAT(IsNotNull(HighPriorityPatchActor, TEXT("Failed to spawn high priority MegaMeshModifier")));

					TestUtils::CreatePatchModifier(HighPriorityPatchActor, MegaMesh, ModifierWorldLocation, HighPriority);
				}
				// Create low priority patch modifier
				{
					const FVector ModifierWorldLocation = FVector(0.0, 1000.0, 2500.0);
					AActor* LowPriorityPatchActor = World->SpawnActor<AActor>(AActor::StaticClass(),
						FTransform::Identity);
					ASSERT_THAT(IsNotNull(LowPriorityPatchActor, TEXT("Failed to spawn low priority MegaMeshModifier")));

					TestUtils::CreatePatchModifier(LowPriorityPatchActor, MegaMesh, ModifierWorldLocation);
				}

				// Notify the editor component that modifiers have been assigned
				MegaMeshEditorComponent->OnModifierAssigned();
			})
			.Until(TEXT("Wait for preview section build to complete"), [this]()
			{
				return !MegaMeshEditorComponent->IsAnyPreviewSectionBuildActive();
			})
			.Then(TEXT("Validate preview section matches expected mesh"), [this]()
			{
				const APreviewSection* PreviewSection = nullptr;
				int32 PreviewSectionCount = 0;

				// Count and capture preview sections
				MegaMeshEditorComponent->ForAllPreviewSections([&](const APreviewSection* InPreviewSection)
				{
					PreviewSection = InPreviewSection;
					++PreviewSectionCount;
					return true;
				});

				// Validate preview section count
				ASSERT_THAT(AreEqual(ExpectedPreviewSectionCount, PreviewSectionCount,
					*FString::Printf(TEXT("PreviewSectionCount should be %d"), ExpectedPreviewSectionCount)));
				ASSERT_THAT(IsNotNull(PreviewSection, TEXT("MegaMesh PreviewSection is null")));

				// Validate preview mesh matches ground truth
				const FString GroundTruthAsset = TEXT("Verify_PatchModifier_Priority_System_Applies_Higher_Priority_First_GroundTruth");
				const FString GroundTruthPath = FString::Printf(
					TEXT("/MeshPartition/UnitTests/PatchModifierTests/%s.%s"),
					*GroundTruthAsset,
					*GroundTruthAsset
				);
				FString ErrorMessage;
				const bool bValid = TestUtils::ValidatePreviewMeshAgainstGroundTruth(
					MegaMeshEditorComponent,
					{ GroundTruthPath },
					ErrorMessage);

				ASSERT_THAT(IsTrue(bValid, *ErrorMessage));
			});
	}

	AFTER_EACH()
	{
		ScopedEditorWorld.Reset();
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	}
};

#endif // WITH_EDITOR
#endif // WITH_DEV_AUTOMATION_TESTS
