// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigidTestUtils.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "PhysicalMaterials/PhysicalMaterial.h"

namespace UE::Physics
{
	FRigidShapeInstanceSetup MakeBoxShape(const FVector3f& InSize, const FVector3f& InCenter, UPhysicalMaterial* InMaterial)
	{
		FBoxGeometry BoxGeom(InSize);
		FRigidShapeInstanceSetup Setup(BoxGeom);
		Setup.LocalTransform = FTransform3f(InCenter);
		// TODO: Material
		return Setup;
	}

	FVector3f MakeSolidBoxInertia(float InMass, const FVector3f& InSize)
	{
		FVector3f SizeSq = InSize * InSize;
		return (InMass / 12.0f) * FVector3f(
			SizeSq.Y + SizeSq.Z,
			SizeSq.X + SizeSq.Z,
			SizeSq.X + SizeSq.Y);
	}
} // namespace UE::Physics

#endif // UE_RIGIDPHYSICS_API_ENABLED
