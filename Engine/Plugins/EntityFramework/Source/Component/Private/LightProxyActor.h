// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GameFramework/Actor.h"
#include "IForwardsSelectionToTypedElement.h"
#include "LightEntityComponent.h"
#include "Templates/SubclassOf.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtr.h"

#include "LightProxyActor.generated.h"

class ULightComponent;

namespace verse
{
class entity;
}

/**
 * Transient actor carrying the ULightComponent that presents a SceneGraph light on the proxy actor path.
 * Each derived proxy actor swaps in its ULightComponent subclass through SetDefaultSubobjectClass.
 * Temporary: the actor path goes away once Mass lights are selectable in the editor (UE-396925).
 * That needs an editor-only sprite primitive per light entity carrying the entity hit proxy, HTypeElementHandleHitProxy from FMassTypeElementFragment as on the mesh path.
 * It also needs a replacement for the ULightComponent visualizers.
 */
UCLASS(MinimalAPI, Transient)
class ALightProxyActor : public AActor
	, public IForwardsSelectionToTypedElement
{
	GENERATED_BODY()

public:
	ALightProxyActor(const FObjectInitializer& ObjectInitializer);

	/** The proxy actor class presenting the given light type. */
	static TSubclassOf<ALightProxyActor> GetProxyActorClass(ESceneGraphLightType LightType);

	ULightComponent* GetLightComponent() const;

#if WITH_EDITOR
	virtual bool IsSelectedInEditor() const override;

	// IForwardsSelectionToTypedElement
	virtual FTypedElementHandle GetSelectionElement(
		FTypedElementListConstPtr InCurrentSelection,
		const ETypedElementSelectionMethod InSelectionMethod) const override;

	/** Entity the editor selects when this proxy is clicked. */
	void SetSelectionEntity(verse::entity* InEntity);

	/** Render the light component as selected, independently of the actor's own selection state. */
	void SetRenderSelected(bool bInRenderSelected);
#endif // WITH_EDITOR

protected:
	static const FName LightComponentName;

private:
	UPROPERTY(Category = LightActor, VisibleAnywhere, BlueprintReadOnly, meta = (AllowPrivateAccess = "true"))
	TObjectPtr<ULightComponent> LightComponent;

#if WITH_EDITORONLY_DATA
	TWeakObjectPtr<verse::entity> SelectionEntity;
	bool bRenderSelected = false;
#endif // WITH_EDITORONLY_DATA
};

/** Point light proxy, shared by the sphere and capsule light types. */
UCLASS(MinimalAPI, Transient)
class APointLightProxyActor : public ALightProxyActor
{
	GENERATED_BODY()

public:
	APointLightProxyActor(const FObjectInitializer& ObjectInitializer);
};

UCLASS(MinimalAPI, Transient)
class ASpotLightProxyActor : public ALightProxyActor
{
	GENERATED_BODY()

public:
	ASpotLightProxyActor(const FObjectInitializer& ObjectInitializer);
};

UCLASS(MinimalAPI, Transient)
class ARectLightProxyActor : public ALightProxyActor
{
	GENERATED_BODY()

public:
	ARectLightProxyActor(const FObjectInitializer& ObjectInitializer);
};

UCLASS(MinimalAPI, Transient)
class ADirectionalLightProxyActor : public ALightProxyActor
{
	GENERATED_BODY()

public:
	ADirectionalLightProxyActor(const FObjectInitializer& ObjectInitializer);
};
