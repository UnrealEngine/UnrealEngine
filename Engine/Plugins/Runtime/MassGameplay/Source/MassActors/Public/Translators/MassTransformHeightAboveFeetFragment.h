// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/EntityElementTypes.h"
#include "MassTransformHeightAboveFeetFragment.generated.h"

/**
 * How far the entity's transform is above the bottom of its actor, for what compares it with heights on the ground, e.g. navigation.
 * UMassAgentCapsuleCollisionSyncTrait adds it when it syncs the capsule's transform. While the capsule alone copies the location to Mass, the
 * transform is at the capsule's center and this is the capsule's half height. With FMassFeetLocationSyncTag, while the entity is the
 * authority, and once the capsule is gone, the transform is at the feet and this is 0. Without this fragment, the transform is at the
 * agent's feet, where Mass movement keeps it.
 */
USTRUCT()
struct FMassTransformHeightAboveFeetFragment : public FMassFragment
{
	GENERATED_BODY()

	float Height = 0.f;
};

/**
 * Another trait than capsule sync syncs the entity's location with its actor, at the actor's feet, e.g. feet, movement or Mover sync. The
 * transform then stays at the feet, and capsule sync only syncs the rotation from the capsule, lifting the capsule above the feet to the actor.
 */
USTRUCT()
struct FMassFeetLocationSyncTag : public FMassTag
{
	GENERATED_BODY()
};
