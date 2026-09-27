// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "Dom/JsonValue.h"

class AActor;
class UActorComponent;
class UBlueprint;
class UClass;
class UObject;
struct FSubobjectDataHandle;

namespace UE::EditorToolset
{
	/**
	 * Returns whether a write to Object is allowed. Object may be an actor, or an actor component
	 * (in which case its owning actor is checked).
	 *
	 * Raises if Object (or its owning actor) sits inside a level instance that is not currently
	 * being edited.
	 */
	bool RequireEditable(UObject* Object);

	/**
	 * Updates the position, rotation, and/or scale of an actor.
	 *
	 * Raises if Actor is a blueprint actor with no root component.
	 */
	void SetActorTransform(AActor* Actor, const FTransform& Xform, bool bWorldSpace);

	/**
	 * Returns a human-readable text diff between two actors' canonical state.
	 *
	 * Raises if OldActor or NewActor is null.
	 */
	FString DiffActors(AActor* OldActor, AActor* NewActor);

	/**
	 * Returns a JSON-safe canonical form of an actor (or a Blueprint's CDO), for diffing. Actor
	 * must not be null.
	 */
	TSharedRef<FJsonObject> CanonicalActorStateJson(AActor* Actor);

	/**
	 * Adds a component of ComponentType named Name to Owner, which may be an actor instance, a
	 * Blueprint, or a SceneComponent (to attach as a child of that component).
	 *
	 * Raises if Owner is null, ComponentType is not an ActorComponent subclass, or the underlying
	 * subobject creation fails.
	 */
	UActorComponent* AddComponent(UObject* Owner, UClass* ComponentType, const FString& Name);

	/**
	 * Adds a new component subobject as a child of BaseHandle, renames it to Name, and returns the
	 * new component.
	 *
	 * Raises and returns nullptr if the SubobjectDataSubsystem reports a failure (e.g. Blueprint
	 * has no SimpleConstructionScript).
	 */
	UActorComponent* AddComponentSubobject(
		const FSubobjectDataHandle& BaseHandle, UClass* ComponentType, const FString& Name, UBlueprint* Blueprint);
}
