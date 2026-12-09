// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "ShowFlags/DebugShowFlags.h"

#if WITH_AUTOMATION_TESTS && WITH_EDITOR

#include "Components/PrimitiveComponent.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "NavigationData.h"
#include "NavigationScriptingTestUtils.h"
#include "NavigationSystem.h"
#include "Scripting/NavigationEditorSubsystem.h"

using UE::Navigation::ScriptingTestUtils::CaptureScriptError;
using UE::Navigation::ScriptingTestUtils::FScopedBlankWorld;
using UE::Navigation::ScriptingTestUtils::RunPython;

namespace UE::NavigationEditor::ShowInGameTest
{

namespace Private
{
// CreateWorld's defaults give only editor worlds a navigation system
const UWorld::InitializationValues& GetInitializationValues()
{
	static const UWorld::InitializationValues Values = UWorld::InitializationValues().ShouldSimulatePhysics(false).CreateNavigation(true);
	return Values;
}
} // namespace Private

// A game world with default navigation data, shown in the game viewport client of a world context, all released with the scope.
// The client is never initialized; its world is set as Init sets it, so its VerifyPathRenderingComponents reaches the world's navigation.
struct FScopedViewedGameWorld
{
	// raw: UWorld::CreateWorld roots the world and the destructor unroots it, so it is not collected while the guard lives
	UWorld* World = nullptr;
	// raw: rooted here and unrooted in the destructor
	UGameViewportClient* GameViewport = nullptr;
	// raw: World's, destroyed with it
	UNavigationSystemV1* NavSys = nullptr;
	// raw: an actor of World, destroyed with it
	ANavigationData* NavData = nullptr;

	explicit FScopedViewedGameWorld(const TCHAR* Name)
		: World(UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld*/ false, Name, /*InWorldPackage*/ nullptr, /*bAddToRoot*/ true
			, SP_NumPlatforms, &Private::GetInitializationValues()))
		, GameViewport(NewObject<UGameViewportClient>(GEngine))
	{
		GameViewport->AddToRoot();
		SetViewportWorld(World);
		FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
		Context.SetCurrentWorld(World);
		Context.GameViewport = GameViewport;
		NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
		NavData = NavSys ? NavSys->GetDefaultNavDataInstance(FNavigationSystem::Create) : nullptr;
	}

	~FScopedViewedGameWorld()
	{
		SetViewportWorld(nullptr);
		// the context goes before the world is destroyed
		FWorldContext* Context = GEngine->GetWorldContextFromWorld(World);
		if (Context)
		{
			Context->GameViewport = nullptr;
		}
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(/*bInformEngineOfWorld*/ false);
		World->RemoveFromRoot();
		GameViewport->RemoveFromRoot();
		GameViewport->MarkAsGarbage();
	}

	FScopedViewedGameWorld(const FScopedViewedGameWorld&) = delete;
	FScopedViewedGameWorld& operator=(const FScopedViewedGameWorld&) = delete;

private:
	// UGameViewportClient::World is protected and only Init sets it
	void SetViewportWorld(UWorld* InWorld) const
	{
		const FObjectProperty* WorldProperty = FindFProperty<FObjectProperty>(UGameViewportClient::StaticClass(), TEXT("World"));
		check(WorldProperty);
		WorldProperty->SetObjectPropertyValue_InContainer(GameViewport, InWorld);
	}
};

} // namespace UE::NavigationEditor::ShowInGameTest

