// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/CapsuleComponent.h"
#include "Components/ChildActorComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpringArmComponent.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/FileManager.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "PlayCheckBurstManager.h"
#include "PlayCheckCameraDirectorSubsystem.h"
#include "PlayCheckModule.h"
#include "PlayCheckSceneSnapshot.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "StaticMeshCompiler.h"
#include "Tickable.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

// The behaviour the live probes proved and no suite covered: a dilation capture's slomo restore, a
// capture outliving another world's teardown, the first orbit carrying the staged lens over, a verb
// landing after the staged camera was destroyed, a staged shot ending mid-capture and where its end
// is placed, and the subject-bounds walk's inclusion and exclusion rules. Each runs in a transient
// Game world registered as a world context, so everything PlayCheck resolves through the engine's
// context list finds it, and nothing needs a viewport or a tick; placing a shot's end needs no world.
namespace PlayCheckWorldBehaviourTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
	constexpr double LocationToleranceUu = 0.01;
	constexpr double AngleToleranceDegrees = 0.01;

	class FScopedTestGameWorld
	{
	public:
		FScopedTestGameWorld()
		{
			check(GEngine);
			World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld=*/false);
			check(World);
			FWorldContext& WorldContext = GEngine->CreateNewWorldContext(EWorldType::Game);
			WorldContext.SetCurrentWorld(World);
			World->InitializeActorsForPlay(FURL());
			World->BeginPlay();
		}

		~FScopedTestGameWorld()
		{
			World->EndPlay(EEndPlayReason::Quit);
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(/*bInformEngineOfWorld=*/false);
		}

		UWorld* Get() const { return World; }

	private:
		UWorld* World = nullptr;
	};

	UStaticMesh* LoadCubeMesh()
	{
		UStaticMesh* const CubeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		check(CubeMesh);
#if WITH_EDITOR
		// A mesh still compiling gives its component no scene proxy, and the bounds walk would then read
		// the cube as colliding-only.
		FStaticMeshCompilingManager::Get().FinishCompilation({ CubeMesh });
#endif
		return CubeMesh;
	}

	AActor* SpawnActorWithRoot(UWorld& World, const FVector& Location, UClass* const ActorClass = AActor::StaticClass())
	{
		AActor* const Actor = World.SpawnActor<AActor>(ActorClass, FTransform(Location));
		check(Actor);
		USceneComponent* const Root = NewObject<USceneComponent>(Actor, TEXT("SubjectRoot"));
		Root->SetMobility(EComponentMobility::Movable);
		Actor->SetRootComponent(Root);
		Root->RegisterComponent();
		Root->SetWorldLocation(Location);
		return Actor;
	}

	// The cube's own half-size is 50 uu; Scale stretches it. The mesh is set before the component is
	// registered, so the component registers with a scene proxy on the spot.
	UStaticMeshComponent* AddCube(AActor& Owner, USceneComponent& Parent, const FName Name,
		const FVector& RelativeLocation, const FVector& Scale)
	{
		UStaticMeshComponent* const Cube = NewObject<UStaticMeshComponent>(&Owner, Name);
		Cube->SetMobility(EComponentMobility::Movable);
		Cube->SetStaticMesh(LoadCubeMesh());
		Cube->SetRelativeLocation(RelativeLocation);
		Cube->SetRelativeScale3D(Scale);
		Cube->SetupAttachment(&Parent);
		Cube->RegisterComponent();
		return Cube;
	}

	ACameraActor* FindStagedCamera(UWorld& World)
	{
		for (TActorIterator<ACameraActor> CameraIterator(&World); CameraIterator; ++CameraIterator)
		{
			if (CameraIterator->GetName().StartsWith(UPlayCheckCameraDirectorSubsystem::StagedCameraNamePrefix))
			{
				return *CameraIterator;
			}
		}
		return nullptr;
	}

	// A parse failure fails the test and yields an empty object, so the field reads after it fail too
	// rather than dereference nothing.
	TSharedPtr<FJsonObject> ParseJson(FAutomationTestBase& Test, const FString& JsonText)
	{
		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonText);
		const bool bParsed = FJsonSerializer::Deserialize(Reader, Root) && Root.IsValid();
		Test.TestTrue(TEXT("the JSON parses"), bParsed);
		return bParsed ? Root : MakeShared<FJsonObject>();
	}

	// The world the director tests stage in: a player controller to take the view target from and a
	// subject whose root sits at the origin.
	struct FDirectorStage
	{
		FScopedTestGameWorld TestWorld;
		UPlayCheckCameraDirectorSubsystem* Director = nullptr;
		AActor* SubjectActor = nullptr;

		FDirectorStage()
		{
			UWorld* const World = TestWorld.Get();
			World->SpawnActor<APlayerController>(APlayerController::StaticClass(), FTransform::Identity);
			Director = World->GetSubsystem<UPlayCheckCameraDirectorSubsystem>();
			check(Director);
			SubjectActor = SpawnActorWithRoot(*World, FVector::ZeroVector);
		}

		void TickDirector() const
		{
			// Tick is the director's own; reached through the tickable interface the engine calls.
			static_cast<FTickableGameObject*>(Director)->Tick(0.0f);
		}
	};
}

// A Dilation capture's slomo is applied to the world, and handed back only while the world still
// holds it: a game that set its own dilation mid-run keeps it, and the manifest records what ran.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckSlomoRestoreTest,
	"PlayCheck.World.SlomoRestore", PlayCheckWorldBehaviourTest::Flags)

bool FPlayCheckSlomoRestoreTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckWorldBehaviourTest;
	// The test's own manager overrides the same process-global throttle and timestep the module's run
	// holds until it finishes, so the two would restore each other's settings.
	const FPlayCheckBurstManager& ModuleManager = FPlayCheckModule::Get();
	if (!ModuleManager.IsIdle())
	{
		AddError(FString::Printf(TEXT("a capture is in flight (token=%llu) -- run this with no capture running"),
			ModuleManager.GetActiveRunToken()));
		return false;
	}
	FScopedTestGameWorld TestWorld;
	AWorldSettings* const WorldSettings = TestWorld.Get()->GetWorldSettings();
	check(WorldSettings);
	const FString Tag = TEXT("playcheck_slomo_restore_test");

	// A capture films the first play world with a local player. With a PIE session open that is the
	// session, and this test would slow it, so it refuses instead.
	if (UE::PlayCheckScene::GetPlayWorld() != TestWorld.Get())
	{
		AddError(TEXT("another play world is live, and a capture would slow it rather than the test world -- run this with no PIE session open"));
		return false;
	}

	// Films one aborted 0.25 slomo run and returns its manifest's time_dilation record. MidRun, when
	// set, is the dilation the "game" sets while the run is in flight.
	auto FilmAbortedRun = [this, &Tag, WorldSettings](const TCHAR* const Label, const TOptional<float> MidRun)
	{
		FPlayCheckBurstOptions Options;
		Options.SlomoFactor = 0.25f;
		Options.Label = Label;
		FPlayCheckBurstManager Manager;
		FString Error;
		const uint64 Token = Manager.Begin(Tag, Options, Error);
		if (!TestNotEqual(FString::Printf(TEXT("%s: the run begins (%s)"), Label, *Error), Token, uint64(0)))
		{
			return TSharedPtr<FJsonObject>();
		}
		TestEqual(FString::Printf(TEXT("%s: slomo is applied to the world"), Label), WorldSettings->TimeDilation, 0.25f);
		if (MidRun.IsSet())
		{
			WorldSettings->SetTimeDilation(MidRun.GetValue());
		}
		TestEqual(FString::Printf(TEXT("%s: the abort names the run"), Label), Manager.AbortForShutdown(), Token);
		FPlayCheckBurstResult Result;
		TestTrue(FString::Printf(TEXT("%s: the aborted run's result is served"), Label), Manager.TryConsumeResult(Token, Result));
		FString ManifestText;
		TestTrue(FString::Printf(TEXT("%s: the aborted run wrote a manifest"), Label),
			FFileHelper::LoadFileToString(ManifestText, *Result.ManifestPath));
		const TSharedPtr<FJsonObject> Manifest = ParseJson(*this, ManifestText);
		const TSharedPtr<FJsonObject>* TimeDilation = nullptr;
		const bool bHasRecord = Manifest.IsValid() && Manifest->TryGetObjectField(TEXT("time_dilation"), TimeDilation);
		TestTrue(FString::Printf(TEXT("%s: the manifest carries time_dilation"), Label), bHasRecord);
		return bHasRecord ? *TimeDilation : TSharedPtr<FJsonObject>();
	};

	// Each of the three runs is aborted, which is how a run is ended without a viewport to film, and
	// each says at Begin that the test world has none.
	AddExpectedMessagePlain(TEXT("which has no game viewport"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 3);
	AddExpectedMessagePlain(TEXT("module_shutdown while state=Capturing"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 3);
	AddExpectedMessagePlain(TEXT("reason=module_shutdown"), ELogVerbosity::Error,
		EAutomationExpectedMessageFlags::Contains, 3);

	// 1. Nothing else touched the dilation: the prior 1.0 is restored.
	WorldSettings->SetTimeDilation(1.0f);
	const TSharedPtr<FJsonObject> Restored = FilmAbortedRun(TEXT("restored"), TOptional<float>());
	TestEqual(TEXT("restored: the world is back at its prior dilation"), WorldSettings->TimeDilation, 1.0f);
	if (Restored.IsValid())
	{
		TestEqual(TEXT("restored: restore"), Restored->GetStringField(TEXT("restore")), FString(TEXT("restored")));
		TestTrue(TEXT("restored: set_by_capture"), Restored->GetBoolField(TEXT("set_by_capture")));
		TestEqual(TEXT("restored: found_at_begin"), Restored->GetNumberField(TEXT("found_at_begin")), 1.0);
		TestEqual(TEXT("restored: applied"), Restored->GetNumberField(TEXT("applied")), 0.25);
		TestTrue(TEXT("restored: held_for_whole_run"), Restored->GetBoolField(TEXT("held_for_whole_run")));
		TestEqual(TEXT("restored: filming_ticks_off_expected"), Restored->GetNumberField(TEXT("filming_ticks_off_expected")), 0.0);
		const FString TestWorldName = TestWorld.Get()->GetOutermost()->GetName();
		TestEqual(TEXT("restored: the filmed world is the test world"), Restored->GetStringField(TEXT("filmed_world")), TestWorldName);
		TestEqual(TEXT("restored: a standalone world slows itself"), Restored->GetStringField(TEXT("slowed_world")), TestWorldName);
	}

	// 2. The game set its own dilation mid-run: it is left in place, and the record shows the change.
	AddExpectedMessagePlain(TEXT("the world's time dilation changed during the capture"), ELogVerbosity::Warning);
	AddExpectedMessagePlain(TEXT("so the game changed it during the run and owns it now"), ELogVerbosity::Warning);
	const TSharedPtr<FJsonObject> Left = FilmAbortedRun(TEXT("left_game_value"), TOptional<float>(0.5f));
	TestEqual(TEXT("left_game_value: the game's dilation stands"), WorldSettings->TimeDilation, 0.5f);
	if (Left.IsValid())
	{
		TestEqual(TEXT("left_game_value: restore"), Left->GetStringField(TEXT("restore")), FString(TEXT("left_game_value")));
		TestFalse(TEXT("left_game_value: held_for_whole_run"), Left->GetBoolField(TEXT("held_for_whole_run")));
		TestEqual(TEXT("left_game_value: observed_min"), Left->GetNumberField(TEXT("observed_min")), 0.25);
		TestEqual(TEXT("left_game_value: observed_max"), Left->GetNumberField(TEXT("observed_max")), 0.5);
	}

	// 3. slomo is absolute: a game running at 0.5 films at 0.25, not 0.125, and gets its 0.5 back.
	WorldSettings->SetTimeDilation(0.5f);
	AddExpectedMessagePlain(TEXT("slomo is absolute"), ELogVerbosity::Warning);
	const TSharedPtr<FJsonObject> Absolute = FilmAbortedRun(TEXT("absolute"), TOptional<float>());
	TestEqual(TEXT("absolute: the game's own dilation is handed back"), WorldSettings->TimeDilation, 0.5f);
	if (Absolute.IsValid())
	{
		TestEqual(TEXT("absolute: found_at_begin"), Absolute->GetNumberField(TEXT("found_at_begin")), 0.5);
		TestEqual(TEXT("absolute: applied"), Absolute->GetNumberField(TEXT("applied")), 0.25);
		TestEqual(TEXT("absolute: restore"), Absolute->GetStringField(TEXT("restore")), FString(TEXT("restored")));
	}

	WorldSettings->SetTimeDilation(1.0f);
	IFileManager::Get().DeleteDirectory(*(FPaths::ProjectSavedDir() / TEXT("Capture") / Tag),
		/*RequireExists=*/false, /*Tree=*/true);
	return true;
}

// A capture ends with the world it films and with no other. FWorldDelegates::OnWorldBeginTearDown
// fires for every world, so another play world going away -- one of this suite's own test worlds,
// the other client of a multi-client PIE session -- must leave the run filming, while the filmed
// world's own teardown still aborts it. Driven through the module's manager, because the module is
// what listens for the teardown.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckTeardownOfAnotherWorldTest,
	"PlayCheck.World.TeardownOfAnotherWorld", PlayCheckWorldBehaviourTest::Flags)

bool FPlayCheckTeardownOfAnotherWorldTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckWorldBehaviourTest;
	FPlayCheckBurstManager& Manager = FPlayCheckModule::Get();
	if (!Manager.IsIdle())
	{
		AddError(FString::Printf(TEXT("a capture is in flight (token=%llu) -- run this with no capture running"),
			Manager.GetActiveRunToken()));
		return false;
	}
	TUniquePtr<FScopedTestGameWorld> FilmedWorld = MakeUnique<FScopedTestGameWorld>();
	if (UE::PlayCheckScene::GetPlayWorld() != FilmedWorld->Get())
	{
		AddError(TEXT("another play world is live, and the capture would film it rather than the test world -- run this with no PIE session open"));
		return false;
	}
	const FString Tag = TEXT("playcheck_teardown_test");

	FPlayCheckBurstOptions Options;
	Options.Label = TEXT("another_world");
	AddExpectedMessagePlain(TEXT("which has no game viewport"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1);
	FString Error;
	const uint64 Token = Manager.Begin(Tag, Options, Error);
	if (!TestNotEqual(FString::Printf(TEXT("the run begins (%s)"), *Error), Token, uint64(0)))
	{
		return false;
	}

	{
		FScopedTestGameWorld OtherPlayWorld;
		TestTrue(TEXT("the capture still films the first play world"),
			UE::PlayCheckScene::GetPlayWorld() == FilmedWorld->Get());
	}
	TestTrue(TEXT("another play world's teardown leaves the run filming"), Manager.IsCapturing());
	TestEqual(TEXT("the run that is filming is still this one"), Manager.GetActiveRunToken(), Token);

	AddExpectedMessagePlain(TEXT("world_teardown while state=Capturing"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("reason=world_teardown"), ELogVerbosity::Error,
		EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("aborted by world teardown"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1);
	FilmedWorld.Reset();
	if (!TestTrue(TEXT("the filmed world's teardown ends the run"), Manager.IsIdle()))
	{
		// Never leave a busy manager, with its engine overrides on, to the tests that follow.
		Manager.AbortForShutdown();
	}
	FPlayCheckBurstResult Result;
	if (TestTrue(TEXT("the aborted run's result is served"), Manager.TryConsumeResult(Token, Result)))
	{
		TestFalse(TEXT("the aborted run failed"), Result.bSuccess);
		TestEqual(TEXT("it failed for its world's teardown"), Result.FailureReason, FString(TEXT("world_teardown")));
	}

	IFileManager::Get().DeleteDirectory(*(FPaths::ProjectSavedDir() / TEXT("Capture") / Tag),
		/*RequireExists=*/false, /*Tree=*/true);
	return true;
}

// The first orbit carries the staged lens over: bearing always, and each unnamed radius, elevation
// and aim offset, so the transform the orbit writes is the one already staged. The reflected verb
// names radius, elevation and a zero aim offset, so only its bearing carries.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckOrbitCarryOverTest,
	"PlayCheck.World.OrbitCarriesTheStagedLens", PlayCheckWorldBehaviourTest::Flags)

bool FPlayCheckOrbitCarryOverTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckWorldBehaviourTest;
	FDirectorStage Stage;
	UWorld* const World = Stage.TestWorld.Get();
	USceneComponent* const SubjectRoot = Stage.SubjectActor->GetRootComponent();

	// Unnamed everything: staged 300 back and 120 up, looking level past the subject.
	TestTrue(TEXT("stage"), Stage.Director->StageCamera(SubjectRoot, NAME_None, FVector(-300.0, 0.0, 120.0),
		FRotator::ZeroRotator, 0, 10.0f));
	ACameraActor* Camera = FindStagedCamera(*World);
	if (!TestNotNull(TEXT("staged camera"), Camera))
	{
		return false;
	}
	const FVector StagedLocation = Camera->GetActorLocation();
	const FRotator StagedRotation = Camera->GetActorRotation();
	FPlayCheckCameraOrbitRequest FollowRequest;
	FollowRequest.ArcDegrees = 0.0;
	FollowRequest.bArcSet = true;
	TestTrue(TEXT("a first orbit naming only its arc arms"), Stage.Director->OrbitSubjectFromRequest(FollowRequest));
	TSharedPtr<FJsonObject> Status = ParseJson(*this, Stage.Director->GetShotStatus());
	TestEqual(TEXT("bearing carried"), Status->GetNumberField(TEXT("orbit_bearing_deg")), 180.0, 1e-3);
	TestEqual(TEXT("radius carried"), Status->GetNumberField(TEXT("orbit_radius_uu")),
		FMath::Sqrt(300.0 * 300.0 + 120.0 * 120.0), 1e-3);
	TestEqual(TEXT("elevation carried"), Status->GetNumberField(TEXT("orbit_elevation_deg")),
		FMath::RadiansToDegrees(FMath::Atan2(120.0, 300.0)), 1e-3);
	Stage.TickDirector();
	TestTrue(FString::Printf(TEXT("arming moved the lens by nothing (%s -> %s)"), *StagedLocation.ToString(),
		*Camera->GetActorLocation().ToString()), Camera->GetActorLocation().Equals(StagedLocation, LocationToleranceUu));
	TestTrue(FString::Printf(TEXT("arming turned the lens by nothing (%s -> %s)"), *StagedRotation.ToString(),
		*Camera->GetActorRotation().ToString()), Camera->GetActorRotation().Equals(StagedRotation, AngleToleranceDegrees));

	// A named radius moves the lens out along the carried bearing and elevation, and then looks
	// straight at the anchor: an aim carried to a new place would frame the subject off-centre.
	TestTrue(TEXT("restage"), Stage.Director->StageCamera(SubjectRoot, NAME_None, FVector(-300.0, 0.0, 120.0),
		FRotator::ZeroRotator, 0, 10.0f));
	Camera = FindStagedCamera(*World);
	if (!TestNotNull(TEXT("restaged camera"), Camera))
	{
		return false;
	}
	FPlayCheckCameraOrbitRequest RadiusRequest;
	RadiusRequest.Radius = 500.0;
	RadiusRequest.bRadiusSet = true;
	TestTrue(TEXT("a first orbit naming only its radius arms"), Stage.Director->OrbitSubjectFromRequest(RadiusRequest));
	Stage.TickDirector();
	const FVector ExpectedLocation = FVector(-300.0, 0.0, 120.0).GetSafeNormal() * 500.0;
	TestTrue(FString::Printf(TEXT("the named radius moved the lens to %s, got %s"), *ExpectedLocation.ToString(),
		*Camera->GetActorLocation().ToString()), Camera->GetActorLocation().Equals(ExpectedLocation, LocationToleranceUu));
	TestTrue(FString::Printf(TEXT("the moved lens looks straight at the anchor, got %s"), *Camera->GetActorRotation().ToString()),
		Camera->GetActorRotation().Equals(FRotator(-FMath::RadiansToDegrees(FMath::Atan2(120.0, 300.0)), 0.0, 0.0),
			AngleToleranceDegrees));

	// The reflected verb: the bearing carries, the aim is straight at the anchor.
	TestTrue(TEXT("stage behind"), Stage.Director->StageCamera(SubjectRoot, NAME_None, FVector(-350.0, 0.0, 0.0),
		FRotator::ZeroRotator, 0, 10.0f));
	Camera = FindStagedCamera(*World);
	if (!TestNotNull(TEXT("camera staged behind"), Camera))
	{
		return false;
	}
	TestTrue(TEXT("the reflected orbit arms"), Stage.Director->OrbitSubject(350.0, 0.0, 12.0));
	Status = ParseJson(*this, Stage.Director->GetShotStatus());
	TestEqual(TEXT("reflected: bearing from the staged lens"), Status->GetNumberField(TEXT("orbit_bearing_deg")), 180.0, 1e-3);
	const TArray<TSharedPtr<FJsonValue>>& AimOffset = Status->GetArrayField(TEXT("orbit_aim_offset_deg"));
	TestTrue(TEXT("reflected: a zero aim offset"), AimOffset.Num() == 3 && FMath::IsNearlyZero(AimOffset[0]->AsNumber())
		&& FMath::IsNearlyZero(AimOffset[1]->AsNumber()) && FMath::IsNearlyZero(AimOffset[2]->AsNumber()));
	Stage.TickDirector();
	TestEqual(TEXT("reflected: the lens looks down at the anchor"), Camera->GetActorRotation().Pitch, -12.0, AngleToleranceDegrees);
	TestEqual(TEXT("reflected: the lens holds the named radius"), Camera->GetActorLocation().Size(), 350.0, LocationToleranceUu);

	Stage.Director->StopShot();
	return true;
}

