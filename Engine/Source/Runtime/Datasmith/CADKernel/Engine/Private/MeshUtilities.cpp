// Copyright Epic Games, Inc. All Rights Reserved. 

#include "MeshUtilities.h"

#include "CADKernelEngineLog.h"

#include "MeshDescriptionBuilder.h"
#include "StaticMeshOperations.h"

namespace UE::CADKernel::MeshUtilities
{
	bool FMeshOperations::OrientMesh(FMeshDescription& MeshDescription)
	{
		// #cad_import: TODO - Refactor MeshOperator::OrientMesh
		return true;
	}

	void FMeshOperations::ResolveTJunctions(FMeshDescription& MeshDescription, double Tolerance)
	{
		// #cad_import: TODO - Refactor MeshOperator::ResolveTJunctions
	}

	void FMeshOperations::RecomputeNullNormal(FMeshDescription& MeshDescriptione)
	{
		// #cad_import: TODO Refactor MeshOperator::RecomputeNullNormal
	}
}