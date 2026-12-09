// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/EntityElementTypes.h"

#include "MassCharacterLocomotionFragments.generated.h"

/** Stances a config can carry a driver for. Sized to the hysteresis array below. */
inline constexpr uint8 MaxCharacterStances = 4;

/**
 * Client side locomotion working state, holding each stance's previous selection for hysteresis. Kept per
 * stance so a driver reads back only its own last selection, whatever order the drivers ran in.
 */
USTRUCT()
struct FMassCharacterLocomotionStateFragment : public FMassFragment
{
	GENERATED_BODY()

	/** Sequence index each stance last selected. INDEX_NONE before that stance's first selection. */
	UPROPERTY(Transient, NotReplicated)
	int32 LastSelectedSequenceIndex[MaxCharacterStances] = { INDEX_NONE, INDEX_NONE, INDEX_NONE, INDEX_NONE };
};

/** Visual yaw offset applied on top of the interpolated transform, published for other systems to read. */
USTRUCT()
struct FMassCharacterFacingFragment : public FMassFragment
{
	GENERATED_BODY()

	/** Degrees of yaw to add to the interpolated rotation. */
	UPROPERTY(Transient, NotReplicated)
	float FacingAngle = 0.0f;
};

/** Server authored locomotion stance. The locomotion trait adds it and the game writes it. */
USTRUCT()
struct FMassCharacterStanceInputFragment : public FMassFragment
{
	GENERATED_BODY()

	/**
	 * Which stance the entity is in. Zero is the default standing stance; a stance driver claims its own
	 * value. Replicated, because the client cannot derive it from velocity or transform.
	 */
	UPROPERTY(Transient)
	uint8 StanceIndex = 0;
};

namespace UE::MassCharacters::Locomotion
{
	/** The default standing stance, driven by the baseline locomotion processor. */
	inline constexpr uint8 StandStanceIndex = 0;

	/** The crouch trait's default stance value, and what the game writes for a crouching pawn. */
	inline constexpr uint8 CrouchStanceIndex = 1;
}
