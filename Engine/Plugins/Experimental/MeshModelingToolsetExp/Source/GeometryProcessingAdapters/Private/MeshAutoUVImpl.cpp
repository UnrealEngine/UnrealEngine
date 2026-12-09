// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GeometryProcessing/MeshAutoUVImpl.h"
#include "MeshDescriptionToDynamicMesh.h"
#include "DynamicMeshToMeshDescription.h"
#include "MeshAttributes.h"
#include "StaticMeshAttributes.h"
#include "ParameterizationOps/ParameterizeMeshOp.h"


DEFINE_LOG_CATEGORY_STATIC(LogMeshAutoUV, Log, All);

using namespace UE::Geometry;


IGeometryProcessing_MeshAutoUV::FOptions FMeshAutoUVImpl::ConstructDefaultOptions()
{
	return IGeometryProcessing_MeshAutoUV::FOptions();
}

void FMeshAutoUVImpl::GenerateUVs(FMeshDescription& InOutMesh, const IGeometryProcessing_MeshAutoUV::FOptions& Options, IGeometryProcessing_MeshAutoUV::FResults& ResultsOut)
{
	TSharedPtr<UE::Geometry::FDynamicMesh3, ESPMode::ThreadSafe> DynamicMesh = MakeShared<UE::Geometry::FDynamicMesh3, ESPMode::ThreadSafe>();
	FMeshDescriptionToDynamicMesh MeshDescriptionToDynamicMesh;
	MeshDescriptionToDynamicMesh.Convert(&InOutMesh, *DynamicMesh);

	UE::Geometry::FParameterizeMeshOp ParameterizeMeshOp;
	ParameterizeMeshOp.InputMesh = DynamicMesh;
	ParameterizeMeshOp.Stretch = Options.UVAtlasStretch;
	ParameterizeMeshOp.NumCharts = Options.UVAtlasNumCharts;
	ParameterizeMeshOp.XAtlasMaxIterations = Options.XAtlasMaxIterations;

	ParameterizeMeshOp.InitialPatchCount = Options.NumInitialPatches;
	ParameterizeMeshOp.PatchCurvatureAlignmentWeight = Options.CurvatureAlignment;
	ParameterizeMeshOp.PatchMergingMetricThresh = Options.MergingThreshold;
	ParameterizeMeshOp.PatchMergingAngleThresh = Options.MaxAngleDeviationDeg;
	ParameterizeMeshOp.ExpMapNormalSmoothingSteps = Options.SmoothingSteps;
	ParameterizeMeshOp.ExpMapNormalSmoothingAlpha = Options.SmoothingAlpha;

	ParameterizeMeshOp.bEnablePacking = Options.bAutoPack;
	ParameterizeMeshOp.Width = ParameterizeMeshOp.Height = Options.PackingTargetWidth;

	if (Options.Method == IGeometryProcessing_MeshAutoUV::EAutoUVMethod::UVAtlas)
	{
		ParameterizeMeshOp.Method = UE::Geometry::EParamOpBackend::UVAtlas;
	}
	else if (Options.Method == IGeometryProcessing_MeshAutoUV::EAutoUVMethod::XAtlas)
	{
		ParameterizeMeshOp.Method = UE::Geometry::EParamOpBackend::XAtlas;
	}
	else
	{
		ParameterizeMeshOp.Method = UE::Geometry::EParamOpBackend::PatchBuilder;
	}

	ParameterizeMeshOp.CalculateResult(nullptr);
	
	TUniquePtr<UE::Geometry::FDynamicMesh3> DynamicMeshWithUVs = ParameterizeMeshOp.ExtractResult();
	if (DynamicMeshWithUVs)
	{
		// The DynamicMesh has now been populated with valid UVs for each vertex instance.
		// Rather than performing a full conversion of the dynamic mesh back to a mesh description, 
		// we can use the mapping in TriIDMap which was generated during the MeshDescription -> DynamicMesh conversion
		// This is actually required as the conversion to a DynamicMesh may have removed duplicate triangles.
		FDynamicMeshUVOverlay* DynamicMeshUVs = DynamicMeshWithUVs->Attributes()->PrimaryUV();
		TVertexInstanceAttributesRef<FVector2f> MeshDescriptionUVs = InOutMesh.VertexInstanceAttributes().GetAttributesRef<FVector2f>(MeshAttribute::VertexInstance::TextureCoordinate);

		TSet<FTriangleID> AssignedTriangles;
		AssignedTriangles.Reserve(DynamicMeshWithUVs->TriangleCount());

		// For each triangle of the dynamic mesh.
		for (const int DynamicMeshTID : DynamicMeshWithUVs->TriangleIndicesItr())
		{
			// Map triangle from the DynamicMesh to it's equivalent in the MeshDescription.
			int32 MeshDescriptionTID = MeshDescriptionToDynamicMesh.TriIDMap[DynamicMeshTID];

			// Grab the vertex instances (3) used by that triangle.
			const FIndex3i DynamicMeshTriVIDs = DynamicMeshWithUVs->GetTriangle(DynamicMeshTID);

			// For each triangle corner index...
			for (int Index = 0; Index < 3; ++Index)
			{
				// Grab the computed UV in the dynamic mesh for that vertex instance.
				const int DynamicMeshVID = DynamicMeshTriVIDs[Index];
				FVector2f UV = DynamicMeshUVs->GetElementAtVertex(DynamicMeshTID, DynamicMeshVID);

				// Assign the computed UV to the mesh description vertex instance.
				FVertexInstanceID MeshDescriptionVID = InOutMesh.GetTriangleVertexInstance(MeshDescriptionTID, Index);
				MeshDescriptionUVs.Set(MeshDescriptionVID, UV);
			}

			AssignedTriangles.Add(FTriangleID(MeshDescriptionTID));
		}

		// Triangles rejected during the DynamicMesh conversion (coincident duplicates or degenerates)
		// received no generated UVs and still hold their original texture coordinates, which are
		// meaningless in the newly packed layout. Give them the UVs of the coincident triangle that
		// was kept, or collapse them to a single point so they cannot bleed over other charts when
		// the mesh is rasterized in UV space.
		int32 NumRecoveredTriangles = 0;
		int32 NumCollapsedTriangles = 0;
		for (const FTriangleID TriangleID : InOutMesh.Triangles().GetElementIDs())
		{
			if (AssignedTriangles.Contains(TriangleID))
			{
				continue;
			}

			TArrayView<const FVertexID> TriangleVertices = InOutMesh.GetTriangleVertices(TriangleID);

			FTriangleID CoincidentTriangleID = INDEX_NONE;
			for (const FTriangleID CandidateID : InOutMesh.GetVertexConnectedTriangles(TriangleVertices[0]))
			{
				if (CandidateID != TriangleID && AssignedTriangles.Contains(CandidateID))
				{
					TArrayView<const FVertexID> CandidateVertices = InOutMesh.GetTriangleVertices(CandidateID);
					auto ContainsVertex = [&CandidateVertices](const FVertexID VertexID) { return CandidateVertices[0] == VertexID || CandidateVertices[1] == VertexID || CandidateVertices[2] == VertexID; };
					if (ContainsVertex(TriangleVertices[1]) && ContainsVertex(TriangleVertices[2]))
					{
						CoincidentTriangleID = CandidateID;
						break;
					}
				}
			}

			if (CoincidentTriangleID != INDEX_NONE)
			{
				NumRecoveredTriangles++;

				TArrayView<const FVertexID> CoincidentVertices = InOutMesh.GetTriangleVertices(CoincidentTriangleID);
				TArrayView<const FVertexInstanceID> CoincidentInstances = InOutMesh.GetTriangleVertexInstances(CoincidentTriangleID);
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					for (int32 CoincidentCorner = 0; CoincidentCorner < 3; ++CoincidentCorner)
					{
						if (CoincidentVertices[CoincidentCorner] == TriangleVertices[Corner])
						{
							MeshDescriptionUVs.Set(InOutMesh.GetTriangleVertexInstance(TriangleID, Corner), MeshDescriptionUVs.Get(CoincidentInstances[CoincidentCorner]));
							break;
						}
					}
				}
			}
			else
			{
				NumCollapsedTriangles++;

				// No coincident triangle to borrow from: sample a UV from any assigned triangle
				// sharing one of our vertices so the collapsed triangle still points at a valid chart.
				FVector2f FallbackUV = FVector2f::ZeroVector;
				bool bFoundFallback = false;
				for (int32 Corner = 0; Corner < 3 && !bFoundFallback; ++Corner)
				{
					for (const FTriangleID CandidateID : InOutMesh.GetVertexConnectedTriangles(TriangleVertices[Corner]))
					{
						if (!AssignedTriangles.Contains(CandidateID))
						{
							continue;
						}
						TArrayView<const FVertexID> CandidateVertices = InOutMesh.GetTriangleVertices(CandidateID);
						TArrayView<const FVertexInstanceID> CandidateInstances = InOutMesh.GetTriangleVertexInstances(CandidateID);
						for (int32 CandidateCorner = 0; CandidateCorner < 3; ++CandidateCorner)
						{
							if (CandidateVertices[CandidateCorner] == TriangleVertices[Corner])
							{
								FallbackUV = MeshDescriptionUVs.Get(CandidateInstances[CandidateCorner]);
								bFoundFallback = true;
								break;
							}
						}
						if (bFoundFallback)
						{
							break;
						}
					}
				}
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					MeshDescriptionUVs.Set(InOutMesh.GetTriangleVertexInstance(TriangleID, Corner), FallbackUV);
				}
			}
		}

		UE_CLOGF(NumRecoveredTriangles > 0, LogMeshAutoUV, Display, "GenerateUVs: %d triangle(s) were not processed by UV generation and were assigned UVs from their coincident triangle.", NumRecoveredTriangles);
		UE_CLOGF(NumCollapsedTriangles > 0, LogMeshAutoUV, Warning, "GenerateUVs: %d triangle(s) were not processed by UV generation and had no coincident triangle to take UVs from, so they no longer occupy valid UV space. Clean up the source geometry to resolve this.", NumCollapsedTriangles);

		ResultsOut.ResultCode = IGeometryProcessing_MeshAutoUV::EResultCode::Success;
	}
	else
	{
		ResultsOut.ResultCode = IGeometryProcessing_MeshAutoUV::EResultCode::UnknownError;
	}
}