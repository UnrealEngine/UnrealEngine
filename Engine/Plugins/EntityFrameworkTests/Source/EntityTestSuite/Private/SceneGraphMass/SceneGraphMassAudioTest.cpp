// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Audio/MassEngineActiveSoundFragments.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Entity.h"
#include "EntityMassHelper.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "Mass/EntityView.h"
#include "Misc/NotNull.h"
#include "SceneGraphMassCVarNames.h"
#include "SceneGraphTestFixtures.h"
#include "SoundComponent.h"
#include "StructUtils/StructView.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

#define UE_TEST_NAME_ROOT "System.Engine.SceneGraph.Mass.Audio"

/**
 * Entity-level coverage of the Mass audio presentation.
 * A sound entering the scene carries MassEngine's audio fragments instead of a UAudioComponent, and keeps them in step with its Verse setters.
 * The disabled console variable stays on the UAudioComponent path, and an editor world keeps the proxy actor whatever the console variable says.
 *
 * Nothing here asserts on a live sound: an automation process has no audio device to start one on,
 * and the sound asset a default sound_component points at resolves to nothing, so both presentations reach the same silence by different routes.
 * The fragments and the absence of the component are what distinguishes the two paths without a device.
 * What the passes do reach without a device is the playback state they attach, the pending tag they consume and the trigger queue they drop.
 * That is what the assertions below cover.
 * The audio passes run in the Apply stage of the Mass end-of-frame pass, so the tests send the end-of-frame updates each frame the way a draw would.
 */

namespace SceneGraphMassAudioTests
{

/**
 * The playback state fragment by reflection: it lives in MassEngine's private headers, which no other module can include.
 * Null only if the type was renamed or moved out of the module.
 */
const UScriptStruct* FindAudioStateFragmentStruct()
{
	return FindObject<UScriptStruct>(nullptr, TEXT("/Script/MassEngine.MassActiveSoundStateFragment"));
}

/**
 * The sound proxy actor class by reflection: it lives in the Component module's private headers, which no other module can include.
 * Null only if the class was renamed or moved out of the module.
 */
const UClass* FindSoundProxyActorClass()
{
	return FindObject<UClass>(nullptr, TEXT("/Script/Component.SoundProxyActor"));
}

/** Counts only the actors of one class, so the fixture's own simulation entity actor cannot be mistaken for a spawned proxy. */
int32 CountActorsOfClass(TNotNull<UWorld*> World, TNotNull<const UClass*> ActorClass)
{
	int32 Count = 0;
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		if (It->IsA(ActorClass))
		{
			++Count;
		}
	}
	return Count;
}

/**
 * The default sound_component names no asset, so its sound never resolves and every read of it retries the load.
 * Once the game world has begun play each retry warns, and every publish of the fragments reads the sound, so the count follows the test's setter calls.
 */
void ExpectSyncLoadWarnings(FAutomationTestBase& Test)
{
	constexpr int32 AtLeastOnce = 0;
	Test.AddExpectedMessagePlain(TEXT("Sync loading Verse asset"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, AtLeastOnce);
}

} // SceneGraphMassAudioTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassAudioEntityCarriesFragmentsTest, UE_TEST_NAME_ROOT ".EntityCarriesAudioFragments"
	, SceneGraphTestFixtures::WorldTestFlags)

