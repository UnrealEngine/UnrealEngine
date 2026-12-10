// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Algo/Sort.h"
#include "Chaos/CollectionPropertyFacade.h"
#include "Chaos/PBDSoftsSolverParticles.h"
#include "ChaosCloth/ChaosClothingSimulationMesh.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationConfig.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationFlesh.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "GeometryCollection/Facades/CollectionVertexBoneWeightsFacade.h"
#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "GeometryCollection/TransformCollection.h"
#include "Math/IntVector.h"
#include "Math/Transform.h"
#include "Templates/SharedPointer.h"

namespace ChaosDeformableTests
{
	/** Index of the lattice point (X, Y, Z) of a flesh cube with NumCells cells per side. */
	inline int32 FleshCubeVertexIndex(int32 X, int32 Y, int32 Z, int32 NumCells)
	{
		const int32 NumPerSide = NumCells + 1;
		return (Z * NumPerSide + Y) * NumPerSide + X;
	}

	/** All lattice points of the horizontal layer Z of a flesh cube. */
	inline TArray<int32> GetFleshCubeLayer(int32 NumCells, int32 Z)
	{
		TArray<int32> Layer;
		for (int32 Y = 0; Y <= NumCells; ++Y)
		{
			for (int32 X = 0; X <= NumCells; ++X)
			{
				Layer.Add(FleshCubeVertexIndex(X, Y, Z, NumCells));
			}
		}
		return Layer;
	}

	/**
	 * Flesh rest collection for a NumCells^3 cube of CellSize cells starting at Origin, split into conforming Kuhn tetrahedra (6 per cell).
	 * Carries what FDeformableSimulationFlesh and FDeformableFleshConstraints read: Vertex/Mass/Stiffness, the boundary Indices,
	 * the Tetrahedral group, the Gauss-Seidel IncidentElements, and one geometry spanning every vertex.
	 * Without tetrahedra only the vertices and the surface are written, so the flesh has no elastic model.
	 */
	inline TSharedPtr<FManagedArrayCollection> MakeFleshCubeRestCollection(int32 NumCells, float CellSize, const FVector3f& Origin, float VertexMass, float Stiffness, bool bWithTetrahedra = true)
	{
		check(NumCells >= 1);
		const int32 NumPerSide = NumCells + 1;
		const int32 NumVertices = NumPerSide * NumPerSide * NumPerSide;

		TSharedPtr<FManagedArrayCollection> Collection = MakeShared<FManagedArrayCollection>();
		Collection->AddElements(NumVertices, FGeometryCollection::VerticesGroup);
		TManagedArray<FVector3f>& Vertex = Collection->AddAttribute<FVector3f>(FName("Vertex"), FGeometryCollection::VerticesGroup);
		TManagedArray<float>& Mass = Collection->AddAttribute<float>(FName("Mass"), FGeometryCollection::VerticesGroup);
		TManagedArray<float>& VertexStiffness = Collection->AddAttribute<float>(FName("Stiffness"), FGeometryCollection::VerticesGroup);
		for (int32 Z = 0; Z < NumPerSide; ++Z)
		{
			for (int32 Y = 0; Y < NumPerSide; ++Y)
			{
				for (int32 X = 0; X < NumPerSide; ++X)
				{
					const int32 Index = FleshCubeVertexIndex(X, Y, Z, NumCells);
					Vertex[Index] = Origin + FVector3f((float)X, (float)Y, (float)Z) * CellSize;
					Mass[Index] = VertexMass;
					VertexStiffness[Index] = Stiffness;
				}
			}
		}

		// Kuhn split: one tetrahedron per axis order, walking the cell diagonal from corner 0 to corner 7
		TArray<FIntVector4> Tetrahedra;
		static const int32 AxisOrders[6][3] = { { 0, 1, 2 }, { 0, 2, 1 }, { 1, 0, 2 }, { 1, 2, 0 }, { 2, 0, 1 }, { 2, 1, 0 } };
		for (int32 Z = 0; Z < NumCells; ++Z)
		{
			for (int32 Y = 0; Y < NumCells; ++Y)
			{
				for (int32 X = 0; X < NumCells; ++X)
				{
					for (const int32 (&AxisOrder)[3] : AxisOrders)
					{
						FIntVector Corner(X, Y, Z);
						int32 TetVertices[4];
						TetVertices[0] = FleshCubeVertexIndex(Corner.X, Corner.Y, Corner.Z, NumCells);
						for (int32 Step = 0; Step < 3; ++Step)
						{
							Corner[AxisOrder[Step]] += 1;
							TetVertices[Step + 1] = FleshCubeVertexIndex(Corner.X, Corner.Y, Corner.Z, NumCells);
						}
						Tetrahedra.Emplace(TetVertices[0], TetVertices[1], TetVertices[2], TetVertices[3]);
					}
				}
			}
		}

		// Boundary triangles are the tetrahedron faces used once, wound so their normal points away from the opposite vertex
		TMap<FIntVector, TPair<FIntVector, int32>> FaceUses;
		for (const FIntVector4& Tet : Tetrahedra)
		{
			for (int32 Opposite = 0; Opposite < 4; ++Opposite)
			{
				FIntVector Face(INDEX_NONE);
				int32 FaceCorner = 0;
				for (int32 Local = 0; Local < 4; ++Local)
				{
					if (Local != Opposite)
					{
						Face[FaceCorner++] = Tet[Local];
					}
				}
				const FVector3f Normal = FVector3f::CrossProduct(Vertex[Face.Y] - Vertex[Face.X], Vertex[Face.Z] - Vertex[Face.X]);
				if (FVector3f::DotProduct(Normal, Vertex[Tet[Opposite]] - Vertex[Face.X]) > 0.f)
				{
					Swap(Face.Y, Face.Z);
				}
				int32 Sorted[3] = { Face.X, Face.Y, Face.Z };
				Algo::Sort(Sorted);
				TPair<FIntVector, int32>& Use = FaceUses.FindOrAdd(FIntVector(Sorted[0], Sorted[1], Sorted[2]), TPair<FIntVector, int32>(Face, 0));
				++Use.Value;
			}
		}
		TArray<FIntVector> BoundaryFaces;
		for (const TPair<FIntVector, TPair<FIntVector, int32>>& Use : FaceUses)
		{
			if (Use.Value.Value == 1)
			{
				BoundaryFaces.Add(Use.Value.Key);
			}
		}
		Collection->AddElements(BoundaryFaces.Num(), FGeometryCollection::FacesGroup);
		TManagedArray<FIntVector>& Indices = Collection->AddAttribute<FIntVector>(FName("Indices"), FGeometryCollection::FacesGroup);
		for (int32 FaceIndex = 0; FaceIndex < BoundaryFaces.Num(); ++FaceIndex)
		{
			Indices[FaceIndex] = BoundaryFaces[FaceIndex];
		}

		// One geometry spanning every vertex, the muscle facade reads its vertex range from it
		Collection->AddElements(1, FGeometryCollection::GeometryGroup);
		Collection->AddAttribute<int32>(FName("VertexStart"), FGeometryCollection::GeometryGroup)[0] = 0;
		Collection->AddAttribute<int32>(FName("VertexCount"), FGeometryCollection::GeometryGroup)[0] = NumVertices;

		if (bWithTetrahedra)
		{
			Collection->AddElements(Tetrahedra.Num(), FName("Tetrahedral"));
			TManagedArray<FIntVector4>& Tetrahedron = Collection->AddAttribute<FIntVector4>(FName("Tetrahedron"), FName("Tetrahedral"));
			TManagedArray<TArray<int32>>& IncidentElements = Collection->AddAttribute<TArray<int32>>(FName("IncidentElements"), FGeometryCollection::VerticesGroup);
			TManagedArray<TArray<int32>>& IncidentElementsLocal = Collection->AddAttribute<TArray<int32>>(FName("IncidentElementsLocalIndex"), FGeometryCollection::VerticesGroup);
			for (int32 TetIndex = 0; TetIndex < Tetrahedra.Num(); ++TetIndex)
			{
				Tetrahedron[TetIndex] = Tetrahedra[TetIndex];
				for (int32 Local = 0; Local < 4; ++Local)
				{
					IncidentElements[Tetrahedra[TetIndex][Local]].Add(TetIndex);
					IncidentElementsLocal[Tetrahedra[TetIndex][Local]].Add(Local);
				}
			}
		}
		return Collection;
	}

	/** Mark vertices kinematic through the bone weights facade, with NumBones transform bones and no bone weights. */
	inline void SetFleshKinematicVertices(FManagedArrayCollection& Collection, TConstArrayView<int32> KinematicVertices, int32 NumBones = 1)
	{
		if (Collection.NumElements(FTransformCollection::TransformGroup) < NumBones)
		{
			Collection.AddElements(NumBones - Collection.NumElements(FTransformCollection::TransformGroup), FTransformCollection::TransformGroup);
		}
		GeometryCollection::Facades::FVertexBoneWeightsFacade BoneWeights(Collection);
		for (const int32 VertexIndex : KinematicVertices)
		{
			BoneWeights.SetVertexKinematic(VertexIndex);
		}
	}