// Every verb that amends a shot from outside Tick ends it and refuses when the staged camera was
// destroyed since the last tick, instead of reaching the camera through a check().
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckVerbAfterCameraDestroyedTest,
	"PlayCheck.World.VerbAfterStagedCameraDestroyed", PlayCheckWorldBehaviourTest::Flags)

bool FPlayCheckVerbAfterCameraDestroyedTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckWorldBehaviourTest;
	FDirectorStage Stage;
	UWorld* const World = Stage.TestWorld.Get();
	USceneComponent* const SubjectRoot = Stage.SubjectActor->GetRootComponent();

	const TArray<FString> VerbNames = { TEXT("OrbitSubject"), TEXT("TrackSubject"), TEXT("SetLens") };
	for (const FString& VerbName : VerbNames)
	{
		const bool bStaged = Stage.Director->StageCamera(SubjectRoot, NAME_None, FVector(-350.0, 0.0, 0.0), FRotator::ZeroRotator, 0, 10.0f);
		ACameraActor* const Camera = FindStagedCamera(*World);
		if (!TestTrue(*FString::Printf(TEXT("%s: stage"), *VerbName), bStaged) || !TestNotNull(*FString::Printf(TEXT("%s: staged camera"), *VerbName), Camera))
		{
			return false;
		}
		Camera->Destroy();
		AddExpectedMessagePlain(FString::Printf(TEXT("%s: the staged camera actor no longer exists"), *VerbName),
			ELogVerbosity::Warning);

		bool bAccepted = true;
		if (VerbName == TEXT("OrbitSubject"))
		{
			FPlayCheckCameraOrbitRequest Request;
			Request.Radius = 350.0;
			Request.bRadiusSet = true;
			bAccepted = Stage.Director->OrbitSubjectFromRequest(Request);
		}
		else if (VerbName == TEXT("TrackSubject"))
		{
			FPlayCheckCameraTrackRequest Request;
			Request.Offset = FVector(-400.0, 0.0, 0.0);
			Request.bOffsetSet = true;
			bAccepted = Stage.Director->TrackSubjectFromRequest(Request);
		}
		else
		{
			bAccepted = Stage.Director->SetLens(60.0, -1.0, false, false, -1.0, -1.0);
		}
		TestFalse(*FString::Printf(TEXT("%s: refused"), *VerbName), bAccepted);
		TestFalse(*FString::Printf(TEXT("%s: the shot ended"), *VerbName), Stage.Director->IsShotArmed());
	}
	return true;
}

// Every staged shot that ends while a capture films is named in the run's result and manifest, however many end between
// the run's ticks, which also record the shot armed as the run began; a shot that ended before the run began is not
// reported. Driven through world ticks as UWorld::Tick runs them, the viewing camera manager's own cache stamp tells an end
// before the camera update, placed on its own frame, from one after it, placed on the next.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckShotEndDuringCaptureTest,
	"PlayCheck.World.ShotEndDuringCapture", PlayCheckWorldBehaviourTest::Flags)

bool FPlayCheckShotEndDuringCaptureTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckWorldBehaviourTest;
	const FPlayCheckBurstManager& ModuleManager = FPlayCheckModule::Get();
	if (!ModuleManager.IsIdle())
	{
		AddError(FString::Printf(TEXT("a capture is in flight (token=%llu) -- run this with no capture running"),
			ModuleManager.GetActiveRunToken()));
		return false;
	}
	FDirectorStage Stage;
	if (UE::PlayCheckScene::GetPlayWorld() != Stage.TestWorld.Get())
	{
		AddError(TEXT("another play world is live, and the capture would film it rather than the test world -- run this with no PIE session open"));
		return false;
	}
	USceneComponent* const SubjectRoot = Stage.SubjectActor->GetRootComponent();
	const FVector Offset(-400.0, 0.0, 80.0);
	UWorld* const World = Stage.TestWorld.Get();
	APlayerController* const ViewingController = UE::PlayCheckScene::FindViewingPlayerController(*World);
	if (!TestNotNull(TEXT("the stage's player controller"), ViewingController)
		|| !TestNotNull(TEXT("its camera manager"), ViewingController->PlayerCameraManager.Get()))
	{
		return false;
	}
	APlayerCameraManager* const CameraManager = ViewingController->PlayerCameraManager;
	// With no local player the camera manager leaves its update to a server and never fills its cache.
	CameraManager->bUseClientSideCameraUpdates = false;

	// One world tick as UWorld::Tick runs it (LevelTick.cpp): the world's time advances, the tickables tick (the director
	// among them), then the camera update stamps the camera manager's cache with that time.
	auto RunWorldTick = [World, CameraManager, &Stage](const TFunctionRef<void()> BeforeCameraUpdate, const TFunctionRef<void()> AfterCameraUpdate)
	{
		World->TimeSeconds += 1.0 / 30.0;
		World->bInTick = true;
		Stage.TickDirector();
		BeforeCameraUpdate();
		CameraManager->UpdateCamera(1.0f / 30.0f);
		AfterCameraUpdate();
		World->bInTick = false;
	};
	auto NoEnd = []() {};

	// A one-frame shot spends its budget on the director's first tick and retires at the top of its second.
	TestTrue(TEXT("the shot before the run is staged"), Stage.Director->StageCamera(SubjectRoot, NAME_None, Offset, FRotator::ZeroRotator, 1));
	RunWorldTick(NoEnd, NoEnd);
	RunWorldTick(NoEnd, NoEnd);
	TestFalse(TEXT("the shot before the run ended"), Stage.Director->IsShotArmed());
	TestTrue(TEXT("the shot during the run is staged"), Stage.Director->StageCamera(SubjectRoot, NAME_None, Offset, FRotator::ZeroRotator, 1));

	AddExpectedMessagePlain(TEXT("which has no game viewport"), ELogVerbosity::Warning);
	AddExpectedMessagePlain(TEXT("module_shutdown while state=Capturing"), ELogVerbosity::Warning);
	AddExpectedMessagePlain(TEXT("reason=module_shutdown"), ELogVerbosity::Error);

	const FString Tag = TEXT("playcheck_shot_end_test");
	FPlayCheckBurstManager Manager;
	FString Error;
	const uint64 Token = Manager.Begin(Tag, FPlayCheckBurstOptions(), Error);
	if (!TestNotEqual(FString::Printf(TEXT("the run begins (%s)"), *Error), Token, uint64(0)))
	{
		return false;
	}
	RunWorldTick(NoEnd, NoEnd);
	RunWorldTick(NoEnd, NoEnd);
	TestFalse(TEXT("the shot during the run ended"), Stage.Director->IsShotArmed());
	// Inside one world tick, a shot stopped before the camera update and one stopped after it: the staged view is read when
	// the viewport draws, after the world tick, so both come before the frame that shows the end.
	auto StageAndStop = [this, &Stage, SubjectRoot, &Offset]()
	{
		TestTrue(TEXT("a shot to stop is staged"), Stage.Director->StageCamera(SubjectRoot, NAME_None, Offset, FRotator::ZeroRotator, 0, 10.0f));
		TestTrue(TEXT("the shot is stopped"), Stage.Director->StopShot());
	};
	RunWorldTick(StageAndStop, StageAndStop);
	// Shots a script stages and stops outside the world tick, after it in this engine frame and more of them than any
	// history would hold, are each taken up as they end. The stage's controller has no viewport, so the world's tick stands
	// in for the draw: a stop after it is where a tool call lands, after the frame is drawn. A player with a viewport is
	// judged by the draw itself.
	constexpr int32 StoppedShotCount = 12;
	for (int32 StoppedShotIndex = 0; StoppedShotIndex < StoppedShotCount; ++StoppedShotIndex)
	{
		TestTrue(TEXT("a shot to stop is staged"), Stage.Director->StageCamera(SubjectRoot, NAME_None, Offset, FRotator::ZeroRotator, 0, 10.0f));
		TestTrue(TEXT("the shot is stopped"), Stage.Director->StopShot());
	}
	// In the next engine frame, before its world tick, a stop comes ahead of that frame's camera update, though the camera
	// manager's stamp still matches the world's time from the frame before.
	++GFrameCounter;
	StageAndStop();
	TestEqual(TEXT("the abort names the run"), Manager.AbortForShutdown(), Token);
	FPlayCheckBurstResult Result;
	TestTrue(TEXT("the aborted run's result is served"), Manager.TryConsumeResult(Token, Result));

	// The run saved no frame, so each end stands with no first frame after it to name.
	constexpr int32 EndedShotCount = 4 + StoppedShotCount;
	if (TestEqual(TEXT("the result has one client"), Result.Clients.Num(), 1)
		&& TestEqual(TEXT("the result names every shot ended during the run"), Result.Clients[0].ShotsEnded.Num(), EndedShotCount))
	{
		const TArray<FPlayCheckBurstShotEnd>& ShotsEndedInResult = Result.Clients[0].ShotsEnded;
		const FPlayCheckBurstShotEnd& BudgetSpent = ShotsEndedInResult[0];
		TestEqual(TEXT("result: reason"), BudgetSpent.End.Reason, FString(TEXT("budget spent")));
		TestEqual(TEXT("result: shot frames"), BudgetSpent.End.Progress.FramesElapsed, 1);
		TestEqual(TEXT("result: budget frames"), BudgetSpent.End.Progress.BudgetFrames, 1);
		TestTrue(TEXT("result: a budget spends in the director's tick, before the camera update"), BudgetSpent.End.bEndedBeforeCameraUpdate);
		TestTrue(TEXT("result: no first frame after"), BudgetSpent.FirstFrameAfter.IsEmpty());
		TestTrue(TEXT("result: a stop before the camera update in the world tick"), ShotsEndedInResult[1].End.bEndedBeforeCameraUpdate);
		TestTrue(TEXT("result: a stop after the camera update in the world tick, before the viewport draws"),
			ShotsEndedInResult[2].End.bEndedBeforeCameraUpdate);
		const FPlayCheckBurstShotEnd& StoppedAfterWorldTick = ShotsEndedInResult[EndedShotCount - 2];
		TestEqual(TEXT("result: the last shot stopped after the world tick"), StoppedAfterWorldTick.End.Reason, FString(TEXT("stop requested")));
		TestFalse(TEXT("result: a stop outside the world tick, after it this engine frame, comes after the camera update"),
			StoppedAfterWorldTick.End.bEndedBeforeCameraUpdate);
		TestTrue(TEXT("result: a stop in the next engine frame, before its world tick, comes before the camera update"),
			ShotsEndedInResult.Last().End.bEndedBeforeCameraUpdate);

		// Against frames drawn in those ends' engine frame and the next, on both paths, the stop inside the world tick lands
		// on the first and the one after the world tick on the second.
		const int64 EndEngineFrame = ShotsEndedInResult[1].End.EngineFrame;
		FPlayCheckFilmedClient Filmed;
		for (int32 FrameIndex = 0; FrameIndex < 2; ++FrameIndex)
		{
			const FString Filename = FString::Printf(TEXT("frame_%04d.png"), FrameIndex);
			Filmed.CapturedFrameFilenames.Add(Filename);
			FPlayCheckFrameEngineClock EngineClock;
			EngineClock.EngineFrame = EndEngineFrame + FrameIndex;
			Filmed.CapturedFrameEngineClockByFilename.Add(Filename, EngineClock);
			Filmed.RealtimeStillEngineFrameByFilename.Add(Filename, EndEngineFrame + FrameIndex);
		}
		Filmed.RealtimeLastMp4EngineFrame = EndEngineFrame + 1;
		Filmed.ShotsEnded = { ShotsEndedInResult[1], StoppedAfterWorldTick };
		for (const bool bRealtime : { false, true })
		{
			const TArray<FPlayCheckBurstShotEnd> Placed = FPlayCheckBurstManager::PlaceShotsEnded(Filmed, bRealtime);
			if (TestEqual(FString::Printf(TEXT("placed (realtime=%d): both stops"), bRealtime ? 1 : 0), Placed.Num(), 2))
			{
				TestEqual(FString::Printf(TEXT("placed (realtime=%d): the stop inside the world tick, on its own frame"), bRealtime ? 1 : 0),
					Placed[0].FirstFrameAfter, FString(TEXT("frame_0000.png")));
				TestEqual(FString::Printf(TEXT("placed (realtime=%d): the stop after the world tick, on the next"), bRealtime ? 1 : 0),
					Placed[1].FirstFrameAfter, FString(TEXT("frame_0001.png")));
			}
		}
	}

	FString ManifestText;
	TestTrue(TEXT("the aborted run wrote a manifest"), FFileHelper::LoadFileToString(ManifestText, *Result.ManifestPath));
	const TSharedPtr<FJsonObject> Manifest = ParseJson(*this, ManifestText);
	const TSharedPtr<FJsonObject>* ShotAtBegin = nullptr;
	if (TestTrue(TEXT("the manifest carries the shot armed at Begin"), Manifest->TryGetObjectField(TEXT("shot_at_begin"), ShotAtBegin)))
	{
		TestEqual(TEXT("shot_at_begin: shot_frames"), (*ShotAtBegin)->GetNumberField(TEXT("shot_frames")), 0.0);
		TestEqual(TEXT("shot_at_begin: budget_frames"), (*ShotAtBegin)->GetNumberField(TEXT("budget_frames")), 1.0);
	}
	const TArray<TSharedPtr<FJsonValue>>* ShotsEnded = nullptr;
	if (TestTrue(TEXT("the manifest carries shots_ended"), Manifest->TryGetArrayField(TEXT("shots_ended"), ShotsEnded))
		&& TestEqual(TEXT("the manifest names every shot ended during the run"), ShotsEnded->Num(), EndedShotCount))
	{
		const TSharedPtr<FJsonObject> ShotEndObject = (*ShotsEnded)[0]->AsObject();
		TestEqual(TEXT("shots_ended: reason"), ShotEndObject->GetStringField(TEXT("reason")), FString(TEXT("budget spent")));
		TestEqual(TEXT("shots_ended: shot_frames"), ShotEndObject->GetNumberField(TEXT("shot_frames")), 1.0);
		TestEqual(TEXT("shots_ended: budget_frames"), ShotEndObject->GetNumberField(TEXT("budget_frames")), 1.0);
		TestTrue(TEXT("shots_ended: ended_before_camera_update"), ShotEndObject->GetBoolField(TEXT("ended_before_camera_update")));
		TestTrue(TEXT("shots_ended: first_frame_after is null"), ShotEndObject->HasTypedField<EJson::Null>(TEXT("first_frame_after")));
		TestTrue(TEXT("shots_ended: first_mp4_frame_after is null on a screenshot run"),
			ShotEndObject->HasTypedField<EJson::Null>(TEXT("first_mp4_frame_after")));
		TestTrue(TEXT("shots_ended: the stop before the camera update"), (*ShotsEnded)[1]->AsObject()->GetBoolField(TEXT("ended_before_camera_update")));
		TestTrue(TEXT("shots_ended: the stop after the camera update, before the viewport draws"),
			(*ShotsEnded)[2]->AsObject()->GetBoolField(TEXT("ended_before_camera_update")));
		TestEqual(TEXT("shots_ended: the last stopped shot"), ShotsEnded->Last()->AsObject()->GetStringField(TEXT("reason")), FString(TEXT("stop requested")));
	}

	IFileManager::Get().DeleteDirectory(*(FPaths::ProjectSavedDir() / TEXT("Capture") / Tag),
		/*RequireExists=*/false, /*Tree=*/true);
	return true;
}

