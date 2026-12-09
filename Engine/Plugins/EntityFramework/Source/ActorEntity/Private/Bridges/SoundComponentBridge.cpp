// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SoundComponentBridge.h"
#include "Assets/AssetTypes.h"
#include "Components/AudioComponent.h"
#include "Entity.h"
#include "SoundComponent.h"
#include "Sound/SoundBase.h"

void FSoundComponentBridge::Initialize(TNotNull<UObject*> InObject, TNotNull<verse::entity*> InEntity)
{
	FActorEntityBridge::Initialize(InObject, InEntity);

	AudioComponent = Cast<UAudioComponent>(InObject);
	EntitySoundComponent = InEntity->GetComponentByType<verse::sound_component>();

	if (!EntitySoundComponent.IsValid())
	{
		EntitySoundComponent = NewObject<verse::sound_component>(InEntity, NAME_None, RF_Transactional);
		EntitySoundComponent->SetWantsImplementation(false);

		InEntity->AddComponents(TArray<TNonNullPtr<verse::component>>({EntitySoundComponent.Get()}));
	}
}

void FSoundComponentBridge::Bind()
{
	FActorEntityBridge::Bind();

	if (ensure(EntitySoundComponent.IsValid() && AudioComponent.IsValid()))
	{
		EntitySoundComponent->OnDecision().AddSP(this, &FSoundComponentBridge::OnEntityComponentDecision);
		EntitySoundComponent->OnSoundChanged().AddSP(this, &FSoundComponentBridge::OnEntityComponentSoundChanged);
		EntitySoundComponent->OnTrigger().AddSP(this, &FSoundComponentBridge::OnEntityComponentSoundTriggerReceived);
	}
}

void FSoundComponentBridge::UnBind()
{
	FActorEntityBridge::UnBind();

	if (EntitySoundComponent.IsValid())
	{
		EntitySoundComponent->OnDecision().RemoveAll(this);
		EntitySoundComponent->OnSoundChanged().RemoveAll(this);
		EntitySoundComponent->OnTrigger().RemoveAll(this);
	}
}

void FSoundComponentBridge::OnEntityComponentDecision(const UE::SceneGraphPlayback::EPlaybackDecision Decision)
{
	using UE::SceneGraphPlayback::EPlaybackDecision;

	if (!AudioComponent.IsValid())
	{
		return;
	}

	switch (Decision)
	{
	case EPlaybackDecision::Start:
		AudioComponent->Play();
		break;
	case EPlaybackDecision::Stop:
		AudioComponent->Stop();
		break;
	case EPlaybackDecision::Fade:
		AudioComponent->FadeOut(UE::SceneGraphPlayback::FadeOutSeconds, 0.0f);
		break;
	case EPlaybackDecision::Silent:
		break;
	}
}

void FSoundComponentBridge::OnEntityComponentSoundChanged(TNonNullPtr<verse::metasound> Sound)
{
	if (AudioComponent.IsValid())
	{
		AudioComponent->SetSound(Sound->Get<USoundBase>());
	}
}

void FSoundComponentBridge::OnEntityComponentSoundTriggerReceived(FName InTriggerName, uint64 InNumTimesToTrigger)
{
	if (AudioComponent.IsValid())
	{
		for (uint64 i = 0; i < InNumTimesToTrigger; ++i)
		{
			AudioComponent->SetTriggerParameter(InTriggerName);
		}
	}
}
