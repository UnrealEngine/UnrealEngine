// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "PlayCheckCameraDirectorSubsystem.h"

#if WITH_DEV_AUTOMATION_TESTS

// What a staged camera does to a first-person pawn's own primitives. The engine draws a bOnlyOwnerSee primitive only for
// a view whose view target is in its owner chain, and a first-person primitive takes its field of view and scale only
// from its owner's camera, so a staged camera hides a first-person weapon and draws the rest of a first-person rig at its
// true size. StageCamera names those primitives; these tests hold the walk to the engine's rules and the director to
// recording it. Each runs in a transient Game world registered as a world context, with no viewport and no tick.
namespace PlayCheckStageVisibilityTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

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

	AActor* SpawnActorWithRoot(UWorld& World, const FName Name, AActor* const Owner = nullptr)
	{
		FActorSpawnParameters SpawnParameters;
		SpawnParameters.Name = Name;
		SpawnParameters.NameMode = FActorSpawnParameters::ESpawnActorNameMode::Required_Fatal;
		SpawnParameters.Owner = Owner;
		AActor* const Actor = World.SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, SpawnParameters);
		check(Actor);
		USceneComponent* const Root = NewObject<USceneComponent>(Actor, TEXT("Root"));
		Actor->SetRootComponent(Root);
		Root->RegisterComponent();
		return Actor;
	}

	// No mesh: the walk reads the component's flags, never what it draws.
	UStaticMeshComponent* AddPrimitive(AActor& Owner, const FName Name, const EFirstPersonPrimitiveType FirstPersonType,
		const bool bOnlyOwnerSee, const bool bOwnerNoSee = false)
	{
		UStaticMeshComponent* const Primitive = NewObject<UStaticMeshComponent>(&Owner, Name);
		Primitive->FirstPersonPrimitiveType = FirstPersonType;
		Primitive->bOnlyOwnerSee = bOnlyOwnerSee;
		Primitive->bOwnerNoSee = bOwnerNoSee;
		Primitive->SetupAttachment(Owner.GetRootComponent());
		Primitive->RegisterComponent();
		return Primitive;
	}

	// The names in a stable order, so a comparison does not depend on component or actor iteration order.
	FString Sorted(TArray<FString> Names)
	{
		Names.Sort();
		return FString::Join(Names, TEXT(", "));
	}

	// A first-person pawn as the Blueprint Arena Shooter template builds one: first-person arms that are not owner-only
	// (the C++ template makes them owner-only too), a world-space body, and a weapon it owns whose first-person mesh is
	// owner-only beside a world-space one.
	struct FFirstPersonRig
	{
		AActor* Pawn = nullptr;
		AActor* Weapon = nullptr;

		explicit FFirstPersonRig(UWorld& World)
		{
			Pawn = SpawnActorWithRoot(World, TEXT("PlayCheckStageVisibility_Pawn"));
			AddPrimitive(*Pawn, TEXT("FirstPersonArms"), EFirstPersonPrimitiveType::FirstPerson, /*bOnlyOwnerSee=*/false);
			AddPrimitive(*Pawn, TEXT("Body"), EFirstPersonPrimitiveType::WorldSpaceRepresentation, /*bOnlyOwnerSee=*/false);
			Weapon = SpawnActorWithRoot(World, TEXT("PlayCheckStageVisibility_Weapon"), Pawn);
			AddPrimitive(*Weapon, TEXT("FP_Weapon"), EFirstPersonPrimitiveType::FirstPerson, /*bOnlyOwnerSee=*/true);
			AddPrimitive(*Weapon, TEXT("TP_Weapon"), EFirstPersonPrimitiveType::WorldSpaceRepresentation, /*bOnlyOwnerSee=*/false);
		}
	};
}

// The walk covers the old view target and every actor it owns at any depth, skips what is not drawn and what the new view
// target owns, and sorts each primitive by what the new view does to it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckViewTargetPrimitivesTest,
	"PlayCheck.World.ViewTargetPrimitives", PlayCheckStageVisibilityTest::Flags)

bool FPlayCheckViewTargetPrimitivesTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckStageVisibilityTest;
	const FScopedTestGameWorld TestWorld;
	UWorld& World = *TestWorld.Get();
	const FFirstPersonRig Rig(World);

	AddPrimitive(*Rig.Pawn, TEXT("Plain"), EFirstPersonPrimitiveType::None, /*bOnlyOwnerSee=*/false);
	AddPrimitive(*Rig.Pawn, TEXT("Cloak"), EFirstPersonPrimitiveType::None, /*bOnlyOwnerSee=*/false, /*bOwnerNoSee=*/true);
	AddPrimitive(*Rig.Pawn, TEXT("HiddenSight"), EFirstPersonPrimitiveType::FirstPerson, /*bOnlyOwnerSee=*/true)->SetVisibility(false);
	AddPrimitive(*Rig.Pawn, TEXT("HiddenInGameSight"), EFirstPersonPrimitiveType::FirstPerson, /*bOnlyOwnerSee=*/true)->SetHiddenInGame(true);

	// Owned through the weapon, so two links down from the view target: still in its owner chain.
	AActor* const Scope = SpawnActorWithRoot(World, TEXT("PlayCheckStageVisibility_Scope"), Rig.Weapon);
	AddPrimitive(*Scope, TEXT("Reticle"), EFirstPersonPrimitiveType::None, /*bOnlyOwnerSee=*/true);

	// A hidden actor draws nothing, but what it owns is drawn on its own terms.
	AActor* const Holster = SpawnActorWithRoot(World, TEXT("PlayCheckStageVisibility_Holster"), Rig.Pawn);
	AddPrimitive(*Holster, TEXT("HolsterMesh"), EFirstPersonPrimitiveType::FirstPerson, /*bOnlyOwnerSee=*/true);
	Holster->SetActorHiddenInGame(true);
	AActor* const Sidearm = SpawnActorWithRoot(World, TEXT("PlayCheckStageVisibility_Sidearm"), Holster);
	AddPrimitive(*Sidearm, TEXT("SidearmMesh"), EFirstPersonPrimitiveType::FirstPerson, /*bOnlyOwnerSee=*/true);

	// Not owned by the view target: a staged camera taking the view from the pawn changes nothing about it.
	AActor* const Stranger = SpawnActorWithRoot(World, TEXT("PlayCheckStageVisibility_Stranger"));
	AddPrimitive(*Stranger, TEXT("StrangerSight"), EFirstPersonPrimitiveType::FirstPerson, /*bOnlyOwnerSee=*/true);

	// The new view target, owning nothing, as a staged camera does.
	const AActor* const Camera = SpawnActorWithRoot(World, TEXT("PlayCheckStageVisibility_Camera"));

	const FPlayCheckViewTargetPrimitives Primitives = UPlayCheckCameraDirectorSubsystem::CollectViewTargetPrimitives(*Rig.Pawn, *Camera);
	TestEqual(TEXT("owner-only primitives, through every link of ownership and past a hidden owner"), Sorted(Primitives.OwnerOnly),
		FString(TEXT("PlayCheckStageVisibility_Scope.Reticle, PlayCheckStageVisibility_Sidearm.SidearmMesh, PlayCheckStageVisibility_Weapon.FP_Weapon")));
	TestEqual(TEXT("first-person primitives that are not owner-only"), Sorted(Primitives.FirstPersonUnscaled),
		FString(TEXT("PlayCheckStageVisibility_Pawn.FirstPersonArms")));
	TestEqual(TEXT("owner-no-see primitives, world-space representations included"), Sorted(Primitives.OwnerNoSee),
		FString(TEXT("PlayCheckStageVisibility_Pawn.Body, PlayCheckStageVisibility_Pawn.Cloak, PlayCheckStageVisibility_Weapon.TP_Weapon")));
	TestTrue(TEXT("hiding the weapon loses the first-person view"), Primitives.LosesFirstPersonView());

	const FPlayCheckViewTargetPrimitives StrangerPrimitives = UPlayCheckCameraDirectorSubsystem::CollectViewTargetPrimitives(*Stranger, *Camera);
	TestEqual(TEXT("a view target owning one owner-only primitive lists only it"), Sorted(StrangerPrimitives.OwnerOnly),
		FString(TEXT("PlayCheckStageVisibility_Stranger.StrangerSight")));

	// Framing the carried weapon: the weapon, and the scope it owns, are below the new view target, so the new view's owner
	// test passes for them and they keep their visibility.
	const FPlayCheckViewTargetPrimitives WeaponView = UPlayCheckCameraDirectorSubsystem::CollectViewTargetPrimitives(*Rig.Pawn, *Rig.Weapon);
	TestEqual(TEXT("framing the weapon hides only what the weapon does not own"), Sorted(WeaponView.OwnerOnly),
		FString(TEXT("PlayCheckStageVisibility_Sidearm.SidearmMesh")));
	TestEqual(TEXT("framing the weapon shows only the owner-no-see primitives it does not own"), Sorted(WeaponView.OwnerNoSee),
		FString(TEXT("PlayCheckStageVisibility_Pawn.Body, PlayCheckStageVisibility_Pawn.Cloak")));

	// Framing an actor that owns the pawn, as a controller owns the pawn it possesses: every owner chain the pawn's view
	// passed still passes, so nothing is reported.
	AActor* const Possessor = SpawnActorWithRoot(World, TEXT("PlayCheckStageVisibility_Possessor"));
	Rig.Pawn->SetOwner(Possessor);
	const FPlayCheckViewTargetPrimitives OwnerView = UPlayCheckCameraDirectorSubsystem::CollectViewTargetPrimitives(*Rig.Pawn, *Possessor);
	TestTrue(TEXT("framing the pawn's owner reports nothing"),
		OwnerView.OwnerOnly.IsEmpty() && OwnerView.FirstPersonUnscaled.IsEmpty() && OwnerView.OwnerNoSee.IsEmpty());
	return true;
}