bool FSceneGraphMassAudioEntityCarriesFragmentsTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphTestFixtures;

	FScopedBoolCVar EnableMassAudio{UE::SceneGraphConfig::MassAudioEnabledCVarName, true};
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	UTEST_TRUE(TEXT("The test world begins play"), Fixture.WorldWrapper.BeginPlayInTestWorld());
	SceneGraphMassAudioTests::ExpectSyncLoadWarnings(*this);

	const UScriptStruct* StateFragmentStruct = SceneGraphMassAudioTests::FindAudioStateFragmentStruct();
	UTEST_NOT_NULL(TEXT("The playback state fragment type"), StateFragmentStruct);

	verse::entity* Child = nullptr;
	verse::sound_component* Sound = nullptr;
	{
		// The Verse class is abstract.
		// Its concrete subclasses are generated per MetaSound asset, and no test project carries one.
		FScopedAllowAbstractClassAllocation AllowAbstract;
		Sound = Fixture.CreateDetachedChildWith<verse::sound_component>(*this, Child);
	}
	if (!Sound)
	{
		return false;
	}

	UTEST_TRUE(TEXT("Adding the sound entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
		UTEST_TRUE(TEXT("The entity has a Mass representation"), View.IsValid());

		const FMassActiveSoundFragment* AudioFragment = View.GetFragmentDataPtr<FMassActiveSoundFragment>();
		UTEST_NOT_NULL(TEXT("Audio fragment"), AudioFragment);
		UTEST_NOT_NULL(TEXT("Audio parameters fragment"), View.GetFragmentDataPtr<FMassActiveSoundParametersFragment>());
		UTEST_NOT_NULL(TEXT("Const shared audio assets fragment"), View.GetConstSharedFragmentDataPtr<FMassActiveSoundAssetsFragment>());

		// AutoPlay and Enabled default to true in Verse, so scene entry plays through the same publish a Play call uses.
		TestTrue(TEXT("Scene entry plays an auto-play sound"), AudioFragment->PlayState == EMassActiveSoundPlayState::Playing);
		TestNull(TEXT("The Mass path creates no audio component"), Sound->GetAudioComponent());
	}

	// Outside a Mass processing window the setters write the live fragments synchronously.
	// The view is fetched again because a write may move the entity.
	Sound->Play();
	uint32 PlayEpoch = 0;
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
		UTEST_TRUE(TEXT("The entity is still live after the write"), View.IsValid());
		const FMassActiveSoundFragment* AudioFragment = View.GetFragmentDataPtr<FMassActiveSoundFragment>();
		UTEST_NOT_NULL(TEXT("Audio fragment after playing"), AudioFragment);
		TestTrue(TEXT("Play reaches the play state"), AudioFragment->PlayState == EMassActiveSoundPlayState::Playing);
		PlayEpoch = AudioFragment->PlayEpoch;
	}

	// Two frames: the create pass defers the playback state and the pending tag, and the start pass consumes the tag once they have landed.
	// Both passes have run by the end of the second frame.
	Fixture.TickWorldAndSendEndOfFrameUpdates();
	Fixture.TickWorldAndSendEndOfFrameUpdates();
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
		UTEST_TRUE(TEXT("The entity is still live after the passes ran"), View.IsValid());
		TestTrue(TEXT("The create pass attached the playback state"), View.GetFragmentDataStruct(StateFragmentStruct).IsValid());
		TestFalse(TEXT("The start pass consumed the pending tag"), View.HasTag<FMassActiveSoundStartPendingTag>());
		TestTrue(TEXT("The create pass tagged the entity"), View.HasTag<FMassActiveSoundCreatedTag>());
	}

	// A second play is a new playback of a sound the consumer may believe is still playing, and only the epoch tells the two apart.
	Sound->Play();
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
		const FMassActiveSoundFragment* AudioFragment = View.GetFragmentDataPtr<FMassActiveSoundFragment>();
		UTEST_NOT_NULL(TEXT("Audio fragment after playing again"), AudioFragment);
		TestTrue(TEXT("Playing again advances the play epoch"), AudioFragment->PlayEpoch != PlayEpoch);
		TestTrue(TEXT("Playing again keeps the play state"), AudioFragment->PlayState == EMassActiveSoundPlayState::Playing);
	}

	// Disable stops the sound without removing anything, the way it clears bAffectsWorld on a Mass light.
	Sound->Disable();
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
		UTEST_TRUE(TEXT("The entity is still live after disabling"), View.IsValid());
		const FMassActiveSoundFragment* AudioFragment = View.GetFragmentDataPtr<FMassActiveSoundFragment>();
		UTEST_NOT_NULL(TEXT("Audio fragment after disabling"), AudioFragment);
		TestTrue(TEXT("Disable folds into the play state"), AudioFragment->PlayState == EMassActiveSoundPlayState::Stopped);
	}

	UTEST_TRUE(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
	TestFalse(TEXT("The Mass entity goes away with the scene removal"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassAudioDisabledCVarKeepsComponentPathTest, UE_TEST_NAME_ROOT ".DisabledCVarKeepsComponentPath"
	, SceneGraphTestFixtures::WorldTestFlags)

bool FSceneGraphMassAudioDisabledCVarKeepsComponentPathTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphTestFixtures;

	FScopedBoolCVar EnableMassAudio{UE::SceneGraphConfig::MassAudioEnabledCVarName, false};
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Child = nullptr;
	verse::sound_component* Sound = nullptr;
	{
		// The Verse class is abstract.
		// Its concrete subclasses are generated per MetaSound asset, and no test project carries one.
		FScopedAllowAbstractClassAllocation AllowAbstract;
		Sound = Fixture.CreateDetachedChildWith<verse::sound_component>(*this, Child);
	}
	if (!Sound)
	{
		return false;
	}

	UTEST_TRUE(TEXT("Adding the sound entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The entity has a Mass representation"), View.IsValid());

	// Whether the UAudioComponent itself exists depends on the process having an audio device, which an automation run may not have.
	// The absence of the fragments is what pins the path.
	TestNull(TEXT("No audio fragment is contributed"), View.GetFragmentDataPtr<FMassActiveSoundFragment>());
	TestNull(TEXT("No audio parameters fragment is contributed"), View.GetFragmentDataPtr<FMassActiveSoundParametersFragment>());
	TestNull(TEXT("No const shared audio assets fragment is contributed"), View.GetConstSharedFragmentDataPtr<FMassActiveSoundAssetsFragment>());

	return TestTrue(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassAudioComponentRemovalStripsFragmentsTest, UE_TEST_NAME_ROOT ".ComponentRemovalStripsFragments"
	, SceneGraphTestFixtures::WorldTestFlags)

bool FSceneGraphMassAudioComponentRemovalStripsFragmentsTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphTestFixtures;

	FScopedBoolCVar EnableMassAudio{UE::SceneGraphConfig::MassAudioEnabledCVarName, true};
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	UTEST_TRUE(TEXT("The test world begins play"), Fixture.WorldWrapper.BeginPlayInTestWorld());
	SceneGraphMassAudioTests::ExpectSyncLoadWarnings(*this);

	verse::entity* Child = nullptr;
	verse::sound_component* Sound = nullptr;
	{
		// The Verse class is abstract.
		// Its concrete subclasses are generated per MetaSound asset, and no test project carries one.
		FScopedAllowAbstractClassAllocation AllowAbstract;
		Sound = Fixture.CreateDetachedChildWith<verse::sound_component>(*this, Child);
	}
	if (!Sound)
	{
		return false;
	}
	UTEST_TRUE(TEXT("Adding the sound entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));

	const UScriptStruct* StateFragmentStruct = SceneGraphMassAudioTests::FindAudioStateFragmentStruct();
	UTEST_NOT_NULL(TEXT("The playback state fragment type"), StateFragmentStruct);

	// One frame for the create pass to attach the playback state and tag the entity, which it does whatever the world has for an audio device.
	Fixture.TickWorldAndSendEndOfFrameUpdates();
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
		UTEST_TRUE(TEXT("The create pass has run"), View.HasTag<FMassActiveSoundCreatedTag>());
		UTEST_TRUE(TEXT("The create pass attached the playback state"), View.GetFragmentDataStruct(StateFragmentStruct).IsValid());
	}

	// The entity stays in the scene: this is the path where the component's own removal must strip what it published.
	UTEST_TRUE(TEXT("Removing the sound component succeeds"), Child->RemoveComponent(Sound));
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
		UTEST_TRUE(TEXT("The entity keeps its Mass representation"), View.IsValid());
		TestNull(TEXT("The audio fragment is gone"), View.GetFragmentDataPtr<FMassActiveSoundFragment>());
		TestNull(TEXT("The audio parameters fragment is gone"), View.GetFragmentDataPtr<FMassActiveSoundParametersFragment>());
		TestNull(TEXT("The const shared audio assets fragment is gone"), View.GetConstSharedFragmentDataPtr<FMassActiveSoundAssetsFragment>());
	}

	// The destroy observers strip the playback state and defer both tag removals to the next flush.
	Fixture.WorldWrapper.TickTestWorld();
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
		TestFalse(TEXT("The created tag is gone with the playback state"), View.HasTag<FMassActiveSoundCreatedTag>());
		TestFalse(TEXT("No start stays pending on an entity with no playback state"), View.HasTag<FMassActiveSoundStartPendingTag>());
		TestFalse(TEXT("The playback state is gone"), View.GetFragmentDataStruct(StateFragmentStruct).IsValid());
	}

	return TestTrue(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
}

/**
 * The audio passes are presentation: they run from the Mass end-of-frame pass at the world's end-of-frame point, not from a tick group.
 * A sound entering a paused world therefore gets its playback state and its first start from the pass alone, like a mesh gets its render state.
 * The world is paused the way UGameplayStatics::SetGamePaused pauses, through a pauser player state, before any frame runs.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassAudioPausedWorldStartsSoundTest, UE_TEST_NAME_ROOT ".PausedWorldStartsSound"
	, SceneGraphTestFixtures::WorldTestFlags)

bool FSceneGraphMassAudioPausedWorldStartsSoundTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphTestFixtures;

	FScopedBoolCVar EnableMassAudio{UE::SceneGraphConfig::MassAudioEnabledCVarName, true};
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	UTEST_TRUE(TEXT("The test world begins play"), Fixture.WorldWrapper.BeginPlayInTestWorld());
	// The default sound_component names no asset, so every read of its sound after begin play retries the load and warns.
	AddExpectedMessagePlain(TEXT("Sync loading Verse asset"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, /*Occurrences*/ 0);

	UWorld* World = Fixture.WorldWrapper.GetTestWorld();
	UTEST_NOT_NULL(TEXT("The test world"), World);
	APlayerState* Pauser = World->SpawnActor<APlayerState>();
	UTEST_NOT_NULL(TEXT("The pauser player state spawns"), Pauser);
	World->GetWorldSettings()->SetPauserPlayerState(Pauser);
	UTEST_TRUE(TEXT("The pauser player state pauses the test world"), World->IsPaused());

	const UScriptStruct* StateFragmentStruct = SceneGraphMassAudioTests::FindAudioStateFragmentStruct();
	UTEST_NOT_NULL(TEXT("The playback state fragment type"), StateFragmentStruct);

	verse::entity* Child = nullptr;
	verse::sound_component* Sound = nullptr;
	{
		// The Verse class is abstract.
		// Its concrete subclasses are generated per MetaSound asset, and no test project carries one.
		FScopedAllowAbstractClassAllocation AllowAbstract;
		Sound = Fixture.CreateDetachedChildWith<verse::sound_component>(*this, Child);
	}
	if (!Sound)
	{
		return false;
	}
	UTEST_TRUE(TEXT("Adding the sound entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));

	// Two frames in the paused world, where the tick groups do no work: both passes have run by the end.
	Fixture.TickWorldAndSendEndOfFrameUpdates();
	Fixture.TickWorldAndSendEndOfFrameUpdates();
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
		UTEST_TRUE(TEXT("The entity is still live after the passes ran"), View.IsValid());
		TestTrue(TEXT("The create pass attached the playback state in the paused world"), View.GetFragmentDataStruct(StateFragmentStruct).IsValid());
		TestTrue(TEXT("The create pass tagged the entity in the paused world"), View.HasTag<FMassActiveSoundCreatedTag>());
		TestFalse(TEXT("The start pass consumed the pending tag in the paused world"), View.HasTag<FMassActiveSoundStartPendingTag>());
	}

	World->GetWorldSettings()->SetPauserPlayerState(nullptr);
	return TestTrue(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassAudioEditorWorldKeepsProxyActorTest, UE_TEST_NAME_ROOT ".EditorWorldKeepsProxyActor"
	, SceneGraphTestFixtures::EditorWorldTestFlags)

bool FSceneGraphMassAudioEditorWorldKeepsProxyActorTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphTestFixtures;

	// The console variable is deliberately on: what pins the actor is the kind of world, not the variable.
	FScopedBoolCVar EnableMassAudio{UE::SceneGraphConfig::MassAudioEnabledCVarName, true};
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this, EWorldType::Editor))
	{
		return false;
	}

	const UClass* ProxyActorClass = SceneGraphMassAudioTests::FindSoundProxyActorClass();
	UTEST_NOT_NULL(TEXT("The sound proxy actor class"), ProxyActorClass);

	verse::entity* Child = nullptr;
	verse::sound_component* Sound = nullptr;
	{
		// The Verse class is abstract.
		// Its concrete subclasses are generated per MetaSound asset, and no test project carries one.
		FScopedAllowAbstractClassAllocation AllowAbstract;
		Sound = Fixture.CreateDetachedChildWith<verse::sound_component>(*this, Child);
	}
	if (!Sound)
	{
		return false;
	}

	UWorld* World = Fixture.WorldWrapper.GetTestWorld();
	UTEST_NOT_NULL(TEXT("The test world"), World);
	const int32 ProxiesBefore = SceneGraphMassAudioTests::CountActorsOfClass(World, ProxyActorClass);

	UTEST_TRUE(TEXT("Adding the sound entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	TestEqual(TEXT("An editor world spawns the proxy actor that gives the sound its clickable sprite")
		, SceneGraphMassAudioTests::CountActorsOfClass(World, ProxyActorClass), ProxiesBefore + 1);

	// Whether the UAudioComponent behind the proxy exists depends on the process having an audio device, which an automation run may not have.
	// The absence of the fragments is what pins the path.
	// An entity with no Mass representation at all carries none of them either, so there is nothing to read in that case.
	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	if (View.IsValid())
	{
		TestNull(TEXT("No audio fragment is contributed in an editor world"), View.GetFragmentDataPtr<FMassActiveSoundFragment>());
		TestNull(TEXT("No audio parameters fragment is contributed in an editor world"), View.GetFragmentDataPtr<FMassActiveSoundParametersFragment>());
		TestNull(TEXT("No const shared audio assets fragment is contributed in an editor world"), View.GetConstSharedFragmentDataPtr<FMassActiveSoundAssetsFragment>());
	}

	UTEST_TRUE(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
	TestEqual(TEXT("Leaving the scene destroys the proxy actor")
		, SceneGraphMassAudioTests::CountActorsOfClass(World, ProxyActorClass), ProxiesBefore);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassAudioTriggersQueueEveryFiringTest, UE_TEST_NAME_ROOT ".TriggersQueueEveryFiring"
	, SceneGraphTestFixtures::WorldTestFlags)

bool FSceneGraphMassAudioTriggersQueueEveryFiringTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphTestFixtures;

	FScopedBoolCVar EnableMassAudio{UE::SceneGraphConfig::MassAudioEnabledCVarName, true};
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	UTEST_TRUE(TEXT("The test world begins play"), Fixture.WorldWrapper.BeginPlayInTestWorld());
	SceneGraphMassAudioTests::ExpectSyncLoadWarnings(*this);

	verse::entity* Child = nullptr;
	verse::sound_component* Sound = nullptr;
	{
		// The Verse class is abstract.
		// Its concrete subclasses are generated per MetaSound asset, and no test project carries one.
		FScopedAllowAbstractClassAllocation AllowAbstract;
		Sound = Fixture.CreateDetachedChildWith<verse::sound_component>(*this, Child);
	}
	if (!Sound)
	{
		return false;
	}

	UTEST_TRUE(TEXT("Adding the sound entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));

	// Two frames land the playback state and consume the pending tag.
	Fixture.TickWorldAndSendEndOfFrameUpdates();
	Fixture.TickWorldAndSendEndOfFrameUpdates();

	// Two firings in one frame are two queue entries: the second write must not replace what the consumer has not drained yet.
	// Read back before the next frame, which is where the update pass drains the queue.
	const FName FirstTrigger(TEXT("First"));
	const FName SecondTrigger(TEXT("Second"));
	Sound->DebugExecuteTrigger(FirstTrigger);
	Sound->DebugExecuteTrigger(SecondTrigger);
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
		UTEST_TRUE(TEXT("The entity is still live after firing"), View.IsValid());
		const FMassActiveSoundParametersFragment* ParametersFragment = View.GetFragmentDataPtr<FMassActiveSoundParametersFragment>();
		UTEST_NOT_NULL(TEXT("Audio parameters fragment after firing"), ParametersFragment);
		UTEST_EQUAL(TEXT("Two firings queue two triggers"), ParametersFragment->PendingTriggers.Num(), 2);
		TestEqual(TEXT("The first firing is still queued"), ParametersFragment->PendingTriggers[0], FirstTrigger);
		TestEqual(TEXT("The second firing queues behind it"), ParametersFragment->PendingTriggers[1], SecondTrigger);
	}

	// A parameter value written after the firings goes to the same fragment, and must leave the queue alone.
	const FName ParameterName(TEXT("Gain"));
	constexpr float ParameterValue = 0.5f;
	Sound->DebugSetFloatParameter(ParameterName, ParameterValue);
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
		UTEST_TRUE(TEXT("The entity is still live after the parameter write"), View.IsValid());
		const FMassActiveSoundParametersFragment* ParametersFragment = View.GetFragmentDataPtr<FMassActiveSoundParametersFragment>();
		UTEST_NOT_NULL(TEXT("Audio parameters fragment after the parameter write"), ParametersFragment);
		TestEqual(TEXT("The parameter write keeps the queued triggers"), ParametersFragment->PendingTriggers.Num(), 2);
		const FAudioParameter* Parameter = ParametersFragment->Parameters.FindByPredicate(
			[ParameterName](const FAudioParameter& Candidate) { return Candidate.ParamName == ParameterName; });
		UTEST_NOT_NULL(TEXT("The parameter value reaches the fragment"), Parameter);
		TestEqual(TEXT("The parameter value is the one written"), Parameter->FloatParam, ParameterValue);
	}

	// The sound has no asset, so it never plays whether or not the run has an audio device.
	// The update pass then drops the firings it cannot deliver, as a trigger on a sound that is not playing is dropped.
	// The values stay for the next start.
	Fixture.TickWorldAndSendEndOfFrameUpdates();
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
		UTEST_TRUE(TEXT("The entity is still live after the update pass"), View.IsValid());
		const FMassActiveSoundParametersFragment* ParametersFragment = View.GetFragmentDataPtr<FMassActiveSoundParametersFragment>();
		UTEST_NOT_NULL(TEXT("Audio parameters fragment after the update pass"), ParametersFragment);
		TestEqual(TEXT("The update pass drops the triggers it cannot fire"), ParametersFragment->PendingTriggers.Num(), 0);
		const FAudioParameter* Parameter = ParametersFragment->Parameters.FindByPredicate(
			[ParameterName](const FAudioParameter& Candidate) { return Candidate.ParamName == ParameterName; });
		UTEST_NOT_NULL(TEXT("The update pass keeps the parameter values"), Parameter);
		TestEqual(TEXT("The kept value is the one written"), Parameter->FloatParam, ParameterValue);
	}

	UTEST_TRUE(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassAudioPlayKeepsOnlyLaterTriggersTest, UE_TEST_NAME_ROOT ".PlayKeepsOnlyLaterTriggers"
	, SceneGraphTestFixtures::WorldTestFlags)

