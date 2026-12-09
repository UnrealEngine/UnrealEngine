// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkeletalSimplifier.h"


const int32 SkeletalSimplifier::LinearAlgebra::SymmetricMatrix::Mapping[9] = { 0, 1, 2,
                                                                               1, 3, 4,
                                                                               2, 4, 5 };



//=============
// TMeshSimplifier
//=============
template <int32 NumDenseAttrs>
SkeletalSimplifier::TMeshSimplifier<NumDenseAttrs>::TMeshSimplifier(const MeshVertType* InSrcVerts, const uint32 InNumSrcVerts,
	const uint32* InSrcIndexes, const uint32 InNumSrcIndexes,
	const float CoAlignmentLimit, const float VolumeImportanceValue, const bool VolumeConservation, const bool bEnforceBoundaries, 
	const bool bMergeCoincidentVertBones, const bool bUseLegacyAttrGradient, const bool bInDeferEdgeCosts)
	:
	coAlignmentLimit(CoAlignmentLimit),
	VolumeImportance(VolumeImportanceValue),
	bPreserveVolume(VolumeConservation),
	bCheckBoneBoundaries(bEnforceBoundaries),
	bMergeBonesOnCoincidentVerts(bMergeCoincidentVertBones),
	bUseLegacyAttrGrad(bUseLegacyAttrGradient),
	bDeferEdgeCosts(bInDeferEdgeCosts),
	MeshManager(InSrcVerts, InNumSrcVerts, InSrcIndexes, InNumSrcIndexes, bMergeCoincidentVertBones)
{

	static_assert(NumDenseAttrs <= IMeshSimplifier::DenseVecDType::Size, "The quadrics can't have room for more basic attributes than the verts have.");

	// initialize the weights to be unit
	BasicAttrWeights.Reset();

	for (int32 i = 0; i < BasicAttrWeights.Num(); ++i)
	{
		BasicAttrWeights.SetElement(i, 1.);
	}



	const int32 NumEdges = MeshManager.TotalNumEdges();

	// Allocate the edge collapse heap
	this->CollapseCostHeap.Resize(NumEdges, NumEdges);


	QuadricCache.RegisterMesh(MeshManager);
}



template <int32 NumDenseAttrs>
SkeletalSimplifier::TMeshSimplifier<NumDenseAttrs>::~TMeshSimplifier()
{
}

template <int32 NumDenseAttrs>
void SkeletalSimplifier::TMeshSimplifier<NumDenseAttrs>::SetBoundaryConstraintWeight(const double Weight)
{
	BoundaryConstraintWeight = Weight;
}

template <int32 NumDenseAttrs>
void SkeletalSimplifier::TMeshSimplifier<NumDenseAttrs>::SetAttributeWeights(const DenseVecDType& Weights)
{
	// Make sure we have enough weights for the basic attrs.
	check(Weights.Num() == MeshVertType::BasicAttrContainerType::Size());

	for (int32 i = 0; i < NumDenseAttrs; ++i)
	{
		BasicAttrWeights[i] = Weights[i];
	}

	// The quadrics have no room for the rest of the attributes, which is only the same as having room for them when they have no weight at all.
	for (int32 i = NumDenseAttrs; i < Weights.Num(); ++i)
	{
		check(Weights[i] == 0.);
	}
}

template <int32 NumDenseAttrs>
void SkeletalSimplifier::TMeshSimplifier<NumDenseAttrs>::SetSparseAttributeWeights(const SparseWeightContainerType& SparseWeights)
{
	AdditionalAttrWeights = SparseWeights;
}


template <int32 NumDenseAttrs>
void SkeletalSimplifier::TMeshSimplifier<NumDenseAttrs>::SetBoundaryLocked()
{
	MeshManager.FlagBoundary(ESimpElementFlags::SIMP_LOCKED);

}

