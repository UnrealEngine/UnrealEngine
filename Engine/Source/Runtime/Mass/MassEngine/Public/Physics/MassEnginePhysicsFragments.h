// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/EngineTypes.h"
#include "Mass/EntityElementTypes.h"

#include "MassEnginePhysicsFragments.generated.h"

class UStaticMesh;

#define UE_API MASSENGINE_API

/**
 * Fragment holding data related to physics collision
 */
USTRUCT()
struct FMassColliderFragment : public FMassConstSharedFragment
{
	GENERATED_BODY()

	FMassColliderFragment() = default;
	UE_API explicit FMassColliderFragment(TNotNull<const UStaticMesh*> Mesh);

	UPROPERTY(Transient, VisibleAnywhere, Category=Debug)
	TEnumAsByte<ECollisionEnabled::Type> CollisionType = ECollisionEnabled::NoCollision;

	UPROPERTY(Transient, VisibleAnywhere, Category=Debug)
	FCollisionResponseContainer CollisionResponse;
};

#undef UE_API