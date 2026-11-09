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
 * What the passes do reach without a device is the playback state they attach and the pending tag they consume, which is what the assertions below cover.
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

#undef UE_TEST_NAME_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS
