// Copyright Epic Games, Inc. All Rights Reserved.

#include "Skeletonization/MeshMedialAxisSampling.h"

#include <atomic>

#include "VertexConnectedComponents.h"
#include "MeshAdapter.h"
#include "MeshAdapter/MeshVertexNormals.h"

#include "DynamicMesh/DynamicBoneAttribute.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicVertexSkinWeightsAttribute.h"

#include "Util/SizedDisjointSet.h"

// Include Eigen/Dense for a 4x4 matrix solve
#if defined(_MSC_VER) && USING_CODE_ANALYSIS
#pragma warning(push)
#pragma warning(disable : 6011)
#pragma warning(disable : 6387)
#pragma warning(disable : 6313)
#pragma warning(disable : 6294)
#endif
PRAGMA_DEFAULT_VISIBILITY_START
THIRD_PARTY_INCLUDES_START
#include <Eigen/Dense>
THIRD_PARTY_INCLUDES_END
PRAGMA_DEFAULT_VISIBILITY_END
#if defined(_MSC_VER) && USING_CODE_ANALYSIS
#pragma warning(pop)
#endif

namespace UE::Geometry::MedialAxis
{

	template<typename MeshType>
	FMedialSkeleton FSkeletonViaSampling::ComputeSkeleton(
		const TMeshAABBTree3<MeshType>& MeshBVH, 
		TFunctionRef<FVector3d(int32)> GetVertexNormal, 
		TFunctionRef<int32(int32)> VIDtoWeldVIDFn, 
		const TFastWindingTree<MeshType>* MeshFWTree)
	{
		using FEigMat4 = Eigen::Matrix4d;
		using FEigVec4 = Eigen::Vector4d;
		
		FMedialSkeleton Result;

		const MeshType& Mesh = *MeshBVH.GetMesh();
		if (Mesh.TriangleCount() == 0)
		{
			return Result;
		}

		// Get mapping from vertex IDs to coincident triangles, accounting for any welding
		TArray<TArray<int32, TInlineAllocator<8>>> VIDtoTIDs, VIDtoNbrVIDs;
		VIDtoTIDs.SetNum(Mesh.MaxVertexID());
		VIDtoNbrVIDs.SetNum(Mesh.MaxVertexID());
		for (int32 TID = 0; TID < Mesh.MaxTriangleID(); ++TID)
		{
			if (Mesh.IsTriangle(TID))
			{
				FIndex3i Tri = Mesh.GetTriangle(TID);
				Tri.A = VIDtoWeldVIDFn(Tri.A);
				Tri.B = VIDtoWeldVIDFn(Tri.B);
				Tri.C = VIDtoWeldVIDFn(Tri.C);
				for (int32 PrevIdx = 2, Idx = 0; Idx < 3; PrevIdx = Idx++)
				{

					VIDtoTIDs[Tri[Idx]].Add(TID);
					VIDtoNbrVIDs[Tri[Idx]].AddUnique(Tri[PrevIdx]);
					VIDtoNbrVIDs[Tri[PrevIdx]].AddUnique(Tri[Idx]);
				}
			}
		}

		// Simple enum to track which vertices are valid (exist in the mesh and are referenced by triangles) and have non-zero-radius medial spheres
		enum EVertexState : uint8
		{
			// unreferenced / not valid
			Skip = 0,
			// valid but failed to find a plausible medial sphere, don't use as source
			NoMedialSphere,
			// fully valid, incl. with a medial sphere
			Valid
		};
		TArray<EVertexState> VertexState; // track whether a vertex ID is valid and has an associated sphere
		VertexState.SetNumZeroed(Mesh.MaxVertexID());

		TArray<bool> AddedVertexSphere; // track whether we've already used a given seed vertex
		AddedVertexSphere.SetNumZeroed(Mesh.MaxVertexID());

		TArray<FSphere> VtxMedialSpheres; // computed initial/seed spheres per vertex
		double InitialRadius = MeshBVH.GetBoundingBox().MaxDim();

		// Pre-compute a medial sphere per-vertex (or a tag indicating where we couldn't find a sphere)
		VtxMedialSpheres.SetNumUninitialized(Mesh.MaxVertexID());
		const double FailedMedialSphereThreshold = FMath::Max(FMathd::ZeroTolerance, ShrinkMedial.RadiusThreshold);
		ParallelFor(Mesh.MaxVertexID(), 
			[&MeshBVH, &Mesh, &VIDtoWeldVIDFn, &VIDtoNbrVIDs, this, &VtxMedialSpheres, &VertexState, InitialRadius, FailedMedialSphereThreshold, &GetVertexNormal]
			(int32 VID)
		{
			if (Mesh.IsVertex(VID) && VIDtoWeldVIDFn(VID) == VID && !VIDtoNbrVIDs[VID].IsEmpty())
			{
				double LocalFindRadius = InitialRadius;
				FVector3d P = Mesh.GetVertex(VID), N = GetVertexNormal(VID);
				bool bHotStart = ShrinkMedial.FindLocalMinCurvatureRadius(Mesh, P, N, VIDtoNbrVIDs[VID], LocalFindRadius);
				VtxMedialSpheres[VID] = ShrinkMedial.FindWithImplicitWeld(MeshBVH, VID, VIDtoWeldVIDFn, P, N, bHotStart, LocalFindRadius);
				VertexState[VID] = VtxMedialSpheres[VID].W > FailedMedialSphereThreshold ? EVertexState::Valid : EVertexState::NoMedialSphere;
			}
		});

		VIDtoNbrVIDs.Empty(); // Not used after this point

		// Start with the biggest medial sphere
		int32 BiggestSphereIdx = INDEX_NONE;
		double BigSphereRad = -1;
		for (int32 VID = 0; VID < Mesh.MaxVertexID(); ++VID)
		{
			if (VertexState[VID] == EVertexState::Valid && VtxMedialSpheres[VID].W > BigSphereRad)
			{
				BigSphereRad = VtxMedialSpheres[VID].W;
				BiggestSphereIdx = VID;
			}
		}
		// Early out if there were no valid medial spheres found
		if (BiggestSphereIdx == INDEX_NONE)
		{
			return Result;
		}

		// Initialize clustering with the found largest sphere, mapping all vertices to that sphere
		Result.Spheres.SetNum(1);
		Result.Spheres[0] = VtxMedialSpheres[BiggestSphereIdx];
		Result.VIDtoClusterIndex.SetNumUninitialized(Mesh.MaxVertexID());
		for (int32 VID = 0; VID < Result.VIDtoClusterIndex.Num(); ++VID)
		{
			Result.VIDtoClusterIndex[VID] = VertexState[VID] == EVertexState::Skip ? INDEX_NONE : 0;
		}


		/// Arrays for tracking clusters and associated stats, will be re-used across multiple iterations below

		TArray<double> MaxErrInCluster; // indexed by cluster ID (i.e., sphere index)
		TArray<int32> MaxErrVertInCluster; // 1:1 with MaxErrInCluster
		TArray<int32> ClusterSize; // number of vertices in a cluster
		TArray<int32> RemapClusters; // used to remap cluster indices during a cluster deletion pass
		TArray<int32> ClusterVertStarts, VertsByCluster, ClustersToUpdate;
		// used to track which clusters should 'sleep' (not be optimized) b/c they haven't added or removed any vertices recently
		TArray<std::atomic<int8>> FullPassesToUpdateCluster;
		FullPassesToUpdateCluster.SetNum(1);
		FullPassesToUpdateCluster[0] = OptimizeSpheresForIterationsPostClusterChange;
		VertsByCluster.SetNumUninitialized(Mesh.MaxVertexID());
		Result.ClusterNeighbors.SetNum(1);
		TArray<int32> ClusterIndicesToSplitHeap; // tracks candidate cluster indices to split (ordered via heap)
		TArray<bool> HasSplitNbr;
		TArray<TArray<int32, TInlineAllocator<3>>> ShouldSplitClusterEdge;
		TArray<FMedialSkeleton::FNbrArray> ClusterNbrNbrs; // Stores neighbors-of-neighbors per cluster (excluding the cluster itself)


		// Helper to compute cluster sizes based on current VIDtoClusterIndex assignments
		auto UpdateClusterSize = [](const MeshType& Mesh, FMedialSkeleton& Result, TArray<int32>& OutClusterSize)
		{
			OutClusterSize.Reset(); OutClusterSize.SetNumZeroed(Result.Spheres.Num());
			for (int32 VID = 0; VID < Mesh.MaxVertexID(); ++VID)
			{
				// Note: Don't need to check Mesh.IsVertex(VID) here, because invalid vertices will already be mapped to the INDEX_NONE cluster index
				int32 ClusterIdx = Result.VIDtoClusterIndex[VID];
				if (ClusterIdx != INDEX_NONE)
				{
					OutClusterSize[ClusterIdx]++;
				}
			}
		};

		// Helper to transform cluster neighbors to neighbors-of-neighbors
		auto BuildClusterNbrNbrs = [&Result, &ClusterNbrNbrs]()
		{
			ClusterNbrNbrs.Reset(); ClusterNbrNbrs.SetNum(Result.Spheres.Num());
			// Cluster Neighbors must be already computed
			if (!ensure(Result.Spheres.Num() == Result.ClusterNeighbors.Num()))
			{
				return;
			}
			ParallelFor(Result.Spheres.Num(), [&Result, &ClusterNbrNbrs](int32 ClusterIdx)
			{
				ClusterNbrNbrs[ClusterIdx].Append(Result.ClusterNeighbors[ClusterIdx]);
				for (int32 Nbr : Result.ClusterNeighbors[ClusterIdx])
				{
					for (int32 NbrNbr : Result.ClusterNeighbors[Nbr])
					{
						if (NbrNbr != ClusterIdx)
						{
							ClusterNbrNbrs[ClusterIdx].AddUnique(NbrNbr);
						}
					}
				}
			});
		};
		
		// Helper compute a spherical quadric error metric for a given triangle, and to sum and evaluate them for faster error calculation
		struct FSQEM
		{
			FEigMat4 A;
			FEigVec4 B;
			double C;
			FSQEM() : A(FEigMat4::Zero()), B(FEigVec4::Zero()), C(0) {}
			FSQEM(const FVector3d& Centroid, const FVector3d& Normal, double Wt)
			{
				FEigVec4 N_1(Normal.X, Normal.Y, Normal.Z, 1.);
				A = (Wt * N_1) * N_1.transpose();
				double NdP = Normal.Dot(Centroid);
				B = N_1 * (2. * NdP * Wt);
				C = NdP * NdP * Wt;
			}
			double Eval(const FSphere& Sphere)
			{
				// Compute the spherical quadric error, s^T A s - s^T B + C
				FEigVec4 S(Sphere.Center.X, Sphere.Center.Y, Sphere.Center.Z, Sphere.W);
				double Aterm = S.transpose() * A * S;
				double Bterm = S.transpose() * B;
				return Aterm - Bterm + C;
			}
			void Add(const FSQEM& Other)
			{
				A += Other.A;
				B += Other.B;
				C += Other.C;
			}
		};

		// cache the triangle normals and areas, and vertex areas and SQEMs, for use in optimization below
		TArray<FVector3f> TriNormals;
		TArray<FSQEM> VtxSQEMs;
		TArray<float> TriAreas, VtxAreas;
		double TotalArea = 0;
		TriNormals.SetNumUninitialized(Mesh.MaxTriangleID());
		TriAreas.SetNumUninitialized(Mesh.MaxTriangleID());
		VtxSQEMs.SetNumZeroed(Mesh.MaxVertexID());
		VtxAreas.SetNumZeroed(Mesh.MaxVertexID());
		for (int32 TID = 0; TID < Mesh.MaxTriangleID(); ++TID)
		{
			if (!Mesh.IsTriangle(TID))
			{
				continue;
			}

			FVector3d Centroid, Normal;
			double Area;
			TMeshQueries<MeshType>::GetTriNormalAreaCentroid(Mesh, TID, Normal, Area, Centroid);
			TotalArea += Area;
			FIndex3i Tri = Mesh.GetTriangle(TID);
			TriNormals[TID] = (FVector3f)Normal;
			TriAreas[TID] = (float)Area;
			for (int32 SubIdx = 0; SubIdx < 3; ++SubIdx)
			{
				// Note we could divide by 3 for the more logical vertex area, but would then need to divide by 3
				// when scaling triangle area contributions in a number of places below as well ...
				// In practice these 1/3 factors will cancel out in our usages
				VtxAreas[VIDtoWeldVIDFn(Tri[SubIdx])] += TriAreas[TID];
				VtxSQEMs[VIDtoWeldVIDFn(Tri[SubIdx])].Add(FSQEM(Centroid, Normal, Area));
			}
		}

		// Stop early on a fully degenerate / zero-area mesh
		if (TotalArea == 0)
		{
			return Result;
		}



		// Area-Weighted Average of face-Normal errors, using FSQEMs
		auto GetVertexAvgSquaredError = [&Mesh, &VtxSQEMs, &VtxAreas, this](int32 VID, const FSphere& Sphere) -> double
		{
			FVector3d V = Mesh.GetVertex(VID);
			double PosErr = (V - Sphere.Center).Length() - Sphere.W;
			double PosErrContrib = PosErr * PosErr * PosErrorWt;
			double NormalErrContrib = VtxAreas[VID] > 0 ? VtxSQEMs[VID].Eval(Sphere) / VtxAreas[VID] : 0.;
			return PosErrContrib + NormalErrContrib;
		};

		// Area-Weighted Average of face-Normal errors, without using FSQEM (should be equivalent to the above GetVertexAvgSquaredError, kept here for comparison -- currently this appears to be slower)
		auto GetVertexAvgSquaredError_NoSQEM = 
			[&Mesh, this, &VtxAreas, &TriNormals, &TriAreas, &VIDtoTIDs]
			(int32 VID, const FSphere& Sphere) -> double
		{
			FVector3d V = Mesh.GetVertex(VID);
			double PosErr = (V - Sphere.Center).Length() - Sphere.W;
			double TotalErr = PosErr * PosErr * PosErrorWt;
			double AreaSum = VtxAreas[VID];
			if (AreaSum > 0)
			{
				double NormalErrContrib = 0;
				for (int32 TID : VIDtoTIDs[VID])
				{
					FVector3d N = (FVector3d)TriNormals[TID];
					double SignedDist = N.Dot(V - Sphere.Center) - Sphere.W;
					NormalErrContrib += TriAreas[TID] * SignedDist * SignedDist;
				}
				TotalErr += NormalErrContrib / AreaSum;
			}
			return TotalErr;
		};

		double LastAvgError = FMathd::MaxReal;
		const double MinClusterErrorToSplitSq = MinClusterErrorToSplit * MinClusterErrorToSplit;


		// Helper to assign a vertex to the lowest-error cluster, via exhaustive search
		auto AssignVertexCluster = [&Result, &Mesh, &VertexState, &GetVertexAvgSquaredError, this, &FullPassesToUpdateCluster](int32 VID)
		{
			if (VertexState[VID] == EVertexState::Skip)
			{
				return;
			}

			int32 OrigCluster = Result.VIDtoClusterIndex[VID];

			double BestErr = GetVertexAvgSquaredError(VID, Result.Spheres[0]);
			int32 BestSphere = 0;
			for (int32 ClusterIdx = 1; ClusterIdx < Result.Spheres.Num(); ++ClusterIdx)
			{
				double Err = GetVertexAvgSquaredError(VID, Result.Spheres[ClusterIdx]);
				if (Err < BestErr)
				{
					BestErr = Err;
					BestSphere = ClusterIdx;
				}
			}
			if (BestSphere != OrigCluster)
			{
				FullPassesToUpdateCluster[BestSphere] = OptimizeSpheresForIterationsPostClusterChange;
				if (OrigCluster != INDEX_NONE)
				{
					FullPassesToUpdateCluster[OrigCluster] = OptimizeSpheresForIterationsPostClusterChange;
				}
			}
			Result.VIDtoClusterIndex[VID] = BestSphere;
		};

		// Helper to assign a vertex to the lowest-error cluster, via local search of the ClusterNbrNbrs
		auto AssignVertexCluster_LocalSearch = [&Result, &Mesh, &VertexState, &GetVertexAvgSquaredError, this, &FullPassesToUpdateCluster, &ClusterNbrNbrs, &AssignVertexCluster](int32 VID)
		{
			checkSlow(ClusterNbrNbrs.Num() == Result.Spheres.Num());
			if (VertexState[VID] == EVertexState::Skip)
			{
				return;
			}

			int32 OrigCluster = Result.VIDtoClusterIndex[VID];
			// fall back to full search for unassigned or isolated clusters
			if (OrigCluster == INDEX_NONE || ClusterNbrNbrs[OrigCluster].IsEmpty())
			{
				AssignVertexCluster(VID);
				return;
			}

			double BestErr = GetVertexAvgSquaredError(VID, Result.Spheres[OrigCluster]);
			int32 BestSphere = OrigCluster;
			for (int32 ClusterIdx : ClusterNbrNbrs[OrigCluster])
			{
				double Err = GetVertexAvgSquaredError(VID, Result.Spheres[ClusterIdx]);
				if (Err < BestErr)
				{
					BestErr = Err;
					BestSphere = ClusterIdx;
				}
			}
			if (BestSphere != OrigCluster)
			{
				FullPassesToUpdateCluster[BestSphere] = OptimizeSpheresForIterationsPostClusterChange;
				if (OrigCluster != INDEX_NONE)
				{
					FullPassesToUpdateCluster[OrigCluster] = OptimizeSpheresForIterationsPostClusterChange;
				}
			}
			Result.VIDtoClusterIndex[VID] = BestSphere;
		};

		// Helper to update cluster assignments, either via exhuastive or local search
		auto UpdateClusterAssignments = 
			[&FullPassesToUpdateCluster, &Result, &Mesh, &AssignVertexCluster_LocalSearch, &AssignVertexCluster, &VIDtoWeldVIDFn, &BuildClusterNbrNbrs, this]
			(bool bStaleClusterNeighbors)
		{
			ensure(FullPassesToUpdateCluster.Num() == Result.Spheres.Num());
			if (UseLocalClusterVertexReassignmentAtClusterCount >= 0 && Result.Spheres.Num() > UseLocalClusterVertexReassignmentAtClusterCount)
			{
				if (bStaleClusterNeighbors)
				{
					Result.ComputeClusterNeighbors(Mesh, VIDtoWeldVIDFn);
				}
				BuildClusterNbrNbrs();
				ParallelFor(Mesh.MaxVertexID(), [&AssignVertexCluster_LocalSearch](int32 VID) { AssignVertexCluster_LocalSearch(VID); });
			}
			else
			{
				ParallelFor(Mesh.MaxVertexID(), [&AssignVertexCluster](int32 VID) { AssignVertexCluster(VID); });
			}
		};

		// Helper to evaluate the cluster error at a given vertex
		// Note: ErrorScaleFactor and ForceMinError are used to force the error to be higher where an edge between clusters intersects the mesh
		//  (when using the bSplitClustersIfEdgesIntersectSurface setting)
		auto UpdateMaxError =
			[&VertexState, &AddedVertexSphere, &Result, &MaxErrInCluster, &MaxErrVertInCluster, &GetVertexAvgSquaredError]
			(int32 VID, double ErrorScaleFactor = 1., double ForcedMinError = 0.)
		{
			// Note this is skipping the vertices that have no associated sphere, 
			// since we are looking for a high-error vertex that we can add a corresponding sphere for
			if (VertexState[VID] != EVertexState::Valid)
			{
				return;
			}
			// Heuristically, we only add the medial sphere of a given vertex once, to help the algorithm avoid 'fixating' on 
			// single bad vertices and to avoid e.g. cases where the same vertex's medial sphere could be repeatedly added and removed.
			// This may not always be ideal, as the optimization could shift spheres s.t. we would want to re-add a vertex's medial sphere.
			// TODO: consider exposing this as a parameter, and/or revisiting the effect of this parameter across more inputs.
			constexpr bool bNeverReAddVertexMedialSpheres = true;
			if (bNeverReAddVertexMedialSpheres && AddedVertexSphere[VID])
			{
				return;
			}
			int32 ClusterIdx = Result.VIDtoClusterIndex[VID];
			double VtxErr = FMath::Max(ForcedMinError, GetVertexAvgSquaredError(VID, Result.Spheres[ClusterIdx]) * ErrorScaleFactor);
			if (VtxErr > MaxErrInCluster[ClusterIdx])
			{
				MaxErrInCluster[ClusterIdx] = VtxErr;
				MaxErrVertInCluster[ClusterIdx] = VID;
			}
		};

		const FAxisAlignedBox3d MaxCenterBounds = MeshBVH.GetBoundingBox();
		const double MaxRadius = MaxCenterBounds.MaxDim();
		
		int32 ItersWithoutIncrease = 0;
		bool bHasSurfaceIntersections = false;
		while (Result.Spheres.Num() < MaxSpheres)
		{
			int32 LastNumSpheres = Result.Spheres.Num();

			MaxErrInCluster.Reset(); MaxErrInCluster.SetNumZeroed(Result.Spheres.Num());
			HasSplitNbr.Reset(); HasSplitNbr.SetNumZeroed(Result.Spheres.Num());

			// Find the highest error vertex per cluster
			MaxErrVertInCluster.Init(INDEX_NONE, Result.Spheres.Num());
			
			for (int32 VID = 0; VID < Mesh.MaxVertexID(); ++VID)
			{
				UpdateMaxError(VID);
			}

			if (bSplitClustersIfEdgesIntersectSurface)
			{
				ShouldSplitClusterEdge.SetNum(Result.Spheres.Num());
				for (int32 Idx = 0; Idx < ShouldSplitClusterEdge.Num(); ++Idx)
				{
					ShouldSplitClusterEdge[Idx].Reset();
				}
				ParallelFor(Result.Spheres.Num(), [&Result, &MeshBVH, &ShouldSplitClusterEdge](int32 ClusterIdx)
				{
					FVector3d ClusterCenter = Result.Spheres[ClusterIdx].Center;
					for (int32 NbrIdx : Result.ClusterNeighbors[ClusterIdx])
					{
						if (NbrIdx > ClusterIdx)
						{
							FVector3d NbrCenter = Result.Spheres[NbrIdx].Center;
							FVector3d Dir = NbrCenter - ClusterCenter;
							double Len = Normalize(Dir);
							if (Len > 0)
							{ 
								FRay3d Ray(ClusterCenter, Dir);
								IMeshSpatial::FQueryOptions Options;
								Options.MaxDistance = Len;
								if (MeshBVH.FindNearestHitTriangle(Ray, Options) != INDEX_NONE)
								{
									ShouldSplitClusterEdge[ClusterIdx].Add(NbrIdx);
								}
							}
						}
					}
				});
				bHasSurfaceIntersections = false;
				for (int32 Idx = 0; Idx < ShouldSplitClusterEdge.Num(); ++Idx)
				{
					if (!ShouldSplitClusterEdge[Idx].IsEmpty())
					{
						bHasSurfaceIntersections = true;
						break;
					}
				}
				if (bHasSurfaceIntersections)
				{
					for (int32 TID = 0; TID < Mesh.MaxTriangleID(); ++TID)
					{
						if (!Mesh.IsTriangle(TID))
						{
							continue;
						}
						FIndex3i Tri = Mesh.GetTriangle(TID);
						Tri.A = VIDtoWeldVIDFn(Tri.A);
						Tri.B = VIDtoWeldVIDFn(Tri.B);
						Tri.C = VIDtoWeldVIDFn(Tri.C);
						for (int32 Prev = 2, Idx = 0; Idx < 3; Prev = Idx++)
						{
							FIndex2i EdgeV(Tri[Prev], Tri[Idx]);
							FIndex2i EdgeCluster(
								Result.VIDtoClusterIndex[EdgeV.A],
								Result.VIDtoClusterIndex[EdgeV.B]);
							if (EdgeCluster.A == EdgeCluster.B 
								|| !ensure(EdgeCluster.A != INDEX_NONE && EdgeCluster.B != INDEX_NONE))
							{
								continue;
							}
							EdgeCluster.Sort();
							if (ShouldSplitClusterEdge[EdgeCluster.A].Contains(EdgeCluster.B))
							{
								UpdateMaxError(EdgeV.A, ErrorScaleNearEdgeSurfaceIntersection, MinClusterErrorToSplitSq + FMathd::ZeroTolerance);
								UpdateMaxError(EdgeV.B, ErrorScaleNearEdgeSurfaceIntersection, MinClusterErrorToSplitSq + FMathd::ZeroTolerance);
							}
						}
					}
				}
			}

			// For clusters w/ max error above threshold, add the max-error vertex's medial sphere
			// (if no neighboring cluster already added a sphere, and up to a fixed number of splits)
			ClusterIndicesToSplitHeap.Reset();
			auto MaxHeapPred = [&MaxErrInCluster](int32 A, int32 B) -> bool { return MaxErrInCluster[A] > MaxErrInCluster[B]; };
			for (int32 Idx = 0; Idx < MaxErrInCluster.Num(); ++Idx)
			{
				if (MaxErrInCluster[Idx] > MinClusterErrorToSplitSq)
				{
					ClusterIndicesToSplitHeap.Add(Idx);
				}
			}
			if (ClusterIndicesToSplitHeap.IsEmpty())
			{
				break;
			}
			ClusterIndicesToSplitHeap.Heapify(MaxHeapPred);
			int32 NumSplits = 0;
			double MinErrorToSplit = MaxErrInCluster[ClusterIndicesToSplitHeap.HeapTop()] * MinFractionOfMaxErrorToSplit;
			int32 MaxNumSplits = FMath::Max(MaxSplitPerIteration, FMath::CeilToInt32(Result.Spheres.Num() * MaxSplitFractionPerIteration));
			if (MaxNumSplits <= 0) // handle case where both Max parameters were disabled (set to 0)
			{
				MaxNumSplits = ClusterIndicesToSplitHeap.Num();
			}
			while (!ClusterIndicesToSplitHeap.IsEmpty() && NumSplits < MaxNumSplits)
			{
				int32 ClusterToSplit;
				ClusterIndicesToSplitHeap.HeapPop(ClusterToSplit, MaxHeapPred, EAllowShrinking::No);
				if (MaxErrInCluster[ClusterToSplit] < MinErrorToSplit)
				{
					break;
				}
				if (!HasSplitNbr[ClusterToSplit])
				{
					int32 ClusterSourceVID = MaxErrVertInCluster[ClusterToSplit];
					AddedVertexSphere[ClusterSourceVID] = true;
					FSphere ToAdd = VtxMedialSpheres[ClusterSourceVID];
					int32 NewClusterIdx = Result.Spheres.Add(ToAdd);
					FullPassesToUpdateCluster.Emplace(OptimizeSpheresForIterationsPostClusterChange);
					checkSlow(FullPassesToUpdateCluster.Num() == Result.Spheres.Num());
					NumSplits++;
					for (int32 Nbr : Result.ClusterNeighbors[ClusterToSplit])
					{
						HasSplitNbr[Nbr] = true;
					}

					// Add new cluster as neighbor of the split cluster, so local re-clustering can find it
					Result.ClusterNeighbors[ClusterToSplit].Add(NewClusterIdx);
					Result.ClusterNeighbors.Emplace_GetRef().Add(ClusterToSplit);
					check(Result.ClusterNeighbors.Num() == Result.Spheres.Num());
				}
			}

			// If no spheres were added, stop iterating
			if (LastNumSpheres == Result.Spheres.Num())
			{
				break;
			}

			UpdateClusterAssignments(false /*bStaleClusterNeighbors, neighbors are already updated above so aren't stale here*/);

			// Delete clusters that are below a minimum size, and re-assign their vertices
			{
				UpdateClusterSize(Mesh, Result, ClusterSize);
				RemoveSmallClusters(Result, ClusterSize, RemapClusters, FullPassesToUpdateCluster, AssignVertexCluster);

				// Track the number of iterations where we delete as many spheres as we add --
				// if this happens repeatedly over multiple sequential iterations, the algorithm is likely stuck
				if (Result.Spheres.Num() > LastNumSpheres)
				{
					ItersWithoutIncrease = 0;
				}
				else
				{
					ItersWithoutIncrease++;
				}
			}

			// Build a flat array of per-cluster vertex IDs for the updated clusters
			// Transform cluster sizes into 'cluster starts' (indicating the first VID for each cluster, in the combined array)
			// Reset cluster size counts for updated clusters to use for per-cluster index tracking
			ClusterVertStarts.Reset(); ClusterVertStarts.SetNumZeroed(Result.Spheres.Num());
			ClustersToUpdate.Reset();
			for (int32 ClusterIdx = 0, ClusterStart = 0; ClusterIdx < Result.Spheres.Num(); ++ClusterIdx)
			{
				if (FullPassesToUpdateCluster[ClusterIdx] > 0)
				{
					ClustersToUpdate.Add(ClusterIdx);
					ClusterVertStarts[ClusterIdx] = ClusterStart;
					ClusterStart += ClusterSize[ClusterIdx];
					ClusterSize[ClusterIdx] = 0;
				}
			}
			// Distribute the vertex IDs to their corresponding cluster in the VertsByCluster array
			for (int32 VID = 0; VID < Mesh.MaxVertexID(); ++VID)
			{
				int32 ClusterIdx = Result.VIDtoClusterIndex[VID];
				if (ClusterIdx != INDEX_NONE && FullPassesToUpdateCluster[ClusterIdx])
				{
					VertsByCluster[ClusterVertStarts[ClusterIdx] + ClusterSize[ClusterIdx]++] = VID;
				}
			}

			// Optimize the sphere for each cluster
			ParallelFor(ClustersToUpdate.Num(),
				[this, &MeshBVH, &MeshFWTree, &Mesh, &Result, &VIDtoTIDs, &TriAreas, &TriNormals, InitialRadius, &MaxCenterBounds, MaxRadius, &FullPassesToUpdateCluster, &ClustersToUpdate, &VtxSQEMs,
				&ClusterVertStarts, &ClusterSize, &VertsByCluster](int32 ClustersToUpdateIdx)
			{
				int32 ClusterIdx = ClustersToUpdate[ClustersToUpdateIdx];
				if (!ensure(FullPassesToUpdateCluster[ClusterIdx] > 0))
				{
					return;
				}

				// optimization is not reliable if the cluster has very few vertices; better to leave the sphere as-is
				if (ClusterSize[ClusterIdx] < FMath::Max(2, MinClusterSizeToOptimize))
				{
					return;
				}
				// the plane-error part of A is just an area-weighted outer product of [N 1] with itself, same as for the SQEM metric, 
				// and doesn't depend on the sphere parameters, so we can compute it once outside of the newton iterations
				FEigMat4 A_SQEM = FEigMat4::Zero();
				for (int32 Idx = ClusterVertStarts[ClusterIdx], EndIdx = ClusterVertStarts[ClusterIdx] + ClusterSize[ClusterIdx]; Idx < EndIdx; ++Idx)
				{
					int32 VID = VertsByCluster[Idx];
					A_SQEM += VtxSQEMs[VID].A;
				}
				for (int32 Iter = 0; Iter < MaxGaussNewtonIterations; ++Iter)
				{
					FEigMat4 A = FEigMat4::Zero();
					FEigVec4 B = FEigVec4::Zero();
					for (int32 Idx = ClusterVertStarts[ClusterIdx], EndIdx = ClusterVertStarts[ClusterIdx] + ClusterSize[ClusterIdx]; Idx < EndIdx; ++Idx)
					{
						int32 VID = VertsByCluster[Idx];
						checkSlow(Result.VIDtoClusterIndex[VID] == ClusterIdx);
						FVector3d VertPos = Mesh.GetVertex(VID);
						double AreaSum = 0;
						for (int32 TID : VIDtoTIDs[VID])
						{
							double AreaWt = (double)TriAreas[TID];
							AreaSum += AreaWt;
							FVector3d TriNormal = (FVector3d)TriNormals[TID];
							FEigVec4 N_1(TriNormal.X, TriNormal.Y, TriNormal.Z, 1.);
							// Plane-error contribution to A added below via A_SQEM
							B += N_1 * (AreaWt * ((VertPos - Result.Spheres[ClusterIdx].Center).Dot((FVector3d)TriNormal) - Result.Spheres[ClusterIdx].W));
						}
						FVector3d FromCenterDir = (VertPos - Result.Spheres[ClusterIdx].Center);
						double FromCenterDist = Normalize(FromCenterDir);
						FEigVec4 D_1(FromCenterDir.X, FromCenterDir.Y, FromCenterDir.Z, 1.);
						A += D_1 * (D_1.transpose() * (AreaSum * PosErrorWt));
						B += D_1 * ((AreaSum * PosErrorWt) * (FromCenterDist - Result.Spheres[ClusterIdx].W));
					}
					A += A_SQEM;
					FEigVec4 Delta = A.ldlt().solve(B);
					if (!Delta.hasNaN())
					{
						FVector3d NewCenter = Result.Spheres[ClusterIdx].Center + FVector3d(Delta[0], Delta[1], Delta[2]);
						double NewRadius = Result.Spheres[ClusterIdx].W + Delta[3];
						
						// if the optimization starts sending the sphere off to a tiny/negative radius, a huge size or outside the input shape bounds, bail out of the optimization
						if (NewRadius <= UE_DOUBLE_SMALL_NUMBER || NewRadius > MaxRadius || !MaxCenterBounds.Contains(NewCenter))
						{
							break;
						}

						Result.Spheres[ClusterIdx].Center = NewCenter;
						Result.Spheres[ClusterIdx].W = NewRadius;

						if (Delta.squaredNorm() < GaussNewtonConvergenceThreshold * GaussNewtonConvergenceThreshold)
						{
							break;
						}
					}
					else // solve failed, stop running the optimization
					{
						break;
					}
				}
				// Project the optimized sphere to a medial sphere, via shrinking
				ShrinkMedial.Project(MeshBVH, Result.Spheres[ClusterIdx], InitialRadius, MeshFWTree);

				// Decrement the UpdatedCluster counter, so we can stop updating clusters that haven't changed recently
				if (--FullPassesToUpdateCluster[ClusterIdx] < 0)
				{
					FullPassesToUpdateCluster[ClusterIdx] = 0;
				}
			}, EParallelForFlags::Unbalanced);

			UpdateClusterAssignments(true /*bStaleClusterNeighbors, they can be stale here b/c e.g. clusters could be deleted above*/);

			// Re-compute cluster neighbors
			Result.ComputeClusterNeighbors(Mesh, VIDtoWeldVIDFn);
			if (ItersWithoutIncrease > 3)
			{
				break;
			}

			// Stop adding spheres if error stops decreasing
			if (MinErrorDelta > 0)
			{
				double AvgError = 0;
				for (int32 VID = 0; VID < Mesh.MaxVertexID(); ++VID)
				{
					if (Result.VIDtoClusterIndex[VID] != INDEX_NONE)
					{
						double AreaWt = (double)VtxAreas[VID];
						AvgError += AreaWt * GetVertexAvgSquaredError(VID, Result.Spheres[Result.VIDtoClusterIndex[VID]]);
					}
				}
				AvgError /= TotalArea;
				if (!bHasSurfaceIntersections && LastAvgError - AvgError < MinErrorDelta * MinErrorDelta)
				{
					break;
				}
				LastAvgError = AvgError;
			}

		}

		// Do a final pass of cluster assignment, filtering, and connectivity
		UpdateClusterAssignments(true /*bStaleClusterNeighbors*/);
		UpdateClusterSize(Mesh, Result, ClusterSize);
		RemoveSmallClusters(Result, ClusterSize, RemapClusters, FullPassesToUpdateCluster, AssignVertexCluster);
		Result.ComputeClusterNeighbors(Mesh, VIDtoWeldVIDFn);
		Result.ComputeClusterTriangles(Mesh, VIDtoWeldVIDFn);

		// For unassigned vertices, try to transfer the cluster assignment from the weld vertex
		for (int32 VID = 0; VID < Result.VIDtoClusterIndex.Num(); ++VID)
		{
			if (Result.VIDtoClusterIndex[VID] == INDEX_NONE)
			{
				int32 WeldVID = VIDtoWeldVIDFn(VID);
				if (Result.VIDtoClusterIndex.IsValidIndex(WeldVID) && WeldVID != VID)
				{
					Result.VIDtoClusterIndex[VID] = Result.VIDtoClusterIndex[WeldVID];
				}
			}
		}

		return Result;
	}

