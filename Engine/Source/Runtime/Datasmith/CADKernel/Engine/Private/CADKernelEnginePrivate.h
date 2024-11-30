// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

#include "MeshUtilities.h"

namespace UE::Geometry
{
	class FDynamicMesh3;
}

namespace UE::CADKernel
{
	class FModel;
	class FFaceMesh;
	class FModelMesh;
	class FTopologicalFace;

	struct FTessellationContext;

	namespace MeshUtilities
	{
		class FMeshWrapperAbstract;
	}

	namespace Private
	{
		bool Tessellate(const TArray<uint8>& RawData, const UE::CADKernel::FTessellationContext& Context, UE::CADKernel::MeshUtilities::FMeshWrapperAbstract& MeshWrapper);
		bool TessellateWithCADKernel(const TArray<uint8>& RawData, const UE::CADKernel::FTessellationContext& Context, UE::Geometry::FDynamicMesh3& Mesh);
		bool TessellateWithCADKernel(const TArray<uint8>& RawData, const UE::CADKernel::FTessellationContext& Context, FMeshDescription& Mesh);

		// For future use
		bool GetFaceTrimmingCurves(const UE::CADKernel::FModel& Model, const UE::CADKernel::FTopologicalFace& Face, TArray<TArray<TArray<FVector>>>& CurvesOut);
		bool GetFaceTrimming2DPolylines(const UE::CADKernel::FModel& Model, const UE::CADKernel::FTopologicalFace& Face, TArray<TArray<FVector2d>>& PolylinesOut);
		bool GetFaceTrimming3DPolylines(const UE::CADKernel::FModel& Model, const UE::CADKernel::FTopologicalFace& Face, TArray<TArray<FVector>>& PolylinesOut);
	}
}

