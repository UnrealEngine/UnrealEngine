// Copyright Epic Games, Inc. All Rights Reserved.

#include "CADKernelEnginePrivate.h"

#include "CADKernelEngine.h"
#include "MeshUtilities.h"

#include "Geo/Curves/CurveUtilities.h"
#include "Mesh/Criteria/Criterion.h"
#include "Mesh/Meshers/Mesher.h"
#include "Mesh/Structure/FaceMesh.h"
#include "Mesh/Structure/ModelMesh.h"
#include "Topo/Model.h"
#include "Topo/TopologicalEdge.h"
#include "Topo/TopologicalFace.h"
#include "Topo/TopologicalFaceUtilities.h"
#include "Topo/TopologicalLoop.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"

#include "Algo/Reverse.h"
#include "MeshDescription.h"

namespace UE::CADKernel::Private
{
	using namespace UE::CADKernel;
	using namespace UE::CADKernel::MeshUtilities;
	using namespace UE::Geometry;

	void CheckPatchIds(FModelMesh& ModelMesh)
	{
		TSet<int32> PatchIds;

		for (FFaceMesh* FaceMesh : ModelMesh.GetFaceMeshes())
		{
			FTopologicalFace& Face = static_cast<FTopologicalFace&>(FaceMesh->GetGeometricEntity());
			PatchIds.Add(Face.GetPatchId());
		}

		printf(">>> Found %d", PatchIds.Num());
	}

	void FillPolygroupLayer(FDynamicMesh3& Mesh, TMap<int32, int32>& OutMapping, const FModelMesh& ModelMesh)
	{
		if (!ensure(Mesh.HasTriangleGroups()))
		{
			return;
		}

		static TSet<int32> LastPatchIdSet;
		TSet<int32> PatchIdSet;
		int32 TriangleCount = 0;

		for (FFaceMesh* FaceMesh : ModelMesh.GetFaceMeshes())
		{
			FTopologicalFace& Face = static_cast<FTopologicalFace&>(FaceMesh->GetGeometricEntity());
			TriangleCount += FaceMesh->TrianglesVerticesIndex.Num() / 3;
		}

		if (LastPatchIdSet.Num() > 0)
		{
			for (int32 PatchId : PatchIdSet)
			{
				ensure(LastPatchIdSet.Contains(PatchId));
			}
		}

		LastPatchIdSet = PatchIdSet;

		const int32 Mesh3TriangleCount = Mesh.TriangleCount();
		ensure(Mesh3TriangleCount == TriangleCount);

		TSet<int32> Missings;
		for (int TriID = 0; TriID < Mesh.TriangleCount(); ++TriID)
		{
			if (!PatchIdSet.Contains(Mesh.GetTriangleGroup(TriID)))
			{
				Missings.Add(Mesh.GetTriangleGroup(TriID));
			}
		}

		ensure(Missings.Num() == 0);

		Mesh.EnableAttributes();
		Mesh.Attributes()->SetNumPolygroupLayers(PatchIdSet.Num());

		TMap<int32, FDynamicMeshPolygroupAttribute*> LayerMapping;
		LayerMapping.Reserve(PatchIdSet.Num());

		int32 Index = -1;
		for (int32 PatchId : PatchIdSet)
		{
			FDynamicMeshPolygroupAttribute* Layer = Mesh.Attributes()->GetPolygroupLayer(++Index);
			Layer->SetName(*FString::Printf(TEXT("Face #%d"), PatchId));

			LayerMapping.Add(PatchId, Layer);
			OutMapping.Add(PatchId, Index);

			for (int TriID = 0; TriID < Mesh.TriangleCount(); ++TriID)
			{
				Layer->SetValue(TriID, -1);
			}
		}

		for (int TriID = 0; TriID < Mesh.TriangleCount(); ++TriID)
		{
			const int32 PatchId = Mesh.GetTriangleGroup(TriID);

			FDynamicMeshPolygroupAttribute** LayerPtr = LayerMapping.Find(PatchId);
			if (ensure(LayerPtr))
			{
				(*LayerPtr)->SetValue(TriID, PatchId);
			}
		}
	}

	void DefineMeshCriteria(FModelMesh& MeshModel, const FCADKernelTessellationSettings& TessellationSettings)
	{
		using namespace UE::CADKernel;

		constexpr bool bInMillimeter = true;

		{
			TSharedPtr<FCriterion> CurvatureCriterion = FCriterion::CreateCriterion(ECriterion::CADCurvature);
			MeshModel.AddCriterion(CurvatureCriterion);

			const double GeometricTolerance = TessellationSettings.GetGeometricTolerance(bInMillimeter);
			TSharedPtr<FCriterion> MinSizeCriterion = FCriterion::CreateCriterion(ECriterion::MinSize, 2. * GeometricTolerance);
			MeshModel.AddCriterion(MinSizeCriterion);
		}

		if (TessellationSettings.GetMaxEdgeLength(bInMillimeter) > SMALL_NUMBER)
		{
			TSharedPtr<FCriterion> MaxSizeCriterion = FCriterion::CreateCriterion(ECriterion::MaxSize, TessellationSettings.GetMaxEdgeLength(bInMillimeter));
			MeshModel.AddCriterion(MaxSizeCriterion);
		}

		if (TessellationSettings.GetChordTolerance(bInMillimeter) > SMALL_NUMBER)
		{
			TSharedPtr<FCriterion> ChordCriterion = FCriterion::CreateCriterion(ECriterion::Sag, TessellationSettings.GetChordTolerance(bInMillimeter));
			MeshModel.AddCriterion(ChordCriterion);
		}

		if (TessellationSettings.NormalTolerance > SMALL_NUMBER)
		{
			TSharedPtr<FCriterion> MaxNormalAngleCriterion = FCriterion::CreateCriterion(ECriterion::Angle, TessellationSettings.NormalTolerance);
			MeshModel.AddCriterion(MaxNormalAngleCriterion);
		}
	}

