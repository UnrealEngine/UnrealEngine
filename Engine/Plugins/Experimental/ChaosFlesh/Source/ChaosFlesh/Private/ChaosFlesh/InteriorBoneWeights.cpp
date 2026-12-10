// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosFlesh/InteriorBoneWeights.h"

#include "Algo/Sort.h"
#include "Chaos/Math/Krylov.h"
#include "Chaos/Math/Poisson.h"
#include "Chaos/Utilities.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "GeometryCollection/Facades/CollectionVertexBoneWeightsFacade.h"
#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Math/IntVector.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"

namespace ChaosFlesh
{
	namespace InteriorBoneWeightsPrivate
	{
		static int32 FindRoot(TArray<int32>& Parent, int32 Vertex)
		{
			while (Parent[Vertex] != Vertex)
			{
				Parent[Vertex] = Parent[Parent[Vertex]];
				Vertex = Parent[Vertex];
			}
			return Vertex;
		}

		struct FComponent
		{
			TArray<int32> Vertices;
			TArray<int32> Tetrahedra;
		};

		// Connected components of the tetrahedral mesh (over tetrahedron vertices).
		static TArray<FComponent> FindComponents(int32 NumVertices, TConstArrayView<FIntVector4> Tetrahedra)
		{
			TArray<int32> Parent;
			Parent.Init(INDEX_NONE, NumVertices);
			for (const FIntVector4& Tet : Tetrahedra)
			{
				for (int32 Corner = 0; Corner < 4; ++Corner)
				{
					if (Parent.IsValidIndex(Tet[Corner]) && Parent[Tet[Corner]] == INDEX_NONE)
					{
						Parent[Tet[Corner]] = Tet[Corner];
					}
				}
				for (int32 Corner = 1; Corner < 4; ++Corner)
				{
					if (Parent.IsValidIndex(Tet[0]) && Parent.IsValidIndex(Tet[Corner]))
					{
						const int32 RootA = FindRoot(Parent, Tet[0]);
						const int32 RootB = FindRoot(Parent, Tet[Corner]);
						if (RootA != RootB)
						{
							Parent[RootB] = RootA;
						}
					}
				}
			}
			TMap<int32, int32> RootToComponent;
			TArray<FComponent> Components;
			for (int32 Vertex = 0; Vertex < NumVertices; ++Vertex)
			{
				if (Parent[Vertex] != INDEX_NONE)
				{
					const int32 Root = FindRoot(Parent, Vertex);
					int32& ComponentIndex = RootToComponent.FindOrAdd(Root, INDEX_NONE);
					if (ComponentIndex == INDEX_NONE)
					{
						ComponentIndex = Components.AddDefaulted();
					}
					Components[ComponentIndex].Vertices.Add(Vertex);
				}
			}
			for (int32 TetIndex = 0; TetIndex < Tetrahedra.Num(); ++TetIndex)
			{
				const FIntVector4& Tet = Tetrahedra[TetIndex];
				if (Parent.IsValidIndex(Tet[0]) && Parent.IsValidIndex(Tet[1]) && Parent.IsValidIndex(Tet[2]) && Parent.IsValidIndex(Tet[3]))
				{
					Components[RootToComponent[FindRoot(Parent, Tet[0])]].Tetrahedra.Add(TetIndex);
				}
			}
			return Components;
		}

		struct FLaplaceMesh
		{
			TArray<FIntVector4> Mesh;
			TArray<TArray<int32>> IncidentElements;
			TArray<TArray<int32>> IncidentElementsLocalIndex;
			TArray<float> DeInverse;
			TArray<float> Measure;
		};