template <int32 NumDenseAttrs>
void SkeletalSimplifier::TMeshSimplifier<NumDenseAttrs>::SetColorEdgeLocked(float ColorDistThreshold)
{

	auto IsDifferntColor = [ColorDistThreshold](const SimpVertType* ASimpVert, const SimpVertType* BSimpVert)->bool
	{
		bool Result = true;
		if (ASimpVert!=nullptr && BSimpVert != nullptr)
		{ 
			const FLinearColor& AColor = ASimpVert->vert.BasicAttributes.Color;
			const FLinearColor& BColor = BSimpVert->vert.BasicAttributes.Color;

		
			Result = (FLinearColor::Dist(AColor, BColor) > ColorDistThreshold);
		}
		return Result;
	};

	MeshManager.FlagEdges(IsDifferntColor, ESimpElementFlags::SIMP_LOCKED);


}

template <int32 NumDenseAttrs>
void SkeletalSimplifier::TMeshSimplifier<NumDenseAttrs>::SetBoxCornersLocked()
{

	MeshManager.FlagBoxCorners(ESimpElementFlags::SIMP_LOCKED);
}

template <int32 NumDenseAttrs>
void SkeletalSimplifier::TMeshSimplifier<NumDenseAttrs>::SetCollapseLog(FCollapseLog* InCollapseLog)
{
	CollapseLog = InCollapseLog;
}

template <int32 NumDenseAttrs>
void SkeletalSimplifier::TMeshSimplifier<NumDenseAttrs>::RecordEdgeCollapse(const SimpEdgeType& Edge, const EdgeUpdateTupleArray& VertexUpdateArray)
{
	checkSlow(CollapseLog != nullptr);
	checkSlow(VertexUpdateArray.Num() > 0);

	const FVector3f& Position0 = Edge.v0->vert.GetPos();
	const FVector3f& Position1 = Edge.v1->vert.GetPos();
	const FVector3f CollapsedPosition = VertexUpdateArray[0].Get<2>().GetPos();

	const FVector3f EdgeVector = Position1 - Position0;
	const float EdgeLengthSquared = EdgeVector.SizeSquared();

	FCollapseLog::FEdgeCollapse& EdgeCollapse = CollapseLog->EdgeCollapses.AddDefaulted_GetRef();
	EdgeCollapse.FirstVertexPairIndex = CollapseLog->VertexPairs.Num();
	EdgeCollapse.NumVertexPairs = VertexUpdateArray.Num();
	EdgeCollapse.Vertex0Index = static_cast<int32>(MeshManager.GetVertIndex(Edge.v0));
	EdgeCollapse.Vertex1Index = static_cast<int32>(MeshManager.GetVertIndex(Edge.v1));
	if (EdgeLengthSquared > UE_SMALL_NUMBER)
	{
		EdgeCollapse.Alpha = FMath::Clamp(FVector3f::DotProduct(CollapsedPosition - Position0, EdgeVector) / EdgeLengthSquared, 0.0f, 1.0f);
	}

	for (const EdgeUpdateTuple& EdgeUpdate : VertexUpdateArray)
	{
		const SimpVertType* Vertex0 = EdgeUpdate.Get<0>();
		const SimpVertType* Vertex1 = EdgeUpdate.Get<1>();

		FCollapseLog::FVertexPair& VertexPair = CollapseLog->VertexPairs.AddDefaulted_GetRef();
		VertexPair.Vertex0Index = (Vertex0 != nullptr) ? static_cast<int32>(MeshManager.GetVertIndex(Vertex0)) : INDEX_NONE;
		VertexPair.Vertex1Index = (Vertex1 != nullptr) ? static_cast<int32>(MeshManager.GetVertIndex(Vertex1)) : INDEX_NONE;
	}
}