	/** Sum of the unsigned tetrahedron volumes of the Tetrahedral group for the given positions. */
	inline float ComputeFleshTetVolume(const FManagedArrayCollection& Collection, TConstArrayView<Chaos::Softs::FSolverVec3> Positions)
	{
		const TManagedArray<FIntVector4>* const Tetrahedron = Collection.FindAttribute<FIntVector4>(FName("Tetrahedron"), FName("Tetrahedral"));
		if (!Tetrahedron)
		{
			return 0.f;
		}
		float Volume = 0.f;
		for (const FIntVector4& Tet : Tetrahedron->GetConstArray())
		{
			const Chaos::Softs::FSolverVec3 E1 = Positions[Tet.Y] - Positions[Tet.X];
			const Chaos::Softs::FSolverVec3 E2 = Positions[Tet.Z] - Positions[Tet.X];
			const Chaos::Softs::FSolverVec3 E3 = Positions[Tet.W] - Positions[Tet.X];
			Volume += FMath::Abs(Chaos::Softs::FSolverVec3::DotProduct(E1, Chaos::Softs::FSolverVec3::CrossProduct(E2, E3))) / 6.f;
		}
		return Volume;
	}

	/** Largest change of a particle position relative to its body's centroid, i.e. the shape change without the rigid translation. */
	inline float GetMaxCentroidRelativeDistance(TConstArrayView<Chaos::Softs::FSolverVec3> A, TConstArrayView<Chaos::Softs::FSolverVec3> B)
	{
		check(A.Num() == B.Num());
		Chaos::Softs::FSolverVec3 CentroidA(0.f);
		Chaos::Softs::FSolverVec3 CentroidB(0.f);
		for (int32 Index = 0; Index < A.Num(); ++Index)
		{
			CentroidA += A[Index];
			CentroidB += B[Index];
		}
		const float InvNum = A.Num() ? 1.f / (float)A.Num() : 0.f;
		CentroidA *= InvNum;
		CentroidB *= InvNum;
		float MaxDistance = 0.f;
		for (int32 Index = 0; Index < A.Num(); ++Index)
		{
			MaxDistance = FMath::Max(MaxDistance, ((A[Index] - CentroidA) - (B[Index] - CentroidB)).Size());
		}
		return MaxDistance;
	}

	/** Extent (max - min) of the positions along one axis. */
	inline float GetPositionsExtent(TConstArrayView<Chaos::Softs::FSolverVec3> Positions, int32 Axis)
	{
		float Min = TNumericLimits<float>::Max();
		float Max = TNumericLimits<float>::Lowest();
		for (const Chaos::Softs::FSolverVec3& Position : Positions)
		{
			Min = FMath::Min(Min, Position[Axis]);
			Max = FMath::Max(Max, Position[Axis]);
		}
		return Positions.Num() ? Max - Min : 0.f;
	}

	inline float GetMinPositionZ(TConstArrayView<Chaos::Softs::FSolverVec3> Positions)
	{
		float Min = TNumericLimits<float>::Max();
		for (const Chaos::Softs::FSolverVec3& Position : Positions)
		{
			Min = FMath::Min(Min, Position.Z);
		}
		return Min;
	}

	/** Single LOD mesh whose only payload is a flesh rest collection of any size. */
	class FFleshCubeTestMesh final : public Chaos::FClothingSimulationMesh
	{
	public:
		explicit FFleshCubeTestMesh(const TSharedPtr<const FManagedArrayCollection>& InRestCollection)
			: FClothingSimulationMesh(TEXT("FleshCubeTestMesh"))
			, RestCollection(InRestCollection)
			, NumPoints(InRestCollection ? InRestCollection->NumElements(FGeometryCollection::VerticesGroup) : 0)
		{
		}

		void SetComponentToWorldTransform(const FTransform& InTransform) { ComponentToWorldTransform = InTransform; }

