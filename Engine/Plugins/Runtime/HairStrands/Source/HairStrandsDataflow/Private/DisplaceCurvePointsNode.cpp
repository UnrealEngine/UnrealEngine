// Copyright Epic Games, Inc. All Rights Reserved.

#include "DisplaceCurvePointsNode.h"

#include "Async/ParallelFor.h"
#include "Curves/RichCurve.h"
#include "Dataflow/DataflowObjectInterface.h"
#include "GeometryCollection/Facades/CollectionCurveFacade.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DisplaceCurvePointsNode)

#define LOCTEXT_NAMESPACE "DisplaceCurvePointsNode"

namespace UE::Groom::Private
{
	/** The curve point offsets store one past the last point of each curve, so a curve starts where the previous one ended. */
	FORCEINLINE int32 GetCurveFirstPoint(TArrayView<const int32> CurvePointOffsets, const int32 CurveIndex)
	{
		return (CurveIndex == 0) ? 0 : CurvePointOffsets[CurveIndex - 1];
	}

	/** Normalized root to tip coordinate, 0 at the root and 1 at the tip. A single point curve is all root, so it stays at 0. */
	FORCEINLINE float GetPointCurveCoord(const int32 PointIndex, const int32 FirstPoint, const int32 PointEnd)
	{
		const int32 LastPoint = PointEnd - 1;
		return (LastPoint > FirstPoint) 
			? static_cast<float>(PointIndex - FirstPoint) / static_cast<float>(LastPoint - FirstPoint) 
			: 0.0f;
	}

	/** Walk root to tip pulling each point back onto its rest distance from the previous one, which bends the curve without changing its length. */
	FORCEINLINE void RestoreCurveSegmentLengths(TArrayView<const FVector3f> RestPositions, const int32 FirstPoint, const int32 PointEnd, TArrayView<FVector3f> InOutPositions)
	{
		for (int32 PointIndex = FirstPoint + 1; PointIndex < PointEnd; ++PointIndex)
		{
			const FVector3f RestSegment = RestPositions[PointIndex] - RestPositions[PointIndex - 1];

			FVector3f Direction = InOutPositions[PointIndex] - InOutPositions[PointIndex - 1];
			if (!Direction.Normalize())
			{
				Direction = RestSegment;
				if (!Direction.Normalize())
				{
					Direction = FVector3f::UpVector;
				}
			}
			InOutPositions[PointIndex] = InOutPositions[PointIndex - 1] + Direction * RestSegment.Size();
		}
	}

	struct FCurveDisplacementParams
	{
		/** Positions the displacement is measured from. Must not alias the output, which is written while these are read. */
		TArrayView<const FVector3f> RestPositions;

		TArrayView<const int32> CurvePointOffsets;

		/** Rest frame per point. Its Z axis is the curve normal, which is the direction a float sample displaces along. */
		TArrayView<const FQuat4f> RestOrientations;

		/** One of these is filled, selected by bUseVectorSampler. */
		TArrayView<const FVector3f> SampledVectors;
		TArrayView<const float> SampledScalars;

		/** Null to displace every curve. */
		const FDataflowCurveSelection* Selection = nullptr;

		/** Null to weight every point at 1. */
		const FRichCurve* RootFalloff = nullptr;

		float Strength = 1.0f;
		EGroomCurveDisplaceMode Mode = EGroomCurveDisplaceMode::OffsetPoints;
		bool bUseVectorSampler = false;
	};

