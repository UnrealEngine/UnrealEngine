// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Concepts/PointerConvertibleTo.h"
#include "GameFrameworkComponent.h"
#include "GameFramework/PlayerState.h"
#include "PlayerStateComponent.generated.h"

#define UE_API MODULARGAMEPLAY_API

class APlayerState;

/**
 * PlayerStateComponent is an actor component made for APlayerState and receives PlayerState events.
 */
UCLASS(MinimalAPI)
class UPlayerStateComponent : public UGameFrameworkComponent
{
	GENERATED_BODY()

public:
	
	UE_API UPlayerStateComponent(const FObjectInitializer& ObjectInitializer);

	/** Gets the player state that owns the component, this will always be valid during gameplay but can return null in the editor */
	template <class T>
	T* GetPlayerState() const
	{
		static_assert(UE::CPointerConvertibleTo<T, APlayerState>, "'T' template parameter to GetPlayerState must be derived from APlayerState");
		return Cast<T>(GetOwner());
	}

	template <class T>
	T* GetPlayerStateChecked() const
	{
		static_assert(UE::CPointerConvertibleTo<T, APlayerState>, "'T' template parameter to GetPlayerStateChecked must be derived from APlayerState");
		return CastChecked<T>(GetOwner());
	}

	//////////////////////////////////////////////////////////////////////////////
	// PlayerState accessors, only valid if called during gameplay
	//////////////////////////////////////////////////////////////////////////////

	/** Gets the pawn that owns the component, this will return null if the pawn does not exist or is still replicating */
	template <class T>
	T* GetPawn() const
	{
		static_assert(UE::CPointerConvertibleTo<T, APawn>, "'T' template parameter to GetPawn must be derived from APawn");
		APlayerState* PlayerState = GetPlayerState<APlayerState>();
		return PlayerState ? PlayerState->GetPawn<T>() : nullptr;
	}

	/** Gets the pawn that owns the component, this will assert if the pawn does not exist or is still replicating */
	template <class T>
	T* GetPawnChecked() const
	{
		static_assert(UE::CPointerConvertibleTo<T, APawn>, "'T' template parameter to GetPawnChecked must be derived from APawn");
		T* Pawn = GetPlayerStateChecked<APlayerState>()->GetPawn<T>();
		check(Pawn);
		return Pawn;
	}

public:

	//////////////////////////////////////////////////////////////////////////////
	// PlayerState events
	//////////////////////////////////////////////////////////////////////////////

	/** Reset properties to default state */
	virtual void Reset() {}

	/** Copy properties which need to be saved in inactive PlayerState */
	virtual void CopyProperties(UPlayerStateComponent* TargetPlayerStateComponent) {}

#if WITH_EDITOR
	virtual TSubclassOf<AActor> GetExpectedOwnerClass() const override
	{
		return APlayerState::StaticClass();
	}
#endif
};

#undef UE_API
