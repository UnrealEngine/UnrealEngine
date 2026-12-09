// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "ActiveSound.h"
#include "Audio/MassEngineActiveSoundFragments.h"
#include "AudioDevice.h"
#include "CoreGlobals.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Entity.h"
#include "EntityMassHelper.h"
#include "EntityTestUtils.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "Mass/EntityFragments.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"
#include "MassEngineRenderPoseFragments.h"
#include "MassEngineTypes.h"
#include "MassSignalSubsystem.h"
#include "Misc/NotNull.h"
#include "Player/VersePlayer.h"
#include "SceneGraphMassCVarNames.h"
#include "SceneGraphTestFixtures.h"
#include "Sound/SoundBase.h"
#include "SoundComponent.h"
#include "StructUtils/StructView.h"
#include "TransformEntityComponent.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

#define UE_TEST_NAME_ROOT "System.Engine.SceneGraph.Mass.Audio"

/**
 * Entity-level coverage of the Mass audio presentation.
 * A sound entering the scene carries MassEngine's audio fragments instead of a UAudioComponent, and keeps them in step with its Verse setters.
 * The disabled console variable stays on the UAudioComponent path, and an editor world keeps the proxy actor whatever the console variable says.
 *
 * Only ActiveSoundFollowsTheRenderPose asserts on a live sound, on a plain Mass entity and where the process has an audio device.
 * The sound asset a default sound_component points at resolves to nothing, so both presentations reach the same silence by different routes.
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

//-----------------------------------------------------------------------------
// While the world's movement handler draws a sound's entity away from where it is simulated, the transform publication stages its render offset.
// The render signal is raised on the entity the sound's entity follows, as a correction of a parent raises it.
// The render signal that ends the offset removes it.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassAudioRenderOffsetFollowsParentTest, UE_TEST_NAME_ROOT ".RenderOffsetFollowsParent"
	, SceneGraphTestFixtures::WorldTestFlags)

bool FSceneGraphMassAudioRenderOffsetFollowsParentTest::RunTest(const FString& Parameters)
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

	verse::entity* Parent = Fixture.CreateDetachedChild(*this);
	verse::entity* Child = nullptr;
	verse::sound_component* Sound = nullptr;
	{
		// The Verse class is abstract.
		// Its concrete subclasses are generated per MetaSound asset, and no test project carries one.
		FScopedAllowAbstractClassAllocation AllowAbstract;
		Sound = Fixture.CreateDetachedChildWith<verse::sound_component>(*this, Child);
	}
	if (!Parent || !Sound)
	{
		return false;
	}
	UTEST_TRUE(TEXT("Adding the parent to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Parent }));
	UTEST_TRUE(TEXT("Adding the sound child under its parent succeeds"), Parent->AddEntitiesNative({ Child }));
	UTEST_NOT_NULL(TEXT("The sound presents through Mass"), UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FMassActiveSoundFragment>());
	verse::transform_component* ParentTransform = Parent->GetComponentByType<verse::transform_component>();
	verse::transform_component* ChildTransform = Child->GetComponentByType<verse::transform_component>();
	UTEST_NOT_NULL(TEXT("The parent has a transform"), ParentTransform);
	UTEST_NOT_NULL(TEXT("The sound child has a transform"), ChildTransform);

	// The nodes registered at scene entry are placed in the graph by the first Execute: a signal raised before it waits a frame.
	Fixture.TickWorldAndSendEndOfFrameUpdates();

	// Rotated about an axis the offset does not turn about, so an offset rotation taken on the wrong side of the simulated one shows.
	const FQuat ParentRotation(FVector::RightVector, UE_PI / 5.0);
	ParentTransform->SetLocalFTransform(FTransform(ParentRotation, FVector(50.0, 0.0, 0.0)));
	Fixture.TickWorldAndSendEndOfFrameUpdates();
	const FTransform SimulatedTransform = ChildTransform->GetGlobalFTransform();
	UTEST_TRUE(TEXT("The sound child follows the rotation of its parent"), SimulatedTransform.GetRotation().Equals(ParentRotation));
	const auto FindRenderOffset = [Child]()
	{
		return UE::SceneGraphAPI::Mass::GetEntityView(Child).GetFragmentDataPtr<FMassRenderOffsetFragment>();
	};
	UTEST_NULL(TEXT("A move of what the sound follows stages no render offset"), FindRenderOffset());

	// A smoothing offset: a world translation, and a rotation about the drawn pose.
	const FVector OffsetTranslation(0.0, 0.0, 120.0);
	const FQuat OffsetRotation(FVector::ForwardVector, UE_PI / 8.0);
	FEntityTestHelpers::FScopedRenderOffsetHandler Handler(*Fixture.WorldWrapper.GetTestWorld());
	Handler.Drawn = ChildTransform;
	Handler.Simulated = FTransform((OffsetRotation * SimulatedTransform.GetRotation()).GetNormalized(), SimulatedTransform.GetLocation() + OffsetTranslation);
	ParentTransform->SignalRenderTransformChanged();
	Fixture.TickWorldAndSendEndOfFrameUpdates();
	const FMassRenderOffsetFragment* OffsetFragment = FindRenderOffset();
	UTEST_NOT_NULL(TEXT("The offset is staged on the render signal of the sound's parent"), OffsetFragment);
	UTEST_TRUE(TEXT("The fragment carries the offset"), OffsetFragment->Translation.Equals(OffsetTranslation) && OffsetFragment->Rotation.Equals(OffsetRotation));

	Handler.Drawn = nullptr;
	ParentTransform->SignalRenderTransformChanged();
	Fixture.TickWorldAndSendEndOfFrameUpdates();
	UTEST_NULL(TEXT("The render signal that ends the offset takes the offset back"), FindRenderOffset());

	return TestTrue(TEXT("Removing the parent from the scene succeeds"), Parent->RemoveFromParentNative());
}

//-----------------------------------------------------------------------------
// A sound starts at the render pose of its entity and follows it: the assertions read the transform the audio device holds for the sound.
// Driven from a plain Mass entity playing an engine sound, since no test project carries a MetaSound for a sound_component to play.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassAudioActiveSoundFollowsRenderPoseTest, UE_TEST_NAME_ROOT ".ActiveSoundFollowsTheRenderPose"
	, SceneGraphTestFixtures::WorldTestFlags)

bool FSceneGraphMassAudioActiveSoundFollowsRenderPoseTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphTestFixtures;

	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	UTEST_TRUE(TEXT("The test world begins play"), Fixture.WorldWrapper.BeginPlayInTestWorld());
	UWorld* World = Fixture.WorldWrapper.GetTestWorld();

	// The device the Mass audio passes resolve for the world.
	FAudioDevice* AudioDevice = World->GetAudioDeviceRaw();
	if (!AudioDevice && GEngine)
	{
		AudioDevice = GEngine->GetMainAudioDeviceRaw();
	}
	if (!AudioDevice)
	{
		AddInfo(TEXT("Skipped: the process has no audio device to start a sound on."));
		return true;
	}
	// The assertions read the sounds of the device from the game thread, which the device allows only while no audio thread runs.
	if (!IsInAudioThread())
	{
		AddInfo(TEXT("Skipped: the process runs an audio thread, so the game thread cannot read the sounds of the device."));
		return true;
	}

	USoundBase* Sound = LoadObject<USoundBase>(nullptr, TEXT("/Engine/EngineSounds/WhiteNoise.WhiteNoise"));
	UTEST_NOT_NULL(TEXT("The engine sound loads"), Sound);
	UMassSignalSubsystem* SignalSubsystem = World->GetSubsystem<UMassSignalSubsystem>();
	UTEST_NOT_NULL(TEXT("The test world has a Mass signal subsystem"), SignalSubsystem);

	FMassEntityManager& EntityManager = *Fixture.EntityManager;
	FMassActiveSoundAssetsFragment AssetsFragment;
	AssetsFragment.Sound = Sound;
	FMassArchetypeSharedFragmentValues SharedFragmentValues;
	SharedFragmentValues.Add(EntityManager.GetOrCreateConstSharedFragment(AssetsFragment));

	// The composition declares the const shared fragment, so CreateEntity does not derive a second archetype from the shared values.
	FMassElementBitSet Composition;
	Composition.Add<FTransformFragment>();
	Composition.Add<FMassRenderOffsetFragment>();
	Composition.Add<FMassActiveSoundFragment>();
	Composition.Add<FMassActiveSoundAssetsFragment>();
	const FMassArchetypeHandle Archetype = EntityManager.CreateArchetype(Composition, FMassArchetypeCreationParams{TEXT("MassActiveSoundRenderPoseTest")});
	const FMassEntityHandle Entity = EntityManager.CreateEntity(Archetype, SharedFragmentValues);

	// The offset is on the entity before its sound starts, so the start is its first reader.
	const FVector SimulatedLocation(0.0, 0.0, 100.0);
	const FVector StartOffset(30.0, 0.0, 0.0);
	EntityManager.GetFragmentDataChecked<FTransformFragment>(Entity).SetTransform(FTransform(SimulatedLocation));
	EntityManager.GetFragmentDataChecked<FMassRenderOffsetFragment>(Entity) = FMassRenderOffsetFragment{.Translation = StartOffset};
	EntityManager.GetFragmentDataChecked<FMassActiveSoundFragment>(Entity).PlayState = EMassActiveSoundPlayState::Playing;

	const auto FindActiveSound = [AudioDevice, Sound, World]() -> FActiveSound*
	{
		for (FActiveSound* ActiveSound : AudioDevice->GetActiveSounds())
		{
			if (ActiveSound && ActiveSound->GetSound() == Sound && ActiveSound->GetWorld() == World)
			{
				return ActiveSound;
			}
		}
		return nullptr;
	};

	Fixture.TickWorldAndSendEndOfFrameUpdates();
	FActiveSound* ActiveSound = FindActiveSound();
	UTEST_NOT_NULL(TEXT("The audio device plays the sound of the entity"), ActiveSound);
	TestTrue(TEXT("A sound starts at the render pose of its entity"), ActiveSound->Transform.GetLocation().Equals(SimulatedLocation + StartOffset));

	// A render pose signal that leaves the pose where it was moves no sound: a change of a mesh's render transform override raises one.
	// The transform the device holds is moved aside first, so a transform applied again would bring it back.
	const FVector AsideLocation(-500.0, 0.0, 0.0);
	ActiveSound->Transform.SetLocation(AsideLocation);
	SignalSubsystem->SignalEntity(UE::Mass::Signals::RenderTransformChanged, Entity);
	Fixture.TickWorldAndSendEndOfFrameUpdates();
	ActiveSound = FindActiveSound();
	UTEST_NOT_NULL(TEXT("The sound keeps playing through a signal that moves nothing"), ActiveSound);
	TestTrue(TEXT("A render pose signal with an unchanged pose applies no transform to the playing sound"), ActiveSound->Transform.GetLocation().Equals(AsideLocation));

	const FVector FadedOffset(10.0, -20.0, 0.0);
	EntityManager.GetFragmentDataChecked<FMassRenderOffsetFragment>(Entity).Translation = FadedOffset;
	SignalSubsystem->SignalEntity(UE::Mass::Signals::RenderTransformChanged, Entity);
	Fixture.TickWorldAndSendEndOfFrameUpdates();
	ActiveSound = FindActiveSound();
	UTEST_NOT_NULL(TEXT("The sound keeps playing through an offset change"), ActiveSound);
	TestTrue(TEXT("A render offset change moves the playing sound"), ActiveSound->Transform.GetLocation().Equals(SimulatedLocation + FadedOffset));

	EntityManager.RemoveFragmentFromEntity(Entity, FMassRenderOffsetFragment::StaticStruct());
	SignalSubsystem->SignalEntity(UE::Mass::Signals::RenderTransformChanged, Entity);
	Fixture.TickWorldAndSendEndOfFrameUpdates();
	ActiveSound = FindActiveSound();
	UTEST_NOT_NULL(TEXT("The sound keeps playing once the offset is gone"), ActiveSound);
	TestTrue(TEXT("A sound whose entity loses its offset returns to the simulated pose"), ActiveSound->Transform.GetLocation().Equals(SimulatedLocation));

	// Stops the sound: the device drops it on its next update.
	EntityManager.DestroyEntity(Entity);
	return true;
}

/**
 * The replicated play audience, through the Mass presentation.
 * An automation world has no local players, so every named audience is one this machine is not in,
 * which is the case the gate exists for: the play is published, and nothing here presents it.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassAudioPerPlayerAudienceGatesPresentationTest, UE_TEST_NAME_ROOT ".PerPlayerAudienceGatesPresentation"
	, SceneGraphTestFixtures::WorldTestFlags)

bool FSceneGraphMassAudioPerPlayerAudienceGatesPresentationTest::RunTest(const FString& Parameters)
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

	UWorld* World = Fixture.WorldWrapper.GetTestWorld();
	UTEST_NOT_NULL(TEXT("The test world"), World);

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
	// AutoPlay off before scene entry, so every start below is one this test asked for.
	// It also keeps Enable from playing on this test's behalf, which would reset the audience the assertions turn on.
	Sound->DebugSetAutoPlay(false);

	UTEST_TRUE(TEXT("Adding the sound entity to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));

	// A named player, not a local one: the world has no local player, so an audience naming it is one this machine is not in.
	// Allocated under the same guard the sound is: a Verse class reaches the test as abstract.
	FScopedAllowAbstractClassAllocation AllowAbstractPlayers;
	verse::player* const Absent = NewObject<verse::player>(World, NAME_None, RF_Transient);
	UTEST_NOT_NULL(TEXT("A named player to build an audience from"), Absent);
	const TNonNullPtr<verse::player> AbsentPtr(Absent);

	// The view is fetched again after every write, since a write may move the entity.
	const auto ReadAudioFragment = [Child]() -> const FMassActiveSoundFragment*
	{
		const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Child);
		return View.GetFragmentDataPtr<FMassActiveSoundFragment>();
	};

	// A play that reaches everybody: the baseline the audience gate must not alter.
	Sound->Play();
	uint32 EveryonePlayEpoch = 0;
	{
		const FMassActiveSoundFragment* AudioFragment = ReadAudioFragment();
		UTEST_NOT_NULL(TEXT("Audio fragment after a play for everybody"), AudioFragment);
		UTEST_TRUE(TEXT("A play naming nobody in particular presents here"), AudioFragment->PlayState == EMassActiveSoundPlayState::Playing);
		EveryonePlayEpoch = AudioFragment->PlayEpoch;
	}

	// A play this machine is not named in leaves the playback already sounding here alone: no stop, and no new epoch.
	Sound->PlayForPlayers({ AbsentPtr });
	{
		const FMassActiveSoundFragment* AudioFragment = ReadAudioFragment();
		UTEST_NOT_NULL(TEXT("Audio fragment after a play for somebody else"), AudioFragment);
		TestTrue(TEXT("A play this machine is not named in does not stop what is sounding"), AudioFragment->PlayState == EMassActiveSoundPlayState::Playing);
		TestTrue(TEXT("A play this machine is not named in starts nothing new here"), AudioFragment->PlayEpoch == EveryonePlayEpoch);
	}

	// The stop is not gated on the audience: a machine that was presenting has to hear about it.
	Sound->Stop();
	{
		const FMassActiveSoundFragment* AudioFragment = ReadAudioFragment();
		UTEST_NOT_NULL(TEXT("Audio fragment after stopping"), AudioFragment);
		UTEST_TRUE(TEXT("Stop reaches the play state whatever the audience is"), AudioFragment->PlayState == EMassActiveSoundPlayState::Stopped);
	}

	// From stopped, a play naming somebody else starts nothing here.
	Sound->PlayForPlayers({ AbsentPtr });
	{
		const FMassActiveSoundFragment* AudioFragment = ReadAudioFragment();
		UTEST_NOT_NULL(TEXT("Audio fragment after a play for somebody else from stopped"), AudioFragment);
		TestTrue(TEXT("A play this machine is not named in presents nothing"), AudioFragment->PlayState == EMassActiveSoundPlayState::Stopped);
	}

	// A disable and a re-enable each republish the fragments. Neither may revive the play this machine was left out of,
	// which is the hole OnRep_Enabled's reactivation closes on the UAudioComponent path.
	Sound->Disable();
	Sound->Enable();
	{
		const FMassActiveSoundFragment* AudioFragment = ReadAudioFragment();
		UTEST_NOT_NULL(TEXT("Audio fragment after re-enabling"), AudioFragment);
		TestTrue(TEXT("Re-enabling does not revive a play this machine is not named in"), AudioFragment->PlayState == EMassActiveSoundPlayState::Stopped);
	}

	// An ordinary play empties the audience again, so this machine is back in it.
	Sound->Play();
	uint32 EpochBeforeEmptyPlay = 0;
	{
		const FMassActiveSoundFragment* AudioFragment = ReadAudioFragment();
		UTEST_NOT_NULL(TEXT("Audio fragment after playing for everybody again"), AudioFragment);
		TestTrue(TEXT("A play for everybody presents here again"), AudioFragment->PlayState == EMassActiveSoundPlayState::Playing);
		TestTrue(TEXT("The audience is empty again"), Sound->DebugGetPlayAudience().IsEmpty());
		EpochBeforeEmptyPlay = AudioFragment->PlayEpoch;
	}

	// An empty audience names nobody, so it starts nothing and leaves the current play alone.
	Sound->PlayForPlayers({});
	{
		const FMassActiveSoundFragment* AudioFragment = ReadAudioFragment();
		UTEST_NOT_NULL(TEXT("Audio fragment after a play naming nobody"), AudioFragment);
		TestTrue(TEXT("A play naming nobody starts nothing"), AudioFragment->PlayEpoch == EpochBeforeEmptyPlay);
		TestTrue(TEXT("A play naming nobody leaves the audience alone"), Sound->DebugGetPlayAudience().IsEmpty());
	}

	UTEST_TRUE(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
	return true;
}

/**
 * The audience comparison in SetPlayAudience: the same players in another order, or with repeats, are the same audience,
 * and an audience that has not moved is not rewritten, so an ordinary play never dirties a second property.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassAudioPerPlayerAudienceIsNormalizedTest, UE_TEST_NAME_ROOT ".PerPlayerAudienceIsNormalized"
	, SceneGraphTestFixtures::WorldTestFlags)

bool FSceneGraphMassAudioPerPlayerAudienceIsNormalizedTest::RunTest(const FString& Parameters)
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

	UWorld* World = Fixture.WorldWrapper.GetTestWorld();
	UTEST_NOT_NULL(TEXT("The test world"), World);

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

	// Allocated under the same guard the sound is: a Verse class reaches the test as abstract.
	FScopedAllowAbstractClassAllocation AllowAbstractPlayers;
	verse::player* const First = NewObject<verse::player>(World, NAME_None, RF_Transient);
	verse::player* const Second = NewObject<verse::player>(World, NAME_None, RF_Transient);
	UTEST_NOT_NULL(TEXT("The first named player"), First);
	UTEST_NOT_NULL(TEXT("The second named player"), Second);

	// Ordered by address, which is the order Algo::Sort leaves the audience in.
	verse::player* Lower = First;
	verse::player* Higher = Second;
	if (Second < First)
	{
		Lower = Second;
		Higher = First;
	}
	const TNonNullPtr<verse::player> LowerPtr(Lower);
	const TNonNullPtr<verse::player> HigherPtr(Higher);

	Sound->PlayForPlayers({ HigherPtr, LowerPtr, HigherPtr });
	const TNonNullPtr<verse::player>* NormalizedData = nullptr;
	{
		const TConstArrayView<TNonNullPtr<verse::player>> Audience = Sound->DebugGetPlayAudience();
		UTEST_EQUAL(TEXT("Repeats are dropped from the audience"), Audience.Num(), 2);
		TestTrue(TEXT("The audience is sorted"), Audience[0] == LowerPtr && Audience[1] == HigherPtr);
		NormalizedData = Audience.GetData();
	}

	// The same audience again, in the order the property already holds: answered before anything is copied or sorted.
	Sound->PlayForPlayers({ LowerPtr, HigherPtr });
	{
		const TConstArrayView<TNonNullPtr<verse::player>> Audience = Sound->DebugGetPlayAudience();
		UTEST_EQUAL(TEXT("A repeated audience keeps its contents"), Audience.Num(), 2);
		TestTrue(TEXT("A repeated audience is not rewritten"), Audience.GetData() == NormalizedData);
	}

	// The same audience reordered and repeated: the first comparison misses, the one after the sort catches it, and still nothing is written.
	Sound->PlayForPlayers({ HigherPtr, HigherPtr, LowerPtr });
	{
		const TConstArrayView<TNonNullPtr<verse::player>> Audience = Sound->DebugGetPlayAudience();
		UTEST_EQUAL(TEXT("A reordered audience keeps its contents"), Audience.Num(), 2);
		TestTrue(TEXT("A reordered, repeated audience is not rewritten"), Audience.GetData() == NormalizedData);
	}

	// A smaller audience is a different one, so it is written.
	Sound->PlayForPlayers({ LowerPtr });
	{
		const TConstArrayView<TNonNullPtr<verse::player>> Audience = Sound->DebugGetPlayAudience();
		UTEST_EQUAL(TEXT("A narrowed audience holds one player"), Audience.Num(), 1);
		TestTrue(TEXT("A narrowed audience holds the player it names"), Audience[0] == LowerPtr);
	}

	// Play reaches everybody, which is the empty audience.
	Sound->Play();
	TestTrue(TEXT("Play empties the audience"), Sound->DebugGetPlayAudience().IsEmpty());

	UTEST_TRUE(TEXT("Removing the entity from the scene succeeds"), Child->RemoveFromParentNative());
	return true;
}

#undef UE_TEST_NAME_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS
