// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosFlesh/MuscleStreamlineReduction.h"

#include "Algo/Reverse.h"
#include "Algo/Sort.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "GeometryCollection/Facades/CollectionMuscleActivationFacade.h"
#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Math/IntVector.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"

namespace ChaosFlesh
{
	const FName MuscleStreamlineWeightAttribute("StreamlineWeight");

	namespace MuscleStreamlineReductionPrivate
	{
		using FMuscleStreamlineDataAlias = GeometryCollection::Facades::FMuscleStreamlineData;

		static int32 FindRoot(TArray<int32>& Parent, int32 Vertex)
		{
			while (Parent[Vertex] != Vertex)
			{
				Parent[Vertex] = Parent[Parent[Vertex]];
				Vertex = Parent[Vertex];
			}
			return Vertex;
		}

		// Per vertex patch id (root vertex of its connected component over tetrahedron edges) for the vertices in Indices, INDEX_NONE elsewhere.
		static TArray<int32> LabelPatches(int32 NumVertices, TConstArrayView<FIntVector4> Tetrahedra, TConstArrayView<int32> Indices)
		{
			TArray<int32> Parent;
			Parent.Init(INDEX_NONE, NumVertices);
			for (const int32 Vertex : Indices)
			{
				if (Parent.IsValidIndex(Vertex))
				{
					Parent[Vertex] = Vertex;
				}
			}
			for (const FIntVector4& Tet : Tetrahedra)
			{
				for (int32 A = 0; A < 4; ++A)
				{
					for (int32 B = A + 1; B < 4; ++B)
					{
						if (Parent.IsValidIndex(Tet[A]) && Parent.IsValidIndex(Tet[B]) && Parent[Tet[A]] != INDEX_NONE && Parent[Tet[B]] != INDEX_NONE)
						{
							const int32 RootA = FindRoot(Parent, Tet[A]);
							const int32 RootB = FindRoot(Parent, Tet[B]);
							if (RootA != RootB)
							{
								Parent[RootB] = RootA;
							}
						}
					}
				}
			}
			TArray<int32> Patch;
			Patch.Init(INDEX_NONE, NumVertices);
			for (const int32 Vertex : Indices)
			{
				if (Parent.IsValidIndex(Vertex) && Parent[Vertex] != INDEX_NONE)
				{
					Patch[Vertex] = FindRoot(Parent, Vertex);
				}
			}
			return Patch;
		}

		static void FindNearest(TConstArrayView<FVector3f> Vertices, TConstArrayView<int32> Candidates, const FVector3f& Point, int32& OutVertex, float& OutDistance)
		{
			OutVertex = INDEX_NONE;
			float BestDistanceSquared = TNumericLimits<float>::Max();
			for (const int32 Vertex : Candidates)
			{
				const float DistanceSquared = FVector3f::DistSquared(Vertices[Vertex], Point);
				if (DistanceSquared < BestDistanceSquared)
				{
					BestDistanceSquared = DistanceSquared;
					OutVertex = Vertex;
				}
			}
			OutDistance = (OutVertex != INDEX_NONE) ? FMath::Sqrt(BestDistanceSquared) : TNumericLimits<float>::Max();
		}

		// Rewrites the streamline groups with SortedKept (ascending original indices). Weights, when not empty, are written to MuscleStreamlineWeightAttribute.
		static void WriteKeptStreamlines(FManagedArrayCollection& Collection, const TArray<GeometryCollection::Facades::FMuscleStreamlineData>& Streamlines,
			TConstArrayView<int32> SortedKept, TConstArrayView<float> Weights)
		{
			using GeometryCollection::Facades::FMuscleActivationFacade;
			const int32 NumStreamlines = Collection.NumElements(FMuscleActivationFacade::StreamlineGroupName);
			const int32 NumPoints = Collection.NumElements(FMuscleActivationFacade::StreamlinePointGroupName);
			const int32 NumKept = SortedKept.Num();
			int32 NumKeptPoints = 0;
			{
				TManagedArray<int32>& MuscleIndex = Collection.ModifyAttribute<int32>(FMuscleActivationFacade::StreamlineMuscleIndex, FMuscleActivationFacade::StreamlineGroupName);
				TManagedArray<float>& RestLength = Collection.ModifyAttribute<float>(FMuscleActivationFacade::StreamlineRestLength, FMuscleActivationFacade::StreamlineGroupName);
				TManagedArray<int32>& PointStart = Collection.ModifyAttribute<int32>(FMuscleActivationFacade::StreamlinePointStart, FMuscleActivationFacade::StreamlineGroupName);
				TManagedArray<int32>& PointCount = Collection.ModifyAttribute<int32>(FMuscleActivationFacade::StreamlinePointCount, FMuscleActivationFacade::StreamlineGroupName);
				TManagedArray<FVector3f>& PointPosition = Collection.ModifyAttribute<FVector3f>(FMuscleActivationFacade::StreamlinePointPosition, FMuscleActivationFacade::StreamlinePointGroupName);
				for (int32 NewIdx = 0; NewIdx < NumKept; ++NewIdx)
				{
					const GeometryCollection::Facades::FMuscleStreamlineData& Line = Streamlines[SortedKept[NewIdx]];
					MuscleIndex[NewIdx] = Line.MuscleIndex;
					RestLength[NewIdx] = Line.RestLength;
					PointStart[NewIdx] = NumKeptPoints;
					PointCount[NewIdx] = Line.Points.Num();
					for (const FVector3f& Point : Line.Points)
					{
						PointPosition[NumKeptPoints++] = Point;
					}
				}
			}
			if (NumKept < NumStreamlines)
			{
				Collection.RemoveElements(FMuscleActivationFacade::StreamlineGroupName, NumStreamlines - NumKept, NumKept);
			}
			if (NumKeptPoints < NumPoints)
			{
				Collection.RemoveElements(FMuscleActivationFacade::StreamlinePointGroupName, NumPoints - NumKeptPoints, NumKeptPoints);
			}
			if (!Weights.IsEmpty())
			{
				TManagedArray<float>& WeightAttribute = Collection.AddAttribute<float>(MuscleStreamlineWeightAttribute, FMuscleActivationFacade::StreamlineGroupName);
				for (int32 NewIdx = 0; NewIdx < NumKept; ++NewIdx)
				{
					WeightAttribute[NewIdx] = Weights[NewIdx];
				}
			}
		}

