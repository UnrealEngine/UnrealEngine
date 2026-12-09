// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Bridges/SoundComponentBridge.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Components/AudioComponent.h"
#include "Entity.h"
#include "Misc/AutomationTest.h"
#include "Sound/SoundBase.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSoundComponentBridgePlaybackTest, "SceneGraph.ActorEntity.BridgedSound.Playback", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSoundComponentBridgePlaybackTest::RunTest(const FString& Parameters)
{
	using UE::SceneGraphPlayback::EPlaybackDecision;

	verse::entity* Entity = NewObject<verse::entity>();
	verse::sound_component* Sound = nullptr;
	{
		FScopedAllowAbstractClassAllocation AllowAbstract;
		Sound = Entity->GetOrCreateComponentByType<verse::sound_component>();
	}
	UAudioComponent* Audio = NewObject<UAudioComponent>();
	USoundBase* Asset = LoadObject<USoundBase>(nullptr, TEXT("/Engine/EngineSounds/1kSineTonePing.1kSineTonePing"));
	if (!TestNotNull(TEXT("the audio asset"), Asset) || !TestNotNull(TEXT("the entity sound"), Sound) || Asset == nullptr || Sound == nullptr)
	{
		return false;
	}
	Audio->SetSound(Asset);
	TSharedRef<FSoundComponentBridge> Bridge = MakeShared<FSoundComponentBridge>();
	Bridge->Initialize(Audio, Entity);
	Bridge->Bind();

	Sound->OnDecision().Broadcast(EPlaybackDecision::Start);
	TestTrue(TEXT("the actor's audio component plays"), Audio->IsPlaying());
	Sound->OnDecision().Broadcast(EPlaybackDecision::Fade);
	TestTrue(TEXT("the actor's active sound is fading out"), Audio->GetPlayState() == EAudioComponentPlayState::FadingOut);
	Sound->OnDecision().Broadcast(EPlaybackDecision::Start);
	TestTrue(TEXT("a new start cancels the fade"), Audio->GetPlayState() == EAudioComponentPlayState::Playing);
	Sound->OnDecision().Broadcast(EPlaybackDecision::Stop);
	TestFalse(TEXT("the actor's audio component stops"), Audio->IsPlaying());

	Bridge->UnBind();
	Sound->OnDecision().Broadcast(EPlaybackDecision::Start);
	TestFalse(TEXT("an unbound bridge does not restart audio"), Audio->IsPlaying());
	Audio->Stop();
	return true;
}
#endif
