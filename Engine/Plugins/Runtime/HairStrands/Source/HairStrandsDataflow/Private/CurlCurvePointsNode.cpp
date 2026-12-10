// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CurlCurvePointsNode.h"

#include "Async/ParallelFor.h"
#include "Curves/RichCurve.h"
#include "Dataflow/DataflowObjectInterface.h"
#include "GeometryCollection/Facades/CollectionCurveFacade.h"
#include "GroomCurveDeformUtils.h"
#include "Math/Quat.h"
#include "Math/RandomStream.h"
#include "Math/UnrealMathUtility.h"
#include "Templates/TypeHash.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CurlCurvePointsNode)

#define LOCTEXT_NAMESPACE "CurlCurvePointsNode"

namespace UE::Groom::Private
{
	struct FCurveCurlParams
	{
		/** Positions the coil is measured from. Must not alias the output, which is written while these are read. */
		TArrayView<const FVector3f> RestPositions;

		TArrayView<const int32> CurvePointOffsets;

		/** Null to curl every curve. */
		const FDataflowCurveSelection* Selection = nullptr;

		/** Null to weight every point at 1. */
		const FRichCurve* RootFalloff = nullptr;

		/** Empty to weight every point at 1, otherwise read at PointIndex times WeightStride. */
		TArrayView<const float> Weights;
		int32 WeightStride = 1;

		float Radius = 1.0f;
		float Pitch = 5.0f;
		float RadiusVariation = 0.0f;
		float PitchVariation = 0.0f;
		int32 Seed = 0;
		bool bPreserveLength = true;
		bool bRandomizePhase = true;
	};

	void CurlCurvePoints(const FCurveCurlParams& Params, TArrayView<FVector3f> OutPositions)
	{
		// Parallel over curves rather than points because the frame and the path cursor both walk each curve serially.
		ParallelFor(Params.CurvePointOffsets.Num(), [&Params, &OutPositions](int32 CurveIndex)
			{
				if (Params.Selection && !Params.Selection->IsSelected(CurveIndex))
				{
					return;
				}

				const int32 FirstPoint = GetCurveFirstPoint(Params.CurvePointOffsets, CurveIndex);
				const int32 PointEnd = Params.CurvePointOffsets[CurveIndex];

				// a single point curve has no tangent to coil around
				if (PointEnd - FirstPoint < 2)
				{
					return;
				}

				float TotalLength = 0.0f;
				for (int32 PointIndex = FirstPoint + 1; PointIndex < PointEnd; ++PointIndex)
				{
					TotalLength += (Params.RestPositions[PointIndex] - Params.RestPositions[PointIndex - 1]).Size();
				}

				// every point sits at the same place, there is no path to coil around
				if (TotalLength <= UE_SMALL_NUMBER)
				{
					return;
				}

				// the phase is drawn last so toggling its randomization does not change the radii and the pitches
				FRandomStream Stream(static_cast<int32>(HashCombine(static_cast<uint32>(Params.Seed), static_cast<uint32>(CurveIndex))));
				const float CurveRadius = Params.Radius * (1.0f + Params.RadiusVariation * Stream.FRandRange(-1.0f, 1.0f));

				// the pitch divides the arc length, so the variation is allowed to shorten it but not to collapse it
				const float CurvePitch = Params.Pitch * FMath::Max(1.0f + Params.PitchVariation * Stream.FRandRange(-1.0f, 1.0f), 0.05f);

				const float PhaseOffset = Params.bRandomizePhase ? Stream.FRand() * UE_TWO_PI : 0.0f;

				// the coil is laid along the rest path, so we keep a cursor on the segment we are currently on
				// and transport the frame onto every segment the cursor crosses
				int32 SegmentIndex = FirstPoint;
				float SegmentStartArc = 0.0f;
				float SegmentLength = (Params.RestPositions[FirstPoint + 1] - Params.RestPositions[FirstPoint]).Size();

				FVector3f Tangent = (Params.RestPositions[FirstPoint + 1] - Params.RestPositions[FirstPoint]).GetSafeNormal();
				if (Tangent.IsZero())
				{
					Tangent = FVector3f::UpVector;
				}

				// the root frame is arbitrary around the tangent, the per curve phase is what breaks the uniformity
				FVector3f Normal, Binormal;
				Tangent.FindBestAxisVectors(Normal, Binormal);

				// RestArc is how far the point sits from the root on the rest curve and never changes,
				// PathArc is how far along that curve we lay it down, and the two only differ when we preserve the length
				float RestArc = 0.0f;
				float PathArc = 0.0f;
				float PreviousRestArc = 0.0f;
				float PreviousWeight = 0.0f;

				for (int32 PointIndex = FirstPoint; PointIndex < PointEnd; ++PointIndex)
				{
					if (PointIndex > FirstPoint)
					{
						RestArc += (Params.RestPositions[PointIndex] - Params.RestPositions[PointIndex - 1]).Size();
					}

					// the coordinate is measured along the arc and not on the point index so the falloff does not skew
					// on curves whose points are unevenly spaced
					float Weight = Params.RootFalloff ? Params.RootFalloff->Eval(RestArc / TotalLength) : 1.0f;
					if (!Params.Weights.IsEmpty())
					{
						Weight *= Params.Weights[PointIndex * Params.WeightStride];
					}

					if (PointIndex > FirstPoint)
					{
						// coiling a span of the rest path stretches it by this factor, so consuming less of the path
						// gives the length back while the coil keeps the radius and the pitch the artist asked for
						const float Stretch = Params.bPreserveLength
							? FMath::Sqrt(1.0f + FMath::Square(UE_TWO_PI * CurveRadius * 0.5f * (PreviousWeight + Weight) / CurvePitch))
							: 1.0f;

						PathArc += (RestArc - PreviousRestArc) / Stretch;
					}

					while (SegmentIndex < PointEnd - 2 && PathArc > SegmentStartArc + SegmentLength)
					{
						SegmentStartArc += SegmentLength;
						++SegmentIndex;
						SegmentLength = (Params.RestPositions[SegmentIndex + 1] - Params.RestPositions[SegmentIndex]).Size();

						// transport the frame onto the new segment so the coil does not twist as the strand bends
						const FVector3f NextTangent = (Params.RestPositions[SegmentIndex + 1] - Params.RestPositions[SegmentIndex]).GetSafeNormal();
						if (!NextTangent.IsZero())
						{
							const FQuat4f Transport = FQuat4f::FindBetweenNormals(Tangent, NextTangent);
							Normal = Transport.RotateVector(Normal);
							Binormal = Transport.RotateVector(Binormal);
							Tangent = NextTangent;
						}
					}

					const float Alpha = (SegmentLength > UE_SMALL_NUMBER)
						? FMath::Clamp((PathArc - SegmentStartArc) / SegmentLength, 0.0f, 1.0f)
						: 0.0f;

					const FVector3f Base = FMath::Lerp(Params.RestPositions[SegmentIndex], Params.RestPositions[SegmentIndex + 1], Alpha);
					const float Theta = UE_TWO_PI * PathArc / CurvePitch + PhaseOffset;

					OutPositions[PointIndex] = Base + CurveRadius * Weight * (FMath::Cos(Theta) * Normal + FMath::Sin(Theta) * Binormal);

					PreviousRestArc = RestArc;
					PreviousWeight = Weight;
				}
			}, EParallelForFlags::None);
	}
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FCurlCurvePointsDataflowNode::FCurlCurvePointsDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Collection);
	RegisterInputConnection(&CurveSelection);
	RegisterInputConnection(&Radius).SetCanHidePin(true).SetPinIsHidden(true);
	RegisterInputConnection(&Pitch).SetCanHidePin(true).SetPinIsHidden(true);
	RegisterInputConnection(&WeightsAttribute);

	RegisterOutputConnection(&Collection, &Collection);

	// make sure we have keys, an empty rich curve evaluates to zero everywhere and would silently disable the node
	if (FRichCurve* const FalloffCurve = RootFalloff.GetRichCurve())
	{
		FalloffCurve->AddKey(0.0f, 0.0f);
		FalloffCurve->AddKey(1.0f, 1.0f);
	}
}

void FCurlCurvePointsDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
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

	// the curve point offsets index the points arrays, so a collection whose offsets run past the Points group would read and write out of bounds
	// IsValid cannot catch this, the non const facade constructor defines the schema so every accessor reports valid whatever the group sizes are
	const TArray<int32>& CurvePointOffsets = CurvesFacade.GetCurvePointOffsets();
	if (CurvePointOffsets.IsEmpty() || CurvePointOffsets.Last() > CurvesFacade.GetNumPoints())
	{
		Context.Warning(LOCTEXT("MismatchedCurveOffsets", "The curve point offsets do not match the collection points, collection will be left untouched."), this, Out);
		SetValue(Context, MoveTemp(OutCollection), &Collection);
		return;
	}

	const float RadiusValue = GetValue<float>(Context, &Radius);
	const float PitchValue = GetValue<float>(Context, &Pitch);
	if (RadiusValue == 0.0f || PitchValue <= 0.0f)
	{
		// early out so a disabled node leaves the collection byte for byte identical
		Context.Info(LOCTEXT("NoCurl", "Radius is zero or pitch is not positive, collection will be left untouched."), this, Out);
		SetValue(Context, MoveTemp(OutCollection), &Collection);
		return;
	}

	const int32 NumPoints = CurvesFacade.GetNumPoints();

	TArrayView<const float> Weights;
	int32 WeightStride = 1;

	const FCollectionAttributeKey WeightKey = GetValue<FCollectionAttributeKey>(Context, &WeightsAttribute);
	if (!WeightKey.Attribute.IsEmpty())
	{
		const TManagedArray<float>* const WeightValues = OutCollection.FindAttribute<float>(FName(WeightKey.Attribute), FName(WeightKey.Group));

		// the groom weight maps are authored on the vertices group which holds the two ribbon vertices of every point,
		// so a usable map has either one value or two values per point
		if (WeightValues && (WeightValues->Num() == NumPoints || WeightValues->Num() == 2 * NumPoints))
		{
			WeightStride = WeightValues->Num() / NumPoints;
			Weights = WeightValues->GetConstArray();
		}
		else
		{
			Context.Warning(LOCTEXT("InvalidWeightsAttribute", "The weights attribute could not be found or does not match the collection points, the curl will not be weighted by a map."), this, Out);
		}
	}

	// validated on the evaluated input rather than the property, which stays empty and would never match the collection
	const FDataflowCurveSelection& DataflowSelection = GetValue<FDataflowCurveSelection>(Context, &CurveSelection);
	const bool bValidSelection = DataflowSelection.IsValidForCollection(CurvesFacade.GetManagedArrayCollection());

	// an unusable selection falls back to curling everything, which is destructive enough to be worth saying out loud
	// it happens when an upstream node changes the curve count after the selection was authored
	if (IsConnected(&CurveSelection) && !bValidSelection)
	{
		Context.Warning(LOCTEXT("MismatchedCurveSelection", "The curve selection does not match the collection curves and will be ignored, every curve will be curled."), this, Out);
	}

	const FRichCurve* const FalloffCurve = RootFalloff.GetRichCurveConst();
	const bool bHasFalloff = (FalloffCurve != nullptr) && (FalloffCurve->GetNumKeys() > 0);

	// snapshotted rather than referenced, the coil writes into the live position array
	// while the arc length and the rest length maths still need the original neighbours
	const TArray<FVector3f> RestPositions = CurvesFacade.GetPointRestPositions();

	UE::Groom::Private::FCurveCurlParams Params;
	Params.RestPositions = RestPositions;
	Params.CurvePointOffsets = CurvePointOffsets;
	Params.Selection = bValidSelection ? &DataflowSelection : nullptr;
	Params.RootFalloff = bHasFalloff ? FalloffCurve : nullptr;
	Params.Weights = Weights;
	Params.WeightStride = WeightStride;
	Params.Radius = RadiusValue;
	Params.Pitch = PitchValue;
	Params.RadiusVariation = RadiusVariation;
	Params.PitchVariation = PitchVariation;
	Params.Seed = Seed;
	Params.bPreserveLength = (CurlMode == EGroomCurveCurlMode::PreserveLength);
	Params.bRandomizePhase = bRandomizePhase;

	// updating the positions in place keeps the vertices group, and so the kinematic and skin weights, intact
	const bool bCurled = CurvesFacade.ModifyPointRestPositions(
		[&Params](TArrayView<FVector3f> OutPositions)
		{
			UE::Groom::Private::CurlCurvePoints(Params, OutPositions);
		});

	if (!bCurled)
	{
		Context.Warning(LOCTEXT("PositionUpdateFailed", "The curve positions could not be updated, collection will be left untouched."), this, Out);
	}

	SetValue(Context, MoveTemp(OutCollection), &Collection);
}

#undef LOCTEXT_NAMESPACE