		struct FStreamlineFeature
		{
			FVector3f Origin = FVector3f::ZeroVector;
			FVector3f Insertion = FVector3f::ZeroVector;
			FVector3f OriginDirection = FVector3f::ZeroVector;
			FVector3f InsertionDirection = FVector3f::ZeroVector;
			float RestLength = 0.f;
			int32 OriginPatch = INDEX_NONE;
			int32 InsertionPatch = INDEX_NONE;
			bool bConnected = false;
		};
	}

	TArray<int32> FilterSurfaceVertices(const FManagedArrayCollection& Collection, TConstArrayView<int32> Indices)
	{
		const TManagedArray<FIntVector4>* const Tetrahedron = Collection.FindAttribute<FIntVector4>("Tetrahedron", "Tetrahedral");
		if (!Tetrahedron)
		{
			return TArray<int32>(Indices);
		}

		// A face shared by two tetrahedra is interior; a face seen once is on the surface.
		TMap<FIntVector3, int32> FaceCount;
		FaceCount.Reserve(Tetrahedron->Num() * 4);
		static constexpr int32 FaceCorners[4][3] = { { 0, 1, 2 }, { 0, 1, 3 }, { 0, 2, 3 }, { 1, 2, 3 } };
		for (const FIntVector4& Tet : Tetrahedron->GetConstArray())
		{
			for (const int32 (&Corners)[3] : FaceCorners)
			{
				int32 Face[3] = { Tet[Corners[0]], Tet[Corners[1]], Tet[Corners[2]] };
				Algo::Sort(Face);
				++FaceCount.FindOrAdd(FIntVector3(Face[0], Face[1], Face[2]));
			}
		}
		TSet<int32> SurfaceVertices;
		for (const TPair<FIntVector3, int32>& Entry : FaceCount)
		{
			if (Entry.Value == 1)
			{
				SurfaceVertices.Add(Entry.Key.X);
				SurfaceVertices.Add(Entry.Key.Y);
				SurfaceVertices.Add(Entry.Key.Z);
			}
		}

		TArray<int32> Result;
		Result.Reserve(Indices.Num());
		for (const int32 Vertex : Indices)
		{
			if (SurfaceVertices.Contains(Vertex))
			{
				Result.Add(Vertex);
			}
		}
		return Result;
	}