		// Laplace solve with the constrained vertices held at their values, set up as Chaos::ComputeFiberField does.
		static void SolveLaplace(const FLaplaceMesh& LaplaceMesh, TConstArrayView<int32> Constrained, TConstArrayView<float> ConstrainedValues,
			int32 MaxIterations, float Tolerance, TArray<float>& OutValues)
		{
			auto Project = [Constrained](TArray<float>& Values)
			{
				for (const int32 Index : Constrained)
				{
					Values[Index] = 0.f;
				}
			};
			auto Multiply = [&LaplaceMesh, &Project](TArray<float>& Out, const TArray<float>& In)
			{
				TArray<float> Projected = In;
				Project(Projected);
				Chaos::Laplacian(LaplaceMesh.Mesh, LaplaceMesh.IncidentElements, LaplaceMesh.IncidentElementsLocalIndex, LaplaceMesh.DeInverse, LaplaceMesh.Measure, Projected, Out);
				Project(Out);
			};

			TArray<float> Boundary;
			Boundary.Init(0.f, OutValues.Num());
			for (int32 Index = 0; Index < Constrained.Num(); ++Index)
			{
				Boundary[Constrained[Index]] = ConstrainedValues[Index];
			}
			TArray<float> MinusResidual;
			Chaos::Laplacian(LaplaceMesh.Mesh, LaplaceMesh.IncidentElements, LaplaceMesh.IncidentElementsLocalIndex, LaplaceMesh.DeInverse, LaplaceMesh.Measure, Boundary, MinusResidual);
			Project(MinusResidual);
			TArray<float> MinusDelta;
			MinusDelta.Init(0.f, OutValues.Num());
			Chaos::LanczosCG(Multiply, MinusDelta, MinusResidual, MaxIterations, Tolerance, false);
			for (int32 Index = 0; Index < OutValues.Num(); ++Index)
			{
				OutValues[Index] = Boundary[Index] - MinusDelta[Index];
			}
		}
	}