bool FSceneGraphMassAudioPlayKeepsOnlyLaterTriggersTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphTestFixtures;

	FScopedBoolCVar EnableMassAudio{UE::SceneGraphConfig::MassAudioEnabledCVarName, true};
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	UTEST_TRUE(TEXT("The test world begins play"), Fixture.WorldWrapper.BeginPlayInTestWorld());
	SceneGraphMassAudioTests::ExpectSyncLoadWarnings(*this);

	verse::entity* Child = nullptr;
	verse::sound_component* Sound = nullptr;
	{
		// The Verse class is abstract.
		// Its concrete subclasses are generated per MetaSound asset, and no test project carries one.
		FScopedAllowAbstractClassAllocation AllowAbstract;
		Sound = Fixture.CreateDetachedChildWith<verse::sound_component>(*this, Child);
	}
	if (!Sound)
	{
		return false;
	}

	UTEST_TRUE(TEXT("Adding the sound entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	Fixture.TickWorldAndSendEndOfFrameUpdates();
	Fixture.TickWorldAndSendEndOfFrameUpdates();

	// Only the queue the publisher leaves is checked: the delivery to the started sound needs an audio device.
	// All three calls land before the next update pass.
	// Scene entry already played the sound, so this play is a replay and only the play epoch moves.
	const FName TriggerBeforePlay(TEXT("Before"));
	const FName TriggerAfterPlay(TEXT("After"));
	const auto IsPublishedPlayState = [Child](const EMassActiveSoundPlayState PlayState)
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
		const FMassActiveSoundFragment* AudioFragment = View.IsValid() ? View.GetFragmentDataPtr<FMassActiveSoundFragment>() : nullptr;
		return AudioFragment && AudioFragment->PlayState == PlayState;
	};
	const auto IsOnlyQueuedTrigger = [Child](const FName TriggerName)
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
		const FMassActiveSoundParametersFragment* ParametersFragment = View.IsValid() ? View.GetFragmentDataPtr<FMassActiveSoundParametersFragment>() : nullptr;
		return ParametersFragment && ParametersFragment->PendingTriggers.Num() == 1 && ParametersFragment->PendingTriggers[0] == TriggerName;
	};

	UTEST_TRUE(TEXT("The sound is playing before the replay"), IsPublishedPlayState(EMassActiveSoundPlayState::Playing));
	Sound->DebugExecuteTrigger(TriggerBeforePlay);
	UTEST_TRUE(TEXT("The trigger fired before the replay is queued"), IsOnlyQueuedTrigger(TriggerBeforePlay));
	Sound->Play();
	Sound->DebugExecuteTrigger(TriggerAfterPlay);
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
		UTEST_TRUE(TEXT("The entity is still live after the replay"), View.IsValid());
		const FMassActiveSoundParametersFragment* ParametersFragment = View.GetFragmentDataPtr<FMassActiveSoundParametersFragment>();
		UTEST_NOT_NULL(TEXT("Audio parameters fragment after the replay"), ParametersFragment);
		UTEST_EQUAL(TEXT("The replay leaves one queued trigger"), ParametersFragment->PendingTriggers.Num(), 1);
		TestEqual(TEXT("The queued trigger is the one fired after the replay"), ParametersFragment->PendingTriggers[0], TriggerAfterPlay);
	}

	// The same calls on a stopped sound, where the play state moves as well.
	Sound->Stop();
	Fixture.TickWorldAndSendEndOfFrameUpdates();
	UTEST_TRUE(TEXT("The sound is stopped before the play from stopped"), IsPublishedPlayState(EMassActiveSoundPlayState::Stopped));
	Sound->DebugExecuteTrigger(TriggerBeforePlay);
	UTEST_TRUE(TEXT("The trigger fired before the play from stopped is queued"), IsOnlyQueuedTrigger(TriggerBeforePlay));
	Sound->Play();
	Sound->DebugExecuteTrigger(TriggerAfterPlay);
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
		UTEST_TRUE(TEXT("The entity is still live after the play from stopped"), View.IsValid());
		const FMassActiveSoundParametersFragment* ParametersFragment = View.GetFragmentDataPtr<FMassActiveSoundParametersFragment>();
		UTEST_NOT_NULL(TEXT("Audio parameters fragment after the play from stopped"), ParametersFragment);
		UTEST_EQUAL(TEXT("The play from stopped leaves one queued trigger"), ParametersFragment->PendingTriggers.Num(), 1);
		TestEqual(TEXT("The queued trigger is the one fired after the play from stopped"), ParametersFragment->PendingTriggers[0], TriggerAfterPlay);
	}

	UTEST_TRUE(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassAudioParameterReadsBackDuringProcessingTest, UE_TEST_NAME_ROOT ".ParameterReadsBackDuringProcessing"
	, SceneGraphTestFixtures::WorldTestFlags)