	FMuscleStreamlineReductionStats ReduceMuscleStreamlines(
		FManagedArrayCollection& Collection,
		TConstArrayView<int32> OriginIndices,
		TConstArrayView<int32> InsertionIndices,
		const FMuscleStreamlineReductionParams& Params)
	{
		using namespace MuscleStreamlineReductionPrivate;
		using GeometryCollection::Facades::FMuscleActivationFacade;
		using GeometryCollection::Facades::FMuscleStreamlineData;

		FMuscleStreamlineReductionStats Stats;
		const FMuscleActivationFacade Facade(Collection);
		const int32 NumStreamlines = Facade.NumStreamlines();
		Stats.NumInput = NumStreamlines;
		Stats.NumKept = NumStreamlines;

		const TManagedArray<FVector3f>* const Vertex = Collection.FindAttribute<FVector3f>("Vertex", FGeometryCollection::VerticesGroup);
		const TManagedArray<FIntVector4>* const Tetrahedron = Collection.FindAttribute<FIntVector4>("Tetrahedron", "Tetrahedral");
		const TManagedArray<int32>* const VertexStart = Collection.FindAttribute<int32>("VertexStart", FGeometryCollection::GeometryGroup);
		const TManagedArray<int32>* const VertexCount = Collection.FindAttribute<int32>("VertexCount", FGeometryCollection::GeometryGroup);
		if (NumStreamlines == 0 || !Vertex || !Tetrahedron || !VertexStart || !VertexCount)
		{
			return Stats;
		}
		const TConstArrayView<FVector3f> Vertices = Vertex->GetConstArray();
		const int32 NumVertices = Vertices.Num();
		const TArray<int32> OriginPatch = LabelPatches(NumVertices, Tetrahedron->GetConstArray(), OriginIndices);
		const TArray<int32> InsertionPatch = LabelPatches(NumVertices, Tetrahedron->GetConstArray(), InsertionIndices);

		// Origin/insertion vertices per muscle, from the muscle's geometry vertex range.
		const int32 NumMuscles = Facade.NumMuscles();
		TArray<TArray<int32>> MuscleOrigins, MuscleInsertions;
		MuscleOrigins.SetNum(NumMuscles);
		MuscleInsertions.SetNum(NumMuscles);
		for (int32 MuscleIdx = 0; MuscleIdx < NumMuscles; ++MuscleIdx)
		{
			const int32 GeometryIdx = Facade.GetMuscleActivationData(MuscleIdx).GeometryGroupIndex;
			if (!VertexStart->IsValidIndex(GeometryIdx))
			{
				continue;
			}
			const int32 Start = (*VertexStart)[GeometryIdx];
			const int32 End = Start + (*VertexCount)[GeometryIdx];
			for (const int32 VertexIdx : OriginIndices)
			{
				if (VertexIdx >= Start && VertexIdx < End)
				{
					MuscleOrigins[MuscleIdx].Add(VertexIdx);
				}
			}
			for (const int32 VertexIdx : InsertionIndices)
			{
				if (VertexIdx >= Start && VertexIdx < End)
				{
					MuscleInsertions[MuscleIdx].Add(VertexIdx);
				}
			}
		}

		TArray<FMuscleStreamlineData> Streamlines;
		TArray<FStreamlineFeature> Features;
		Streamlines.SetNum(NumStreamlines);
		Features.SetNum(NumStreamlines);
		TArray<TArray<int32>> MuscleStreamlines;
		MuscleStreamlines.SetNum(NumMuscles);
		for (int32 LineIdx = 0; LineIdx < NumStreamlines; ++LineIdx)
		{
			Streamlines[LineIdx] = Facade.GetStreamlineData(LineIdx);
			const FMuscleStreamlineData& Line = Streamlines[LineIdx];
			if (!MuscleStreamlines.IsValidIndex(Line.MuscleIndex) || Line.Points.Num() < 2)
			{
				continue;
			}
			MuscleStreamlines[Line.MuscleIndex].Add(LineIdx);

			FStreamlineFeature& Feature = Features[LineIdx];
			const int32 NumPoints = Line.Points.Num();
			Feature.Origin = Line.Points[0];
			Feature.Insertion = Line.Points[NumPoints - 1];
			Feature.OriginDirection = (Line.Points[1] - Line.Points[0]).GetSafeNormal();
			Feature.InsertionDirection = (Line.Points[NumPoints - 2] - Line.Points[NumPoints - 1]).GetSafeNormal();
			Feature.RestLength = Line.RestLength;

			int32 NearestOrigin, NearestInsertion;
			float OriginGap, InsertionGap;
			FindNearest(Vertices, MuscleOrigins[Line.MuscleIndex], Feature.Origin, NearestOrigin, OriginGap);
			FindNearest(Vertices, MuscleInsertions[Line.MuscleIndex], Feature.Insertion, NearestInsertion, InsertionGap);
			Feature.OriginPatch = (NearestOrigin != INDEX_NONE) ? OriginPatch[NearestOrigin] : INDEX_NONE;
			Feature.InsertionPatch = (NearestInsertion != INDEX_NONE) ? InsertionPatch[NearestInsertion] : INDEX_NONE;
			Feature.bConnected = OriginGap <= Params.MaxEndGap && InsertionGap <= Params.MaxEndGap;
		}

		const float EndPointTolerance = FMath::Max(Params.EndPointTolerance, UE_KINDA_SMALL_NUMBER);
		const float EndDirectionTolerance = FMath::DegreesToRadians(FMath::Max(Params.EndDirectionTolerance, UE_KINDA_SMALL_NUMBER));
		const float RestLengthTolerance = FMath::Max(Params.RestLengthTolerance, UE_KINDA_SMALL_NUMBER);
		// Normalized distance: <= 1 when every criterion is within its tolerance.
		auto Distance = [&Features, EndPointTolerance, EndDirectionTolerance, RestLengthTolerance](int32 A, int32 B) -> float
		{
			const FStreamlineFeature& FA = Features[A];
			const FStreamlineFeature& FB = Features[B];
			const float OriginDistance = FVector3f::Dist(FA.Origin, FB.Origin) / EndPointTolerance;
			const float InsertionDistance = FVector3f::Dist(FA.Insertion, FB.Insertion) / EndPointTolerance;
			const float OriginAngle = FMath::Acos(FMath::Clamp(FA.OriginDirection | FB.OriginDirection, -1.f, 1.f)) / EndDirectionTolerance;
			const float InsertionAngle = FMath::Acos(FMath::Clamp(FA.InsertionDirection | FB.InsertionDirection, -1.f, 1.f)) / EndDirectionTolerance;
			const float LengthDifference = FMath::Abs(FA.RestLength - FB.RestLength) / (RestLengthTolerance * FMath::Max3(FA.RestLength, FB.RestLength, UE_KINDA_SMALL_NUMBER));
			return FMath::Max(FMath::Max3(OriginDistance, InsertionDistance, OriginAngle), FMath::Max(InsertionAngle, LengthDifference));
		};

		TArray<int32> KeptLines;
		TArray<float> KeptWeights;
		for (int32 MuscleIdx = 0; MuscleIdx < NumMuscles; ++MuscleIdx)
		{
			TArray<int32> Candidates;
			for (const int32 LineIdx : MuscleStreamlines[MuscleIdx])
			{
				if (Features[LineIdx].bConnected)
				{
					Candidates.Add(LineIdx);
				}
			}
			Stats.NumDisconnected += MuscleStreamlines[MuscleIdx].Num() - Candidates.Num();
			if (Candidates.IsEmpty() && !MuscleStreamlines[MuscleIdx].IsEmpty())
			{
				Candidates = MuscleStreamlines[MuscleIdx];
				Stats.NumDisconnected -= Candidates.Num();
				++Stats.NumMusclesKeptUnfiltered;
			}

			// Pairwise normalized distances; pairs across separate origin or insertion patches never merge.
			const int32 NumCandidates = Candidates.Num();
			TArray<float> PairDistance;
			PairDistance.Init(TNumericLimits<float>::Max(), NumCandidates * NumCandidates);
			for (int32 A = 0; A < NumCandidates; ++A)
			{
				for (int32 B = 0; B < NumCandidates; ++B)
				{
					const FStreamlineFeature& FA = Features[Candidates[A]];
					const FStreamlineFeature& FB = Features[Candidates[B]];
					if (FA.OriginPatch == FB.OriginPatch && FA.InsertionPatch == FB.InsertionPatch)
					{
						PairDistance[A * NumCandidates + B] = (A == B) ? 0.f : Distance(Candidates[A], Candidates[B]);
					}
				}
			}

			// Greedy cover: the streamline with the most unassigned neighbors (all within the scaled tolerance of it) represents them.
			auto Cluster = [&PairDistance, NumCandidates](float Scale, TArray<int32>& OutRepresentatives, TArray<float>& OutWeights)
			{
				OutRepresentatives.Reset();
				OutWeights.Reset();
				TArray<bool> bAssigned;
				bAssigned.Init(false, NumCandidates);
				int32 NumAssigned = 0;
				while (NumAssigned < NumCandidates)
				{
					int32 Best = INDEX_NONE;
					int32 BestCount = 0;
					for (int32 A = 0; A < NumCandidates; ++A)
					{
						if (!bAssigned[A])
						{
							int32 Count = 0;
							for (int32 B = 0; B < NumCandidates; ++B)
							{
								Count += (!bAssigned[B] && PairDistance[A * NumCandidates + B] <= Scale) ? 1 : 0;
							}
							if (Count > BestCount)
							{
								BestCount = Count;
								Best = A;
							}
						}
					}
					for (int32 B = 0; B < NumCandidates; ++B)
					{
						if (!bAssigned[B] && PairDistance[Best * NumCandidates + B] <= Scale)
						{
							bAssigned[B] = true;
							++NumAssigned;
						}
					}
					OutRepresentatives.Add(Best);
					OutWeights.Add(float(BestCount));
				}
			};

			// Widen the tolerance until the muscle fits the cap; simple muscles already fit at the base tolerance and keep fewer streamlines.
			TArray<int32> Representatives;
			TArray<float> Weights;
			float Scale = 1.f;
			Cluster(Scale, Representatives, Weights);
			constexpr float MaxScale = 1000.f;
			while (Params.MaxStreamlinesPerMuscle > 0 && Representatives.Num() > Params.MaxStreamlinesPerMuscle && Scale < MaxScale)
			{
				Scale *= 1.5f;
				Cluster(Scale, Representatives, Weights);
			}
			for (int32 Index = 0; Index < Representatives.Num(); ++Index)
			{
				KeptLines.Add(Candidates[Representatives[Index]]);
				KeptWeights.Add(Weights[Index]);
			}
		}

		// Rewrite the streamline groups with the kept streamlines, in their original order.
		TArray<int32> Order;
		Order.SetNum(KeptLines.Num());
		for (int32 Index = 0; Index < Order.Num(); ++Index)
		{
			Order[Index] = Index;
		}
		Order.Sort([&KeptLines](int32 A, int32 B) { return KeptLines[A] < KeptLines[B]; });
		TArray<int32> SortedKept;
		TArray<float> SortedWeights;
		for (const int32 Index : Order)
		{
			SortedKept.Add(KeptLines[Index]);
			SortedWeights.Add(KeptWeights[Index]);
		}
		WriteKeptStreamlines(Collection, Streamlines, SortedKept, SortedWeights);

		Stats.NumKept = SortedKept.Num();
		return Stats;
	}

	int32 RemoveShortStreamlines(FManagedArrayCollection& Collection, float MinLengthRatio)
	{
		using namespace MuscleStreamlineReductionPrivate;
		using GeometryCollection::Facades::FMuscleActivationFacade;
		using GeometryCollection::Facades::FMuscleStreamlineData;

		const FMuscleActivationFacade Facade(Collection);
		const int32 NumStreamlines = Facade.NumStreamlines();
		if (NumStreamlines == 0 || MinLengthRatio <= 0.f)
		{
			return 0;
		}

		TArray<FMuscleStreamlineData> Streamlines;
		Streamlines.SetNum(NumStreamlines);
		TMap<int32, TArray<float>> MuscleLengths;
		for (int32 LineIdx = 0; LineIdx < NumStreamlines; ++LineIdx)
		{
			Streamlines[LineIdx] = Facade.GetStreamlineData(LineIdx);
			MuscleLengths.FindOrAdd(Streamlines[LineIdx].MuscleIndex).Add(Streamlines[LineIdx].RestLength);
		}
		TMap<int32, float> MinLength;
		for (TPair<int32, TArray<float>>& Entry : MuscleLengths)
		{
			Entry.Value.Sort();
			MinLength.Add(Entry.Key, MinLengthRatio * Entry.Value[Entry.Value.Num() / 2]);
		}

		const TManagedArray<float>* const ExistingWeight = Collection.FindAttribute<float>(MuscleStreamlineWeightAttribute, FMuscleActivationFacade::StreamlineGroupName);
		TArray<int32> Kept;
		TArray<float> KeptWeights;
		for (int32 LineIdx = 0; LineIdx < NumStreamlines; ++LineIdx)
		{
			if (Streamlines[LineIdx].RestLength >= MinLength[Streamlines[LineIdx].MuscleIndex])
			{
				Kept.Add(LineIdx);
				if (ExistingWeight)
				{
					KeptWeights.Add((*ExistingWeight)[LineIdx]);
				}
			}
		}
		const int32 NumRemoved = NumStreamlines - Kept.Num();
		if (NumRemoved > 0)
		{
			WriteKeptStreamlines(Collection, Streamlines, Kept, KeptWeights);
		}
		return NumRemoved;
	}

	namespace MuscleStreamlineReductionPrivate
	{
		static float PolylineLength(TConstArrayView<FVector3f> Points)
		{
			float Length = 0.f;
			for (int32 Index = 1; Index < Points.Num(); ++Index)
			{
				Length += FVector3f::Dist(Points[Index], Points[Index - 1]);
			}
			return Length;
		}