	template<typename MeshType>
	FMedialSkeleton FSkeletonViaSampling::ComputeSkeleton(const TMeshAABBTree3<MeshType>& MeshBVH, TFunctionRef<bool(int32)> OptionalBoundaryVertexFilter, double ImplicitVertexNormalWeldThreshold, const TFastWindingTree<MeshType>* MeshFWTree)
	{
		const MeshType& Mesh = *MeshBVH.GetMesh();

		TArray<FVector3f> Normals;
		Normals.SetNumUninitialized(Mesh.MaxVertexID());
		auto NormalFn = [&Normals](int32 VID) -> FVector3d { return (FVector3d)Normals[VID]; };
		if (ImplicitVertexNormalWeldThreshold > 0)
		{
			FVertexConnectedComponents WeldVerts(Mesh.MaxVertexID());
			WeldVerts.ConnectCloseFilteredVertices(Mesh, ImplicitVertexNormalWeldThreshold, OptionalBoundaryVertexFilter);
			// Extract the fully-compacted weld parent array, since we will access it a lot
			TArray<int32> WeldIdx;
			WeldIdx.SetNumUninitialized(Mesh.MaxVertexID());
			ParallelFor(Mesh.MaxVertexID(), [&WeldIdx, &WeldVerts](int32 VID) { WeldIdx[VID] = WeldVerts.GetComponentThreadsafe(VID); });
			MeshNormals::ComputeWeldedVertexNormals(Mesh, [&WeldIdx](int32 VID)->int32 {return WeldIdx[VID];}, Normals);
			return ComputeSkeleton(MeshBVH, NormalFn, [&WeldIdx](int32 VID)->int32 {return WeldIdx[VID];}, MeshFWTree);
		}
		else
		{
			MeshNormals::ComputeVertexNormals(Mesh, Normals);
			return ComputeSkeleton(MeshBVH, NormalFn, [](int32 VID)->int32 {return VID;}, MeshFWTree);
		}
	}

