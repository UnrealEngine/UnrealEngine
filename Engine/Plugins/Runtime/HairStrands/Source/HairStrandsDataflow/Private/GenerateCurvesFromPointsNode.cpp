// Copyright Epic Games, Inc. All Rights Reserved.

#include "GenerateCurvesFromPointsNode.h"

#include "Dataflow/DataflowObjectInterface.h"
#include "GeometryCollection/Facades/CollectionCurveFacade.h"
#include "GeometryCollection/Facades/PointsFacade.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GenerateCurvesFromPointsNode)

#define LOCTEXT_NAMESPACE "GenerateCurvesFromPointsNode"

FGenerateCurvesFromPointsDataflowNode::FGenerateCurvesFromPointsDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Collection);
	RegisterInputConnection(&Points);
	RegisterInputConnection(&NormalSampler);
	RegisterInputConnection(&NormalAttribute);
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
	const float CurveLength = FMath::Max(0.f, GetValue(Context, &Length));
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
		bNormalInitialized = true;
	}

	TArray<FVector3f> PointRestPositions;
	TArray<int32> CurvePointOffsets;
	TArray<int32> CurveSourceIndices;
	PointRestPositions.Reserve(NumInputPoints * PointsPerCurve);
	CurvePointOffsets.Reserve(NumInputPoints);
	CurveSourceIndices.Reserve(NumInputPoints);

	const float Step = CurveLength / static_cast<float>(PointsPerCurve - 1);

	int32 PointOffset = 0;
	for (int32 Index = 0; Index < NumInputPoints; ++Index)
	{
		const FVector3f Base = BasePositions[Index];
		const FVector3f Direction = Normals[Index];
		const float LengthMultiplier = LengthMask[Index];

		for (int32 Sample = 0; Sample < PointsPerCurve; ++Sample)
		{
			PointRestPositions.Add(Base + Direction * (LengthMultiplier * Step * static_cast<float>(Sample)));
		}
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