// A shot's end is placed at the first saved frame drawn without it, by the engine frame each frame was drawn in (a Realtime
// still, rendered from): the end's own when it came before that frame's camera update, else the next. On Realtime the same
// rule names the first mp4 frame drawn without it, skipping one whose engine frame is unknown, when the client published
// its index and the mp4 runs on past the end; the screenshot paths name none. An end while a pause held the camera names
// neither. An end with nothing filmed after it is left out, and a client that saved no frame keeps its end.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckShotEndPlacementTest,
	"PlayCheck.World.ShotEndPlacement", PlayCheckWorldBehaviourTest::Flags)

bool FPlayCheckShotEndPlacementTest::RunTest(const FString& Parameters)
{
	auto MakeShotEnd = [](const TCHAR* const Reason, const int64 EngineFrame, const bool bEndedBeforeCameraUpdate)
	{
		FPlayCheckBurstShotEnd ShotEnd;
		ShotEnd.End.Reason = Reason;
		ShotEnd.End.EngineFrame = EngineFrame;
		// Later than every frame's wall clock below, which must not decide.
		ShotEnd.End.WallClockSeconds = 5000.0;
		ShotEnd.End.bEndedBeforeCameraUpdate = bEndedBeforeCameraUpdate;
		return ShotEnd;
	};

	// Screenshot path: five frames drawn in engine frames 10 to 14.
	FPlayCheckFilmedClient Screenshot;
	for (int32 FrameIndex = 0; FrameIndex < 5; ++FrameIndex)
	{
		const FString Filename = FString::Printf(TEXT("frame_%04d.png"), FrameIndex);
		Screenshot.CapturedFrameFilenames.Add(Filename);
		Screenshot.CapturedFrameWallClockByFilename.Add(Filename, 100.0 + FrameIndex);
		FPlayCheckFrameEngineClock EngineClock;
		EngineClock.EngineFrame = 10 + FrameIndex;
		Screenshot.CapturedFrameEngineClockByFilename.Add(Filename, EngineClock);
	}
	FPlayCheckBurstShotEnd HeldByPause = MakeShotEnd(TEXT("while a pause held the camera"), 12, true);
	HeldByPause.End.bCameraHeldByPause = true;
	Screenshot.ShotsEnded = {
		MakeShotEnd(TEXT("before the camera update of a frame"), 11, true),
		MakeShotEnd(TEXT("after the camera update of a frame"), 11, false),
		HeldByPause,
		MakeShotEnd(TEXT("after the camera update of the last frame"), 14, false),
		MakeShotEnd(TEXT("after the last frame"), 15, true),
	};
	// An mp4 and its index beside the screenshot path's frames, so only the timing keeps the ends from naming an mp4 frame.
	for (int64 EngineFrame = 10; EngineFrame <= 14; ++EngineFrame)
	{
		FPlayCheckMp4Frame& Mp4Frame = Screenshot.RealtimeMp4Frames.AddDefaulted_GetRef();
		Mp4Frame.TimeHns = (EngineFrame - 10) * 333333;
		Mp4Frame.DurationHns = 333333;
		Mp4Frame.EngineFrame = EngineFrame;
	}
	Screenshot.Mp4FramesFilename = TEXT("mp4_frames.jsonl");
	const TArray<FPlayCheckBurstShotEnd> ScreenshotPlaced = FPlayCheckBurstManager::PlaceShotsEnded(Screenshot, false);
	if (TestEqual(TEXT("screenshot: the ends with no frame drawn without them are left out"), ScreenshotPlaced.Num(), 3))
	{
		TestEqual(TEXT("screenshot: an end before the camera update leaves its own frame the first without the shot"),
			ScreenshotPlaced[0].FirstFrameAfter, FString(TEXT("frame_0001.png")));
		TestEqual(TEXT("screenshot: an end after it, from a late tick group, leaves its frame showing the staged view"),
			ScreenshotPlaced[1].FirstFrameAfter, FString(TEXT("frame_0002.png")));
		TestTrue(TEXT("screenshot: an end while a pause held the camera names no frame"), ScreenshotPlaced[2].FirstFrameAfter.IsEmpty());
		for (const FPlayCheckBurstShotEnd& Placed : ScreenshotPlaced)
		{
			TestEqual(TEXT("screenshot: no end names an mp4 frame"), Placed.FirstMp4FrameAfter, static_cast<int32>(INDEX_NONE));
		}
	}

	// Realtime: an mp4 frame on every other engine frame from 100 to 114, as the encoder's rate leaves them, with one whose
	// engine frame was not known (-1) after 104, so mp4 frames 0..8 show 100, 102, 104, -1, 106, 108, 110, 112 and 114, and
	// stills rendered from 100, 106 and 112. With bStillAfterMp4 a fourth still is rendered from 116, after the mp4's last
	// frame, as an encoder drop at the end leaves one; without bIndexPublished the client published no mp4_frames.jsonl.
	const auto FillRealtime = [&MakeShotEnd](FPlayCheckFilmedClient& Client, const bool bIndexPublished, const bool bStillAfterMp4)
	{
		const TArray<int64> Mp4EngineFrames = { 100, 102, 104, -1, 106, 108, 110, 112, 114 };
		for (int32 Mp4FrameIndex = 0; Mp4FrameIndex < Mp4EngineFrames.Num(); ++Mp4FrameIndex)
		{
			FPlayCheckMp4Frame& Mp4Frame = Client.RealtimeMp4Frames.AddDefaulted_GetRef();
			Mp4Frame.TimeHns = Mp4FrameIndex * 333333;
			Mp4Frame.DurationHns = 333333;
			Mp4Frame.EngineFrame = Mp4EngineFrames[Mp4FrameIndex];
		}
		if (bIndexPublished)
		{
			Client.Mp4FramesFilename = TEXT("mp4_frames.jsonl");
		}
		TArray<int64> StillEngineFrames = { 100, 106, 112 };
		if (bStillAfterMp4)
		{
			StillEngineFrames.Add(116);
		}
		for (int32 StillIndex = 0; StillIndex < StillEngineFrames.Num(); ++StillIndex)
		{
			const FString Filename = FString::Printf(TEXT("still_%04d.png"), StillIndex);
			Client.CapturedFrameFilenames.Add(Filename);
			Client.RealtimeStillEngineFrameByFilename.Add(Filename, StillEngineFrames[StillIndex]);
			Client.CapturedFrameWallClockByFilename.Add(Filename, 1000.0 + StillIndex);
		}
		Client.RealtimeLastMp4EngineFrame = 114;
		FPlayCheckBurstShotEnd RealtimeHeldByPause = MakeShotEnd(TEXT("while a pause held the camera, before the camera update"), 108, true);
		RealtimeHeldByPause.End.bCameraHeldByPause = true;
		Client.ShotsEnded = {
			MakeShotEnd(TEXT("before the camera update at a still"), 106, true),
			MakeShotEnd(TEXT("after the camera update at a still"), 106, false),
			RealtimeHeldByPause,
			MakeShotEnd(TEXT("before the camera update after the last still"), 113, true),
			MakeShotEnd(TEXT("after the camera update of the mp4's last frame"), 114, false),
			MakeShotEnd(TEXT("after the mp4's last frame"), 116, true),
		};
	};

	FPlayCheckFilmedClient Realtime;
	FillRealtime(Realtime, true, false);
	const TArray<FPlayCheckBurstShotEnd> RealtimePlaced = FPlayCheckBurstManager::PlaceShotsEnded(Realtime, true);
	if (TestEqual(TEXT("realtime: the ends with nothing in the mp4 after them are left out"), RealtimePlaced.Num(), 4))
	{
		TestEqual(TEXT("realtime: an end before the camera update leaves its own still the first without the shot"),
			RealtimePlaced[0].FirstFrameAfter, FString(TEXT("still_0001.png")));
		TestEqual(TEXT("realtime: an end before the camera update leaves its own engine frame's mp4 frame the first, past the unknown one"),
			RealtimePlaced[0].FirstMp4FrameAfter, 4);
		TestEqual(TEXT("realtime: an end after it leaves the next still the first"), RealtimePlaced[1].FirstFrameAfter,
			FString(TEXT("still_0002.png")));
		TestEqual(TEXT("realtime: an end after it, on an engine frame the mp4 skipped, names the next mp4 frame"),
			RealtimePlaced[1].FirstMp4FrameAfter, 5);
		TestTrue(TEXT("realtime: an end while a pause held the camera names no still"), RealtimePlaced[2].FirstFrameAfter.IsEmpty());
		TestEqual(TEXT("realtime: an end while a pause held the camera names no mp4 frame"), RealtimePlaced[2].FirstMp4FrameAfter,
			static_cast<int32>(INDEX_NONE));
		TestTrue(TEXT("realtime: an end only the mp4 films after has no still"), RealtimePlaced[3].FirstFrameAfter.IsEmpty());
		TestEqual(TEXT("realtime: an end only the mp4 films after names its mp4 frame"), RealtimePlaced[3].FirstMp4FrameAfter, 8);
	}

	// No published index: the same ends and stills, and no mp4 frame named.
	FPlayCheckFilmedClient Unpublished;
	FillRealtime(Unpublished, false, false);
	const TArray<FPlayCheckBurstShotEnd> UnpublishedPlaced = FPlayCheckBurstManager::PlaceShotsEnded(Unpublished, true);
	if (TestEqual(TEXT("no index: the same ends are placed"), UnpublishedPlaced.Num(), 4))
	{
		TestEqual(TEXT("no index: the stills are named as before"), UnpublishedPlaced[1].FirstFrameAfter, FString(TEXT("still_0002.png")));
		for (const FPlayCheckBurstShotEnd& Placed : UnpublishedPlaced)
		{
			TestEqual(TEXT("no index: no end names an mp4 frame"), Placed.FirstMp4FrameAfter, static_cast<int32>(INDEX_NONE));
		}
	}

	// A still after the mp4's last frame: the ends past the mp4 are placed on it, and name no mp4 frame.
	FPlayCheckFilmedClient StillAfterMp4;
	FillRealtime(StillAfterMp4, true, true);
	const TArray<FPlayCheckBurstShotEnd> StillAfterMp4Placed = FPlayCheckBurstManager::PlaceShotsEnded(StillAfterMp4, true);
	if (TestEqual(TEXT("still after the mp4: every end is placed"), StillAfterMp4Placed.Num(), 6))
	{
		for (int32 EndIndex = 4; EndIndex < 6; ++EndIndex)
		{
			TestEqual(FString::Printf(TEXT("still after the mp4: end %d is placed on the last still"), EndIndex),
				StillAfterMp4Placed[EndIndex].FirstFrameAfter, FString(TEXT("still_0003.png")));
			TestEqual(FString::Printf(TEXT("still after the mp4: end %d names no mp4 frame, as the mp4 ended first"), EndIndex),
				StillAfterMp4Placed[EndIndex].FirstMp4FrameAfter, static_cast<int32>(INDEX_NONE));
		}
	}

	// A client that saved no frame keeps its end, with nothing to place it against.
	FPlayCheckFilmedClient NoFrames;
	NoFrames.ShotsEnded = { MakeShotEnd(TEXT("no frames"), 50, true) };
	const TArray<FPlayCheckBurstShotEnd> NoFramesPlaced = FPlayCheckBurstManager::PlaceShotsEnded(NoFrames, false);
	TestTrue(TEXT("no frames: the end stands with no frame after it"), NoFramesPlaced.Num() == 1 && NoFramesPlaced[0].FirstFrameAfter.IsEmpty());
	return true;
}