//----------------------------------------------------------------------//
// SetNavigationShownInGame, IsNavigationShownInGame
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_NavigationShownInGame,
	"System.Navigation.Scripting.Debug.NavigationShownInGame",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_NavigationShownInGame::RunTest(const FString& Parameters)
{
	const UE::NavigationEditor::ShowInGameTest::FScopedViewedGameWorld Viewed(TEXT("NavigationEditorSubsystemShowInGameWorld"));
	UWorld* World = Viewed.World;
	UGameViewportClient* GameViewport = Viewed.GameViewport;
	ANavigationData* NavData = Viewed.NavData;
	if (!TestTrue(TEXT("The world resolves to the test's game viewport"), World->GetGameViewport() == GameViewport)
		|| !TestNotNull(TEXT("The world has a navigation system"), Viewed.NavSys)
		|| !TestNotNull(TEXT("The world has default navigation data"), NavData))
	{
		return false;
	}
	// navigation data without a rendering component, the case show Navigation gives one to
	if (UPrimitiveComponent* SpawnedRenderingComp = NavData->RenderingComp)
	{
		SpawnedRenderingComp->DestroyComponent();
	}
	NavData->RenderingComp = nullptr;

	bool bShownAfterOn = false;
	bool bShownAfterOff = true;
	bool bFlagAfterOn = false;
	bool bFlagAfterOff = true;
	bool bRenderingCompAfterOn = false;
	const FString Error = CaptureScriptError([World, GameViewport, NavData, &bShownAfterOn, &bShownAfterOff, &bFlagAfterOn, &bFlagAfterOff
		, &bRenderingCompAfterOn]()
	{
		UNavigationEditorSubsystem::SetNavigationShownInGame(World, true);
		bFlagAfterOn = !!GameViewport->EngineShowFlags.As<FDebugShowFlags>().Navigation;
		bRenderingCompAfterOn = NavData->RenderingComp && NavData->RenderingComp->IsRegistered();
		bShownAfterOn = UNavigationEditorSubsystem::IsNavigationShownInGame(World);
		UNavigationEditorSubsystem::SetNavigationShownInGame(World, false);
		bFlagAfterOff = !!GameViewport->EngineShowFlags.As<FDebugShowFlags>().Navigation;
		bShownAfterOff = UNavigationEditorSubsystem::IsNavigationShownInGame(World);
	});
	TestTrue(TEXT("Showing and hiding raise nothing"), Error.IsEmpty());
	TestTrue(TEXT("Showing sets the viewport's Navigation show flag"), bFlagAfterOn);
	TestTrue(TEXT("Showing gives the default navigation data a registered rendering component"), bRenderingCompAfterOn);
	TestTrue(TEXT("Shown reads back as shown"), bShownAfterOn);
	TestFalse(TEXT("Hiding clears the viewport's Navigation show flag"), bFlagAfterOff);
	TestFalse(TEXT("Hidden reads back as hidden"), bShownAfterOff);

	// the flag the console command toggles is the one read here
	GameViewport->HandleShowCommand(TEXT("Navigation"), *GLog, World);
	bool bShownAfterConsole = false;
	const FString ReadError = CaptureScriptError([World, &bShownAfterConsole]()
	{
		bShownAfterConsole = UNavigationEditorSubsystem::IsNavigationShownInGame(World);
	});
	TestTrue(TEXT("Reading after the console command raises nothing"), ReadError.IsEmpty());
	TestTrue(TEXT("show Navigation reads back as shown"), bShownAfterConsole);

	RunPython(*this, FString::Printf(TEXT(
		"world = unreal.find_object(None, '%s')\n"
		"assert world is not None\n"
		"nav = unreal.NavigationEditorSubsystem\n"
		"nav.set_navigation_shown_in_game(world, False)\n"
		"assert nav.is_navigation_shown_in_game(world) is False\n"
		"nav.set_navigation_shown_in_game(world, True)\n"
		"assert nav.is_navigation_shown_in_game(world) is True\n"), *World->GetPathName()));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorSubsystem_NavigationShownInGameRaises,
	"System.Navigation.Scripting.Debug.NavigationShownInGameRaises",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorSubsystem_NavigationShownInGameRaises::RunTest(const FString& Parameters)
{
	const auto TestRaises = [this](UWorld* World, const TCHAR* Case, const TCHAR* Expected)
	{
		const FString SetError = CaptureScriptError([World]() { UNavigationEditorSubsystem::SetNavigationShownInGame(World, true); });
		TestTrue(FString::Printf(TEXT("Set: %s raises"), Case), SetError.Contains(Expected));
		bool bShown = true;
		const FString IsError = CaptureScriptError([World, &bShown]() { bShown = UNavigationEditorSubsystem::IsNavigationShownInGame(World); });
		TestTrue(FString::Printf(TEXT("Is: %s raises"), Case), IsError.Contains(Expected));
		TestFalse(FString::Printf(TEXT("Is: %s reads false"), Case), bShown);
	};

	TestRaises(nullptr, TEXT("A null world"), TEXT("World must not be null"));

	UWorld* EditorWorld = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (TestNotNull(TEXT("The editor has an editor world"), EditorWorld))
	{
		TestRaises(EditorWorld, TEXT("An editor world"), TEXT("is an editor world"));
	}

	const FScopedBlankWorld Blank(TEXT("NavigationEditorSubsystemShowInGameUnviewedWorld"));
	TestRaises(Blank.World, TEXT("A game world without a game viewport"), TEXT("has no game viewport"));

	return !HasAnyErrors();
}

#endif // WITH_AUTOMATION_TESTS && WITH_EDITOR