	bool TessellateWithCADKernel(const TArray<uint8>& RawData, const FTessellationContext& Context, FDynamicMesh3& Mesh)
	{
		TSharedPtr<FMeshWrapperAbstract> MeshWrapper = FMeshWrapperAbstract::MakeWrapper(Context, Mesh);
		return Tessellate(RawData, Context, *MeshWrapper);
	}

	bool TessellateWithCADKernel(const TArray<uint8>& RawData, const FTessellationContext& Context, FMeshDescription& Mesh)
	{
		TSharedPtr<FMeshWrapperAbstract> MeshWrapper = FMeshWrapperAbstract::MakeWrapper(Context, Mesh);
		return Tessellate(RawData, Context, *MeshWrapper);
	}
	
	bool Tessellate(const TArray<uint8>& RawData, const UE::CADKernel::FTessellationContext& Context, FMeshWrapperAbstract& MeshWrapper)
	{
		TSharedRef<FSession> Session = MakeShared<FSession>(Context.TessellationSettings.GetGeometricTolerance(true));
		Session->AddDatabase(RawData);

		FModel& Model = Session->GetModel();
		if (Model.GetBodies().IsEmpty())
		{
			return false;
		}

		// Tessellate the model
		TSharedRef<FModelMesh> ModelMesh = FEntity::MakeShared<FModelMesh>();

		const double GeometriTolerance = Context.TessellationSettings.GetGeometricTolerance(true);
		FMesher Mesher(*ModelMesh, GeometriTolerance, false/*bActivateThinZoneMeshing*/);

		DefineMeshCriteria(*ModelMesh, Context.TessellationSettings);
		Mesher.MeshEntity(Model);

		// #cad_import: Extract mesh data from FModelMesh using MeshWrapper

		return true;
	}

	bool GetFaceTrimmingCurves(const FModel& Model, const FTopologicalFace& Face, TArray<TArray<TArray<FVector>>>& CurvesOut)
	{
		using namespace UE::CADKernel;

		const int32 CurvesCount = CurvesOut.Num();

		CurvesOut.Reserve(CurvesCount + Face.GetLoops().Num());

		for (const TSharedPtr<FTopologicalLoop>& Loop : Face.GetLoops())
		{
			TArray<TArray<FVector>> Polylines;
			Polylines.Reserve(Loop->GetEdges().Num());

			for (const FOrientedEdge& Edge : Loop->GetEdges())
			{
				TArray<FVector> Polyline;

				Polyline = CurveUtilities::GetPoles(*Edge.Entity->GetCurve()->Get2DCurve());

				
				if (Polyline.Num() > 1)
				{
					if (Edge.Direction == EOrientation::Back)
					{
						if (Polyline.Num() == 2)
						{
							FVector Reserve = Polyline[0];
							Polyline[0] = MoveTemp(Polyline[1]);
							Polyline[1] = MoveTemp(Reserve);
						}
						else
						{
							Algo::Reverse(Polyline);
						}
					}

					Polylines.Emplace(MoveTemp(Polyline));
				}
			}

			if (Polylines.Num() > 1)
			{
				CurvesOut.Add(MoveTemp(Polylines));
			}
		}

		return CurvesOut.Num() > CurvesCount;
	}

	bool GetFaceTrimming2DPolylines(const FModel& Model, const FTopologicalFace& Face, TArray<TArray<FVector2d>>& PolylinesOut)
	{
		using namespace UE::CADKernel;

		const int32 PolylinesCount = PolylinesOut.Num();

		PolylinesOut.Reserve(PolylinesCount + Face.GetLoops().Num());

		for (const TSharedPtr<FTopologicalLoop>& Loop : Face.GetLoops())
		{
			TArray<FVector2d> Polyline;

			Polyline = TopologicalFaceUtilities::Get2DPolyline(*Loop);

			if (Polyline.Num() > 1)
			{
				PolylinesOut.Add(MoveTemp(Polyline));
			}
		}

		return PolylinesOut.Num() > PolylinesCount;
	}

	bool GetFaceTrimming3DPolylines(const FModel& Model, const FTopologicalFace& Face, TArray<TArray<FVector>>& PolylinesOut)
	{
		using namespace UE::CADKernel;

		const int32 PolylinesCount = PolylinesOut.Num();

		PolylinesOut.Reserve(PolylinesCount + Face.GetLoops().Num());

		for (const TSharedPtr<FTopologicalLoop>& Loop : Face.GetLoops())
		{
			TArray<FVector> Polyline;

			Polyline = TopologicalFaceUtilities::Get3DPolyline(*Loop);

			if (Polyline.Num() > 1)
			{
				PolylinesOut.Add(MoveTemp(Polyline));
			}
		}

		return PolylinesOut.Num() > PolylinesCount;
	}
}