// The subject box: drawn primitives under the subject, child-actor parts included; cameras, booms,
// attached actors, hidden primitives, hidden actors and collision shapes excluded; the colliding set
// only when nothing is drawn; nothing at all for a bare scene component.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckSubjectBoundsTest,
	"PlayCheck.World.SubjectBoundsWalk", PlayCheckWorldBehaviourTest::Flags)

bool FPlayCheckSubjectBoundsTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckWorldBehaviourTest;
	FScopedTestGameWorld TestWorld;
	UWorld* const World = TestWorld.Get();

	// A pawn, so the plain AActor its child actor spawns is not the owner's own class, which the
	// engine refuses as a cycle.
	AActor* const Character = SpawnActorWithRoot(*World, FVector::ZeroVector, APawn::StaticClass());
	USceneComponent* const Root = Character->GetRootComponent();
	// The body: 100 x 100 x 200, centred on the root.
	AddCube(*Character, *Root, TEXT("Body"), FVector::ZeroVector, FVector(1.0, 1.0, 2.0));

	// A part composed through a ChildActorComponent, the way Lyra builds its visible body: a 100 uu
	// cube centred 300 above the root.
	// The child actor spawns rootless, so its root is built here and attached under the component,
	// which is where CreateChildActor attaches a child actor's root.
	UChildActorComponent* const PartComponent = NewObject<UChildActorComponent>(Character, TEXT("Part"));
	PartComponent->SetMobility(EComponentMobility::Movable);
	PartComponent->SetChildActorClass(AActor::StaticClass());
	PartComponent->SetRelativeLocation(FVector(0.0, 0.0, 300.0));
	PartComponent->SetupAttachment(Root);
	PartComponent->RegisterComponent();
	AActor* const PartActor = PartComponent->GetChildActor();
	check(PartActor);
	USceneComponent* const PartRoot = NewObject<USceneComponent>(PartActor, TEXT("PartRoot"));
	PartRoot->SetMobility(EComponentMobility::Movable);
	PartActor->SetRootComponent(PartRoot);
	PartRoot->RegisterComponent();
	PartRoot->AttachToComponent(PartComponent, FAttachmentTransformRules::SnapToTargetNotIncludingScale);
	AddCube(*PartActor, *PartRoot, TEXT("PartMesh"), FVector::ZeroVector, FVector::OneVector);

	// Everything below must stay out of the rendered box.
	USpringArmComponent* const Boom = NewObject<USpringArmComponent>(Character, TEXT("Boom"));
	Boom->SetupAttachment(Root);
	Boom->RegisterComponent();
	AddCube(*Character, *Boom, TEXT("OnTheBoom"), FVector(0.0, 0.0, 2000.0), FVector::OneVector);
	UCameraComponent* const FollowCamera = NewObject<UCameraComponent>(Character, TEXT("FollowCamera"));
	FollowCamera->SetupAttachment(Root);
	FollowCamera->RegisterComponent();
	AddCube(*Character, *FollowCamera, TEXT("OnTheCamera"), FVector(-2000.0, 0.0, 0.0), FVector::OneVector);
	UStaticMeshComponent* const HiddenCube =
		AddCube(*Character, *Root, TEXT("HiddenInGame"), FVector(0.0, 2000.0, 0.0), FVector::OneVector);
	HiddenCube->SetHiddenInGame(true);
	UCapsuleComponent* const VisibleCapsule = NewObject<UCapsuleComponent>(Character, TEXT("VisibleCapsule"));
	VisibleCapsule->InitCapsuleSize(500.0f, 800.0f);
	VisibleCapsule->SetHiddenInGame(false);
	VisibleCapsule->SetupAttachment(Root);
	VisibleCapsule->RegisterComponent();
	AActor* const Weapon = SpawnActorWithRoot(*World, FVector(0.0, 0.0, -2000.0));
	AddCube(*Weapon, *Weapon->GetRootComponent(), TEXT("WeaponMesh"), FVector::ZeroVector, FVector::OneVector);
	Weapon->AttachToComponent(Root, FAttachmentTransformRules::KeepWorldTransform);

	const TCHAR* BoundsSource = TEXT("unset");
	// Drawn means holding a scene proxy, and a process that cannot render gives a primitive none.
	if (FApp::CanEverRender())
	{
		const FBox Rendered = UPlayCheckCameraDirectorSubsystem::ComputeSubjectBounds(*Root, BoundsSource);
		TestEqual(TEXT("drawn geometry reads as rendered"), FString(BoundsSource), FString(TEXT("rendered")));
		const FBox ExpectedRendered(FVector(-50.0, -50.0, -100.0), FVector(50.0, 50.0, 350.0));
		TestTrue(FString::Printf(TEXT("the rendered box is the body and its child-actor part, %s; got %s"),
			*ExpectedRendered.ToString(), *Rendered.ToString()),
			Rendered.Min.Equals(ExpectedRendered.Min, 0.5) && Rendered.Max.Equals(ExpectedRendered.Max, 0.5));

		// A hidden actor draws nothing: hiding the part drops it from the box.
		PartActor->SetActorHiddenInGame(true);
		const FBox WithoutPart = UPlayCheckCameraDirectorSubsystem::ComputeSubjectBounds(*Root, BoundsSource);
		TestEqual(TEXT("a hidden child actor is not drawn"), WithoutPart.Max.Z, 100.0, 0.5);
	}
	else
	{
		AddInfo(TEXT("this process cannot render, so nothing is drawn and the rendered box is not checked"));
	}

	// Nothing drawn: the colliding set, which here is the capsule alone -- the hidden cube's collision is off.
	AActor* const CollisionOnly = SpawnActorWithRoot(*World, FVector(5000.0, 0.0, 0.0));
	UCapsuleComponent* const Capsule = NewObject<UCapsuleComponent>(CollisionOnly, TEXT("Capsule"));
	Capsule->InitCapsuleSize(40.0f, 90.0f);
	Capsule->SetupAttachment(CollisionOnly->GetRootComponent());
	Capsule->RegisterComponent();
	UStaticMeshComponent* const InvisibleMesh = AddCube(*CollisionOnly, *CollisionOnly->GetRootComponent(),
		TEXT("Invisible"), FVector::ZeroVector, FVector::OneVector);
	InvisibleMesh->SetVisibility(false);
	InvisibleMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	const FBox Colliding = UPlayCheckCameraDirectorSubsystem::ComputeSubjectBounds(*CollisionOnly->GetRootComponent(), BoundsSource);
	TestEqual(TEXT("with nothing drawn the box is the colliding set"), FString(BoundsSource), FString(TEXT("colliding")));
	TestTrue(FString::Printf(TEXT("the colliding box is the capsule, got %s"), *Colliding.ToString()),
		Colliding.GetExtent().Equals(FVector(40.0, 40.0, 90.0), 0.5));

	// A bare scene component has no extent of its own.
	AActor* const Bare = SpawnActorWithRoot(*World, FVector(-5000.0, 0.0, 0.0));
	const FBox None = UPlayCheckCameraDirectorSubsystem::ComputeSubjectBounds(*Bare->GetRootComponent(), BoundsSource);
	TestEqual(TEXT("a bare scene component reads none"), FString(BoundsSource), FString(TEXT("none")));
	TestFalse(TEXT("a bare scene component has no box"), bool(None.IsValid));

	// Destroyed while the world still has its context: a child actor destroyed by the world's own
	// teardown, after the context is gone, logs that the world has none.
	Character->Destroy();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
