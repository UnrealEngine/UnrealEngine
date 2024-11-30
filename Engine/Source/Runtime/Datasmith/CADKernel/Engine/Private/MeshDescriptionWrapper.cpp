// Copyright Epic Games, Inc. All Rights Reserved. 

#include "MeshDescriptionWrapper.h"

#include "CADKernelEngine.h"
#include "CADKernelEngineLog.h"
#include "MeshUtilities.h"

#include "MeshDescriptionBuilder.h"

namespace UE::CADKernel::MeshUtilities
{
	TSharedPtr<FMeshWrapperAbstract> FMeshWrapperAbstract::MakeWrapper(const FMeshExtractionContext& Context, FMeshDescription& Mesh)
	{
		return MakeShared<FMeshDescriptionWrapper>(Context, Mesh);
	}

	FMeshDescriptionWrapper::FMeshDescriptionWrapper(const FMeshExtractionContext& InContext, FMeshDescription& InMesh)
		: FMeshWrapperAbstract(InContext)
		, Attributes(InMesh)
		, Mesh(InMesh)
	{
		Attributes.Register();
		if (Attributes.IsValid())
		{
			VertexPositions = Mesh.GetVertexPositions();
			VertexInstanceNormals = Attributes.GetVertexInstanceNormals();
			VertexInstanceTangents = Attributes.GetVertexInstanceTangents();
			VertexInstanceBinormalSigns = Attributes.GetVertexInstanceBinormalSigns();
			VertexInstanceColors = Attributes.GetVertexInstanceColors();
			VertexInstanceUVs = Attributes.GetVertexInstanceUVs();
			PolygonAttributes = Attributes.GetPolygonGroups();
			PolygonGroupImportedMaterialSlotNames = Attributes.GetPolygonGroupMaterialSlotNames();
		}
	}

	void FMeshDescriptionWrapper::FinalizeMesh()
	{
		if (bIsFinalized)
		{
			return;
		}

		AddSymmetry();

		if (Context.MeshParams.bNeedSwapOrientation)
		{
			for (const FVertexInstanceID VertexInstanceID : Mesh.VertexInstances().GetElementIDs())
			{
				VertexInstanceNormals[VertexInstanceID] *= -1.f;
			}
		}

		for (const FVertexInstanceID VertexInstanceID : Mesh.VertexInstances().GetElementIDs())
		{
			VertexInstanceColors[VertexInstanceID] = FLinearColor::White;
			VertexInstanceTangents[VertexInstanceID] = FVector3f(ForceInitToZero);
			VertexInstanceBinormalSigns[VertexInstanceID] = 0.0f;
		}

		bIsFinalized = true;
	}

	void FMeshDescriptionWrapper::AddSymmetry()
	{
		if (!Context.MeshParams.bIsSymmetric)
		{
			return;
		}

		FMatrix44f SymmetricMatrix = (FMatrix44f)GetSymmetricMatrix(Context.MeshParams.SymmetricOrigin, Context.MeshParams.SymmetricNormal);

		TMap<FVertexID, FVertexID> VertexMapping;
		VertexMapping.Reserve(VertexPositions.GetNumElements());

		for (const FVertexID VertexID : Mesh.Vertices().GetElementIDs())
		{
			const FVector4f SymmetricPosition = FVector4f(SymmetricMatrix.TransformPosition(VertexPositions[VertexID]));

			const FVertexID NewVertexID = Mesh.CreateVertex();
			VertexPositions[NewVertexID] = FVector3f(SymmetricPosition);

			VertexMapping.Add(VertexID, NewVertexID);
		}

		FVertexID3 NewVertices;
		FVertexInstanceID3 NewVertexInstanceIDs;
		FVertexInstanceID3 VertexInstancesIDs;
		TArray<FVertexInstanceID> VertexInstancesIDArray(VertexInstancesIDs.ABC, 3);

		for (const FPolygonID PolygonID : Mesh.Polygons().GetElementIDs())
		{
			Mesh.GetPolygonVertexInstances(PolygonID, VertexInstancesIDArray);

			NewVertices[0] = VertexMapping[Mesh.GetVertexInstanceVertex(VertexInstancesIDs[2])];
			NewVertices[1] = VertexMapping[Mesh.GetVertexInstanceVertex(VertexInstancesIDs[1])];
			NewVertices[2] = VertexMapping[Mesh.GetVertexInstanceVertex(VertexInstancesIDs[0])];

			NewVertexInstanceIDs[0] = Mesh.CreateVertexInstance(NewVertices[0]);
			NewVertexInstanceIDs[1] = Mesh.CreateVertexInstance(NewVertices[1]);
			NewVertexInstanceIDs[2] = Mesh.CreateVertexInstance(NewVertices[2]);

			VertexInstanceUVs.Set(NewVertexInstanceIDs[0], 0/*UVChannel*/, VertexInstanceUVs.Get(VertexInstancesIDs[2]));
			VertexInstanceUVs.Set(NewVertexInstanceIDs[1], 0/*UVChannel*/, VertexInstanceUVs.Get(VertexInstancesIDs[1]));
			VertexInstanceUVs.Set(NewVertexInstanceIDs[2], 0/*UVChannel*/, VertexInstanceUVs.Get(VertexInstancesIDs[0]));

			VertexInstanceNormals[NewVertexInstanceIDs[0]] = SymmetricMatrix.TransformVector(VertexInstanceNormals[VertexInstancesIDs[2]]);
			VertexInstanceNormals[NewVertexInstanceIDs[1]] = SymmetricMatrix.TransformVector(VertexInstanceNormals[VertexInstancesIDs[1]]);
			VertexInstanceNormals[NewVertexInstanceIDs[2]] = SymmetricMatrix.TransformVector(VertexInstanceNormals[VertexInstancesIDs[0]]);

			// Add the triangle as a polygon to the mesh description
			const FPolygonID NewPolygonID = Mesh.CreatePolygon(Mesh.GetPolygonPolygonGroup(PolygonID), NewVertexInstanceIDs.ABC);

			// Set patch id attribute
			PolygonAttributes[NewPolygonID] = PolygonAttributes[PolygonID];
		}
	}

	// Inspired from FDynamicMesh3::AppendTriangle and its usage
	bool FMeshDescriptionWrapper::GetVertexInstances(const FArray3i& Vertices, FVertexInstanceID3& VertexInstances)
	{
		FVertexID3 Triangle(VertexIDs[Vertices[0]], VertexIDs[Vertices[1]], VertexIDs[Vertices[2]]);

		if (Triangle.A == Triangle.B || Triangle.A == Triangle.C || Triangle.C == Triangle.B)
		{
			// Degenerated triangle
			return false;
		}

		FEdgeID Edges[3];
		bool IsBoundary[3]{ true, true, true };

		Edges[0] = FindEdge(Triangle.A, Triangle.B, IsBoundary[0]);
		Edges[1] = FindEdge(Triangle.B, Triangle.C, IsBoundary[1]);
		Edges[2] = FindEdge(Triangle.C, Triangle.A, IsBoundary[2]);

		// At least one edge is non-manifold
		if (IsBoundary[0] == false || IsBoundary[1] == false || IsBoundary[2] == false)
		{
			// #cad_debug
			ensure(false);

			bool bDuplicate[3]{ false, false, false };
			if (IsBoundary[0] == false)
			{
				bDuplicate[0] = true;
				bDuplicate[1] = true;
			}
			if (IsBoundary[1] == false)
			{
				bDuplicate[1] = true;
				bDuplicate[2] = true;
			}
			if (IsBoundary[2] == false)
			{
				bDuplicate[2] = true;
				bDuplicate[0] = true;
			}

			FVertexInstanceID3 NewTrianle(Triangle.A, Triangle.B, Triangle.C);
			for (int32 Index = 0; Index < 3; ++Index)
			{
				if (bDuplicate[Index])
				{
					const FVertexID VertexID = Mesh.CreateVertex();
					VertexPositions[VertexID] = VertexPositions[Triangle[Index]];
					NewTrianle[Index] = VertexID;

					// Make sure new triangle using faulty vertex index uses the newly created one.
					VertexIDs[Vertices[Index]] = VertexID;
				}
			}

			VertexInstances.A = Mesh.CreateVertexInstance(NewTrianle.A);
			VertexInstances.B = Mesh.CreateVertexInstance(NewTrianle.B);
			VertexInstances.C = Mesh.CreateVertexInstance(NewTrianle.C);
		}
		else
		{
			VertexInstances.A = Mesh.CreateVertexInstance(Triangle.A);
			VertexInstances.B = Mesh.CreateVertexInstance(Triangle.B);
			VertexInstances.C = Mesh.CreateVertexInstance(Triangle.C);
		}

		return true;
	}

	bool FMeshDescriptionWrapper::SetVertices(TArray<FVector>&& InVertices)
	{
		VertexIndexOffset = VertexPositions.GetNumElements();
		ensure(bAreVerticesSet == false && VertexIndexOffset == 0);

		TArray<FVector> Vertices = MoveTemp(InVertices);;
		AddNewVertices(MoveTemp(Vertices));

		bAreVerticesSet = true;

		return true;
	}

	bool FMeshDescriptionWrapper::AddNewVertices(TArray<FVector>&& InVertices)
	{
		using namespace UE::CADKernel;

		if (bAreVerticesSet)
		{
			return false;
		}

		VertexIndexOffset = VertexPositions.GetNumElements();

		const int32 VertexCount = InVertices.Num();

		Mesh.ReserveNewVertices(Context.MeshParams.bIsSymmetric ? VertexCount * 2 : VertexCount);
		VertexIDs.Empty(VertexCount);

		// Make Mesh.VertexPositions and VertexID
		ConvertVectorArray(Context.ModelParams.ModelCoordSys, InVertices);

		for (const FVector& Vertex : InVertices)
		{
			const FVertexID VertexID = Mesh.CreateVertex();
			VertexPositions[VertexID] = FVector3f(Vertex);
			VertexIDs.Add(VertexID);
		}

		return true;
	}

	bool FMeshDescriptionWrapper::ReserveNewTriangles(int32 TriangleCount)
	{
		if (Context.MeshParams.bIsSymmetric)
		{
			TriangleCount *= 2;
		}

		Mesh.ReserveNewPolygons(TriangleCount);
		Mesh.ReserveNewVertexInstances(TriangleCount * 3);
		Mesh.ReserveNewUVs(TriangleCount * 3);
		Mesh.ReserveNewEdges(TriangleCount * 3);

		if (MaterialToPolygonGroupMapping.Num() >= NANITE_MAX_CLUSTER_MATERIALS)
		{
			UE_LOG(LogCADKernelEngine, Warning, TEXT("The main UE5 rendering systems do not support more than %d materials per mesh. Only the first %d materials are kept. The others are replaced by the last one"), NANITE_MAX_CLUSTER_MATERIALS, NANITE_MAX_CLUSTER_MATERIALS);
		}

		// Add to the mesh, a polygon groups per material
		int32 PolyGroupIndex = 0;
		FPolygonGroupID PolyGroupID = 0;
		for (TPair<uint32, FPolygonGroupID>& Material : MaterialToPolygonGroupMapping)
		{
			if (PolyGroupIndex < NANITE_MAX_CLUSTER_MATERIALS)
			{
				uint32 MaterialHash = Material.Key;
				FName ImportedSlotName = *LexToString(MaterialHash);
				PolyGroupID = Mesh.CreatePolygonGroup();
				PolygonGroupImportedMaterialSlotNames[PolyGroupID] = ImportedSlotName;
				PolyGroupIndex++;
			}

			Material.Value = PolyGroupID;
		}

		return true;
	}

	bool FMeshDescriptionWrapper::AddTriangle(int32 GroupID, uint32 MaterialID, const FArray3i& VertexIndices, const TArrayView<FVector3f>& InNormals, const TArrayView<FVector2f>& InTexCoords)
	{
		ensure(InNormals.Num() == 3 && InTexCoords.Num() == 3);

		const bool bNeedSwapOrientation = Context.MeshParams.bNeedSwapOrientation;
		const FArray3i& Orientation = bNeedSwapOrientation ? CounterClockwise : Clockwise;

		FPolygonGroupID PolygonGroupID = GetPolygonGroupID(MaterialID);
		FVertexInstanceID3 VertexInstanceIDs;
		FArray3i Vertices{
			VertexIndexOffset + VertexIndices[Orientation[0]],
			VertexIndexOffset + VertexIndices[Orientation[1]],
			VertexIndexOffset + VertexIndices[Orientation[2]]
		};

		if (!GetVertexInstances(Vertices, VertexInstanceIDs))
		{
			return false;
		}

		// Fill up arrays associated with vertex instances
		VertexInstanceUVs.Set(VertexInstanceIDs[0], 0/*UVChannel*/, FVector2f(InTexCoords[Orientation[0]] * ScaleUV));
		VertexInstanceUVs.Set(VertexInstanceIDs[1], 0/*UVChannel*/, FVector2f(InTexCoords[Orientation[1]] * ScaleUV));
		VertexInstanceUVs.Set(VertexInstanceIDs[2], 0/*UVChannel*/, FVector2f(InTexCoords[Orientation[2]] * ScaleUV));

		VertexInstanceNormals[VertexInstanceIDs[0]] = FVector3f(InNormals[Orientation[0]]);
		VertexInstanceNormals[VertexInstanceIDs[1]] = FVector3f(InNormals[Orientation[1]]);
		VertexInstanceNormals[VertexInstanceIDs[2]] = FVector3f(InNormals[Orientation[2]]);

		// Add the triangle as a polygon to the mesh description
		const FPolygonID PolygonID = Mesh.CreatePolygon(PolygonGroupID, VertexInstanceIDs.ABC);

		// Set group attribute
		PolygonAttributes[PolygonID] = GroupID;

		return true;
	}

	bool FMeshDescriptionWrapper::StartFaceTriangles(int32 TriangleCount, const TArray<FVector3f>& InNormals, const TArray<FVector2f>& InTexCoords)
	{
		ensure(InNormals.Num() == InTexCoords.Num());
		Normals = InNormals;
		TexCoords = InTexCoords;

		return true;
	}

	bool FMeshDescriptionWrapper::AddFaceTriangles(const TArray<FFaceTriangle>& FaceTriangles)
	{
		const bool bNeedSwapOrientation = Context.MeshParams.bNeedSwapOrientation;
		const FArray3i& Orientation = bNeedSwapOrientation ? CounterClockwise : Clockwise;
		
		FPolygonGroupID PolygonGroupID;
		FVertexInstanceID3 VertexInstanceIDs;

		for (const FFaceTriangle& FaceTriangle : FaceTriangles)
		{
			FArray3i Vertices{
				VertexIndexOffset + FaceTriangle.VertexIndices[Orientation[0]],
				VertexIndexOffset + FaceTriangle.VertexIndices[Orientation[1]],
				VertexIndexOffset + FaceTriangle.VertexIndices[Orientation[2]]
			};

			if (!GetVertexInstances(Vertices, VertexInstanceIDs))
			{
				return false;
			}

			// Fill up arrays associated with vertex instances
			VertexInstanceUVs.Set(VertexInstanceIDs[0], 0/*UVChannel*/, FVector2f(TexCoords[FaceTriangle.TexCoords[Orientation[0]]] * ScaleUV));
			VertexInstanceUVs.Set(VertexInstanceIDs[1], 0/*UVChannel*/, FVector2f(TexCoords[FaceTriangle.TexCoords[Orientation[1]]] * ScaleUV));
			VertexInstanceUVs.Set(VertexInstanceIDs[2], 0/*UVChannel*/, FVector2f(TexCoords[FaceTriangle.TexCoords[Orientation[2]]] * ScaleUV));

			VertexInstanceNormals[VertexInstanceIDs[0]] = FVector3f(Normals[FaceTriangle.Normals[Orientation[0]]]);
			VertexInstanceNormals[VertexInstanceIDs[1]] = FVector3f(Normals[FaceTriangle.Normals[Orientation[1]]]);
			VertexInstanceNormals[VertexInstanceIDs[2]] = FVector3f(Normals[FaceTriangle.Normals[Orientation[2]]]);

			// Add the triangle as a polygon to the mesh description
			PolygonGroupID = GetPolygonGroupID(FaceTriangle.MaterialID);
			const FPolygonID PolygonID = Mesh.CreatePolygon(PolygonGroupID, VertexInstanceIDs.ABC);

			// Set group attribute
			PolygonAttributes[PolygonID] = FaceTriangle.GroupID;
		}

		return true;
	}

	void FMeshDescriptionWrapper::EndFaceTriangles()
	{
	}

	void FCADKernelStaticMeshAttributes::Register(bool bKeepExistingAttribute)
	{
		FStaticMeshAttributes::Register(bKeepExistingAttribute);

		using namespace ExtendedMeshAttribute;

		if (!MeshDescription.PolygonAttributes().HasAttribute(PolyTriGroups) || !bKeepExistingAttribute)
		{
			MeshDescription.PolygonAttributes().RegisterAttribute<int32>(PolyTriGroups, 1, 0, EMeshAttributeFlags::AutoGenerated);
		}

		ensure(IsValid());
	}

	TPolygonAttributesRef<int32> FCADKernelStaticMeshAttributes::GetPolygonGroups()
	{
		using namespace ExtendedMeshAttribute;
		return MeshDescription.PolygonAttributes().GetAttributesRef<int32>(PolyTriGroups);
	}

	TPolygonAttributesConstRef<int32> FCADKernelStaticMeshAttributes::GetPolygonGroups() const
	{
		using namespace ExtendedMeshAttribute;
		return MeshDescription.PolygonAttributes().GetAttributesRef<int32>(PolyTriGroups);
	}
}