// StageCamera records what it hides from the view target it takes over, says so in a warning, and stays quiet for a view
// target with nothing first-person or owner-only.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckStageRecordsViewTargetPrimitivesTest,
	"PlayCheck.World.StageRecordsViewTargetPrimitives", PlayCheckStageVisibilityTest::Flags)

bool FPlayCheckStageRecordsViewTargetPrimitivesTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckStageVisibilityTest;
	const FScopedTestGameWorld TestWorld;
	UWorld& World = *TestWorld.Get();
	APlayerController* const Controller = World.SpawnActor<APlayerController>(APlayerController::StaticClass(), FTransform::Identity);
	check(Controller);
	UPlayCheckCameraDirectorSubsystem* const Director = World.GetSubsystem<UPlayCheckCameraDirectorSubsystem>();
	check(Director);
	const FFirstPersonRig Rig(World);

	Controller->SetViewTarget(Rig.Pawn);
	if (!TestTrue(TEXT("the pawn is the view target before staging"), Controller->GetViewTarget() == Rig.Pawn))
	{
		return false;
	}
	AddExpectedMessagePlain(TEXT("StageCamera: the staged camera films 'PlayCheckStageVisibility_Pawn' as an observer"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1);
	TestTrue(TEXT("the shot stages"), Director->StageCamera(Rig.Pawn->GetRootComponent(), NAME_None, FVector(-300.0, 0.0, 100.0),
		FRotator::ZeroRotator, /*Frames=*/0, /*Seconds=*/1.0f));
	TestTrue(TEXT("staging leaves the pawn the view target, so the player aims through its own camera"), Controller->GetViewTarget() == Rig.Pawn);
	const FPlayCheckViewTargetPrimitives& Recorded = Director->GetPriorViewTargetPrimitives();
	TestEqual(TEXT("the weapon's owner-only mesh is recorded as hidden"), Sorted(Recorded.OwnerOnly),
		FString(TEXT("PlayCheckStageVisibility_Weapon.FP_Weapon")));
	TestEqual(TEXT("the arms are recorded as drawn without first-person scale"), Sorted(Recorded.FirstPersonUnscaled),
		FString(TEXT("PlayCheckStageVisibility_Pawn.FirstPersonArms")));
	TestEqual(TEXT("the world-space body and weapon are recorded as shown instead"), Sorted(Recorded.OwnerNoSee),
		FString(TEXT("PlayCheckStageVisibility_Pawn.Body, PlayCheckStageVisibility_Weapon.TP_Weapon")));
	TestTrue(TEXT("the shot stops"), Director->StopShot());
	TestTrue(TEXT("the pawn is still the view target after the shot"), Controller->GetViewTarget() == Rig.Pawn);

	// A plain prop has nothing a staged camera changes: the record is empty and no warning is logged.
	AActor* const Prop = SpawnActorWithRoot(World, TEXT("PlayCheckStageVisibility_Prop"));
	AddPrimitive(*Prop, TEXT("PropMesh"), EFirstPersonPrimitiveType::None, /*bOnlyOwnerSee=*/false);
	Controller->SetViewTarget(Prop);
	TestTrue(TEXT("the second shot stages"), Director->StageCamera(Prop->GetRootComponent(), NAME_None, FVector(-300.0, 0.0, 100.0),
		FRotator::ZeroRotator, /*Frames=*/0, /*Seconds=*/1.0f));
	const FPlayCheckViewTargetPrimitives& PropRecorded = Director->GetPriorViewTargetPrimitives();
	TestTrue(TEXT("a plain view target records nothing"),
		PropRecorded.OwnerOnly.IsEmpty() && PropRecorded.FirstPersonUnscaled.IsEmpty() && PropRecorded.OwnerNoSee.IsEmpty());
	TestTrue(TEXT("the second shot stops"), Director->StopShot());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
