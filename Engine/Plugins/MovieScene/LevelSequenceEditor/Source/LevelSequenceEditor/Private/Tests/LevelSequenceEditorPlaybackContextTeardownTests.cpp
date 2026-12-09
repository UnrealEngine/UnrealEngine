// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/LevelSequenceEditorSettings.h"
#include "Misc/LevelSequencePlaybackContext.h"

namespace UE::LevelSequenceEditor::Tests
{

/**
 * Registers a world under a PIE world context, the way PIE does, so the playback context treats it as a PIE world
 * without starting a play session. Auto bind to PIE is forced on for the lifetime of the scope.
 */
struct FScopedFakePIEWorld
{
	UWorld* World = nullptr;
	UWorld* EditorWorld = nullptr;

	explicit FScopedFakePIEWorld(FAutomationTestBase& Test)
	{
		if (!GEditor || GEditor->PlayWorld)
		{
			Test.AddError(TEXT("Requires the editor with no play session running"));
			return;
		}

		EditorWorld = GEditor->GetEditorWorldContext().World();
		if (!Test.TestNotNull(TEXT("Editor world"), EditorWorld))
		{
			return;
		}

		ULevelSequenceEditorSettings* Settings = GetMutableDefault<ULevelSequenceEditorSettings>();
		bPreviousAutoBindToPIE = Settings->bAutoBindToPIE;
		Settings->bAutoBindToPIE = true;

		// CreateWorld makes a uniquely named package; the previous test's world may not be collected yet
		World = UWorld::CreateWorld(EWorldType::Game, false);
		GEngine->CreateNewWorldContext(EWorldType::PIE).SetCurrentWorld(World);
	}

	~FScopedFakePIEWorld()
	{
		if (World)
		{
			RemoveWorldContext();
			World->DestroyWorld(false);
			for (UWorld* ReplacedWorld : ReplacedWorlds)
			{
				ReplacedWorld->DestroyWorld(false);
			}
			GetMutableDefault<ULevelSequenceEditorSettings>()->bAutoBindToPIE = bPreviousAutoBindToPIE;
		}
	}

	bool IsValid() const
	{
		return World && EditorWorld;
	}

	/**
	 * Removes the PIE world context without destroying the world, as UEditorEngine::EndPlayMap does. EndPlayMap removes it
	 * silently; DestroyWorldContext also broadcasts WorldContextDestroyedEvent, which FLevelSequencePlaybackContext ignores.
	 */
	void RemoveWorldContext()
	{
		if (World && GEngine->GetWorldContextFromWorld(World))
		{
			GEngine->DestroyWorldContext(World);
		}
	}