	void DisplaceCurvePoints(const FCurveDisplacementParams& Params, TArrayView<FVector3f> OutPositions)
	{
		// Parallel over curves rather than points because the length preserving pass walks each curve serially.
		ParallelFor(Params.CurvePointOffsets.Num(), [&Params, &OutPositions](int32 CurveIndex)
			{
				if (Params.Selection && !Params.Selection->IsSelected(CurveIndex))
				{
					return;
				}

				const int32 FirstPoint = GetCurveFirstPoint(Params.CurvePointOffsets, CurveIndex);
				const int32 PointEnd = Params.CurvePointOffsets[CurveIndex];

				for (int32 PointIndex = FirstPoint; PointIndex < PointEnd; ++PointIndex)
				{
					// A float sample displaces along the curve normal, matching the mesh displace node. 
					const FVector3f Displacement = Params.bUseVectorSampler
						? Params.SampledVectors[PointIndex]
						: Params.RestOrientations[PointIndex].GetAxisZ() * Params.SampledScalars[PointIndex];

					const float Weight = Params.RootFalloff
						? Params.RootFalloff->Eval(GetPointCurveCoord(PointIndex, FirstPoint, PointEnd))
						: 1.0f;

					OutPositions[PointIndex] = Params.RestPositions[PointIndex] + Displacement * Params.Strength * Weight;
				}

				if (Params.Mode == EGroomCurveDisplaceMode::PreserveLength)
				{
					RestoreCurveSegmentLengths(Params.RestPositions, FirstPoint, PointEnd, OutPositions);
				}
			}, EParallelForFlags::None);
	}
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FDisplaceCurvePointsDataflowNode::FDisplaceCurvePointsDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Collection);
	RegisterInputConnection(&Sampler);
	RegisterInputConnection(&CurveSelection);
	RegisterInputConnection(&Strength).SetCanHidePin(true).SetPinIsHidden(true);

	RegisterOutputConnection(&Collection, &Collection);

	// An empty rich curve evaluates to zero everywhere, which would silently disable the node.
	if (FRichCurve* const FalloffCurve = RootFalloff.GetRichCurve())
	{
		FalloffCurve->AddKey(0.0f, 0.0f);
		FalloffCurve->AddKey(1.0f, 1.0f);
	}
}

void FDisplaceCurvePointsDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (!Out->IsA(&Collection))
	{
		return;
	}

	FManagedArrayCollection OutCollection = GetValue(Context, &Collection);
	GeometryCollection::Facades::FCollectionCurveGeometryFacade CurvesFacade(OutCollection);

	if (!CurvesFacade.IsValid() || CurvesFacade.GetNumPoints() == 0)
	{
		Context.Warning(LOCTEXT("InvalidCurveFacade", "The input collection does not contain any curve, collection will be left untouched."), this, Out);
		SetValue(Context, MoveTemp(OutCollection), &Collection);
		return;
	}

	// The curve point offsets index the points arrays, so a collection whose offsets run past the Points group would read and write out of bounds.
	// IsValid cannot catch this: the non const facade constructor defines the schema, so every accessor reports valid regardless of the group sizes.
	const TArray<int32>& CurvePointOffsets = CurvesFacade.GetCurvePointOffsets();
	if (CurvePointOffsets.IsEmpty() || CurvePointOffsets.Last() > CurvesFacade.GetNumPoints())
	{
		Context.Warning(LOCTEXT("MismatchedCurveOffsets", "The curve point offsets do not match the collection points, collection will be left untouched."), this, Out);
		SetValue(Context, MoveTemp(OutCollection), &Collection);
		return;
	}

	if (!IsConnected(&Sampler))
	{
		Context.Warning(LOCTEXT("UnconnectedSampler", "No sampler is provided, collection will be left untouched."), this, Out);
		SetValue(Context, MoveTemp(OutCollection), &Collection);
		return;
	}

	const float StrengthValue = GetValue<float>(Context, &Strength);
	if (StrengthValue == 0.0f)
	{
		// Early out so a disabled node leaves the collection byte for byte identical.
		Context.Info(LOCTEXT("ZeroStrength", "Strength value is zero, collection will be left untouched."), this, Out);
		SetValue(Context, MoveTemp(OutCollection), &Collection);
		return;
	}

	// Held by value because GetValue returns the storage by value, and TryGet hands back pointers into it.
	const FDataflowSamplerTypesStorage SamplerStorage = GetValue(Context, &Sampler);

	// A sampler with no implementation silently leaves the sampled values untouched, 
	// so treat it as unresolved rather than displacing the curves by whatever the output buffer happened to contain.
	const FDataflowVectorSampler* const StoredVectorSampler = SamplerStorage.TryGet<FDataflowVectorSampler>();
	const FDataflowVectorSampler* const VectorSampler = (StoredVectorSampler && StoredVectorSampler->GetImpl().IsValid()) ? StoredVectorSampler : nullptr;

	const FDataflowFloatSampler* const StoredFloatSampler = SamplerStorage.TryGet<FDataflowFloatSampler>();
	const FDataflowFloatSampler* const FloatSampler = (!VectorSampler && StoredFloatSampler && StoredFloatSampler->GetImpl().IsValid()) ? StoredFloatSampler : nullptr;

	if (!VectorSampler && !FloatSampler)
	{
		Context.Warning(LOCTEXT("UnresolvedSampler", "The connected sampler is empty or is neither a vector nor a float sampler, the curves are left untouched."), this, Out);
		SetValue(Context, MoveTemp(OutCollection), &Collection);
		return;
	}

	// Snapshotted rather than referenced: the displacement writes into the live position array, while the rest length maths still needs the original neighbours.
	const TArray<FVector3f> RestPositions = CurvesFacade.GetPointRestPositions();
	const int32 NumPoints = RestPositions.Num();

	TArray<FVector3f> SampledVectors;
	TArray<float> SampledScalars;
	if (VectorSampler)
	{
		SampledVectors.SetNumZeroed(NumPoints);
		VectorSampler->Sample(RestPositions, SampledVectors);
	}
	else
	{
		SampledScalars.SetNumZeroed(NumPoints);
		FloatSampler->Sample(RestPositions, SampledScalars);
	}

	// Validated on the evaluated input rather than the property, which stays empty and would never match the collection.
	const FDataflowCurveSelection& DataflowSelection = GetValue<FDataflowCurveSelection>(Context, &CurveSelection);
	const bool bValidSelection = DataflowSelection.IsValidForCollection(CurvesFacade.GetManagedArrayCollection());

	// An unusable selection falls back to displacing everything, which is destructive enough to be worth saying out
	// loud. It happens when an upstream node changes the curve count after the selection was authored.
	if (IsConnected(&CurveSelection) && !bValidSelection)
	{
		Context.Warning(LOCTEXT("MismatchedCurveSelection", "The curve selection does not match the collection curves and will be ignored, every curve will be displaced."), this, Out);
	}

	const FRichCurve* const FalloffCurve = RootFalloff.GetRichCurveConst();
	const bool bHasFalloff = (FalloffCurve != nullptr) && (FalloffCurve->GetNumKeys() > 0);

	UE::Groom::Private::FCurveDisplacementParams Params;
	Params.RestPositions = RestPositions;
	Params.CurvePointOffsets = CurvePointOffsets;
	Params.RestOrientations = CurvesFacade.GetPointRestOrientations();
	Params.SampledVectors = SampledVectors;
	Params.SampledScalars = SampledScalars;
	Params.Selection = bValidSelection ? &DataflowSelection : nullptr;
	Params.RootFalloff = bHasFalloff ? FalloffCurve : nullptr;
	Params.Strength = StrengthValue;
	Params.Mode = DisplaceMode;
	Params.bUseVectorSampler = (VectorSampler != nullptr);

	// Updating the positions in place keeps the vertices group, and so the kinematic and skin weights, intact.
	const bool bDisplaced = CurvesFacade.ModifyPointRestPositions(
		[&Params](TArrayView<FVector3f> OutPositions)
		{
			UE::Groom::Private::DisplaceCurvePoints(Params, OutPositions);
		});

	if (!bDisplaced)
	{
		Context.Warning(LOCTEXT("PositionUpdateFailed", "The curve positions could not be updated, collection will be left untouched."), this, Out);
	}

	SetValue(Context, MoveTemp(OutCollection), &Collection);
}

#undef LOCTEXT_NAMESPACE
