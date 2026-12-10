// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Camera/PlayerCameraManager.h"
#include "GameFramework/GameplayCamerasPlayerCameraManager.h"
#include "GameFramework/PlayerController.h"
#include "Tests/AutomationCommon.h"

// UE-389088: Assertion failed: OwningController in FTViewTarget::CheckViewTarget, when a camera manager
// with no owning PlayerController is asked for its view target.

namespace UE::Cameras::Test
{
	/** Spawns a player controller (with its own camera manager) in a test world that hasn't begun play. */
	static APlayerController* SpawnTestPlayerController(UWorld* World)
	{
		APlayerController* PlayerController = World->SpawnActor<APlayerController>();
		if (PlayerController && !PlayerController->PlayerCameraManager)
		{
			PlayerController->SpawnPlayerCameraManager();
		}
		return PlayerController;
	}

	/**
 * Only records logs from the systems under test. In Fortnite, background systems (e.g. LogSparksSongCatalog)
 * log unrelated errors while the test runs, which would otherwise fail the test.
 */
	class FCameraManagerOwnershipTestBase : public FAutomationTestBase
	{
	public:
		FCameraManagerOwnershipTestBase(const FString& InName, const bool bInComplexTask)
			: FAutomationTestBase(InName, bInComplexTask)
		{
		}

		virtual bool ShouldCaptureLogCategory(const FName& Category) const override
		{
			static const TSet<FName> CapturedCategories = { TEXT("LogCameraSystem"), TEXT("LogPlayerCameraManager") };
			return CapturedCategories.Contains(Category);
		}
	};
}

// Engine: a camera manager that never ran InitializeFor (spawned directly, duplicated, placed) must not assert.
// Before the engine fix this hits check(OwningController) in FTViewTarget::CheckViewTarget, or check(PCOwner) in UpdateCamera.
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FCameraManagerWithoutOwnerTest, UE::Cameras::Test::FCameraManagerOwnershipTestBase,
	"System.Engine.GameplayCameras.CameraManagerOwnership.NeverInitialized",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCameraManagerWithoutOwnerTest::RunTest(const FString& Parameters)
{
	AddExpectedError(TEXT("CheckViewTarget called on a camera manager"), EAutomationExpectedErrorFlags::Contains, 0);
	AddExpectedError(TEXT("UpdateCamera called on camera manager"), EAutomationExpectedErrorFlags::Contains, 1);

	FTestWorldWrapper WorldWrapper;
	UTEST_TRUE("CreateWorld", WorldWrapper.CreateTestWorld(EWorldType::Game));
	UWorld* World = WorldWrapper.GetTestWorld();

	APlayerCameraManager* CameraManager = World->SpawnActor<APlayerCameraManager>();
	UTEST_NOT_NULL("CameraManager", CameraManager);
	UTEST_NULL("No owner", CameraManager->GetOwningPlayerController());

	UTEST_NULL("GetViewTarget", CameraManager->GetViewTarget());
	UTEST_NULL("GetViewTargetPawn", CameraManager->GetViewTargetPawn());
	CameraManager->UpdateCamera(0.016f);

	return true;
}