	void FSkeletonViaSampling::RemoveSmallClusters(FMedialSkeleton& Result, TArray<int32>& InOutClusterSize, 
		TArray<int32>& OutRemapClusters, 
		TArray<std::atomic<int8>>& OutUpdatedClusters,
		TFunctionRef<void(int32)> AssignVertexCluster)
	{
		const int32 MinimumClusterSize = FMath::Max(MinClusterSizeToKeep, 0);
		checkSlow(InOutClusterSize.Num() == Result.Spheres.Num());
		OutRemapClusters.Init(INDEX_NONE, Result.Spheres.Num());
		int32 ValidClusters = 0, LargestClusterIdx = 0, LargestClusterSize = -1;
		for (int32 ClusterIdx = 0; ClusterIdx < Result.Spheres.Num(); ++ClusterIdx)
		{
			if (InOutClusterSize[ClusterIdx] > LargestClusterSize)
			{
				LargestClusterSize = InOutClusterSize[ClusterIdx];
				LargestClusterIdx = ClusterIdx;
			}
			if (InOutClusterSize[ClusterIdx] < MinimumClusterSize)
			{
				OutRemapClusters[ClusterIdx] = INDEX_NONE;
			}
			else
			{
				OutRemapClusters[ClusterIdx] = ValidClusters++;
			}
		}
		// recover from edge case where all clusters were deleted, by keeping the largest cluster
		if (ValidClusters == 0)
		{
			OutRemapClusters[LargestClusterIdx] = ValidClusters++;
		}
		for (int32 ClusterIdx = 0; ClusterIdx < Result.Spheres.Num(); ++ClusterIdx)
		{
			int32 NewIdx = OutRemapClusters[ClusterIdx];
			if (NewIdx != INDEX_NONE)
			{
				Result.Spheres[NewIdx] = Result.Spheres[ClusterIdx];
				InOutClusterSize[NewIdx] = InOutClusterSize[ClusterIdx];
				OutUpdatedClusters[NewIdx] = OutUpdatedClusters[ClusterIdx].load();
			}
		}
		Result.Spheres.SetNum(ValidClusters, EAllowShrinking::No);
		InOutClusterSize.SetNum(ValidClusters, EAllowShrinking::No);
		OutUpdatedClusters.SetNum(ValidClusters, EAllowShrinking::No);
		for (int32 VID = 0; VID < Result.VIDtoClusterIndex.Num(); ++VID)
		{
			int32& ClusterIdx = Result.VIDtoClusterIndex[VID];
			if (ClusterIdx != INDEX_NONE)
			{
				ClusterIdx = OutRemapClusters[ClusterIdx];
				if (ClusterIdx == INDEX_NONE)
				{
					AssignVertexCluster(VID);
					InOutClusterSize[Result.VIDtoClusterIndex[VID]]++;
				}
			}
		}
	}

