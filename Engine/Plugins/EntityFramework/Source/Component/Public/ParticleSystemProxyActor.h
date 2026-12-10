// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GameFramework/Actor.h"
#include "IForwardsSelectionToTypedElement.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "ParticleSystemProxyActor.generated.h"

#define UE_API COMPONENT_API

class UNiagaraComponent;

namespace verse
{
class entity;
}

/** Proxy actor class for particle_system_entity_component. */
UCLASS(MinimalAPI, Transient)
class AParticleSystemProxyActor : public AActor
	, public IForwardsSelectionToTypedElement
{
	GENERATED_BODY()

public:
	UE_API AParticleSystemProxyActor(const FObjectInitializer& ObjectInitializer);

#if WITH_EDITOR
	virtual bool IsSelectedInEditor() const override;

	// IForwardsSelectionToTypedElement
	UE_API virtual FTypedElementHandle GetSelectionElement(
		FTypedElementListConstPtr InCurrentSelection,
		const ETypedElementSelectionMethod InSelectionMethod) const override;
#endif // WITH_EDITOR

	/** Name of the NiagaraComponent.  Use this name if you want to use a different class (with ObjectInitializer.SetDefaultSubobjectClass). */
	static UE_API FName ParticleSystemComponentName;

	UNiagaraComponent* GetNiagaraComponent() { return NiagaraComponent;  }

private:
	UPROPERTY()
	TObjectPtr<class UNiagaraComponent> NiagaraComponent = nullptr;

#if WITH_EDITORONLY_DATA
public:
	TWeakObjectPtr<verse::entity> SelectionEntity;
	bool bRenderSelected = false;
#endif // WITH_EDITORONLY_DATA
};

#undef UE_API