// Plugin: a normal steal/release returns the controller to its original camera manager.
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FGameplayCamerasStealReleaseTest, UE::Cameras::Test::FCameraManagerOwnershipTestBase,
	"System.Engine.GameplayCameras.CameraManagerOwnership.StealThenRelease",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FGameplayCamerasStealReleaseTest::RunTest(const FString& Parameters)
{
	using namespace UE::Cameras::Test;

	FTestWorldWrapper WorldWrapper;
	UTEST_TRUE("CreateWorld", WorldWrapper.CreateTestWorld(EWorldType::Game));
	UWorld* World = WorldWrapper.GetTestWorld();

	APlayerController* PlayerController = SpawnTestPlayerController(World);
	UTEST_NOT_NULL("PlayerController", PlayerController);
	APlayerCameraManager* OriginalCameraManager = PlayerController->PlayerCameraManager;
	UTEST_NOT_NULL("OriginalCameraManager", OriginalCameraManager);

	AGameplayCamerasPlayerCameraManager* GameplayCameraManager = World->SpawnActor<AGameplayCamerasPlayerCameraManager>();
	UTEST_NOT_NULL("GameplayCameraManager", GameplayCameraManager);

	GameplayCameraManager->StealPlayerController(PlayerController);
	UTEST_EQUAL("Stolen", PlayerController->PlayerCameraManager.Get(), (APlayerCameraManager*)GameplayCameraManager);
	UTEST_EQUAL("Stolen owner", GameplayCameraManager->GetOwningPlayerController(), PlayerController);

	GameplayCameraManager->ReleasePlayerController();
	UTEST_EQUAL("Restored", PlayerController->PlayerCameraManager.Get(), OriginalCameraManager);
	UTEST_EQUAL("Restored owner", OriginalCameraManager->GetOwningPlayerController(), PlayerController);
	UTEST_NULL("Released has no owner", GameplayCameraManager->GetOwningPlayerController());
	UTEST_NOT_NULL("GetViewTarget", PlayerController->GetViewTarget());

	return true;
}

// Plugin: stealing again while already holding a controller must not leave the controller on an ownerless camera manager.
// Before the plugin fix this fails at "Owned by controller" (the controller ends up on a released camera manager).
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FGameplayCamerasRestealCameraManagerTest, UE::Cameras::Test::FCameraManagerOwnershipTestBase,
	"System.Engine.GameplayCameras.CameraManagerOwnership.StealTwiceThenRelease",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FGameplayCamerasRestealCameraManagerTest::RunTest(const FString& Parameters)
{
	using namespace UE::Cameras::Test;

	AddExpectedError(TEXT("already controls"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedError(TEXT("isn't the active camera manager"), EAutomationExpectedErrorFlags::Contains, 1);

	FTestWorldWrapper WorldWrapper;
	UTEST_TRUE("CreateWorld", WorldWrapper.CreateTestWorld(EWorldType::Game));
	UWorld* World = WorldWrapper.GetTestWorld();

	APlayerController* PlayerController = SpawnTestPlayerController(World);
	UTEST_NOT_NULL("PlayerController", PlayerController);
	APlayerCameraManager* OriginalCameraManager = PlayerController->PlayerCameraManager;
	UTEST_NOT_NULL("OriginalCameraManager", OriginalCameraManager);

	AGameplayCamerasPlayerCameraManager* A = World->SpawnActor<AGameplayCamerasPlayerCameraManager>();
	AGameplayCamerasPlayerCameraManager* B = World->SpawnActor<AGameplayCamerasPlayerCameraManager>();
	UTEST_NOT_NULL("A", A);
	UTEST_NOT_NULL("B", B);

	A->StealPlayerController(PlayerController);   // PC -> A
	B->StealPlayerController(PlayerController);   // PC -> B (B's original is A)
	A->StealPlayerController(PlayerController);   // refused: A already controls PC          ("already controls")

	A->ReleasePlayerController();                  // refused: PC is on B, not A                ("isn't the active camera manager")
	B->ReleasePlayerController();                  // PC -> A, which still owns it

	UTEST_EQUAL("Owned by controller (after B release)",
		PlayerController->PlayerCameraManager->GetOwningPlayerController(), PlayerController);
	UTEST_NOT_NULL("GetViewTarget (after B release)", PlayerController->GetViewTarget());

	A->ReleasePlayerController();                  // PC -> original
	UTEST_EQUAL("Back on original", PlayerController->PlayerCameraManager.Get(), OriginalCameraManager);
	UTEST_EQUAL("Original owned by controller", OriginalCameraManager->GetOwningPlayerController(), PlayerController);
	UTEST_NOT_NULL("GetViewTarget (final)", PlayerController->GetViewTarget());

	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS