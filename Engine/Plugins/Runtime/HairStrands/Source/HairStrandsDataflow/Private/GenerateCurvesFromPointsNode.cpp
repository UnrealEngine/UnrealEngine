// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GenerateCurvesFromPointsNode.h"

#include "Dataflow/DataflowObjectInterface.h"
#include "GeometryCollection/Facades/CollectionCurveFacade.h"
#include "GeometryCollection/Facades/PointsFacade.h"
#include "Math/RandomStream.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GenerateCurvesFromPointsNode)

#define LOCTEXT_NAMESPACE "GenerateCurvesFromPointsNode"

FGenerateCurvesFromPointsDataflowNode::FGenerateCurvesFromPointsDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Collection);
	RegisterInputConnection(&Points);
	RegisterInputConnection(&NormalSampler);
	RegisterInputConnection(&NormalAttribute);
	RegisterInputConnection(&FlowSampler);
	RegisterInputConnection(&RootBias);
	RegisterInputConnection(&SteerStrength);
	RegisterInputConnection(&SteerStrengthVariation);
	RegisterInputConnection(&RandomSeed);
	RegisterInputConnection(&LengthSampler);
	RegisterInputConnection(&Length);
	RegisterInputConnection(&LengthMaskAttribute);
	RegisterInputConnection(&NumPoints);
	RegisterInputConnection(&Thickness).SetCanHidePin(true).SetPinIsHidden(true);
	RegisterOutputConnection(&Collection, &Collection);
}

void FGenerateCurvesFromPointsDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (!Out->IsA(&Collection))
	{
		return;
	}

	FManagedArrayCollection OutCollection = GetValue(Context, &Collection);

	const FDataflowPoints& InPoints = GetValue(Context, &Points);
	const GeometryCollection::Facades::FPointsFacade PointsFacade = InPoints.GetPointsFacade();
	const int32 NumInputPoints = PointsFacade.GetNumPoints();

	if (NumInputPoints == 0)
	{
		Context.Warning(LOCTEXT("InputPointsEmpty", "Zero input points, no curve generated"), this, Out);
		SetValue(Context, MoveTemp(OutCollection), &Collection);
		return;
	}

	const int32 PointsPerCurve = FMath::Max(2, GetValue(Context, &NumPoints));
	const FName NormalAttributeName(*GetValue(Context, &NormalAttribute));
	const FName LengthMaskAttributeName(*GetValue(Context, &LengthMaskAttribute));

	const TArray<FVector3f> BasePositions = PointsFacade.GetPointsAsFloatArray();

	// normal sampler has the priority
	TArray<FVector3f> Normals;
	Normals.SetNumUninitialized(NumInputPoints);

	bool bNormalInitialized = false;
	if (IsConnected(&NormalSampler))
	{
		const FDataflowVectorSampler& VectorSampler = GetValue(Context, &NormalSampler);
		VectorSampler.Sample(BasePositions, Normals);
		bNormalInitialized = true;
	}

	if (!bNormalInitialized)
	{
		// try to find an matching attribute
		const bool bHasNormalAttribute = !NormalAttributeName.IsNone()
			&& PointsFacade.HasAttribute(NormalAttributeName)
			&& PointsFacade.GetAttributeType(NormalAttributeName) == EManagedArrayType::FVectorType;
		if (bHasNormalAttribute)
		{
			const TArray<FVector3f>& AttrNormals = PointsFacade.GetVector3AttributeValues(NormalAttributeName);
			for (int32 Index = 0; Index < NumInputPoints; ++Index)
			{
				Normals[Index] = AttrNormals[Index];
			}
			bNormalInitialized = true;
		}
		else
		{
			Context.Warning(LOCTEXT("NoNormalAttribute", "No Vector3 normal attribute found on the input points and no vector sampler is connected; defaulting extrusion direction to +Z."), this, Out);
		}
	}

	if (!bNormalInitialized)
	{
		// last resort : Z up
		Normals.Init(FVector3f::UpVector, NumInputPoints);
		bNormalInitialized = true;
	}

	// A degenerate normal would collapse the whole curve onto its root, so substitute +Z.
	for (FVector3f& Normal : Normals)
	{
		if (!Normal.Normalize())
		{
			Normal = FVector3f::UpVector;
		}
	}

	TArray<float> LengthMask;
	LengthMask.Init(1.f, NumInputPoints);
	const bool bHasLengthMaskAttribute = !LengthMaskAttributeName.IsNone()
		&& PointsFacade.HasAttribute(LengthMaskAttributeName)
		&& PointsFacade.GetAttributeType(LengthMaskAttributeName) == EManagedArrayType::FFloatType;
	if (bHasLengthMaskAttribute)
	{
		const TArray<float>& AttrLengthMask = PointsFacade.GetFloatAttributeValues(LengthMaskAttributeName);
		for (int32 Index = 0; Index < NumInputPoints; ++Index)
		{
			LengthMask[Index] = AttrLengthMask[Index];
		}
	}

	TArray<FVector3f> PointRestPositions;
	TArray<int32> CurvePointOffsets;
	TArray<int32> CurveSourceIndices;
	PointRestPositions.SetNumUninitialized(NumInputPoints * PointsPerCurve);
	CurvePointOffsets.Reserve(NumInputPoints);
	CurveSourceIndices.Reserve(NumInputPoints);

	// Each strand's whole length, read per point from the sampler where one is connected and taken
	// flat from the Length property where one is not. The sampler takes priority the way the normal
	// sampler does, so a drawn field can say how long the hair is as well as which way it goes.
	TArray<float> StepLengths;
	if (IsConnected(&LengthSampler))
	{
		StepLengths.SetNumUninitialized(NumInputPoints);
		GetValue(Context, &LengthSampler).Sample(BasePositions, StepLengths);
	}
	else
	{
		StepLengths.Init(GetValue(Context, &Length), NumInputPoints);
	}

	// Folded down to what one step covers, so the growth loop stays a single read per point.
	// The mask applies to whichever supplied the length. A stroke sampler runs down to zero at the end
	// of a stroke, which is the taper that was drawn, and returns zero outright where no curve reached
	// at all; both collapse that strand onto its root the way a zero mask already does. Floor it with
	// a Max sampler where the roots past the drawing should still grow something.
	const float InverseNumSteps = 1.f / static_cast<float>(PointsPerCurve - 1);
	for (int32 Index = 0; Index < NumInputPoints; ++Index)
	{
		StepLengths[Index] = FMath::Max(0.f, StepLengths[Index]) * LengthMask[Index] * InverseNumSteps;
	}

	// Leaning the root and turning along the strand both read the flow, and either is usable without the other:
	// a bias with no steer sets the strands off along the flow and runs them straight from there.
	const bool bHasFlow = IsConnected(&FlowSampler);
	const float RootBiasAmount = bHasFlow ? FMath::Clamp(GetValue(Context, &RootBias), 0.f, 1.f) : 0.f;
	const bool bSteer = bHasFlow && GetValue(Context, &SteerStrength) > 0.f;

	// How far toward the flow each strand has turned by its tip.
	// Applied along the strand in proportion to how far up it the point is, so the strand curves at a constant rate rather than swinging round near the root and running straight after it.
	TArray<float> SteerAmounts;
	if (bSteer)
	{
		const float Strength = FMath::Clamp(GetValue(Context, &SteerStrength), 0.f, 1.f);
		const float Variation = FMath::Clamp(GetValue(Context, &SteerStrengthVariation), 0.f, 1.f);
		const int32 Seed = GetValue(Context, &RandomSeed);

		SteerAmounts.Init(Strength, NumInputPoints);

		if (Variation > 0.f)
		{
			for (int32 Index = 0; Index < NumInputPoints; ++Index)
			{
				// Drawn against the point's position rather than its index, so adding a point does not reshuffle every other strand in the groom.
				const FVector3f& Base = BasePositions[Index];
				const uint32 PointHash = HashCombine(GetTypeHash(Base.X), HashCombine(GetTypeHash(Base.Y), GetTypeHash(Base.Z)));
				FRandomStream Stream(static_cast<int32>(HashCombine(static_cast<uint32>(Seed), PointHash)));

				SteerAmounts[Index] = FMath::Clamp(Strength * (1.f + Variation * Stream.FRandRange(-1.f, 1.f)), 0.f, 1.f);
			}
		}
	}

	TArray<FVector3f> CurrentPositions = BasePositions;

	TArray<FVector3f> FlowDirections;
	const FDataflowVectorSampler& Flow = GetValue(Context, &FlowSampler);
	if (bSteer || RootBiasAmount > 0.f)
	{
		// Sampled at the roots up front: the root bias needs it, and the first step is at the roots too, so taking it here saves sampling the same positions twice.
		FlowDirections.SetNumUninitialized(NumInputPoints);
		Flow.Sample(CurrentPositions, FlowDirections);
	}

	// Where each strand sets off, which is the root direction leaned toward the flow. 
	// Everything the steer does afterwards is measured from here, so leaning the root and turning along the strand compose rather than fight:
	// a bias of b followed by a steer of s lands the tip at b + (1-b)s.
	TArray<FVector3f> RootDirections = Normals;
	if (RootBiasAmount > 0.f)
	{
		for (int32 Index = 0; Index < NumInputPoints; ++Index)
		{
			const FVector3f FlowDirection = FlowDirections[Index].GetSafeNormal();
			if (!FlowDirection.IsNearlyZero())
			{
				const FQuat ToFlow = FQuat::FindBetweenNormals(FVector(Normals[Index]), FVector(FlowDirection));
				const FQuat Lean = FQuat::Slerp(FQuat::Identity, ToFlow, RootBiasAmount);

				RootDirections[Index] = FVector3f(Lean.RotateVector(FVector(Normals[Index]))).GetSafeNormal();
			}
		}
	}

	TArray<FVector3f> CurrentDirections = RootDirections;

	for (int32 Index = 0; Index < NumInputPoints; ++Index)
	{
		PointRestPositions[Index * PointsPerCurve] = BasePositions[Index];
	}

	// Walked a step at a time across every strand at once, rather than strand by strand, 
	// because the samplers take a batch of positions and one call per step beats one per point.
	for (int32 Sample = 1; Sample < PointsPerCurve; ++Sample)
	{
		// The first step is still at the roots, where the flow was already sampled before the loop.
		if (bSteer && Sample > 1)
		{
			Flow.Sample(CurrentPositions, FlowDirections);
		}

		// How far up the strand this step lands, which is what the turn is proportioned against.
		const float AlongCurve = static_cast<float>(Sample) / static_cast<float>(PointsPerCurve - 1);

		for (int32 Index = 0; Index < NumInputPoints; ++Index)
		{
			const float StepLength = StepLengths[Index];

			if (bSteer)
			{
				const FVector3f FlowDirection = FlowDirections[Index].GetSafeNormal();
				if (!FlowDirection.IsNearlyZero())
				{
					// Measured from the direction the strand set off in every step rather than from the last one, 
					// so the turn cannot accumulate and the shape is the same at any Points Count.
					const FVector3f& RootDirection = RootDirections[Index];
					const float Alpha = AlongCurve * SteerAmounts[Index];

					// Rotating toward the flow rather than blending to it keeps the direction a unit vector, 
					// and FindBetweenNormals picks an axis when the two are exactly opposed.
					const FQuat ToFlow = FQuat::FindBetweenNormals(FVector(RootDirection), FVector(FlowDirection));
					const FQuat Turn = FQuat::Slerp(FQuat::Identity, ToFlow, Alpha);

					CurrentDirections[Index] = FVector3f(Turn.RotateVector(FVector(RootDirection))).GetSafeNormal();
				}
			}

			CurrentPositions[Index] += CurrentDirections[Index] * StepLength;
			PointRestPositions[Index * PointsPerCurve + Sample] = CurrentPositions[Index];
		}
	}

	int32 PointOffset = 0;
	for (int32 Index = 0; Index < NumInputPoints; ++Index)
	{
		PointOffset += PointsPerCurve;
		CurvePointOffsets.Add(PointOffset);
		CurveSourceIndices.Add(Index);
	}

	const TArray<int32> GeometryCurveOffsets = { NumInputPoints };
	const TArray<FString> GeometryGroupNames = { GeometryGroupName };
	const TArray<float> GeometryCurveThickness = { FMath::Max(0.f, GetValue(Context, &Thickness)) };

	GeometryCollection::Facades::FCollectionCurveGeometryFacade CurveFacade(OutCollection);
	CurveFacade.InitCurvesCollection(PointRestPositions, CurvePointOffsets, GeometryCurveOffsets, GeometryGroupNames, GeometryCurveThickness, CurveSourceIndices);

	SetValue(Context, MoveTemp(OutCollection), &Collection);
}

#undef LOCTEXT_NAMESPACE