template <int32 NumDenseAttrs>
void SkeletalSimplifier::TMeshSimplifier<NumDenseAttrs>::InitCosts()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SkeletalSimplifier::InitCosts);

	// The cost of an edge can't be computed in parallel, as it marks the verts and tris around the edge while it works.
	// The quadrics that the costs are computed from only read the mesh, and so can.
	QuadricCache.ComputeAllWedgeQuadrics([this](const SimpTriType& Tri) -> WedgeQuadricType
	{
		return ComputeTriQuadric(Tri);
	});

	const int32 NumEdges = MeshManager.TotalNumEdges();
	for (int i = 0; i < NumEdges; ++i)
	{
		SimpEdgeType* edgePtr = MeshManager.GetEdgePtr(i);
		double cost = ComputeEdgeCollapseCost(edgePtr);
		checkSlow(FMath::IsFinite(cost));
		CollapseCostHeap.Add(cost, i);
	}
}



template <int32 NumDenseAttrs>
FVector SkeletalSimplifier::TMeshSimplifier<NumDenseAttrs>::ComputeEdgeCollapseVertsPos(SimpEdgeType* edge, EdgeUpdateTupleArray& EdgeAndNewVertArray, TArray< WedgeQuadricType, TInlineAllocator<16> >& wedgeQuadricArray, Quadrics::FEdgeQuadric& edgeQuadric)
{

	typedef SkeletalSimplifier::Quadrics::TQuadricOptimizer<WedgeQuadricType>      OptimizerType;

	// The newVerts and quadrics are going to be populated by this function.

	checkSlow(EdgeAndNewVertArray.Num() == 0);
	checkSlow(wedgeQuadricArray.Num() == 0);

	edgeQuadric.Zero();

	SimpEdgeType* e;
	SimpVertType* v;

	OptimizerType  Optimizer;

	// The new verts are left without bones, which saves copying them for every edge whose cost is computed.
	// Bones take no part in the quadrics, and a collapse sets the bones of its new verts afterwards.
	const auto AddNewVert = [&EdgeAndNewVertArray](SimpVertType* Vert0, SimpVertType* Vert1, const MeshVertType& SourceVert)
	{
		EdgeUpdateTuple& NewVert = EdgeAndNewVertArray.Emplace_GetRef(Vert0, Vert1, MeshVertType());
		NewVert.Get<2>().CopyWithoutBones(SourceVert);
	};

	//LockVertFlags(SIMP_MARK1);

	edge->v0->EnableFlagsGroup(SIMP_MARK1);
	edge->v1->EnableFlagsGroup(SIMP_MARK1);

	// add edges
	e = edge;
	do {
		checkSlow(e == MeshManager.FindEdge(e->v0, e->v1));
		checkSlow(e->v0->adjTris.Num() > 0);
		checkSlow(e->v1->adjTris.Num() > 0);

		AddNewVert(e->v0, e->v1, e->v1->vert);

		WedgeQuadricType& quadric = wedgeQuadricArray.Emplace_GetRef(GetWedgeQuadric(e->v0));
		quadric += GetWedgeQuadric(e->v1);


		e->v0->DisableFlags(SIMP_MARK1);
		e->v1->DisableFlags(SIMP_MARK1);

		e = e->next;
	} while (e != edge);

	// add remainder verts
	v = edge->v0;
	do {
		if (v->TestFlags(SIMP_MARK1))
		{
			//newVerts.Add(v->vert);
			AddNewVert(v, nullptr, v->vert);

			wedgeQuadricArray.Add(GetWedgeQuadric(v));


			v->DisableFlags(SIMP_MARK1);
		}
		v = v->next;
	} while (v != edge->v0);

	v = edge->v1;
	do {
		if (v->TestFlags(SIMP_MARK1))
		{
			AddNewVert(nullptr, v, v->vert);

			wedgeQuadricArray.Add(GetWedgeQuadric(v));


			v->DisableFlags(SIMP_MARK1);
		}
		v = v->next;
	} while (v != edge->v1);



	checkSlow(wedgeQuadricArray.Num() <= 256);

	

	// Include EdgeQuadrics to try to keep UV seams 
	// and the like from deviating too much.
	// NB: the edge quadric will be non-zero only if the edge
	//     has a single side..
	
	v = edge->v0;
	do {
		// This includes an edge quadric for every single-sided edge that shares this vert
		edgeQuadric += GetEdgeQuadric(v);
		v = v->next;
	} while (v != edge->v0);

	v = edge->v1;
	do {
		// This includes an edge quadric for every single-sided edge that shares this vert
		edgeQuadric += GetEdgeQuadric(v);
		v = v->next;
	} while (v != edge->v1);

	// Add all the quadrics to the Optimizer
	Optimizer.AddEdgeQuadric(edgeQuadric);  // edge quadric
	for (uint32 q = 0, qMax = wedgeQuadricArray.Num(); q < qMax; ++q)
	{
		Optimizer.AddFaceQuadric(wedgeQuadricArray[q]); // vertex quadrics
	}

	// Compute the new location
	FVector newPos;
	{
		bool bLocked0 = edge->v0->TestFlags(SIMP_LOCKED);
		bool bLocked1 = edge->v1->TestFlags(SIMP_LOCKED);
		checkSlow( !( bLocked0 && bLocked1) ); // can't have both locked

		// find position
		if (bLocked0)
		{
			// v0 position
			newPos = (FVector)edge->v0->GetPos();
		}
		else if (bLocked1)
		{
			// v1 position
			newPos = (FVector)edge->v1->GetPos();
		}
		else
		{
			// optimal position
			LinearAlgebra::Vec3d OptimalPos;
			bool valid = Optimizer.Optimize(OptimalPos, bPreserveVolume, VolumeImportance);
			if (!valid)
			{
				// Couldn't find optimal so choose middle
				newPos = (FVector)(edge->v0->GetPos() + edge->v1->GetPos()) * 0.5f;
			}
			else
			{
				newPos[0] = OptimalPos[0]; 
				newPos[1] = OptimalPos[1]; 
				newPos[2] = OptimalPos[2];
			}
		}
	}

	return newPos;

}


template <int32 NumDenseAttrs>
void SkeletalSimplifier::TMeshSimplifier<NumDenseAttrs>::ComputeEdgeCollapseVerts(SimpEdgeType* edge, EdgeUpdateTupleArray& EdgeAndNewVertArray)
{
	// The newVerts are going to be populated by this function.

	checkSlow(EdgeAndNewVertArray.Num() == 0);

	// Compute the quadrics for verts and compute the new vert location.
	Quadrics::FEdgeQuadric edgeQuadric;
	TArray< WedgeQuadricType, TInlineAllocator<16> > wedgeQuadricArray;

	ComputeEdgeCollapseVertsAndQuadrics(edge, EdgeAndNewVertArray, edgeQuadric, wedgeQuadricArray);
}

template <int32 NumDenseAttrs>
void SkeletalSimplifier::TMeshSimplifier<NumDenseAttrs>::ComputeEdgeCollapseVertsAndFixBones(SimpEdgeType* edge, EdgeUpdateTupleArray& EdgeAndNewVertArray)
{
	ComputeEdgeCollapseVerts(edge, EdgeAndNewVertArray);

	// Positions of the two edges
	const SimpVertType* Vert0 = edge->v0;
	const SimpVertType* Vert1 = edge->v1;

	const FVector Pos0 = (FVector)Vert0->vert.GetPos();
	const FVector Pos1 = (FVector)Vert1->vert.GetPos();

	// Position of the collapsed vert

	const FVector CollapsedPos = (FVector)EdgeAndNewVertArray[0].Get<2>().GetPos();

	// Find edge endpoint that is closest to the collapsed vert location.

	const float DstSqr0 = FVector::DistSquared(CollapsedPos, Pos0);
	const float DstSqr1 = FVector::DistSquared(CollapsedPos, Pos1);

	const auto& ClosestSimpliferVert = (DstSqr1 < DstSqr0) ? Vert1->vert : Vert0->vert;

	const auto& SrcBones         = ClosestSimpliferVert.GetSparseBones();
	const int32 ClosestSrcVertIndex  = ClosestSimpliferVert.ClosestSrcVertIndex;
	const int32 NumNewVerts      = EdgeAndNewVertArray.Num();

	for (int32 i = 0; i < NumNewVerts; ++i)
	{
		MeshVertType& simpVert   = EdgeAndNewVertArray[i].Get<2>();
		simpVert.SparseBones     = SrcBones;
		simpVert.ClosestSrcVertIndex = ClosestSrcVertIndex;
	}

}


template <int32 NumDenseAttrs>
double SkeletalSimplifier::TMeshSimplifier<NumDenseAttrs>::ComputeEdgeCollapseVertsAndCost(SimpEdgeType* edge, EdgeUpdateTupleArray& EdgeAndNewVertArray)
{
	// The newVerts are going to be populated by this function.

	checkSlow(EdgeAndNewVertArray.Num() == 0);

	// Compute the quadrics for verts and compute the new vert location.
	Quadrics::FEdgeQuadric edgeQuadric;
	TArray< WedgeQuadricType, TInlineAllocator<16> > WedgeQuadricArray;

	ComputeEdgeCollapseVertsAndQuadrics(edge, EdgeAndNewVertArray, edgeQuadric, WedgeQuadricArray);

	// All the MeshVerts share the same location - just use the first for this
	double cost = edgeQuadric.Evaluate(EdgeAndNewVertArray[0].Get<2>().GetPos());

	// accumulate the attribute quadrics values.
	for (int i = 0; i < WedgeQuadricArray.Num(); i++)
	{
		MeshVertType& simpVert = EdgeAndNewVertArray[i].Get<2>();

		// sum cost of new verts 
		cost += WedgeQuadricArray[i].Evaluate(simpVert, BasicAttrWeights, AdditionalAttrWeights);
	}

	return cost;
}



template <int32 NumDenseAttrs>
float SkeletalSimplifier::TMeshSimplifier<NumDenseAttrs>::CalculateNormalShift(const SimpTriType& tri, const SimpVertType* oldVert, const FVector& Pos) const 
{
	uint32 k;
	if ( oldVert== tri.verts[0])
		k = 0;
	else if (oldVert == tri.verts[1])
		k = 1;
	else
		k = 2;

	const FVector& v0 = (FVector)tri.verts[k]->GetPos();
	const FVector& v1 = (FVector)tri.verts[k = (1 << k) & 3]->GetPos();
	const FVector& v2 = (FVector)tri.verts[k = (1 << k) & 3]->GetPos();

	const FVector d21 = v2 - v1;
	const FVector d01 = v0 - v1;
	const FVector dp1 = Pos - v1;

	// the current face normal
	FVector n0 = FVector::CrossProduct(d01, d21);

	// face normal when you move oldVert to Pos
	FVector n1 = FVector::CrossProduct(dp1, d21);

	bool bValid = n0.Normalize();
	bValid = bValid && n1.Normalize();

	return (bValid) ? FVector::DotProduct(n0, n1) : 1.f;
}

template <int32 NumDenseAttrs>
double SkeletalSimplifier::TMeshSimplifier<NumDenseAttrs>::ComputeEdgeCollapseCost(SimpEdgeType* edge)
{


	if (edge->v0->TestFlags(SIMP_LOCKED) && edge->v1->TestFlags(SIMP_LOCKED))
	{
		return FLT_MAX;
	}


	// New verts that replace the edges in this edge group.

	EdgeUpdateTupleArray EdgeAndNewVertArray;
	double cost = ComputeEdgeCollapseVertsAndCost(edge, EdgeAndNewVertArray);

	// All the new verts share the same location, but will have different attributes.

	const FVector newPos = (FVector)EdgeAndNewVertArray[0].Get<2>().GetPos();

	// add penalties
	// the below penalty code works with groups so no need to worry about remainder verts

	SimpVertType* u = edge->v0;
	SimpVertType* v = edge->v1;
	SimpVertType* vert;

	double penalty = 0.;

	{
		const double P = this->DegreePenalty;
		const uint32 L = this->DegreeLimit;

		//const int degreeLimit = 24;
		//const float degreePenalty = 100.0f;

		// Degrees =  number of triangles that share u + number of triangles that share v.
		uint32 Degrees = MeshManager.GetDegree(*u);
		Degrees       += MeshManager.GetDegree(*v);


		if (Degrees > L)
		{
			penalty += P * (Degrees - L);
		}
	}

	if (bCheckBoneBoundaries)
	// Penalty to select against bone boundaries
	{
		const double BadBonePenalty = invalidPenalty;

		bool bIsBoneBoundary = false;

		// Test all the edges in this edge group to see 
		// if the collapse of one of them violates the bone criteria

		SimpEdgeType* e = edge;
	
		do {

			// Penalty for collapsing across a bone boundary.
			const auto& UBones = e->v0->vert.GetSparseBones();
			const auto& VBones = e->v1->vert.GetSparseBones();

			auto UBoneIDIter = UBones.GetData().CreateConstIterator();
			auto VBoneIDIter = VBones.GetData().CreateConstIterator();

			if (UBoneIDIter && VBoneIDIter)
			{
				int32 ULeadingBone = UBoneIDIter.Key();
				int32 VLeadingBone = VBoneIDIter.Key();

				if (ULeadingBone  != VLeadingBone)
				{
					bIsBoneBoundary = true;
				}
			}
#if 0
			if (UBones.Num() != VBones.Num())
			{
				penalty += BadBonePenalty;
			}
			else
			{
				auto UBoneIDIter = UBones.GetData().CreateConstIterator();
				auto VBoneIDIter = VBones.GetData().CreateConstIterator();
				
				for (; UBoneIDIter && VBoneIDIter; ++UBoneIDIter, ++VBoneIDIter)
				{
					int32 ULeadingBone = UBoneIDIter.Key();
					int32 VLeadingBone = VBoneIDIter.Key();
					if (ULeadingBone != VLeadingBone)  // check the bone id 
					{
						penalty += BadBonePenalty;
					}
				}
			}
#endif			
			e = e->next;
		} while (e != edge && bIsBoneBoundary == false);

		if (bIsBoneBoundary)
		{
			penalty += BadBonePenalty;
		}

		#if (0)
		// Do all the verts in each vert group have the same bones?
		{

			auto VertexGroupBoneValidator = [BadBonePenalty](SimpVertType* v)->double
			{
				bool bValid = true;
				SimpVertType* vTmp = v;
				const auto& BoneArray = v->vert.GetSparseBones();
				const int32 NumBones = BoneArray.Num();

				while (vTmp->next != v)
				{
					vTmp = vTmp->next;
					const auto& OtherBoneArray = vTmp->vert.GetSparseBones();
					if (NumBones != OtherBoneArray.Num())
					{
						bValid = false;;
					}
					else
					{
						// Test that the bones are in the same order
						auto UBoneIDIter = BoneArray.GetData().CreateConstIterator();
						auto VBoneIDIter = OtherBoneArray.GetData().CreateConstIterator();

						for (; UBoneIDIter && VBoneIDIter; ++UBoneIDIter, ++VBoneIDIter)
						{
							int32 ULeadingBone = UBoneIDIter.Key();
							int32 VLeadingBone = VBoneIDIter.Key();
							if (ULeadingBone != VLeadingBone)  // check the bone id 
							{
								bValid = false;
							}
						}
					}
				}

				return (bValid)? 0. : BadBonePenalty;

			};

			penalty += VertexGroupBoneValidator(e->v0);
			penalty += VertexGroupBoneValidator(e->v1);

		}
		#endif

	}



	{

		const double penaltyToPreventEdgeFolding = invalidPenalty;
		const double penaltyAgainstCurvatureChange = 0.25 * invalidPenalty;

		// Keep track of the max specialized weight associated with a split vert in this group.
		float SpecialWeight = 0.f;

		v->EnableAdjTriFlagsGroup(SIMP_MARK1);

		// u
		vert = u;
		do {
			SpecialWeight = FMath::Max(SpecialWeight, vert->vert.SpecializedWeight);
			for (TriIterator i = vert->adjTris.Begin(); i != vert->adjTris.End(); ++i)
			{
				SimpTriType* tri = *i;
				if (!tri->TestFlags(SIMP_MARK1))
				{
					
#if 1
					if (!tri->ReplaceVertexIsValid(vert, (FVector3f)newPos))
					{
						penalty += penaltyToPreventEdgeFolding;
					}
#else
					// dot product of face normal with the face normal that results from moving the vert to new vert.
					float NormDotNorm = CalculateNormalShift(*tri, vert, newPos);
					if (NormDotNorm < 0.f)
					{
						penalty += penaltyToPreventEdgeFolding;

					}
					else if (NormDotNorm < coAlignmentLimit)
					{
						penalty += penaltyAgainstCurvatureChange;
					}
#endif
					//penalty += tri->ReplaceVertexIsValid(vert, newPos, minDotProduct) ? 0.0f : penaltyToPreventEdgeFolding;
				}
				tri->DisableFlags(SIMP_MARK1);
			}
			vert = vert->next;
		} while (vert != u);

		// v
		vert = v;
		do {
			SpecialWeight = FMath::Max(SpecialWeight, vert->vert.SpecializedWeight);
			for (TriIterator i = vert->adjTris.Begin(); i != vert->adjTris.End(); ++i)
			{
				SimpTriType* tri = *i;
				if (tri->TestFlags(SIMP_MARK1))
				{
#if 1
					if (!tri->ReplaceVertexIsValid(vert, (FVector3f)newPos))
					{
						penalty += penaltyToPreventEdgeFolding;
					}
#else
					// dot product of face normal with the face normal that results from moving the vert to new vert.
					float NormDotNorm = CalculateNormalShift(*tri, vert, newPos);
					if (NormDotNorm < 0.f)
					{
						penalty += penaltyToPreventEdgeFolding;

					}
					else if (NormDotNorm < coAlignmentLimit)
					{
						penalty += penaltyAgainstCurvatureChange;
					}
					//penalty += tri->ReplaceVertexIsValid(vert, newPos, minDotProduct) ? 0.0f : penaltyToPreventEdgeFolding;
#endif
				}
				tri->DisableFlags(SIMP_MARK1);
			}
			vert = vert->next;
		} while (vert != v);

		penalty += SpecialWeight;
	}

	return  cost + penalty;
}


template <int32 NumDenseAttrs>
int32 SkeletalSimplifier::TMeshSimplifier<NumDenseAttrs>::CountDegenerates() const
{
	return MeshManager.CountDegeneratesTris();
}


template <int32 NumDenseAttrs>
void SkeletalSimplifier::TMeshSimplifier<NumDenseAttrs>::OutputMesh(MeshVertType* verts, uint32* indexes, bool bWeldVtxColorAttrs, TArray<int32>* LockedVerts, TArray<int32>* OutSourceVertIndices, TArray<int32>* OutSourceTriIndices)
{

	if(bMergeBonesOnCoincidentVerts)
	{
		// Fix-up to make sure that verts that share the same location (e.g. UV boundaries) have the same bone weights
		// (otherwise we will get cracks when the characters animate)
		// Get the vert groups that share the same locations.

		VertPtrArray CoincidentVertGroups;
		MeshManager.GetCoincidentVertGroups(CoincidentVertGroups);

		const int32 NumCoincidentVertGroups = CoincidentVertGroups.Num();
 

		// Make sure all the bones are the same
		for (int32 i = 0; i < NumCoincidentVertGroups; ++i)
		{
			SimpVertType* HeadVert = CoincidentVertGroups[i];
			const auto& HeadSparseBones = HeadVert->vert.SparseBones;
			SimpVertType* tmp = HeadVert->next;
			while (tmp != HeadVert)
			{
				tmp->vert.SparseBones = HeadSparseBones;
				tmp = tmp->next;
			}

		}

	}


	if (bWeldVtxColorAttrs)
	{
		MeshManager.WeldNonSplitBasicAttributes(FSimplifierMeshManager::EVtxElementWeld::Color);
	}

	MeshManager.OutputMesh(verts, indexes, LockedVerts, OutSourceVertIndices, OutSourceTriIndices);

}