		static TArray<FMuscleStreamlineDataAlias> ReadStreamlines(const FManagedArrayCollection& Collection)
		{
			const GeometryCollection::Facades::FMuscleActivationFacade Facade(Collection);
			TArray<FMuscleStreamlineDataAlias> Streamlines;
			Streamlines.SetNum(Facade.NumStreamlines());
			for (int32 LineIdx = 0; LineIdx < Streamlines.Num(); ++LineIdx)
			{
				Streamlines[LineIdx] = Facade.GetStreamlineData(LineIdx);
			}
			return Streamlines;
		}

		static void WriteAllStreamlines(FManagedArrayCollection& Collection, const TArray<FMuscleStreamlineDataAlias>& Streamlines)
		{
			TArray<int32> All;
			All.SetNum(Streamlines.Num());
			for (int32 Index = 0; Index < All.Num(); ++Index)
			{
				All[Index] = Index;
			}
			// The streamline and point counts can change, so both groups are grown to the new totals before the rewrite.
			using GeometryCollection::Facades::FMuscleActivationFacade;
			const int32 NumExistingLines = Collection.NumElements(FMuscleActivationFacade::StreamlineGroupName);
			if (Streamlines.Num() > NumExistingLines)
			{
				Collection.AddElements(Streamlines.Num() - NumExistingLines, FMuscleActivationFacade::StreamlineGroupName);
			}
			int32 NumPoints = 0;
			for (const FMuscleStreamlineDataAlias& Line : Streamlines)
			{
				NumPoints += Line.Points.Num();
			}
			const int32 NumExisting = Collection.NumElements(FMuscleActivationFacade::StreamlinePointGroupName);
			if (NumPoints > NumExisting)
			{
				Collection.AddElements(NumPoints - NumExisting, FMuscleActivationFacade::StreamlinePointGroupName);
			}
			const TManagedArray<float>* const Weight = Collection.FindAttribute<float>(MuscleStreamlineWeightAttribute, FMuscleActivationFacade::StreamlineGroupName);
			TArray<float> Weights = Weight ? TArray<float>(Weight->GetConstArray()) : TArray<float>();
			if (!Weights.IsEmpty())
			{
				Weights.SetNum(Streamlines.Num());
				for (int32 Index = NumExistingLines; Index < Weights.Num(); ++Index)
				{
					Weights[Index] = 1.f;
				}
			}
			WriteKeptStreamlines(Collection, Streamlines, All, Weights);
		}

		// Tetrahedral mesh walk along the piecewise constant fiber field: exact exit-face crossings, no step size.
		struct FTetWalker
		{
			TConstArrayView<FVector3f> Vertices;
			TConstArrayView<FIntVector4> Tetrahedra;
			TConstArrayView<FVector3f> FiberDirections;
			TMap<FIntVector3, TArray<int32, TInlineAllocator<2>>> FaceTets;
			TArray<TArray<int32>> VertexTets;

			static FIntVector3 FaceKey(int32 A, int32 B, int32 C)
			{
				int32 Face[3] = { A, B, C };
				Algo::Sort(Face);
				return FIntVector3(Face[0], Face[1], Face[2]);
			}

			static constexpr int32 FaceCorners[4][3] = { { 1, 2, 3 }, { 0, 2, 3 }, { 0, 1, 3 }, { 0, 1, 2 } }; // face opposite corner i

			void Build()
			{
				VertexTets.SetNum(Vertices.Num());
				FaceTets.Reserve(Tetrahedra.Num() * 2);
				for (int32 TetIdx = 0; TetIdx < Tetrahedra.Num(); ++TetIdx)
				{
					const FIntVector4& Tet = Tetrahedra[TetIdx];
					for (int32 Corner = 0; Corner < 4; ++Corner)
					{
						VertexTets[Tet[Corner]].Add(TetIdx);
						const int32 (&Face)[3] = FaceCorners[Corner];
						FaceTets.FindOrAdd(FaceKey(Tet[Face[0]], Tet[Face[1]], Tet[Face[2]])).Add(TetIdx);
					}
				}
			}

			bool Contains(int32 TetIdx, const FVector3f& Point) const
			{
				const FIntVector4& Tet = Tetrahedra[TetIdx];
				const FVector3f A = Vertices[Tet[0]], B = Vertices[Tet[1]], C = Vertices[Tet[2]], D = Vertices[Tet[3]];
				const float Volume = FVector3f::DotProduct(B - A, FVector3f::CrossProduct(C - A, D - A));
				if (FMath::Abs(Volume) <= UE_SMALL_NUMBER)
				{
					return false;
				}
				const float Tolerance = -1.0e-4f;
				const float W1 = FVector3f::DotProduct(Point - A, FVector3f::CrossProduct(C - A, D - A)) / Volume;
				const float W2 = FVector3f::DotProduct(B - A, FVector3f::CrossProduct(Point - A, D - A)) / Volume;
				const float W3 = FVector3f::DotProduct(B - A, FVector3f::CrossProduct(C - A, Point - A)) / Volume;
				return W1 >= Tolerance && W2 >= Tolerance && W3 >= Tolerance && (1.f - W1 - W2 - W3) >= Tolerance;
			}

