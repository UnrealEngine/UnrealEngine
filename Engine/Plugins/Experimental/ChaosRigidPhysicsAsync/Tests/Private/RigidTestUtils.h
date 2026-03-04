// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if UE_RIGIDPHYSICS_API_ENABLED

#include "Chaos/ImplicitFwd.h"
#include "Math/Bounds.h"
#include "Math/Transform.h"
#include "RigidPhysics/RigidLog.h"
#include "RigidPhysics/RigidShapeInstance.h"

class UPhysicalMaterial;

namespace Chaos
{
	class FPerShapeData;
}

namespace UE::Physics
{
	// Utility for Unit Tests until the API if more fully implemented
	FRigidShapeInstancePtr MakeBoxShape(const FVector3f& InSize, const FVector3f& InCenter = FVector3f::Zero(), UPhysicalMaterial* InMaterial = nullptr);
	FVector3f MakeSolidBoxInertia(float InMass, const FVector3f& InSize);

}

#endif