	void FMedialSkeletonToTreeSkeletonOptions::ToHierarchy(const FMedialSkeleton& InMedialSkeleton, TArray<int32>& OutParent, TArray<FTransform>& OutTransform, FMedialSkeletonToTreeSkeletonOptions Options, int32 InRootIndex,
		TArray<int32>* OutBoneIndexToMedialIndex, TArray<int32>* OutMedialIndexToBoneIndex)
	{
		using namespace UE::Geometry;

		const int32 NumClusters = InMedialSkeleton.ClusterNeighbors.Num();
		if (!ensureMsgf(NumClusters == InMedialSkeleton.Spheres.Num(), TEXT("Invalid medial skeleton data; %d spheres does not match %d cluster neighbors"), InMedialSkeleton.Spheres.Num(), NumClusters))
		{
			return;
		}

		// setup/clear output arrays
		TArray<int32> LocalIndexToMedial;
		TArray<int32>* UseIndexToMedial = OutBoneIndexToMedialIndex ? OutBoneIndexToMedialIndex : &LocalIndexToMedial;
		UseIndexToMedial->Empty(NumClusters);
		OutParent.Empty(NumClusters);
		OutTransform.Empty(NumClusters);
		if (OutMedialIndexToBoneIndex)
		{
			OutMedialIndexToBoneIndex->Empty(NumClusters);
		}

		if (NumClusters == 0)
		{
			return;
		}

		TArray<FIndex2i> Edges;
		for (int32 Source = 0; Source < NumClusters; ++Source)
		{
			for (int32 Dest : InMedialSkeleton.ClusterNeighbors[Source])
			{
				if (!ensure(InMedialSkeleton.ClusterNeighbors.IsValidIndex(Dest)))
				{
					continue;
				}
				if (Source < Dest)
				{
					Edges.Emplace(Source, Dest);
				}
			}
		}
		
		if (Options.EdgeWeightMethod == FMedialSkeletonToTreeSkeletonOptions::EEdgeWeightMethod::ArrayOrder)
		{
			Edges.Sort([](const FIndex2i& A, const FIndex2i& B) { return A.A + A.B < B.A + B.B; });
		}
		else if (Options.EdgeWeightMethod == FMedialSkeletonToTreeSkeletonOptions::EEdgeWeightMethod::AvgRadius)
		{
			Edges.Sort([&InMedialSkeleton](const FIndex2i& A, const FIndex2i& B) 
				{
					return	InMedialSkeleton.Spheres[A.A].W + InMedialSkeleton.Spheres[A.B].W > // note: greater than, so we prefer connections between larger spheres
							InMedialSkeleton.Spheres[B.A].W + InMedialSkeleton.Spheres[B.B].W;
				}
			);
		}
		else // EdgeLength
		{
			Edges.Sort([&InMedialSkeleton](const FIndex2i& A, const FIndex2i& B)
				{
					return	FVector::DistSquared(InMedialSkeleton.Spheres[A.A].Center, InMedialSkeleton.Spheres[A.B].Center) <
							FVector::DistSquared(InMedialSkeleton.Spheres[B.A].Center, InMedialSkeleton.Spheres[B.B].Center);
				}
			);
		}

		// Use a disjoint set to track the connectivity as we add one edge at a time
		FSizedDisjointSet MedialForest;
		MedialForest.Init(InMedialSkeleton.ClusterNeighbors.Num());

		// KeptNbrs will hold the subset of the medial skeleton ClusterNeighbors that form a spanning tree
		TArray<TArray<int32, TInlineAllocator<8>>> KeptNbrs;
		KeptNbrs.SetNum(NumClusters);
		for (const FIndex2i& Edge : Edges)
		{
			// add the edge only if the clusters aren't already indirectly connected by a previously-added edge
			if (MedialForest.Find(Edge.A) != MedialForest.Find(Edge.B))
			{
				MedialForest.Union(Edge.A, Edge.B);
				KeptNbrs[Edge.A].Add(Edge.B);
				KeptNbrs[Edge.B].Add(Edge.A);
			}
		}

		int32 RootIdx = InMedialSkeleton.Spheres.IsValidIndex(InRootIndex) ? InRootIndex : 0;

		if (Options.MergeDisconnectedMethod == EMergeDisconnectedMethod::ConnectClosestBones)
		{
			int32 IterLimit = NumClusters; // sanity check to avoid infinite loop, medial forest may take several iterations to merge to a single tree, but should never take more iterations than there are clusters (and typically, hopefully, much fewer!)
			while (MedialForest.GetSize(0) != NumClusters && ensure(IterLimit-- > 0))
			{
				const int32 RootTree = MedialForest.Find(RootIdx);
				struct FLinkCandidate
				{
					double DistSq;
					FIndex2i Edge;
				};
				TMap<int32, FLinkCandidate> BestLinks;
				for (int32 Idx = 0; Idx < NumClusters; ++Idx)
				{
					const int32 IdxTree = MedialForest.Find(Idx);
					if (IdxTree != RootTree)
					{
						// find the closest neighbor by brute force
						double ClosestDistSq = FMathd::MaxReal;
						if (FLinkCandidate* BestLink = BestLinks.Find(IdxTree))
						{
							ClosestDistSq = BestLink->DistSq;
						}

						int32 Closest = INDEX_NONE;
						for (int32 NbrIdx = 0; NbrIdx < NumClusters; ++NbrIdx)
						{
							// Any disconnected tree is a candidate for a new edge (not just the root tree)
							if (Idx != NbrIdx && MedialForest.Find(NbrIdx) != IdxTree)
							{
								double DSq = FVector3d::DistSquared(InMedialSkeleton.Spheres[Idx].Center, InMedialSkeleton.Spheres[NbrIdx].Center);
								if (DSq < ClosestDistSq)
								{
									ClosestDistSq = DSq;
									Closest = NbrIdx;
								}
							}
						}
						if (Closest != INDEX_NONE)
						{
							BestLinks.Add(IdxTree, FLinkCandidate{ ClosestDistSq, FIndex2i(Idx, Closest) });
						}
					}
				}
				for (const TPair<int32, FLinkCandidate>& Link : BestLinks)
				{
					MedialForest.Union(Link.Value.Edge.A, Link.Value.Edge.B);
					KeptNbrs[Link.Value.Edge.A].Add(Link.Value.Edge.B);
					KeptNbrs[Link.Value.Edge.B].Add(Link.Value.Edge.A);
				}
			}
		}

		
		FVector3d RootCenter = InMedialSkeleton.Spheres[RootIdx].Center;

		TArray<bool> Visited;
		Visited.SetNumZeroed(NumClusters);

		TArray<FIndex2i> MedialQueue;

		if (MedialForest.GetSize(RootIdx) != NumClusters)
		{
			ensure(Options.MergeDisconnectedMethod == EMergeDisconnectedMethod::AddTopLevelRoot); // should only reach here w/ this merge method; otherwise, expect we have already merged to a single root

			// add the virtual root at origin
			OutParent.Add(INDEX_NONE);
			OutTransform.Add(FTransform::Identity);
			UseIndexToMedial->Add(INDEX_NONE); // virtual root doesn't correspond to a medial skeleton cluster

			TSet<int32> SeenTrees;
			for (int32 Idx = 0; Idx < NumClusters; ++Idx)
			{
				int32 TreeIdx = MedialForest.Find(Idx);
				bool bWasInSet = false;
				SeenTrees.FindOrAdd(TreeIdx, &bWasInSet);
				if (!bWasInSet)
				{
					MedialQueue.Emplace(Idx, 0);
				}
			}
		}

		// If above multi-root handling hasn't already added to the queue, add the root
		if (MedialQueue.IsEmpty())
		{
			MedialQueue.Emplace(RootIdx, INDEX_NONE);
		}

		while (!MedialQueue.IsEmpty())
		{
			FIndex2i SrcIdxOutParent = MedialQueue.Pop(EAllowShrinking::No);
			// note: should not have already visited, because we enforced a tree structure on the graph by construction above
			if (!ensure(!Visited[SrcIdxOutParent.A]))
			{
				continue;
			}
			Visited[SrcIdxOutParent.A] = true;
			int32 OutIdx = UseIndexToMedial->Add(SrcIdxOutParent.A);
			OutParent.Add(SrcIdxOutParent.B);
			FVector3d ParentPos(0.);
			if (SrcIdxOutParent.B != INDEX_NONE && (*UseIndexToMedial)[SrcIdxOutParent.B] != INDEX_NONE)
			{
				ParentPos = InMedialSkeleton.Spheres[(*UseIndexToMedial)[SrcIdxOutParent.B]].Center;
			}
			OutTransform.Add(FTransform(InMedialSkeleton.Spheres[SrcIdxOutParent.A].Center - ParentPos));
			for (int32 Nbr : KeptNbrs[SrcIdxOutParent.A])
			{
				if (!Visited[Nbr])
				{
					MedialQueue.Emplace(Nbr, OutIdx);
				}
			}
		}

		if (OutMedialIndexToBoneIndex)
		{
			OutMedialIndexToBoneIndex->Init(INDEX_NONE, NumClusters);
			for (int32 BoneIdx = 0; BoneIdx < UseIndexToMedial->Num(); ++BoneIdx)
			{
				int32 MedialIdx = (*UseIndexToMedial)[BoneIdx];
				if (OutMedialIndexToBoneIndex->IsValidIndex(MedialIdx))
				{
					(*OutMedialIndexToBoneIndex)[MedialIdx] = BoneIdx;
				}
			}
		}
	}