	FInteriorBoneWeightsStats FillInteriorBoneWeights(FManagedArrayCollection& Collection, const FInteriorBoneWeightsParams& Params)
	{
		using namespace InteriorBoneWeightsPrivate;

		FInteriorBoneWeightsStats Stats;
		const TManagedArray<FVector3f>* const Vertex = Collection.FindAttribute<FVector3f>("Vertex", FGeometryCollection::VerticesGroup);
		const TManagedArray<FIntVector4>* const Tetrahedron = Collection.FindAttribute<FIntVector4>("Tetrahedron", "Tetrahedral");
		GeometryCollection::Facades::FVertexBoneWeightsFacade BoneWeights(Collection);
		if (!Vertex || !Tetrahedron || !BoneWeights.IsValid())
		{
			return Stats;
		}
		const TManagedArray<TArray<int32>>& BoneIndices = BoneWeights.GetBoneIndices();
		const TManagedArray<TArray<float>>& BoneWeightValues = BoneWeights.GetBoneWeights();
		const int32 NumVertices = Vertex->Num();

		// Normalized existing weights per vertex; empty when the vertex has no positive weight.
		TArray<TMap<int32, float>> KnownWeights;
		KnownWeights.SetNum(NumVertices);
		for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
		{
			float Sum = 0.f;
			for (int32 Influence = 0; Influence < BoneIndices[VertexIndex].Num() && Influence < BoneWeightValues[VertexIndex].Num(); ++Influence)
			{
				if (BoneWeightValues[VertexIndex][Influence] > 0.f)
				{
					KnownWeights[VertexIndex].FindOrAdd(BoneIndices[VertexIndex][Influence]) += BoneWeightValues[VertexIndex][Influence];
					Sum += BoneWeightValues[VertexIndex][Influence];
				}
			}
			for (TPair<int32, float>& Weight : KnownWeights[VertexIndex])
			{
				Weight.Value /= Sum;
			}
		}

		const TArray<FComponent> Components = FindComponents(NumVertices, Tetrahedron->GetConstArray());
		for (const FComponent& Component : Components)
		{
			TArray<int32> FreeLocal;
			TArray<int32> ConstrainedLocal;
			TArray<int32> ComponentBones;
			for (int32 LocalIndex = 0; LocalIndex < Component.Vertices.Num(); ++LocalIndex)
			{
				const TMap<int32, float>& Known = KnownWeights[Component.Vertices[LocalIndex]];
				if (Known.IsEmpty())
				{
					FreeLocal.Add(LocalIndex);
				}
				else
				{
					ConstrainedLocal.Add(LocalIndex);
					for (const TPair<int32, float>& Weight : Known)
					{
						ComponentBones.AddUnique(Weight.Key);
					}
				}
			}
			if (FreeLocal.IsEmpty())
			{
				continue;
			}
			if (ConstrainedLocal.IsEmpty())
			{
				Stats.NumUnreached += FreeLocal.Num();
				++Stats.NumUnreachedComponents;
				continue;
			}

			TMap<int32, int32> GlobalToLocal;
			TArray<FVector3f> LocalX;
			LocalX.Reserve(Component.Vertices.Num());
			for (int32 LocalIndex = 0; LocalIndex < Component.Vertices.Num(); ++LocalIndex)
			{
				GlobalToLocal.Add(Component.Vertices[LocalIndex], LocalIndex);
				LocalX.Add((*Vertex)[Component.Vertices[LocalIndex]]);
			}
			FLaplaceMesh LaplaceMesh;
			TArray<TArray<int32>> MeshIndices;
			LaplaceMesh.Mesh.Reserve(Component.Tetrahedra.Num());
			MeshIndices.Reserve(Component.Tetrahedra.Num());
			for (const int32 TetIndex : Component.Tetrahedra)
			{
				const FIntVector4& Tet = (*Tetrahedron)[TetIndex];
				const FIntVector4 LocalTet(GlobalToLocal[Tet[0]], GlobalToLocal[Tet[1]], GlobalToLocal[Tet[2]], GlobalToLocal[Tet[3]]);
				LaplaceMesh.Mesh.Add(LocalTet);
				MeshIndices.Add({ LocalTet[0], LocalTet[1], LocalTet[2], LocalTet[3] });
			}
			LaplaceMesh.IncidentElements = Chaos::Utilities::ComputeIncidentElements(MeshIndices, &LaplaceMesh.IncidentElementsLocalIndex);
			Chaos::ComputeDeInverseAndElementMeasures(LaplaceMesh.Mesh, LocalX, LaplaceMesh.DeInverse, LaplaceMesh.Measure);

			// Harmonic weight per bone; the free vertices' influences are gathered across the bone solves.
			TArray<TArray<TPair<int32, float>>> FreeInfluences;
			FreeInfluences.SetNum(FreeLocal.Num());
			TArray<float> ConstrainedValues;
			ConstrainedValues.SetNumUninitialized(ConstrainedLocal.Num());
			TArray<float> Solution;
			for (const int32 Bone : ComponentBones)
			{
				for (int32 Index = 0; Index < ConstrainedLocal.Num(); ++Index)
				{
					const float* const Weight = KnownWeights[Component.Vertices[ConstrainedLocal[Index]]].Find(Bone);
					ConstrainedValues[Index] = Weight ? *Weight : 0.f;
				}
				Solution.SetNumZeroed(Component.Vertices.Num());
				SolveLaplace(LaplaceMesh, ConstrainedLocal, ConstrainedValues, Params.MaxIterations, Params.Tolerance, Solution);
				for (int32 Index = 0; Index < FreeLocal.Num(); ++Index)
				{
					const float Value = FMath::Clamp(Solution[FreeLocal[Index]], 0.f, 1.f);
					if (Value > 0.f)
					{
						FreeInfluences[Index].Add({ Bone, Value });
					}
				}
			}

			TArray<int32> Indices;
			TArray<float> Weights;
			for (int32 Index = 0; Index < FreeLocal.Num(); ++Index)
			{
				TArray<TPair<int32, float>>& Influences = FreeInfluences[Index];
				if (Influences.IsEmpty())
				{
					++Stats.NumUnreached;
					continue;
				}
				Algo::Sort(Influences, [](const TPair<int32, float>& A, const TPair<int32, float>& B) { return A.Value > B.Value || (A.Value == B.Value && A.Key < B.Key); });
				// The strongest influence is always kept so every reached vertex gets weights.
				int32 NumKept = 1;
				while (NumKept < Influences.Num() && NumKept < FMath::Max(Params.MaxInfluences, 1) && Influences[NumKept].Value >= Params.MinWeight)
				{
					++NumKept;
				}
				float Sum = 0.f;
				for (int32 Influence = 0; Influence < NumKept; ++Influence)
				{
					Sum += Influences[Influence].Value;
				}
				Indices.Reset();
				Weights.Reset();
				for (int32 Influence = 0; Influence < NumKept; ++Influence)
				{
					Indices.Add(Influences[Influence].Key);
					Weights.Add(Influences[Influence].Value / Sum);
				}
				BoneWeights.ModifyBoneWeight(Component.Vertices[FreeLocal[Index]], Indices, Weights);
				++Stats.NumFilled;
			}
		}
		return Stats;
	}
}
