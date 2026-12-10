// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Concepts/PointerConvertibleTo.h"
#include "GameFramework/PlayerController.h"
#include "GameFrameworkComponent.h"
#include "ControllerComponent.generated.h"

#define UE_API MODULARGAMEPLAY_API

/**
 * ControllerComponent is an actor component made for AController and receives controller events.
 */
UCLASS(MinimalAPI)
class UControllerComponent : public UGameFrameworkComponent
{
	GENERATED_BODY()

public:
	
	UE_API UControllerComponent(const FObjectInitializer& ObjectInitializer);

	/** Gets the controller that owns the component, this will always be valid during gameplay but can return null in the editor */
	template <class T>
	T* GetController() const
	{
		static_assert(UE::CPointerConvertibleTo<T, AController>, "'T' template parameter to GetController must be derived from AController");
		return Cast<T>(GetOwner());
	}

	template <class T>
	T* GetControllerChecked() const
	{
		static_assert(UE::CPointerConvertibleTo<T, AController>, "'T' template parameter to GetControllerChecked must be derived from AController");
		return CastChecked<T>(GetOwner());
	}

	//////////////////////////////////////////////////////////////////////////////
	// Controller accessors
	// Usable for any type of AController owner, only valid if called during gameplay
	//////////////////////////////////////////////////////////////////////////////

	/** Returns the pawn that is currently possessed by the owning controller, will often return null */
	template <class T>
	T* GetPawn() const
	{
		static_assert(UE::CPointerConvertibleTo<T, APawn>, "'T' template parameter to GetPawn must be derived from APawn");
		AController* Controller = GetController<AController>();
		return Controller ? Controller->GetPawn<T>() : nullptr;
	}

	/** Returns the pawn that is currently possessed by the owning controller */
	template <class T>
	T* GetPawnChecked() const
	{
		static_assert(UE::CPointerConvertibleTo<T, APawn>, "'T' template parameter to GetPawnChecked must be derived from APawn");
		T* Pawn = GetControllerChecked<AController>()->GetPawn<T>();
		check(Pawn);
		return Pawn;
	}

	/** Returns the actor that is serving as the current view target for the owning controller */
	template <class T>
	T* GetViewTarget() const
	{
		static_assert(UE::CPointerConvertibleTo<T, AActor>, "'T' template parameter to GetViewTarget must be derived from AActor");
		AController* Controller = GetController<AController>();
		return Cast<T>(Controller ? Controller->GetViewTarget() : nullptr);
	}

	/** Returns the actor that is serving as the current view target for the owning controller */
	template <class T>
	T* GetViewTargetChecked() const
	{
		static_assert(UE::CPointerConvertibleTo<T, AActor>, "'T' template parameter to GetViewTargetChecked must be derived from AActor");
		return CastChecked<T>(GetControllerChecked<AController>()->GetViewTarget());
	}

	/** If this controller is possessing a pawn return the pawn, if not return the view target */
	template <class T>
	T* GetPawnOrViewTarget() const
	{
		if (T* Pawn = GetPawn<T>())
		{
			return Pawn;
		}
		else
		{
			return GetViewTarget<T>();
		}
	}

	/** Returns the player state attached to this controller if there is one */
	template <class T>
	T* GetPlayerState() const
	{
		static_assert(UE::CPointerConvertibleTo<T, APlayerState>, "'T' template parameter to GetPlayerState must be derived from APlayerState");
		AController* Controller = GetController<AController>();
		return Controller ? Controller->GetPlayerState<T>() : nullptr;
	}

	/** Returns the player state attached to this controller */
	template <class T>
	T* GetPlayerStateChecked() const
	{
		static_assert(UE::CPointerConvertibleTo<T, APlayerState>, "'T' template parameter to GetPlayerStateChecked must be derived from APlayerState");
		T* PlayerState = GetControllerChecked<AController>()->GetPlayerState<T>();
		check(PlayerState);
		return PlayerState;
	}

	/** Returns true if the owning controller is considered to be local */
	UE_API bool IsLocalController() const;

	/** Returns the point of view for either a player or controlled pawn */
	UE_API void GetPlayerViewPoint(FVector& Location, FRotator& Rotation) const;

	//////////////////////////////////////////////////////////////////////////////
	// PlayerController accessors
	// Only returns correct values for APlayerController owners
	//////////////////////////////////////////////////////////////////////////////

	template <class T>
	T* GetPlayer() const
	{
		static_assert(UE::CPointerConvertibleTo<T, UPlayer>, "'T' template parameter to GetPlayer must be derived from UPlayer");
		APlayerController* PC = Cast<APlayerController>(GetOwner());
		return PC ? Cast<T>(PC->Player) : nullptr;
	}

public:

	//////////////////////////////////////////////////////////////////////////////
	// PlayerController events
	// These only happen if the controller is a PlayerController
	//////////////////////////////////////////////////////////////////////////////

	/** Called after the PlayerController's viewport/net connection is associated with this player controller. */
	virtual void ReceivedPlayer() {}

	/** PlayerTick is only called if the PlayerController has a PlayerInput object. Therefore, it will only be called for locally controlled PlayerControllers. */
	virtual void PlayerTick(float DeltaTime) {}

#if WITH_EDITOR
	virtual TSubclassOf<AActor> GetExpectedOwnerClass() const override
	{
		return AController::StaticClass();
	}
#endif
};

#undef UE_API
