// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Concepts/PointerConvertibleTo.h"
#include "GameFrameworkComponent.h"
#include "GameFramework/Pawn.h"
#include "PawnComponent.generated.h"

#define UE_API MODULARGAMEPLAY_API

class APlayerState;

/**
 * PawnComponent is an actor component made for APawn and receives pawn events.
 */
UCLASS(MinimalAPI)
class UPawnComponent : public UGameFrameworkComponent
{
	GENERATED_BODY()

public:
	
	UE_API UPawnComponent(const FObjectInitializer& ObjectInitializer);

	/** Gets the pawn that owns the component, this will always be valid during gameplay but can return null in the editor */
	template <class T>
	T* GetPawn() const
	{
		static_assert(UE::CPointerConvertibleTo<T, APawn>, "'T' template parameter to GetPawn must be derived from APawn");
		return Cast<T>(GetOwner());
	}

	template <class T>
	T* GetPawnChecked() const
	{
		static_assert(UE::CPointerConvertibleTo<T, APawn>, "'T' template parameter to GetPawnChecked must be derived from APawn");
		return CastChecked<T>(GetOwner());
	}

	//////////////////////////////////////////////////////////////////////////////
	// Pawn accessors, only valid if called during gameplay
	//////////////////////////////////////////////////////////////////////////////

	/** Gets the player state that owns the component, this can return null on clients for player pawns that are still being replicated */
	template <class T>
	T* GetPlayerState() const
	{
		static_assert(UE::CPointerConvertibleTo<T, APlayerState>, "'T' template parameter to GetPlayerState must be derived from APlayerState");
		APawn* Pawn = GetPawn<APawn>();
		return Pawn ? Pawn->GetPlayerState<T>() : nullptr;
	}

	/** Gets the player state that owns the component, this can assert on clients for player pawns that are still being replicated */
	template <class T>
	T* GetPlayerStateChecked() const
	{
		static_assert(UE::CPointerConvertibleTo<T, APlayerState>, "'T' template parameter to GetPlayerStateChecked must be derived from APlayerState");
		T* PlayerState = GetPawnChecked<APawn>()->GetPlayerState<T>();
		check(PlayerState);
		return PlayerState;
	}

	/** Gets the controller that owns the component, this will usually be null on clients */
	template <class T>
	T* GetController() const
	{
		static_assert(UE::CPointerConvertibleTo<T, AController>, "'T' template parameter to GetController must be derived from AController");
		APawn* Pawn = GetPawn<APawn>();
		return Pawn ? Pawn->GetController<T>() : nullptr;
	}

	/** Gets the controller that owns the component, this will usually assert on clients */
	template <class T>
	T* GetControllerChecked() const
	{
		static_assert(UE::CPointerConvertibleTo<T, AController>, "'T' template parameter to GetControllerChecked must be derived from AController");
		T* Controller = GetPawnChecked<APawn>()->GetController<T>();
		check(Controller);
		return Controller;
	}

#if WITH_EDITOR
	virtual TSubclassOf<AActor> GetExpectedOwnerClass() const override
	{
		return APawn::StaticClass();
	}
#endif
};

#undef UE_API