	/** Gives the PIE world context a new world, as seamless travel does, without any world added or destroyed events */
	void ReplaceWorld()
	{
		if (FWorldContext* Context = World ? GEngine->GetWorldContextFromWorld(World) : nullptr)
		{
			ReplacedWorlds.Add(World);
			World = UWorld::CreateWorld(EWorldType::Game, false);
			Context->SetCurrentWorld(World);
		}
	}

private:
	TArray<UWorld*> ReplacedWorlds;
	bool bPreviousAutoBindToPIE = true;
};

} // namespace UE::LevelSequenceEditor::Tests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLevelSequencePlaybackContextSkipsTearingDownPIEWorldTest,
	"Sequencer.LevelSequenceEditor.PlaybackContext.SkipsTearingDownPIEWorld",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLevelSequencePlaybackContextSkipsTearingDownPIEWorldTest::RunTest(const FString& Parameters)
{
	UE::LevelSequenceEditor::Tests::FScopedFakePIEWorld FakePIE(*this);
	if (!FakePIE.IsValid())
	{
		return false;
	}

	// A new playback context computes its world on first use
	TestEqual(TEXT("A live PIE world is chosen as the playback context"),
		MakeShared<FLevelSequencePlaybackContext>(nullptr)->GetPlaybackContextAndClient().Key, FakePIE.World);

	// PIE end tears every PIE world down before it removes their world contexts, and listeners can query the
	// playback context in between
	FakePIE.World->bIsTearingDown = true;
	TestEqual(TEXT("A PIE world that is tearing down is skipped in favor of the editor world"),
		MakeShared<FLevelSequencePlaybackContext>(nullptr)->GetPlaybackContextAndClient().Key, FakePIE.EditorWorld);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLevelSequencePlaybackContextDropsCachedTearingDownWorldTest,
	"Sequencer.LevelSequenceEditor.PlaybackContext.DropsCachedTearingDownWorld",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLevelSequencePlaybackContextDropsCachedTearingDownWorldTest::RunTest(const FString& Parameters)
{
	UE::LevelSequenceEditor::Tests::FScopedFakePIEWorld FakePIE(*this);
	if (!FakePIE.IsValid())
	{
		return false;
	}

	TSharedRef<FLevelSequencePlaybackContext> PlaybackContext = MakeShared<FLevelSequencePlaybackContext>(nullptr);
	TestEqual(TEXT("The live PIE world is cached as the playback context"), PlaybackContext->GetPlaybackContextAndClient().Key, FakePIE.World);

	// After PIE end tears the world down and drops its context, a context cached during PIE end must not survive.
	// Anything Sequencer then creates in that world (such as a director instance) would keep it alive.
	FakePIE.World->bIsTearingDown = true;
	FakePIE.RemoveWorldContext();
	TestEqual(TEXT("A cached world that is tearing down is replaced by the editor world"), PlaybackContext->GetPlaybackContextAndClient().Key, FakePIE.EditorWorld);

	// An explicit choice of a world that is tearing down is not honored either
	PlaybackContext->OverrideWith(FakePIE.World, nullptr);
	TestEqual(TEXT("An overridden world that is tearing down is replaced by the editor world"), PlaybackContext->GetPlaybackContextAndClient().Key, FakePIE.EditorWorld);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLevelSequencePlaybackContextRebindsAfterWorldReplacedTest,
	"Sequencer.LevelSequenceEditor.PlaybackContext.RebindsAfterWorldReplaced",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLevelSequencePlaybackContextRebindsAfterWorldReplacedTest::RunTest(const FString& Parameters)
{
	UE::LevelSequenceEditor::Tests::FScopedFakePIEWorld FakePIE(*this);
	if (!FakePIE.IsValid())
	{
		return false;
	}

	TSharedRef<FLevelSequencePlaybackContext> PlaybackContext = MakeShared<FLevelSequencePlaybackContext>(nullptr);
	UWorld* const TravelSourceWorld = FakePIE.World;
	TestEqual(TEXT("The live PIE world is cached as the playback context"), PlaybackContext->GetPlaybackContextAndClient().Key, TravelSourceWorld);

	// Seamless travel tears the source world down before giving its world context the destination world
	TravelSourceWorld->bIsTearingDown = true;
	TestEqual(TEXT("While the PIE world is tearing down the editor world is used"), PlaybackContext->GetPlaybackContextAndClient().Key, FakePIE.EditorWorld);

	FakePIE.ReplaceWorld();
	TestEqual(TEXT("The destination world is used once it replaces the torn-down world"), PlaybackContext->GetPlaybackContextAndClient().Key, FakePIE.World);

	// PIE end: the fallback chosen while the world tears down settles once its world context is removed
	FakePIE.World->bIsTearingDown = true;
	TestEqual(TEXT("While the destination world is tearing down the editor world is used"), PlaybackContext->GetPlaybackContextAndClient().Key, FakePIE.EditorWorld);
	FakePIE.RemoveWorldContext();
	TestEqual(TEXT("After PIE end the editor world is used"), PlaybackContext->GetPlaybackContextAndClient().Key, FakePIE.EditorWorld);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
