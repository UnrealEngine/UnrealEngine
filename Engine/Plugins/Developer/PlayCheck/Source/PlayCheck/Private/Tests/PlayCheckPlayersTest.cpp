// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "PlayCheckBurstManager.h"
#include "PlayCheckModule.h"
#include "PlayCheckPlayers.h"
#include "PlayCheckSceneSnapshot.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

// The player resolver against world contexts the test sets up itself. Instance-number gaps (a play session
// with several servers leaves them) cannot be produced by a plain PIE session -- late join appends the
// next number and closing a window ends the session -- so these tests are where numbers are proven to be
// identities rather than indices. Each world is a transient Game world registered as a world context with
// the PIE instance the test names, so the resolver's context scan finds it and nothing needs a viewport.
namespace PlayCheckPlayersTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	class FScopedTestGameWorld
	{
	public:
		explicit FScopedTestGameWorld(const int32 PIEInstance)
		{
			check(GEngine);
			World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld=*/false);
			check(World);
			FWorldContext& WorldContext = GEngine->CreateNewWorldContext(EWorldType::Game);
			WorldContext.SetCurrentWorld(World);
			WorldContext.PIEInstance = PIEInstance;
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

	// Gives a test world what a PIE client has and a dedicated server lacks: an owning game instance on its
	// world context, a local player, and a player controller spawned in the world, the controller and the local
	// player linked both ways. The controller goes with its world; the game instance and local player are held
	// for the test and handed to the garbage collector after it.
	class FScopedTestLocalPlayer
	{
	public:
		explicit FScopedTestLocalPlayer(UWorld* const World)
		{
			check(World);
			FWorldContext* const WorldContext = GEngine->GetWorldContextFromWorld(World);
			check(WorldContext);
			GameInstance.Reset(NewObject<UGameInstance>(GEngine));
			LocalPlayer.Reset(NewObject<ULocalPlayer>(GEngine));
			WorldContext->OwningGameInstance = GameInstance.Get();
			APlayerController* const PlayerController = World->SpawnActor<APlayerController>(APlayerController::StaticClass(), FTransform::Identity);
			check(PlayerController);
			PlayerController->Player = LocalPlayer.Get();
			LocalPlayer->PlayerController = PlayerController;
		}

	private:
		TStrongObjectPtr<UGameInstance> GameInstance;
		TStrongObjectPtr<ULocalPlayer> LocalPlayer;
	};

	// The tests add play worlds to the engine's context list, which a live PIE session or a capture in flight
	// would then see as players of its own; refuse rather than disturb either.
	bool RefuseWhileSomethingIsLive(FAutomationTestBase& Test)
	{
		const FPlayCheckBurstManager& ModuleManager = FPlayCheckModule::Get();
		if (!ModuleManager.IsIdle())
		{
			Test.AddError(FString::Printf(TEXT("a capture is in flight (token=%llu) -- run this with no capture running"),
				ModuleManager.GetActiveRunToken()));
			return true;
		}
		if (!UE::PlayCheck::ListLivePlayers().IsEmpty())
		{
			Test.AddError(FString::Printf(TEXT("a play session is live (%s) -- run this with no PIE session open"),
				*UE::PlayCheck::DescribeLivePlayers()));
			return true;
		}
		return false;
	}
}

// Numbers with gaps resolve by identity: listed as they are, a selector deduplicated and sorted, and a number
// in a gap refused with every live number named.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckPlayersNumbersWithGapsTest,
	"PlayCheck.Players.NumbersWithGaps", PlayCheckPlayersTest::Flags)

bool FPlayCheckPlayersNumbersWithGapsTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckPlayersTest;
	if (RefuseWhileSomethingIsLive(*this))
	{
		return false;
	}
	const FScopedTestGameWorld WorldZero(0);
	const FScopedTestGameWorld WorldThree(3);
	const FScopedTestGameWorld WorldFive(5);

	const FString LiveNumbers = FString::JoinBy(UE::PlayCheck::ListLivePlayers(), TEXT(", "), [](const FPlayCheckPlayer& LivePlayer)
	{
		return FString::FromInt(LivePlayer.Number);
	});
	TestEqual(TEXT("ListLivePlayers lists the numbers as they are, gaps and all"), LiveNumbers, FString(TEXT("0, 3, 5")));

	TArray<FPlayCheckPlayer> Resolved;
	FString Error;
	const TArray<int32> Selector = { 5, 3, 3 };
	const bool bResolved = UE::PlayCheck::ResolvePlayers(Selector, Resolved, Error);
	TestTrue(FString::Printf(TEXT("ResolvePlayers({5, 3, 3}) succeeds (error: %s)"), *Error), bResolved);
	if (TestEqual(TEXT("the selector is deduplicated"), Resolved.Num(), 2))
	{
		TestEqual(TEXT("the first resolved player is 3"), Resolved[0].Number, 3);
		TestEqual(TEXT("player 3 is world three"), Resolved[0].World.Get(), WorldThree.Get());
		TestEqual(TEXT("the second resolved player is 5"), Resolved[1].Number, 5);
		TestEqual(TEXT("player 5 is world five"), Resolved[1].World.Get(), WorldFive.Get());
	}

	AddExpectedMessagePlain(TEXT("player 4 is not playing"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	FPlayCheckPlayer Unknown;
	FString UnknownError;
	const bool bUnknownResolved = UE::PlayCheck::ResolvePlayer(4, Unknown, UnknownError);
	TestFalse(TEXT("ResolvePlayer(4) fails: 4 is a gap, not a player"), bUnknownResolved);
	for (const TCHAR* const LiveNumber : { TEXT("0 ("), TEXT("3 ("), TEXT("5 (") })
	{
		TestTrue(FString::Printf(TEXT("the error names live player '%s' (got: %s)"), LiveNumber, *UnknownError), UnknownError.Contains(LiveNumber));
	}
	return true;
}

// The default player is the first play context whose game instance has a local player controller, not the
// first play world: a player-less world 0 (a dedicated server's shape) is passed over. Two worlds with local
// players are created out of number order, so the tie between them is pinned to context order, which is the
// documented rule; a live PIE session creates its contexts in number order, so there the two agree.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckPlayersDefaultMatchesPlayWorldTest,
	"PlayCheck.Players.DefaultMatchesPlayWorld", PlayCheckPlayersTest::Flags)

