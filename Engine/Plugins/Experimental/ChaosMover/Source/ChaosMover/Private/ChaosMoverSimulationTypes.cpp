// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosMover/ChaosMoverSimulationTypes.h"

void FChaosMoverSimulationDefaultInputs::Reset()
{
	CollisionResponseParams = FCollisionResponseParams();
	CollisionQueryParams = FCollisionQueryParams();
	UpDir = FVector::UpVector;
	Gravity = -980.7 * UpDir;
	PhysicsObjectGravity = 0.0f;
	PhysicsObject = nullptr;
	OwningActor = nullptr;
	CollisionChannel = ECC_Pawn;
}