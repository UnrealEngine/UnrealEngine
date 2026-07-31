// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GameFramework/Actor.h"
#include "UObject/Object.h"
#include "UObject/SoftObjectPtr.h"
#include "Constrainable.generated.h"

/**
 * FControlRig_Constrainable represents the future transformable handle (the child or the parent of a constraint) as a
 * UObject/Socket wrapper. 
 *
 * It is meant to be edited through a custom detail customization (FConstrainableDetails) rather than the default struct
 * layout.
 */
USTRUCT()
struct FControlRig_Constrainable
{
	GENERATED_BODY()

	UPROPERTY()
	TSoftObjectPtr<AActor> Actor = nullptr;

	UPROPERTY()
	TSoftObjectPtr<UObject> Object = nullptr;

	UPROPERTY()
	FName Socket = NAME_None;

	/** @return The constrained actor, or null when unset. */
	AActor* GetActor() const { return Actor.Get(); }
	/** @return The constrained object, or null when unset. */
	UObject* GetObject() const { return Object.Get(); }

	/** Sets the constrained actor. */
	void SetActor(AActor* InActor) { Actor = InActor; }
	/** Sets the constrained object. */
	void SetObject(UObject* InObject) { Object = InObject; }
	
	/** @return Whether any object is set. */
	bool IsSet() const { return Actor != nullptr || Object != nullptr; }
	
	void Reset()
	{
		Actor = nullptr;
		Object = nullptr;
	}

	friend bool operator==(const FControlRig_Constrainable& Left, const FControlRig_Constrainable& Right)
	{
		return Left.Actor == Right.Actor
			&& Left.Object == Right.Object
			&& Left.Socket == Right.Socket;
	}

	friend bool operator!=(const FControlRig_Constrainable& Left, const FControlRig_Constrainable& Right)
	{
		return !(Left == Right);
	}
};