bool FPlayCheckPlayersDefaultMatchesPlayWorldTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckPlayersTest;
	if (RefuseWhileSomethingIsLive(*this))
	{
		return false;
	}
	const FScopedTestGameWorld WorldWithoutLocalPlayer(0);
	TestEqual(TEXT("with no local player anywhere, the default falls back to the first play world"), UE::PlayCheck::ResolveDefaultPlayWorld(), WorldWithoutLocalPlayer.Get());

	const FScopedTestGameWorld FirstWorldWithLocalPlayer(3);
	const FScopedTestGameWorld SecondWorldWithLocalPlayer(2);
	const FScopedTestLocalPlayer FirstLocalPlayer(FirstWorldWithLocalPlayer.Get());
	const FScopedTestLocalPlayer SecondLocalPlayer(SecondWorldWithLocalPlayer.Get());

	UWorld* const DefaultWorld = UE::PlayCheck::ResolveDefaultPlayWorld();
	TestEqual(TEXT("the default is the first context with a local player controller (player 3), not the player-less world 0 nor the lower-numbered player 2"),
		DefaultWorld, FirstWorldWithLocalPlayer.Get());
	// PlayCheckScene keeps its own copy of the rule, for the scene tools that cannot depend on PlayCheck; the two must agree.
	TestEqual(TEXT("the scene tools' play world is the resolver's default"), UE::PlayCheckScene::GetPlayWorld(), DefaultWorld);

	for (const FPlayCheckPlayer& LivePlayer : UE::PlayCheck::ListLivePlayers())
	{
		const FPlayCheckPlayerInfo Info = UE::PlayCheck::DescribePlayerInfo(LivePlayer);
		TestEqual(FString::Printf(TEXT("player %d is the default only if it is player 3"), Info.Number), Info.bIsDefault, Info.Number == 3);
		TestEqual(FString::Printf(TEXT("player %d has a local controller only if it was given one"), Info.Number), Info.bHasLocalController, Info.Number != 0);
	}
	return true;
}

// A standalone world with no viewport reports exactly that, and the info names its number, role, net mode
// and world.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckPlayersRoleAndViewportTest,
	"PlayCheck.Players.RoleAndViewport", PlayCheckPlayersTest::Flags)

bool FPlayCheckPlayersRoleAndViewportTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckPlayersTest;
	if (RefuseWhileSomethingIsLive(*this))
	{
		return false;
	}
	const FScopedTestGameWorld TestWorld(2);

	FPlayCheckPlayer Player;
	if (!TestTrue(TEXT("FindPlayerForWorld finds the test world"), UE::PlayCheck::FindPlayerForWorld(*TestWorld.Get(), Player)))
	{
		return false;
	}
	TestEqual(TEXT("a standalone game world is a Standalone player"), Player.Role, EPlayCheckPlayerRole::Standalone);
	TestFalse(TEXT("a world context with no game viewport has no viewport"), Player.HasViewport());

	const FPlayCheckPlayerInfo Info = UE::PlayCheck::DescribePlayerInfo(Player);
	TestEqual(TEXT("Info.Number"), Info.Number, 2);
	TestEqual(TEXT("Info.Role"), Info.Role, EPlayCheckPlayerRole::Standalone);
	TestEqual(TEXT("Info.NetMode"), Info.NetMode, FString(TEXT("Standalone")));
	TestEqual(TEXT("Info.World is the world's package name"), Info.World, TestWorld.Get()->GetOutermost()->GetName());
	TestFalse(TEXT("Info.bHasViewport"), Info.bHasViewport);
	TestEqual(TEXT("no viewport, so no viewport size"), Info.ViewportSize, FIntPoint::ZeroValue);
	TestEqual(TEXT("no window, so no window size"), Info.WindowSize, FIntPoint::ZeroValue);
	TestFalse(TEXT("no local controller"), Info.bHasLocalController);
	TestTrue(TEXT("the only play world is the default player"), Info.bIsDefault);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
