// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SoundProxyActor.h"

#include "AudioDevice.h"
#include "Components/AudioComponent.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityTypedElementSupport.h"
#include "Sound/SoundBase.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SoundProxyActor)

ASoundProxyActor::ASoundProxyActor()
{
	bReplicates = false;
}

UAudioComponent* ASoundProxyActor::CreateAudioComponent(USoundBase* Sound)
{
	if (!Sound || HasAnyFlags(RF_BeginDestroyed | RF_ClassDefaultObject) || IsUnreachable())
	{
		return nullptr;
	}

	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}

	// The actor form of FCreateComponentParams is what makes this proxy the component's owner, which is the whole point of the actor.
	const FAudioDevice::FCreateComponentParams Params(World, this);
	UAudioComponent* NewComponent = FAudioDevice::CreateComponent(Sound, Params);
	RootComponent = AudioComponent = NewComponent;
	return NewComponent;
}

UAudioComponent* ASoundProxyActor::GetAudioComponent() const
{
	return AudioComponent;
}

void ASoundProxyActor::UpdateTransform(const FTransform& InTransform)
{
	if (AudioComponent && AudioComponent->IsPlaying())
	{
		SetActorTransform(InTransform);
	}
}

#if WITH_EDITOR

bool ASoundProxyActor::IsSelectedInEditor() const
{
	return bRenderSelected;
}

FTypedElementHandle ASoundProxyActor::GetSelectionElement(FTypedElementListConstPtr InCurrentSelection, const ETypedElementSelectionMethod InSelectionMethod) const
{
	return UE::EntityTypedElementSupport::GetEntitySelectionElement(SelectionEntity.Get());
}

void ASoundProxyActor::SetSelectionEntity(verse::entity* InEntity)
{
	SelectionEntity = InEntity;
}

void ASoundProxyActor::SetRenderSelected(const bool bInRenderSelected)
{
	bRenderSelected = bInRenderSelected;
	PushSelectionToProxies();
	MarkComponentsRenderStateDirty();
}

#endif // WITH_EDITOR