		virtual int32 GetNumLODs() const override { return 1; }
		virtual int32 GetLODIndex() const override { return 0; }
		virtual int32 GetOwnerLODIndex(int32 InLODIndex) const override { return InLODIndex; }
		virtual bool IsValidLODIndex(int32 InLODIndex) const override { return InLODIndex == 0; }
		virtual int32 GetNumPoints(int32 InLODIndex) const override { return IsValidLODIndex(InLODIndex) ? NumPoints : 0; }
		virtual int32 GetNumPatternPoints(int32 InLODIndex) const override { return 0; }
		virtual TConstArrayView<FVector3f> GetPositions(int32 InLODIndex) const override { return TConstArrayView<FVector3f>(); }
		virtual TConstArrayView<FVector2f> GetPatternPositions(int32 InLODIndex) const override { return TConstArrayView<FVector2f>(); }
		virtual TConstArrayView<FVector3f> GetNormals(int32 InLODIndex) const override { return TConstArrayView<FVector3f>(); }
		virtual TConstArrayView<uint32> GetIndices(int32 InLODIndex) const override { return TConstArrayView<uint32>(); }
		virtual TConstArrayView<uint32> GetPatternIndices(int32 InLODIndex) const override { return TConstArrayView<uint32>(); }
		virtual TConstArrayView<uint32> GetPatternToWeldedIndices(int32 InLODIndex) const override { return TConstArrayView<uint32>(); }
		virtual TArray<FName> GetWeightMapNames(int32 InLODIndex) const override { return TArray<FName>(); }
		virtual TMap<FString, int32> GetWeightMapIndices(int32 InLODIndex) const override { return TMap<FString, int32>(); }
		virtual TArray<TConstArrayView<Chaos::FRealSingle>> GetWeightMaps(int32 InLODIndex) const override { return TArray<TConstArrayView<Chaos::FRealSingle>>(); }
		virtual TMap<FString, const TSet<int32>*> GetVertexSets(int32 InLODIndex) const override { return TMap<FString, const TSet<int32>*>(); }
		virtual TMap<FString, const TSet<int32>*> GetFaceSets(int32 InLODIndex) const override { return TMap<FString, const TSet<int32>*>(); }
		virtual TMap<FString, TConstArrayView<int32>> GetFaceIntMaps(int32 InLODIndex) const override { return TMap<FString, TConstArrayView<int32>>(); }
		virtual TArray<TConstArrayView<TTuple<int32, int32, float>>> GetTethers(int32 InLODIndex, bool bUseGeodesicTethers) const override { return TArray<TConstArrayView<TTuple<int32, int32, float>>>(); }
		virtual int32 GetReferenceBoneIndex() const override { return INDEX_NONE; }
		virtual FTransform GetReferenceBoneTransform() const override { return FTransform::Identity; }
		virtual const TArray<FTransform>& GetBoneTransforms() const override { return BoneTransforms; }
		virtual const FTransform& GetComponentToWorldTransform() const override { return ComponentToWorldTransform; }
		virtual const TArray<FMatrix44f>& GetRefToLocalMatrices() const override { return RefToLocalMatrices; }
		virtual TConstArrayView<int32> GetBoneMap() const override { return TConstArrayView<int32>(); }
		virtual TConstArrayView<FClothVertBoneData> GetBoneData(int32 InLODIndex) const override { return TConstArrayView<FClothVertBoneData>(); }
		virtual TConstArrayView<FMeshToMeshVertData> GetTransitionUpSkinData(int32 InLODIndex) const override { return TConstArrayView<FMeshToMeshVertData>(); }
		virtual TConstArrayView<FMeshToMeshVertData> GetTransitionDownSkinData(int32 InLODIndex) const override { return TConstArrayView<FMeshToMeshVertData>(); }

		virtual TSharedPtr<const FManagedArrayCollection> GetManagedArrayCollection(int32 InLODIndex) const override
		{
			return IsValidLODIndex(InLODIndex) ? RestCollection : TSharedPtr<const FManagedArrayCollection>();
		}

	private:
		TSharedPtr<const FManagedArrayCollection> RestCollection;
		int32 NumPoints = 0;
		FTransform ComponentToWorldTransform = FTransform::Identity;
		TArray<FTransform> BoneTransforms;
		TArray<FMatrix44f> RefToLocalMatrices;
	};

	/** Empty flesh config property collection; tests add the model keys they exercise. */
	inline TSharedPtr<FManagedArrayCollection> MakeFleshCubePropertyCollection()
	{
		TSharedPtr<FManagedArrayCollection> Collection = MakeShared<FManagedArrayCollection>();
		Chaos::Softs::FCollectionPropertyMutableFacade(Collection).DefineSchema();
		return Collection;
	}

	/** Owns a flesh deformable with its mesh and config; declare it before the scene so it outlives the solver teardown. */
	struct FFleshCubeTestDeformable
	{
		FFleshCubeTestDeformable(const TSharedPtr<const FManagedArrayCollection>& InRestCollection, const TSharedPtr<const FManagedArrayCollection>& InPropertyCollection, uint32 GroupId = 0)
			: RestCollection(InRestCollection)
			, Mesh(InRestCollection)
			, Config(TArray<TSharedPtr<const FManagedArrayCollection>>({ InPropertyCollection }))
			, Flesh(&Config, &Mesh, TArray<Chaos::FDeformableSimulationCollider*>(), GroupId)
		{
		}

		TSharedPtr<const FManagedArrayCollection> RestCollection;
		FFleshCubeTestMesh Mesh;
		Chaos::FDeformableSimulationConfig Config;
		Chaos::FDeformableSimulationFlesh Flesh;
	};
}