	void FMedialSkeletonToTreeSkeletonOptions::ToDynamicMeshSkeleton(const FMedialSkeleton& InMedialSkeleton, FDynamicMesh3& TargetMesh, FName WeightProfileName, FMedialSkeletonToTreeSkeletonOptions Options, int32 RootIndex)
	{
		TArray<int32> BoneRemap;
		TArray<int32> Parents;
		TArray<FTransform> Poses;

		ToHierarchy(InMedialSkeleton, Parents, Poses, Options, RootIndex, nullptr, &BoneRemap);

		if (Poses.IsEmpty())
		{
			// no skeleton to add
			return;
		}

		// make sure attributes are enabled so we can add skeleton data
		TargetMesh.EnableAttributes();

		// transfer hierarchy to mesh bones
		const int32 NumBones = Parents.Num();
		FDynamicMeshAttributeSet* AttributeSet = TargetMesh.Attributes();
		{
			AttributeSet->EnableBones(NumBones);
			FDynamicMeshBoneNameAttribute* BoneNameAttrib = AttributeSet->GetBoneNames();
			FDynamicMeshBoneParentIndexAttribute* BoneParentIndices = AttributeSet->GetBoneParentIndices();
			FDynamicMeshBonePoseAttribute* BonePoses = AttributeSet->GetBonePoses();
			FDynamicMeshBoneColorAttribute* BoneColors = AttributeSet->GetBoneColors();

			for (int32 BoneIdx = 0; BoneIdx < NumBones; ++BoneIdx)
			{
				FName BoneName("Bone", BoneIdx);
				BoneNameAttrib->SetValue(BoneIdx, BoneName);
				BoneParentIndices->SetValue(BoneIdx, Parents[BoneIdx]);
				BonePoses->SetValue(BoneIdx, Poses[BoneIdx]);
				BoneColors->SetValue(BoneIdx, FVector4f::One());
			}
		}

		// Remove any existing skin weight attributes; they would generally not be compatible with the newly-created bones
		TargetMesh.Attributes()->RemoveAllSkinWeightsAttributes();
		// Add our new skin weight attribute
		FDynamicMeshVertexSkinWeightsAttribute* Attribute = new FDynamicMeshVertexSkinWeightsAttribute(&TargetMesh);
		TargetMesh.Attributes()->AttachSkinWeightsAttribute(WeightProfileName, Attribute);

		// Transfer cluster assignments as rigid weights
		using FBoneWeights = UE::AnimationCore::FBoneWeights;
		using FBoneWeight = UE::AnimationCore::FBoneWeight;
		ensureMsgf(TargetMesh.MaxVertexID() == InMedialSkeleton.VIDtoClusterIndex.Num(), TEXT("Medial skeleton does not match target mesh max ID: %d vs %d"), InMedialSkeleton.VIDtoClusterIndex.Num(), TargetMesh.MaxVertexID());
		for (int32 VID = 0; VID < InMedialSkeleton.VIDtoClusterIndex.Num(); ++VID)
		{
			if (!TargetMesh.IsVertex(VID))
			{
				continue;
			}
			int32 SourceClusterIndex = InMedialSkeleton.VIDtoClusterIndex[VID];
			if (!BoneRemap.IsValidIndex(SourceClusterIndex))
			{
				continue;
			}
			int32 BoneIndex = BoneRemap[SourceClusterIndex];
			if (!ensureMsgf(BoneIndex >= 0 && BoneIndex <= TNumericLimits<FBoneIndexType>::Max(), TEXT("Invalid bone index %d"), BoneIndex))
			{
				continue;
			}
			FBoneWeights Wts;
			Wts.SetBoneWeight(static_cast<FBoneIndexType>(BoneIndex), 1.f);
			Attribute->SetValue(VID, Wts);
		}
	}