			// Tet containing Point among the tets around the nearest of Candidates (vertices of the streamline's muscle) and their neighbors.
			int32 Locate(const FVector3f& Point, TConstArrayView<int32> Candidates) const
			{
				int32 Nearest = INDEX_NONE;
				float BestDistanceSquared = TNumericLimits<float>::Max();
				for (const int32 VertexIdx : Candidates)
				{
					const float DistanceSquared = FVector3f::DistSquared(Vertices[VertexIdx], Point);
					if (DistanceSquared < BestDistanceSquared)
					{
						BestDistanceSquared = DistanceSquared;
						Nearest = VertexIdx;
					}
				}
				if (Nearest == INDEX_NONE)
				{
					return INDEX_NONE;
				}
				TSet<int32> Visited;
				TArray<int32> Ring = VertexTets[Nearest];
				for (int32 Depth = 0; Depth < 3 && !Ring.IsEmpty(); ++Depth)
				{
					TArray<int32> Next;
					for (const int32 TetIdx : Ring)
					{
						if (Visited.Contains(TetIdx))
						{
							continue;
						}
						Visited.Add(TetIdx);
						if (Contains(TetIdx, Point))
						{
							return TetIdx;
						}
						for (int32 Corner = 0; Corner < 4; ++Corner)
						{
							Next.Append(VertexTets[Tetrahedra[TetIdx][Corner]]);
						}
					}
					Ring = MoveTemp(Next);
				}
				return INDEX_NONE;
			}

			// Walks from Point (inside TetIdx) along Sign * fiber direction until it leaves the mesh, appending each face crossing.
			// Returns false when the field vanishes or the walk does not reach the boundary within MaxSteps.
			bool WalkToBoundary(int32 TetIdx, FVector3f Point, float Sign, TArray<FVector3f>& OutPoints) const
			{
				constexpr int32 MaxSteps = 512;
				int32 EnteredFace = INDEX_NONE;
				for (int32 Step = 0; Step < MaxSteps; ++Step)
				{
					FVector3f Direction = (FiberDirections[TetIdx] * Sign).GetSafeNormal();
					const FIntVector4& Tet = Tetrahedra[TetIdx];
					if (EnteredFace != INDEX_NONE)
					{
						// A direction leading back out through the entered face slides along it instead, so the walk never leaves the tet.
						const int32 (&Face)[3] = FaceCorners[EnteredFace];
						const FVector3f A = Vertices[Tet[Face[0]]];
						FVector3f Normal = FVector3f::CrossProduct(Vertices[Tet[Face[1]]] - A, Vertices[Tet[Face[2]]] - A).GetSafeNormal();
						if (FVector3f::DotProduct(Normal, Vertices[Tet[EnteredFace]] - A) > 0.f)
						{
							Normal = -Normal;
						}
						const float Approach = FVector3f::DotProduct(Normal, Direction);
						if (Approach > 0.f)
						{
							Direction = (Direction - Approach * Normal).GetSafeNormal();
						}
					}
					if (Direction.IsNearlyZero())
					{
						return false;
					}
					float ExitDistance = TNumericLimits<float>::Max();
					int32 ExitCorner = INDEX_NONE;
					for (int32 Corner = 0; Corner < 4; ++Corner)
					{
						const int32 (&Face)[3] = FaceCorners[Corner];
						const FVector3f A = Vertices[Tet[Face[0]]], B = Vertices[Tet[Face[1]]], C = Vertices[Tet[Face[2]]];
						FVector3f Normal = FVector3f::CrossProduct(B - A, C - A).GetSafeNormal();
						if (FVector3f::DotProduct(Normal, Vertices[Tet[Corner]] - A) > 0.f)
						{
							Normal = -Normal; // outward: away from the opposite corner
						}
						const float Approach = FVector3f::DotProduct(Normal, Direction);
						if (Approach > UE_KINDA_SMALL_NUMBER && Corner != EnteredFace)
						{
							const float Distance = FMath::Max(FVector3f::DotProduct(Normal, A - Point) / Approach, 0.f);
							if (Distance < ExitDistance)
							{
								ExitDistance = Distance;
								ExitCorner = Corner;
							}
						}
					}
					if (ExitCorner == INDEX_NONE)
					{
						return false;
					}
					Point += Direction * ExitDistance;
					OutPoints.Add(Point);

					const int32 (&Face)[3] = FaceCorners[ExitCorner];
					const FIntVector3 Key = FaceKey(Tet[Face[0]], Tet[Face[1]], Tet[Face[2]]);
					const TArray<int32, TInlineAllocator<2>>* const Tets = FaceTets.Find(Key);
					const int32 NextTet = (Tets && Tets->Num() == 2) ? ((*Tets)[0] == TetIdx ? (*Tets)[1] : (*Tets)[0]) : INDEX_NONE;
					if (NextTet == INDEX_NONE)
					{
						return true; // boundary face
					}
					EnteredFace = INDEX_NONE;
					for (int32 Corner = 0; Corner < 4; ++Corner)
					{
						const int32 (&NextFace)[3] = FaceCorners[Corner];
						const FIntVector4& Next = Tetrahedra[NextTet];
						if (FaceKey(Next[NextFace[0]], Next[NextFace[1]], Next[NextFace[2]]) == Key)
						{
							EnteredFace = Corner;
						}
					}
					TetIdx = NextTet;
				}
				return false;
			}
		};
	}

	int32 ExtendStreamlineEndsToSurface(FManagedArrayCollection& Collection, TConstArrayView<int32> OriginIndices, TConstArrayView<int32> InsertionIndices, float MaxEndGap)
	{
		using namespace MuscleStreamlineReductionPrivate;
		using GeometryCollection::Facades::FMuscleActivationFacade;

		const TManagedArray<FVector3f>* const Vertex = Collection.FindAttribute<FVector3f>("Vertex", FGeometryCollection::VerticesGroup);
		const TManagedArray<FIntVector4>* const Tetrahedron = Collection.FindAttribute<FIntVector4>("Tetrahedron", "Tetrahedral");
		const TManagedArray<FVector3f>* const FiberDirection = Collection.FindAttribute<FVector3f>("FiberDirection", "Tetrahedral");
		const TManagedArray<int32>* const VertexStart = Collection.FindAttribute<int32>("VertexStart", FGeometryCollection::GeometryGroup);
		const TManagedArray<int32>* const VertexCount = Collection.FindAttribute<int32>("VertexCount", FGeometryCollection::GeometryGroup);
		if (!Vertex || !Tetrahedron || !FiberDirection || !VertexStart || !VertexCount)
		{
			return 0;
		}

		FTetWalker Walker;
		Walker.Vertices = Vertex->GetConstArray();
		Walker.Tetrahedra = Tetrahedron->GetConstArray();
		Walker.FiberDirections = FiberDirection->GetConstArray();
		Walker.Build();

		const FMuscleActivationFacade Facade(Collection);
		const int32 NumMuscles = Facade.NumMuscles();
		TArray<TArray<int32>> MuscleVertices, MuscleOrigins, MuscleInsertions;
		MuscleVertices.SetNum(NumMuscles);
		MuscleOrigins.SetNum(NumMuscles);
		MuscleInsertions.SetNum(NumMuscles);
		for (int32 MuscleIdx = 0; MuscleIdx < NumMuscles; ++MuscleIdx)
		{
			const int32 GeometryIdx = Facade.GetMuscleActivationData(MuscleIdx).GeometryGroupIndex;
			if (!VertexStart->IsValidIndex(GeometryIdx))
			{
				continue;
			}
			const int32 Start = (*VertexStart)[GeometryIdx];
			const int32 End = Start + (*VertexCount)[GeometryIdx];
			for (int32 VertexIdx = Start; VertexIdx < End; ++VertexIdx)
			{
				MuscleVertices[MuscleIdx].Add(VertexIdx);
			}
			for (const int32 VertexIdx : OriginIndices)
			{
				if (VertexIdx >= Start && VertexIdx < End)
				{
					MuscleOrigins[MuscleIdx].Add(VertexIdx);
				}
			}
			for (const int32 VertexIdx : InsertionIndices)
			{
				if (VertexIdx >= Start && VertexIdx < End)
				{
					MuscleInsertions[MuscleIdx].Add(VertexIdx);
				}
			}
		}

		auto NearestGap = [&Walker](TConstArrayView<int32> Candidates, const FVector3f& Point)
		{
			float Best = TNumericLimits<float>::Max();
			for (const int32 VertexIdx : Candidates)
			{
				Best = FMath::Min(Best, FVector3f::Dist(Walker.Vertices[VertexIdx], Point));
			}
			return Best;
		};

		TArray<FMuscleStreamlineDataAlias> Streamlines = ReadStreamlines(Collection);
		int32 NumExtended = 0;
		for (FMuscleStreamlineDataAlias& Line : Streamlines)
		{
			if (!MuscleVertices.IsValidIndex(Line.MuscleIndex) || Line.Points.Num() < 2)
			{
				continue;
			}
			const int32 MuscleIdx = Line.MuscleIndex;
			// Backward from the first point toward the origin surface; kept only when it exits next to an origin vertex.
			TArray<FVector3f> Backward;
			const int32 StartTet = Walker.Locate(Line.Points[0], MuscleVertices[MuscleIdx]);
			if (StartTet != INDEX_NONE && Walker.WalkToBoundary(StartTet, Line.Points[0], -1.f, Backward) && !Backward.IsEmpty()
				&& NearestGap(MuscleOrigins[MuscleIdx], Backward.Last()) <= MaxEndGap)
			{
				Algo::Reverse(Backward);
				Backward.Append(Line.Points);
				Line.Points = MoveTemp(Backward);
				++NumExtended;
			}
			TArray<FVector3f> Forward;
			const FVector3f LastPoint = Line.Points.Last();
			const int32 EndTet = Walker.Locate(LastPoint, MuscleVertices[MuscleIdx]);
			if (EndTet != INDEX_NONE && Walker.WalkToBoundary(EndTet, LastPoint, 1.f, Forward) && !Forward.IsEmpty()
				&& NearestGap(MuscleInsertions[MuscleIdx], Forward.Last()) <= MaxEndGap)
			{
				Line.Points.Append(Forward);
				++NumExtended;
			}
			Line.RestLength = PolylineLength(Line.Points);
		}
		WriteAllStreamlines(Collection, Streamlines);
		return NumExtended;
	}

