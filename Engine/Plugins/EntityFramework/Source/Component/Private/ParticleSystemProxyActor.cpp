// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ParticleSystemProxyActor.h"

#include "Entity.h"
#include "EntityTypedElementSupport.h"
#include "NiagaraComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ParticleSystemProxyActor)

FName AParticleSystemProxyActor::ParticleSystemComponentName(TEXT("NiagaraComponent"));

AParticleSystemProxyActor::AParticleSystemProxyActor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	NiagaraComponent = CreateDefaultSubobject<UNiagaraComponent>(ParticleSystemComponentName);
	NiagaraComponent->bAutoActivate = false;
	RootComponent = NiagaraComponent;
}

#if WITH_EDITOR

bool AParticleSystemProxyActor::IsSelectedInEditor() const
{
	return bRenderSelected;
}

FTypedElementHandle AParticleSystemProxyActor::GetSelectionElement(FTypedElementListConstPtr InCurrentSelection, const ETypedElementSelectionMethod InSelectionMethod) const
{
	return UE::EntityTypedElementSupport::GetEntitySelectionElement(SelectionEntity.Get());
}

#endif // WITH_EDITOR