TUniquePtr<SkeletalSimplifier::IMeshSimplifier> SkeletalSimplifier::MakeMeshSimplifier(const int32 NumTexCoords,
	const MeshVertType* InSrcVerts, const uint32 InNumSrcVerts,
	const uint32* InSrcIndexes, const uint32 InNumSrcIndexes,
	const float CoAlignmentLimit, const float VolumeImportanceValue, const bool VolumeConservation, const bool bEnforceBoundaries,
	const bool bMergeCoincidentVertBones, const bool bUseLegacyAttrGradient, const bool bInDeferEdgeCosts)
{
	// The texture coordinates are the last of the basic attributes, with two attributes each.
	constexpr int32 MaxNumTexCoords = MeshVertType::BasicAttrContainerType::NumUVs;
	constexpr int32 NumBasicAttrs = IMeshSimplifier::DenseVecDType::Size;
	static_assert(MaxNumTexCoords == 4, "A simplifier has to be made for each number of texture coordinates.");

	switch (NumTexCoords)
	{
	case 0:
		return MakeUnique<TMeshSimplifier<NumBasicAttrs - 8>>(InSrcVerts, InNumSrcVerts, InSrcIndexes, InNumSrcIndexes,
			CoAlignmentLimit, VolumeImportanceValue, VolumeConservation, bEnforceBoundaries, bMergeCoincidentVertBones, bUseLegacyAttrGradient, bInDeferEdgeCosts);
	case 1:
		return MakeUnique<TMeshSimplifier<NumBasicAttrs - 6>>(InSrcVerts, InNumSrcVerts, InSrcIndexes, InNumSrcIndexes,
			CoAlignmentLimit, VolumeImportanceValue, VolumeConservation, bEnforceBoundaries, bMergeCoincidentVertBones, bUseLegacyAttrGradient, bInDeferEdgeCosts);
	case 2:
		return MakeUnique<TMeshSimplifier<NumBasicAttrs - 4>>(InSrcVerts, InNumSrcVerts, InSrcIndexes, InNumSrcIndexes,
			CoAlignmentLimit, VolumeImportanceValue, VolumeConservation, bEnforceBoundaries, bMergeCoincidentVertBones, bUseLegacyAttrGradient, bInDeferEdgeCosts);
	case 3:
		return MakeUnique<TMeshSimplifier<NumBasicAttrs - 2>>(InSrcVerts, InNumSrcVerts, InSrcIndexes, InNumSrcIndexes,
			CoAlignmentLimit, VolumeImportanceValue, VolumeConservation, bEnforceBoundaries, bMergeCoincidentVertBones, bUseLegacyAttrGradient, bInDeferEdgeCosts);
	default:
		return MakeUnique<TMeshSimplifier<NumBasicAttrs>>(InSrcVerts, InNumSrcVerts, InSrcIndexes, InNumSrcIndexes,
			CoAlignmentLimit, VolumeImportanceValue, VolumeConservation, bEnforceBoundaries, bMergeCoincidentVertBones, bUseLegacyAttrGradient, bInDeferEdgeCosts);
	}
}