	int32 AddInsertionSeededStreamlines(FManagedArrayCollection& Collection, TConstArrayView<int32> OriginIndices, TConstArrayView<int32> InsertionIndices, float MaxEndGap)
	{
		using namespace MuscleStreamlineReductionPrivate;
		using GeometryCollection::Facades::FMuscleActivationFacade;

		const TManagedArray<FVector3f>* const Vertex = Collection.FindAttribute<FVector3f>("Vertex", FGeometryCollection::VerticesGroup);
		const TManagedArray<FIntVector4>* const Tetrahedron = Collection.FindAttribute<FIntVector4>("Tetrahedron", "Tetrahedral");
		const TManagedArray<FVector3f>* const FiberDirection = Collection.FindAttribute<FVector3f>("FiberDirection", "Tetrahedral");
		const TManagedArray<int32>* const VertexStart = Collection.FindAttribute<int32>("VertexStart", FGeometryCollection::GeometryGroup);
		const TManagedArray<int32>* const VertexCount = Collection.FindAttribute<int32>("VertexCount", FGeometryCollection::GeometryGroup);
		if (!Vertex || !Tetrahedron || !FiberDirection || !VertexStart || !VertexCount)
		{
			return 0;
		}

		FTetWalker Walker;
		Walker.Vertices = Vertex->GetConstArray();
		Walker.Tetrahedra = Tetrahedron->GetConstArray();
		Walker.FiberDirections = FiberDirection->GetConstArray();
		Walker.Build();

		TArray<bool> bOrigin, bInsertion;
		bOrigin.Init(false, Walker.Vertices.Num());
		bInsertion.Init(false, Walker.Vertices.Num());
		for (const int32 VertexIdx : OriginIndices)
		{
			if (bOrigin.IsValidIndex(VertexIdx))
			{
				bOrigin[VertexIdx] = true;
			}
		}
		for (const int32 VertexIdx : InsertionIndices)
		{
			if (bInsertion.IsValidIndex(VertexIdx))
			{
				bInsertion[VertexIdx] = true;
			}
		}

		const FMuscleActivationFacade Facade(Collection);
		TArray<FMuscleStreamlineDataAlias> Streamlines = ReadStreamlines(Collection);
		const int32 NumExisting = Streamlines.Num();
		for (int32 MuscleIdx = 0; MuscleIdx < Facade.NumMuscles(); ++MuscleIdx)
		{
			const int32 GeometryIdx = Facade.GetMuscleActivationData(MuscleIdx).GeometryGroupIndex;
			if (!VertexStart->IsValidIndex(GeometryIdx))
			{
				continue;
			}
			const int32 Start = (*VertexStart)[GeometryIdx];
			const int32 End = Start + (*VertexCount)[GeometryIdx];
			TArray<int32> Origins, Insertions;
			for (int32 VertexIdx = Start; VertexIdx < End; ++VertexIdx)
			{
				if (bOrigin[VertexIdx])
				{
					Origins.Add(VertexIdx);
				}
				if (bInsertion[VertexIdx])
				{
					Insertions.Add(VertexIdx);
				}
			}

			// One seed per tetrahedron touching an insertion vertex (not entirely inside the insertion), as the origin seeding does at the other end.
			TSet<int32> SeedTets;
			for (const int32 VertexIdx : Insertions)
			{
				for (const int32 TetIdx : Walker.VertexTets[VertexIdx])
				{
					const FIntVector4& Tet = Walker.Tetrahedra[TetIdx];
					if (!(bInsertion[Tet[0]] && bInsertion[Tet[1]] && bInsertion[Tet[2]] && bInsertion[Tet[3]]))
					{
						SeedTets.Add(TetIdx);
					}
				}
			}
			for (const int32 TetIdx : SeedTets)
			{
				const FIntVector4& Tet = Walker.Tetrahedra[TetIdx];
				const FVector3f Seed = 0.25f * (Walker.Vertices[Tet[0]] + Walker.Vertices[Tet[1]] + Walker.Vertices[Tet[2]] + Walker.Vertices[Tet[3]]);
				TArray<FVector3f> Backward, Forward;
				if (!Walker.WalkToBoundary(TetIdx, Seed, -1.f, Backward) || !Walker.WalkToBoundary(TetIdx, Seed, 1.f, Forward) || Backward.IsEmpty() || Forward.IsEmpty())
				{
					continue;
				}
				auto Gap = [&Walker](TConstArrayView<int32> Candidates, const FVector3f& Point)
				{
					float Best = TNumericLimits<float>::Max();
					for (const int32 VertexIdx : Candidates)
					{
						Best = FMath::Min(Best, FVector3f::Dist(Walker.Vertices[VertexIdx], Point));
					}
					return Best;
				};
				if (Gap(Origins, Backward.Last()) > MaxEndGap || Gap(Insertions, Forward.Last()) > MaxEndGap)
				{
					continue;
				}
				FMuscleStreamlineDataAlias Line;
				Line.MuscleIndex = MuscleIdx;
				Algo::Reverse(Backward);
				Line.Points = MoveTemp(Backward);
				Line.Points.Add(Seed);
				Line.Points.Append(Forward);
				Line.RestLength = PolylineLength(Line.Points);
				Streamlines.Add(MoveTemp(Line));
			}
		}
		const int32 NumAdded = Streamlines.Num() - NumExisting;
		if (NumAdded > 0)
		{
			WriteAllStreamlines(Collection, Streamlines);
		}
		return NumAdded;
	}

	void ResampleStreamlines(FManagedArrayCollection& Collection, int32 NumPointsPerLine)
	{
		using namespace MuscleStreamlineReductionPrivate;
		if (NumPointsPerLine < 4)
		{
			return;
		}
		TArray<FMuscleStreamlineDataAlias> Streamlines = ReadStreamlines(Collection);
		for (FMuscleStreamlineDataAlias& Line : Streamlines)
		{
			const int32 NumPoints = Line.Points.Num();
			if (NumPoints <= NumPointsPerLine)
			{
				continue;
			}
			// The end points and their neighbors give the end directions; the interior points only matter for the length.
			TArray<FVector3f> Kept = { Line.Points[0], Line.Points[1] };
			const int32 NumInterior = NumPointsPerLine - 4;
			for (int32 InteriorIdx = 1; InteriorIdx <= NumInterior; ++InteriorIdx)
			{
				const int32 SourceIdx = 1 + FMath::RoundToInt(float(InteriorIdx) * float(NumPoints - 3) / float(NumInterior + 1));
				Kept.Add(Line.Points[SourceIdx]);
			}
			Kept.Add(Line.Points[NumPoints - 2]);
			Kept.Add(Line.Points[NumPoints - 1]);
			Line.Points = MoveTemp(Kept);
			Line.RestLength = PolylineLength(Line.Points);
		}
		WriteAllStreamlines(Collection, Streamlines);
	}
}
