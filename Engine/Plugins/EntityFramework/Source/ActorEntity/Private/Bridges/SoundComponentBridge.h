// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ActorEntityBridge.h"
#include "SoundComponent.h"
#include "UObject/WeakObjectPtrTemplates.h"

namespace verse
{
	class entity;
	class metasound;
}

class UAudioComponent;

class FSoundComponentBridge : public TActorEntityBridge<verse::sound_component>
{

public:
	virtual void Initialize(TNotNull<UObject*> InObject, TNotNull<verse::entity*> InEntity) override;
	virtual void Bind() override;
	virtual void UnBind() override;

private:
	void OnEntityComponentDecision(UE::SceneGraphPlayback::EPlaybackDecision Decision);
	void OnEntityComponentSoundChanged(TNonNullPtr<verse::metasound> Sound);
	void OnEntityComponentSoundTriggerReceived(FName InTriggerName, uint64 InNumTimesToTrigger);

	TWeakObjectPtr<UAudioComponent> AudioComponent;
	TWeakObjectPtr<verse::sound_component> EntitySoundComponent;
};
