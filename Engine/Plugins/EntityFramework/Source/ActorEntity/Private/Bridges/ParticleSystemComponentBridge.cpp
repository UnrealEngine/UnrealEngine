// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ParticleSystemComponentBridge.h"
#include "Assets/AssetTypes.h"
#include "Entity.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "FXSystemComponent.h"
#include "ParticleSystemEntityComponent.h"

void FParticleSystemComponentBridge::Initialize(TNotNull<UObject*> InObject, TNotNull<verse::entity*> InEntity)
{
	FActorEntityBridge::Initialize(InObject, InEntity);

	FXSystemComponent = Cast<UFXSystemComponent>(InObject);
	EntityParticleSystemComponent = InEntity->GetComponentByType<verse::particle_system_component>();

	if (!EntityParticleSystemComponent.IsValid())
	{
		EntityParticleSystemComponent = NewObject<verse::particle_system_component>(InEntity, NAME_None, RF_Transactional);
		EntityParticleSystemComponent->SetWantsImplementation(false);

		InEntity->AddComponents(TArray<TNonNullPtr<verse::component>>({EntityParticleSystemComponent.Get()}));
	}
}

void FParticleSystemComponentBridge::Bind()
{
	FActorEntityBridge::Bind();

	if (ensure(EntityParticleSystemComponent.IsValid() && FXSystemComponent.IsValid()))
	{
		EntityParticleSystemComponent->OnIsEnabledChanged().AddSP(this, &FParticleSystemComponentBridge::OnEntityComponentEnabledChanged);
	}
}

void FParticleSystemComponentBridge::UnBind()
{
	FActorEntityBridge::UnBind();

	if (EntityParticleSystemComponent.IsValid())
	{
		EntityParticleSystemComponent->OnIsEnabledChanged().RemoveAll(this);
	}
}

void FParticleSystemComponentBridge::OnEntityComponentEnabledChanged(bool bIsEnabled)
{
	if (FXSystemComponent.IsValid())
	{
		if (bIsEnabled)
		{
			FXSystemComponent->ActivateSystem();
		}
		else
		{
			FXSystemComponent->DeactivateImmediate();
		}
	}
}