	// Instantiate templated ComputeSkeleton methods for the supported mesh types
	template FMedialSkeleton FSkeletonViaSampling::ComputeSkeleton<FDynamicMesh3>(const TMeshAABBTree3<FDynamicMesh3>& MeshBVH, TFunctionRef<FVector3d(int32)> GetVertexNormal, TFunctionRef<int32(int32)> VIDtoWeldVIDFn, const TFastWindingTree<FDynamicMesh3>* MeshFWTree);
	template FMedialSkeleton FSkeletonViaSampling::ComputeSkeleton<FDynamicMesh3>(const TMeshAABBTree3<FDynamicMesh3>& MeshBVH, TFunctionRef<bool(int32)> OptionalBoundaryVertexFilter, double ImplicitVertexNormalWeldThreshold, const TFastWindingTree<FDynamicMesh3>* MeshFWTree);
	template FMedialSkeleton FSkeletonViaSampling::ComputeSkeleton<FTriangleMeshAdapterd>(const TMeshAABBTree3<FTriangleMeshAdapterd>& MeshBVH, TFunctionRef<FVector3d(int32)> GetVertexNormal, TFunctionRef<int32(int32)> VIDtoWeldVIDFn, const TFastWindingTree<FTriangleMeshAdapterd>* MeshFWTree);
	template FMedialSkeleton FSkeletonViaSampling::ComputeSkeleton<FTriangleMeshAdapterd>(const TMeshAABBTree3<FTriangleMeshAdapterd>& MeshBVH, TFunctionRef<bool(int32)> OptionalBoundaryVertexFilter, double ImplicitVertexNormalWeldThreshold, const TFastWindingTree<FTriangleMeshAdapterd>* MeshFWTree);
	


} // namespace UE::Geometry::MedialAxis