bool FSceneGraphMassAudioParameterReadsBackDuringProcessingTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphTestFixtures;

	FScopedBoolCVar EnableMassAudio{UE::SceneGraphConfig::MassAudioEnabledCVarName, true};
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	UTEST_TRUE(TEXT("The test world begins play"), Fixture.WorldWrapper.BeginPlayInTestWorld());
	SceneGraphMassAudioTests::ExpectSyncLoadWarnings(*this);

	verse::entity* Child = nullptr;
	verse::sound_component* Sound = nullptr;
	{
		// The Verse class is abstract.
		// Its concrete subclasses are generated per MetaSound asset, and no test project carries one.
		FScopedAllowAbstractClassAllocation AllowAbstract;
		Sound = Fixture.CreateDetachedChildWith<verse::sound_component>(*this, Child);
	}
	if (!Sound)
	{
		return false;
	}

	UTEST_TRUE(TEXT("Adding the sound entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	Fixture.TickWorldAndSendEndOfFrameUpdates();

	const FName ParameterName(TEXT("Gain"));
	const auto FindParameter = [ParameterName](const TArray<FAudioParameter>& InParameters)
	{
		return InParameters.FindByPredicate([ParameterName](const FAudioParameter& Candidate) { return Candidate.ParamName == ParameterName; });
	};

	constexpr float FirstValue = 0.25f;
	Sound->DebugSetFloatParameter(ParameterName, FirstValue);
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
		UTEST_TRUE(TEXT("The entity is live after the first write"), View.IsValid());
		const FMassActiveSoundParametersFragment* ParametersFragment = View.GetFragmentDataPtr<FMassActiveSoundParametersFragment>();
		UTEST_NOT_NULL(TEXT("Audio parameters fragment after the first write"), ParametersFragment);
		const FAudioParameter* Parameter = FindParameter(ParametersFragment->Parameters);
		UTEST_NOT_NULL(TEXT("A write outside processing lands in the fragment at once"), Parameter);
		TestEqual(TEXT("The fragment holds the first value"), Parameter->FloatParam, FirstValue);
	}

	// A processing window defers the fragment write to the next command flush.
	// GetParameters answers from the component, so a read in the same window already returns the value written.
	constexpr float SecondValue = 0.75f;
	{
		const FMassEntityManager::FScopedProcessing ProcessingScope = Fixture.EntityManager->NewProcessingScope();
		Sound->DebugSetFloatParameter(ParameterName, SecondValue);

		TArray<FAudioParameter> ReadParameters;
		Sound->GetParameters(ReadParameters);
		const FAudioParameter* ReadParameter = FindParameter(ReadParameters);
		UTEST_NOT_NULL(TEXT("GetParameters returns the parameter during processing"), ReadParameter);
		TestEqual(TEXT("GetParameters returns the value just written"), ReadParameter->FloatParam, SecondValue);

		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
		UTEST_TRUE(TEXT("The entity is live during processing"), View.IsValid());
		const FMassActiveSoundParametersFragment* ParametersFragment = View.GetFragmentDataPtr<FMassActiveSoundParametersFragment>();
		UTEST_NOT_NULL(TEXT("Audio parameters fragment during processing"), ParametersFragment);
		const FAudioParameter* Parameter = FindParameter(ParametersFragment->Parameters);
		UTEST_NOT_NULL(TEXT("The fragment still carries the parameter"), Parameter);
		TestEqual(TEXT("The fragment write waits for the command flush"), Parameter->FloatParam, FirstValue);
	}

	// The next pass flushes the deferred write.
	Fixture.TickWorldAndSendEndOfFrameUpdates();
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
		UTEST_TRUE(TEXT("The entity is live after the flush"), View.IsValid());
		const FMassActiveSoundParametersFragment* ParametersFragment = View.GetFragmentDataPtr<FMassActiveSoundParametersFragment>();
		UTEST_NOT_NULL(TEXT("Audio parameters fragment after the flush"), ParametersFragment);
		const FAudioParameter* Parameter = FindParameter(ParametersFragment->Parameters);
		UTEST_NOT_NULL(TEXT("The flushed fragment carries the parameter"), Parameter);
		TestEqual(TEXT("The flush lands the deferred write"), Parameter->FloatParam, SecondValue);
	}

	UTEST_TRUE(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
	return true;
}

#undef UE_TEST_NAME_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS
