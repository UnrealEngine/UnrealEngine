// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/SceneComponent.h"
#include "GameFramework/Actor.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"

#include "UnrealEdCopyPasteTestActor.generated.h"

/** Minimal concrete UObject used as an instance sub-object target in copy/paste tests. */
UCLASS()
class UUnrealEdCopyPasteTestSubobject : public UObject
{
	GENERATED_BODY()

public:
	/** Nested instance sub-object outer'd to this sub-object (not to the owning actor). */
	UPROPERTY(Instanced)
	TObjectPtr<UUnrealEdCopyPasteTestSubobject> NestedSubobject;
};

/**
 * Test-only actor used by the cross-actor sub-object copy/paste test.
 * Owns a default USceneComponent sub-object that peer actors can reference, plus an
 * EditAnywhere reference pointer so paired instances can be wired into a symmetric
 * cross-actor reference graph.
 */
UCLASS(NotPlaceable, HideDropdown, Transient)
class AUnrealEdCopyPasteTestActor : public AActor
{
	GENERATED_BODY()

public:
	AUnrealEdCopyPasteTestActor();

	/** Default sub-object (the actor's RootComponent) that the peer actor references across a paste. */
	UPROPERTY(VisibleAnywhere, Category = "Test")
	TObjectPtr<USceneComponent> TestComponent;

	/** Cross-actor reference to the peer's TestComponent. */
	UPROPERTY(EditAnywhere, Category = "Test")
	TObjectPtr<USceneComponent> ExternalRef;

	/** Instance sub-object created at runtime (not in the constructor); the peer actor references this across a paste. */
	UPROPERTY(Instanced)
	TObjectPtr<UUnrealEdCopyPasteTestSubobject> InstanceSubobject;

	/** Cross-actor reference to the peer's InstanceSubobject. */
	UPROPERTY(EditAnywhere, Category = "Test")
	TObjectPtr<UUnrealEdCopyPasteTestSubobject> ExternalInstanceRef;

	/** Cross-actor reference to the peer's nested sub-object (InstanceSubobject->NestedSubobject). */
	UPROPERTY(EditAnywhere, Category = "Test")
	TObjectPtr<UUnrealEdCopyPasteTestSubobject> ExternalNestedRef;

	/** Tag used by the test to identify the pasted copy of this actor after import. */
	UPROPERTY(EditAnywhere, Category = "Test")
	FName TestTag;
};
