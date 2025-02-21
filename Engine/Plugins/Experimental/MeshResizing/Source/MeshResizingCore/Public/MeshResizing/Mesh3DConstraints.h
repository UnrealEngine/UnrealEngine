// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 
#include "UObject/NameTypes.h"
#include "Chaos/PBDFlatWeightMap.h"
#include "Containers/Array.h"

namespace UE::Geometry
{
	class FDynamicMesh3;
}
namespace UE::MeshResizing
{
	class FShearConstraint
	{
	public:
		MESHRESIZINGCORE_API FShearConstraint(float ShearConstraintStrength, const TArray<float>& ShearConstraintWeights, const int32 NumParticles);
		MESHRESIZINGCORE_API void Apply(UE::Geometry::FDynamicMesh3& ResizedMesh, const UE::Geometry::FDynamicMesh3& InitialResizedMesh, const UE::Geometry::FDynamicMesh3& BaseMesh) const;

	private:
		int32 NumParticles;
		Chaos::Softs::FPBDFlatWeightMapView ShearWeightMap;
	};
}

