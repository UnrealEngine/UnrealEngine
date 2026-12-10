// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Core/Chrono.h"
#include "Core/Types.h"

namespace UE::CADKernel
{
class FModelMesh;
class FTopologicalShapeEntity;

class FMesher
{
protected:

	double GeometricTolerance;
	bool bThinZoneMeshing = false;

	FModelMesh& MeshModel;

public:

	CADKERNEL_API FMesher(FModelMesh& InMeshModel, double GeometricTolerance, bool bActivateThinZoneMeshing);

	CADKERNEL_API void MeshEntities(TArray<FTopologicalShapeEntity*>& InEntities);

	void MeshEntity(FTopologicalShapeEntity& InEntity)
	{
		TArray<FTopologicalShapeEntity*> Entities;
		Entities.Add(&InEntity);
		MeshEntities(Entities);
	}
};

} // namespace UE::CADKernel

