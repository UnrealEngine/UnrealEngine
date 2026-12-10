// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "PlayCheckPlacement.generated.h"

#define UE_API PLAYCHECK_API

struct FPlayCheckPlayer;

/** Where PlacePlayer put a player's pawn, read once it had landed and its owning client had taken the position. */
USTRUCT(BlueprintType, MinimalAPI)
struct FPlayCheckPlacedPlayer
{
	GENERATED_BODY()

	/** The player placed, by its PIE window title number. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Placement")
	int32 Player = INDEX_NONE;

	/** The location asked for. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Placement")
	FVector RequestedLocation = FVector::ZeroVector;

	/** Where the pawn stood once it landed: on the authority (the server for a network client), after the engine moved it clear of anything its collision overlapped there and after any fall to the floor. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Placement")
	FVector LandedLocation = FVector::ZeroVector;

	/** How far the engine moved the pawn from RequestedLocation as it placed it, before any fall: clear of what its collision overlapped and, for a character, onto a floor within reach below it. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Placement")
	double FitDistance = 0.0;

	/** How far the pawn moved from where it was placed until it stood still at LandedLocation: a fall to the floor below, or a slide. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Placement")
	double FallDistance = 0.0;

	/** Where the owning client's own copy of the pawn stood when PlacePlayer completed: within a few units of LandedLocation, which it took from the server. LandedLocation itself for a listen host or a standalone player. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Placement")
	FVector ClientLocation = FVector::ZeroVector;

	/** The pawn's rotation on the player's own machine once placed, which for a network client its own copy keeps (no server correction carries a character's facing). */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Placement")
	FRotator PawnRotation = FRotator::ZeroRotator;

	/** The player's control rotation on its own machine once placed, which the view and move input follow. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Placement")
	FRotator ControlRotation = FRotator::ZeroRotator;

	/** The character's movement mode once landed: the game's own mode on land, Walking or NavWalking. Empty for a pawn without character movement. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Placement")
	FString MovementMode;

	/** Whether the pawn's collision stayed on, as it does unless something else turned it off. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Placement")
	bool bCollisionEnabled = false;

	/** Engine frames of the player's world waited for the pawn to land and its owning client to take the position. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Placement")
	int32 FramesWaited = 0;

	/** The world the pawn was placed in: the server's for a network client, the player's own otherwise. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Placement")
	FString AuthorityWorld;

	/** The pawn placed, by object path in that world. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck|Placement")
	FString Pawn;
};

// Placing a player's pawn for a test, as the game's own teleport would rather than as a cheat does: on the authority, so
// the owning client takes the position through movement correction, with collision on and the character walking. A move
// of only the client's own copy is undone by the server, and BugItGo turns collision off; this is neither.
namespace UE::PlayCheck
{
	// The most frames PlacePlayer waits for the pawn to land and its owning client to take the position.
	inline constexpr int32 MaxPlacementFrames = 600;

	// Teleports Player's pawn to Location on the authority (its in-process server for a network client), facing Rotation
	// when set: the pawn turns to its yaw and the player's control rotation to all of it, on the player's own machine. The
	// engine moves the pawn clear of geometry its collision would overlap; a spot where it cannot fit is refused, naming
	// what blocks it. A character is stopped and given the game's own movement mode for the spot (walking on land), then
	// lands on its floor; a pawn without character movement has no floor to find, so it only has to stand still. OnDone
	// runs on the game thread once the pawn has landed and stopped and, for a network client,
	// the client's own copy is where the server's is, with the placement; or with an error: invalid
	// arguments, the dedicated server, a player with no pawn or with drives running on it, a network client whose server is
	// not in this process or whose pawn is not a character, a pawn whose movement trusts the client's position (the server
	// would take the old one back), a blocked spot, a player already being placed, a pawn whose own movement puts it back, a pawn still falling or moving,
	// or a client still elsewhere, after MaxFrames, or the pawn, its controller or its world gone meanwhile.
	UE_API void PlacePlayer(const FPlayCheckPlayer& Player, const FVector& Location, const TOptional<FRotator>& Rotation, int32 MaxFrames,
		TFunction<void(const FPlayCheckPlacedPlayer& Placed, const FString& Error)> OnDone);
}

#undef UE_API
