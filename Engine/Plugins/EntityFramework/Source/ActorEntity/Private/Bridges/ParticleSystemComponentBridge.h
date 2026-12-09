// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ActorEntityBridge.h"
#include "ParticleSystemEntityComponent.h"

namespace verse
{
	class entity;
	class particle_system;
}

class UFXSystemComponent;

class FParticleSystemComponentBridge : public TActorEntityBridge<verse::particle_system_component>
{

public:
	virtual void Initialize(TNotNull<UObject*> InObject, TNotNull<verse::entity*> InEntity) override;
	virtual void Bind() override;
	virtual void UnBind() override;

private:
	void OnEntityComponentEnabledChanged(bool bIsEnabled);

	TWeakObjectPtr<UFXSystemComponent> FXSystemComponent;
	TWeakObjectPtr<verse::particle_system_component> EntityParticleSystemComponent;
};
