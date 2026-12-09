// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GameFramework/Actor.h"
#include "IForwardsSelectionToTypedElement.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtr.h"

#include "SoundProxyActor.generated.h"

class UAudioComponent;
class USoundBase;

namespace verse
{
class entity;
}

/**
 * Transient actor owning the UAudioComponent that presents a SceneGraph sound on the proxy actor path.
 * The actor is what gives that component an editor sprite.
 * USceneComponent::CreateSpriteComponent builds one only for a component that has an owner, in a world that is not a game world.
 * The sprite is the only thing a sound has to click in a viewport, and this actor turns the click into a selection of the entity.
 * Temporary: the actor path goes away once the Mass path covers editor selection (UE-396925).
 */
UCLASS(MinimalAPI, Transient)
class ASoundProxyActor : public AActor
	, public IForwardsSelectionToTypedElement
{
	GENERATED_BODY()

public:
	ASoundProxyActor();

	/**
	 * Builds the audio component this proxy presents, as its root component so the actor and the component move together.
	 * Null when the sound resolves to nothing, or when the proxy is already going away.
	 */
	UAudioComponent* CreateAudioComponent(USoundBase* Sound);

	UAudioComponent* GetAudioComponent() const;

	/**
	 * Moves the proxy to the given transform, but only while its sound is audible.
	 * A silent sound has no position anyone can hear, so the move is deferred to the next start.
	 */
	void UpdateTransform(const FTransform& InTransform);

#if WITH_EDITOR
	virtual bool IsSelectedInEditor() const override;

	// IForwardsSelectionToTypedElement
	virtual FTypedElementHandle GetSelectionElement(
		FTypedElementListConstPtr InCurrentSelection,
		const ETypedElementSelectionMethod InSelectionMethod) const override;

	/** Entity the editor selects when this proxy is clicked. */
	void SetSelectionEntity(verse::entity* InEntity);

	/** Render the audio component as selected, independently of the actor's own selection state. */
	void SetRenderSelected(bool bInRenderSelected);
#endif // WITH_EDITOR

private:
	UPROPERTY(Category = AudioActor, VisibleAnywhere, BlueprintReadOnly, meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UAudioComponent> AudioComponent;

#if WITH_EDITORONLY_DATA
	TWeakObjectPtr<verse::entity> SelectionEntity;
	bool bRenderSelected = false;
#endif // WITH_EDITORONLY_DATA
};
