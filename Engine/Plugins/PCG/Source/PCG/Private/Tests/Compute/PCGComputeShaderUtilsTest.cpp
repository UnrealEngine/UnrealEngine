// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "Tests/Compute/PCGGPUTestCommon.h"

#include "PCGCommon.h"
#include "PCGGraph.h"
#include "PCGPoint.h"
#include "Compute/Elements/PCGCustomHLSL.h"
#include "Data/PCGBasePointData.h"
#include "Elements/PCGCreatePoints.h"
#include "Elements/PCGGather.h"
#include "Helpers/PCGHelpers.h"
#include "Metadata/PCGMetadataAttributeTpl.h"

#include "Algo/Count.h"
#include "Math/Interval.h"

namespace PCGComputeShaderUtilsTest
{
	FString FormatFloat3(const FVector& InVector)
	{
		return FString::Printf(TEXT("float3(%.9g, %.9g, %.9g)"), InVector.X, InVector.Y, InVector.Z);
	}

	/** Formats the transform as an HLSL float4x4 literal with the scaled axes in the columns. */
	FString FormatFloat4x4(const FTransform& InTransform)
	{
		const FMatrix Matrix = InTransform.ToMatrixWithScale();
		const FVector AxisX = Matrix.GetScaledAxis(EAxis::X);
		const FVector AxisY = Matrix.GetScaledAxis(EAxis::Y);
		const FVector AxisZ = Matrix.GetScaledAxis(EAxis::Z);
		const FVector Translation = Matrix.GetOrigin();

		return FString::Printf(TEXT("float4x4(%.9g, %.9g, %.9g, %.9g, %.9g, %.9g, %.9g, %.9g, %.9g, %.9g, %.9g, %.9g, 0, 0, 0, 1)"),
			AxisX.X, AxisY.X, AxisZ.X, Translation.X,
			AxisX.Y, AxisY.Y, AxisZ.Y, Translation.Y,
			AxisX.Z, AxisY.Z, AxisZ.Z, Translation.Z);
	}

	FPCGPoint MakePoint(const FVector& InPosition, const FRotator& InRotation, const FVector& InScale, const FVector& InBoundsMin, const FVector& InBoundsMax)
	{
		FPCGPoint Point;
		Point.Transform = FTransform(InRotation, InPosition, InScale);
		Point.BoundsMin = InBoundsMin;
		Point.BoundsMax = InBoundsMax;

		return Point;
	}

	FPCGPoint MakePoint(const FVector& InPosition, double InExtent)
	{
		return MakePoint(InPosition, FRotator::ZeroRotator, FVector::One(), FVector(-InExtent), FVector(InExtent));
	}

	/** Runs CreatePoints -> CustomHLSL -> Gather over InPoints and hands the readback point data to InValidate. */
	bool RunGraph(FAutomationTestBase* InTest, const TArray<FPCGPoint>& InPoints, const FString& InSourceText, TFunctionRef<bool(const UPCGBasePointData*)> InValidate)
	{
		FPCGGPUGraphTestRunner Runner;

		UPCGCreatePointsSettings* CreatePointsSettings = nullptr;
		UPCGNode* CreatePointsNode = Runner.Graph->AddNodeOfType<UPCGCreatePointsSettings>(CreatePointsSettings);
		CreatePointsSettings->PointsToCreate = InPoints;
		CreatePointsSettings->CoordinateSpace = EPCGCoordinateSpace::World;

		UPCGCustomHLSLSettings* HLSLSettings = nullptr;
		UPCGNode* HLSLNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(HLSLSettings);
		HLSLSettings->SetKernelType(EPCGKernelType::PointProcessor);
		HLSLSettings->SetSourceText(InSourceText);

		UPCGGatherSettings* GatherSettings = nullptr;
		UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

		Runner.Graph->AddEdge(CreatePointsNode, PCGPinConstants::DefaultOutputLabel, HLSLNode, PCGPinConstants::DefaultInputLabel);
		Runner.Graph->AddEdge(HLSLNode, PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

		TArray<FPCGDataCollection> OutNodeData;
		if (!Runner.Execute({ .Test = InTest, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
		{
			return false;
		}

		return PCGTestsCommon::ValidateSingleTaggedData(InTest, OutNodeData[0], [InTest, &InPoints, &InValidate](const FPCGTaggedData& TaggedData)
		{
			const UPCGBasePointData* OutPoints = Cast<UPCGBasePointData>(TaggedData.Data);
			if (!InTest->TestNotNull(TEXT("Readback data is point data"), OutPoints))
			{
				return false;
			}

			if (!InTest->TestEqual(TEXT("Output point count"), OutPoints->GetNumPoints(), InPoints.Num()))
			{
				return false;
			}

			return InValidate(OutPoints);
		});
	}

	/** Reads a metadata attribute into OutValues, one entry per point. */
	template <typename T>
	bool ReadAttribute(FAutomationTestBase* InTest, const UPCGBasePointData* InPoints, const TCHAR* InName, TArray<T>& OutValues)
	{
		const UPCGMetadata* Metadata = InPoints->ConstMetadata();
		const FPCGMetadataAttribute<T>* Attribute = Metadata ? Metadata->GetConstTypedAttribute<T>(FName(InName)) : nullptr;

		if (!Attribute)
		{
			InTest->AddError(FString::Printf(TEXT("Output has no '%s' attribute of the expected type"), InName));
			return false;
		}

		const FConstPCGPointValueRanges Ranges(InPoints);

		OutValues.Reset(InPoints->GetNumPoints());
		for (int32 Index = 0; Index < InPoints->GetNumPoints(); ++Index)
		{
			OutValues.Add(Attribute->GetValueFromItemKey(Ranges.MetadataEntryRange[Index]));
		}

		return true;
	}

	bool CheckBool(FAutomationTestBase* InTest, const TCHAR* InWhat, int32 InIndex, bool bInActual, bool bInExpected)
	{
		return InTest->TestTrue(*FString::Printf(TEXT("[%d] %s (expected %d, got %d)"), InIndex, InWhat, bInExpected, bInActual), bInActual == bInExpected);
	}

	bool CheckFloat(FAutomationTestBase* InTest, const TCHAR* InWhat, int32 InIndex, double InActual, double InExpected, double InTolerance)
	{
		return InTest->TestNearlyEqual(*FString::Printf(TEXT("[%d] %s"), InIndex, InWhat), InActual, InExpected, InTolerance);
	}

	/** Fails if every point got the same answer, which a helper stuck on one result would also produce. */
	bool CheckBothOutcomes(FAutomationTestBase* InTest, const TCHAR* InWhat, const TArray<bool>& InValues)
	{
		const int32 NumTrue = static_cast<int32>(Algo::Count(InValues, true));

		return InTest->TestTrue(*FString::Printf(TEXT("%s returns both true and false"), InWhat), NumTrue > 0 && NumTrue < InValues.Num());
	}

	/** Fails if the values never cross zero. */
	bool CheckBothSigns(FAutomationTestBase* InTest, const TCHAR* InWhat, const TArray<float>& InValues, double InTolerance)
	{
		const bool bAnyNegative = InValues.ContainsByPredicate([InTolerance](float InValue) { return InValue < -InTolerance; });
		const bool bAnyPositive = InValues.ContainsByPredicate([InTolerance](float InValue) { return InValue > InTolerance; });

		return InTest->TestTrue(*FString::Printf(TEXT("%s returns both signs"), InWhat), bAnyNegative && bAnyPositive);
	}

	/** Half open box overlap. FBox::Intersect is inclusive, so it cannot stand in for this. */
	bool ReferenceOverlap(const FBox& InA, const FBox& InB)
	{
		return InA.Min.X < InB.Max.X && InB.Min.X < InA.Max.X
			&& InA.Min.Y < InB.Max.Y && InB.Min.Y < InA.Max.Y
			&& InA.Min.Z < InB.Max.Z && InB.Min.Z < InA.Max.Z;
	}

	/** Signed distance between two axis aligned boxes. Negative when they overlap, by the shallowest per axis overlap. */
	double ReferenceDistance(const FBox& InQuery, const FBox& InTarget)
	{
		const double OutsideDistance = FMath::Sqrt(InQuery.ComputeSquaredDistanceToBox(InTarget));
		if (OutsideDistance > 0.0)
		{
			return OutsideDistance;
		}

		const FVector OverlapLow = InTarget.Max - InQuery.Min;
		const FVector OverlapHigh = InQuery.Max - InTarget.Min;

		return -FMath::Min3(
			FMath::Min(OverlapLow.X, OverlapHigh.X),
			FMath::Min(OverlapLow.Y, OverlapHigh.Y),
			FMath::Min(OverlapLow.Z, OverlapHigh.Z));
	}

	/** Signed distance from a world position to an oriented box, by unrotating into the box's frame. */
	double ReferenceOBBDistance(const FTransform& InTransform, const FBox& InBounds, const FVector& InWorldPosition)
	{
		const FVector Extent = InBounds.GetExtent() * InTransform.GetScale3D().GetAbs();
		const FVector Offset = InTransform.GetRotation().UnrotateVector(InWorldPosition - InTransform.TransformPosition(InBounds.GetCenter()));

		return ReferenceDistance(FBox(Offset, Offset), FBox(-Extent, Extent));
	}

	void GetWorldVertices(const FTransform& InTransform, const FBox& InBounds, FVector (&OutVertices)[8])
	{
		InBounds.GetVertices(OutVertices);

		for (FVector& Vertex : OutVertices)
		{
			Vertex = InTransform.TransformPosition(Vertex);
		}
	}

	FDoubleInterval ProjectOntoAxis(const FVector (&InVertices)[8], const FVector& InAxis)
	{
		FDoubleInterval Range;

		for (const FVector& Vertex : InVertices)
		{
			Range.Include(FVector::DotProduct(Vertex, InAxis));
		}

		return Range;
	}

	/**
	 * Widest separating axis gap between two oriented boxes, taken from the projected corners rather than from an axis dot product matrix.
	 * Negative when the boxes overlap.
	 */
	double ReferenceOBBGap(const FTransform& InTransformA, const FBox& InBoundsA, const FTransform& InTransformB, const FBox& InBoundsB)
	{
		FVector VerticesA[8];
		FVector VerticesB[8];
		GetWorldVertices(InTransformA, InBoundsA, VerticesA);
		GetWorldVertices(InTransformB, InBoundsB, VerticesB);

		const FVector AxesA[3] = { InTransformA.GetUnitAxis(EAxis::X), InTransformA.GetUnitAxis(EAxis::Y), InTransformA.GetUnitAxis(EAxis::Z) };
		const FVector AxesB[3] = { InTransformB.GetUnitAxis(EAxis::X), InTransformB.GetUnitAxis(EAxis::Y), InTransformB.GetUnitAxis(EAxis::Z) };

		TArray<FVector, TInlineAllocator<15>> Axes;
		Axes.Append(AxesA, 3);
		Axes.Append(AxesB, 3);

		for (const FVector& AxisA : AxesA)
		{
			for (const FVector& AxisB : AxesB)
			{
				// Skips near parallel pairs on the same threshold IntersectOBB uses.
				const FVector Cross = FVector::CrossProduct(AxisA, AxisB);
				if (Cross.SizeSquared() > 1e-6)
				{
					Axes.Add(Cross.GetUnsafeNormal());
				}
			}
		}

		double MaxGap = TNumericLimits<double>::Lowest();

		for (const FVector& Axis : Axes)
		{
			const FDoubleInterval RangeA = ProjectOntoAxis(VerticesA, Axis);
			const FDoubleInterval RangeB = ProjectOntoAxis(VerticesB, Axis);

			MaxGap = FMath::Max(MaxGap, FMath::Max(RangeB.Min - RangeA.Max, RangeA.Min - RangeB.Max));
		}

		return MaxGap;
	}
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGComputeShaderUtilsIntersectAABBTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.ShaderUtils.IntersectAABB",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGComputeShaderUtilsIntersectAABBTest::RunTest(const FString& Parameters)
{
	using namespace PCGComputeShaderUtilsTest;

	constexpr double Tolerance = 0.01;

	const FBox TargetBox(FVector(-300.0, -200.0, -100.0), FVector(300.0, 200.0, 100.0));

	// Identity rotation and unit scale throughout, so a point's world box is its position offset by its local bounds.
	const TArray<FPCGPoint> Points = {
		MakePoint(FVector(0.0, 0.0, 0.0), 50.0),

		// On each min and max face in turn.
		MakePoint(FVector(-300.0, 0.0, 0.0), 50.0),
		MakePoint(FVector(300.0, 0.0, 0.0), 50.0),
		MakePoint(FVector(0.0, -200.0, 0.0), 50.0),
		MakePoint(FVector(0.0, 200.0, 0.0), 50.0),
		MakePoint(FVector(0.0, 0.0, -100.0), 50.0),
		MakePoint(FVector(0.0, 0.0, 100.0), 50.0),

		// Box meets the target's max X face exactly.
		MakePoint(FVector(350.0, 0.0, 0.0), 50.0),

		// Clear of the target, on one axis and on all three.
		MakePoint(FVector(1000.0, 0.0, 0.0), 50.0),
		MakePoint(FVector(-1000.0, -1000.0, -1000.0), 50.0),

		// Box swallows the target.
		MakePoint(FVector(0.0, 0.0, 0.0), 5000.0),

		// Position outside the target, boxes still overlapping.
		MakePoint(FVector(0.0, 250.0, 0.0), 100.0),
	};

	const FString SourceText = FString::Printf(TEXT(
		"const float3 TargetMin = %s;\n"
		"const float3 TargetMax = %s;\n"
		"\n"
		"const float3 PointPosition = In_GetPosition(In_DataIndex, ElementIndex);\n"
		"const float3 PointMin = PointPosition + In_GetBoundsMin(In_DataIndex, ElementIndex);\n"
		"const float3 PointMax = PointPosition + In_GetBoundsMax(In_DataIndex, ElementIndex);\n"
		"\n"
		"Out_SetBool(Out_DataIndex, ElementIndex, 'PositionInside', IntersectAABB(PointPosition, TargetMin, TargetMax));\n"
		"Out_SetBool(Out_DataIndex, ElementIndex, 'BoxesOverlap', IntersectAABB(PointMin, PointMax, TargetMin, TargetMax));\n"
		"Out_SetFloat(Out_DataIndex, ElementIndex, 'PositionDistance', SignedDistanceToAABB(PointPosition, TargetMin, TargetMax));\n"
		"Out_SetFloat(Out_DataIndex, ElementIndex, 'BoxDistance', SignedDistanceToAABB(PointMin, PointMax, TargetMin, TargetMax));\n"),
		*FormatFloat3(TargetBox.Min),
		*FormatFloat3(TargetBox.Max));

	return RunGraph(this, Points, SourceText, [&](const UPCGBasePointData* OutPoints)
	{
		TArray<bool> PositionInside;
		TArray<bool> BoxesOverlap;
		TArray<float> PositionDistance;
		TArray<float> BoxDistance;

		if (!ReadAttribute(this, OutPoints, TEXT("PositionInside"), PositionInside)
			|| !ReadAttribute(this, OutPoints, TEXT("BoxesOverlap"), BoxesOverlap)
			|| !ReadAttribute(this, OutPoints, TEXT("PositionDistance"), PositionDistance)
			|| !ReadAttribute(this, OutPoints, TEXT("BoxDistance"), BoxDistance))
		{
			return false;
		}

		bool bPassed = true;

		for (int32 Index = 0; Index < Points.Num(); ++Index)
		{
			const FVector Position = Points[Index].Transform.GetLocation();
			const FBox WorldBox(Position + Points[Index].BoundsMin, Position + Points[Index].BoundsMax);

			bPassed &= CheckBool(this, TEXT("IntersectAABB position"), Index, PositionInside[Index], PCGHelpers::IsInsideBounds(TargetBox, Position));
			bPassed &= CheckBool(this, TEXT("IntersectAABB box"), Index, BoxesOverlap[Index], ReferenceOverlap(WorldBox, TargetBox));
			bPassed &= CheckFloat(this, TEXT("SignedDistanceToAABB position"), Index, PositionDistance[Index], ReferenceDistance(FBox(Position, Position), TargetBox), Tolerance);
			bPassed &= CheckFloat(this, TEXT("SignedDistanceToAABB box"), Index, BoxDistance[Index], ReferenceDistance(WorldBox, TargetBox), Tolerance);
		}

		bPassed &= CheckBothOutcomes(this, TEXT("IntersectAABB position"), PositionInside);
		bPassed &= CheckBothOutcomes(this, TEXT("IntersectAABB box"), BoxesOverlap);
		bPassed &= CheckBothSigns(this, TEXT("SignedDistanceToAABB position"), PositionDistance, Tolerance);
		bPassed &= CheckBothSigns(this, TEXT("SignedDistanceToAABB box"), BoxDistance, Tolerance);

		return bPassed;
	});
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGComputeShaderUtilsIntersectOBBTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.ShaderUtils.IntersectOBB",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGComputeShaderUtilsIntersectOBBTest::RunTest(const FString& Parameters)
{
	using namespace PCGComputeShaderUtilsTest;

	constexpr double Tolerance = 0.1;

	// A 400 x 100 x 100 slab running along (1, 1, 0), with local bounds that do not straddle its origin.
	const FTransform TargetTransform(FRotator(0.0, 45.0, 0.0), FVector(100.0, 0.0, 0.0), FVector(2.0, 1.0, 1.0));
	const FBox TargetBounds(FVector(0.0, -50.0, -50.0), FVector(200.0, 50.0, 50.0));

	const FVector TargetCenter = TargetTransform.TransformPosition(TargetBounds.GetCenter());
	const FVector TargetShortAxis = TargetTransform.GetUnitAxis(EAxis::Y);

	// Takes a position in the target's local space.
	auto AtTargetLocal = [&TargetTransform](double InX, double InY, double InZ)
	{
		return TargetTransform.TransformPosition(FVector(InX, InY, InZ));
	};

	const TArray<FPCGPoint> Points = {
		// Inside, at the center and partway along the long axis.
		MakePoint(AtTargetLocal(100.0, 0.0, 0.0), 30.0),
		MakePoint(AtTargetLocal(150.0, 0.0, 0.0), 30.0),

		// Past the +X face, and behind the origin end.
		MakePoint(AtTargetLocal(250.0, 0.0, 0.0), 30.0),
		MakePoint(AtTargetLocal(-40.0, 0.0, 0.0), 30.0),

		// Off the short axis, inside the target's world bounds but outside the oriented box.
		MakePoint(AtTargetLocal(100.0, 80.0, 0.0), 10.0),

		// Same position with a bigger box, so the boxes overlap while the position stays outside.
		MakePoint(AtTargetLocal(100.0, 80.0, 0.0), 60.0),

		// Clear of the target.
		MakePoint(FVector(5000.0, 0.0, 0.0), 50.0),
		MakePoint(TargetCenter + 600.0 * TargetShortAxis, FRotator(0.0, 30.0, 0.0), FVector(1.0, 2.0, 1.0), FVector(-40.0), FVector(40.0)),

		// Long box crossing the target at right angles through its center.
		MakePoint(TargetCenter, FRotator(0.0, -45.0, 0.0), FVector::One(), FVector(-300.0, -20.0, -20.0), FVector(300.0, 20.0, 20.0)),

		// Stacked above on Z with a 2x Z scale. The first clears the target, the second reaches it only because of the scale.
		MakePoint(TargetCenter + FVector(0.0, 0.0, 400.0), FRotator::ZeroRotator, FVector(1.0, 1.0, 2.0), FVector(-50.0), FVector(50.0)),
		MakePoint(TargetCenter + FVector(0.0, 0.0, 120.0), FRotator::ZeroRotator, FVector(1.0, 1.0, 2.0), FVector(-50.0), FVector(50.0)),

		// Negative scale.
		MakePoint(TargetCenter, FRotator::ZeroRotator, FVector(-1.0, 1.0, 1.0), FVector(-40.0), FVector(40.0)),

		// Rotated, scaled 3x on X, bounds off its origin. Puts the query position at local (70.7, 0, 0), inside its 50..100 span on X.
		MakePoint(TargetCenter - FVector(150.0, 150.0, 0.0), FRotator(0.0, 45.0, 0.0), FVector(3.0, 1.0, 1.0), FVector(50.0, -30.0, -30.0), FVector(100.0, 30.0, 30.0)),
	};

	// Run against each point's own transform, straight out of In_GetPointTransform, rather than a float4x4 this file emitted.
	const FVector QueryPosition = TargetCenter;

	const FString SourceText = FString::Printf(TEXT(
		"const float4x4 TargetTransform = %s;\n"
		"const float3 TargetMin = %s;\n"
		"const float3 TargetMax = %s;\n"
		"const float3 QueryPosition = %s;\n"
		"\n"
		"const float3 PointPosition = In_GetPosition(In_DataIndex, ElementIndex);\n"
		"const float4x4 PointTransform = In_GetPointTransform(In_DataIndex, ElementIndex);\n"
		"const float3 PointMin = In_GetBoundsMin(In_DataIndex, ElementIndex);\n"
		"const float3 PointMax = In_GetBoundsMax(In_DataIndex, ElementIndex);\n"
		"\n"
		"Out_SetBool(Out_DataIndex, ElementIndex, 'PositionInside', IntersectOBB(PointPosition, TargetTransform, TargetMin, TargetMax));\n"
		"Out_SetBool(Out_DataIndex, ElementIndex, 'BoxesOverlap', IntersectOBB(PointTransform, PointMin, PointMax, TargetTransform, TargetMin, TargetMax));\n"
		"Out_SetBool(Out_DataIndex, ElementIndex, 'QueryInPointBox', IntersectOBB(QueryPosition, PointTransform, PointMin, PointMax));\n"
		"Out_SetFloat(Out_DataIndex, ElementIndex, 'PositionDistance', SignedDistanceToOBB(PointPosition, TargetTransform, TargetMin, TargetMax));\n"),
		*FormatFloat4x4(TargetTransform),
		*FormatFloat3(TargetBounds.Min),
		*FormatFloat3(TargetBounds.Max),
		*FormatFloat3(QueryPosition));

	return RunGraph(this, Points, SourceText, [&](const UPCGBasePointData* OutPoints)
	{
		TArray<bool> PositionInside;
		TArray<bool> BoxesOverlap;
		TArray<bool> QueryInPointBox;
		TArray<float> PositionDistance;

		if (!ReadAttribute(this, OutPoints, TEXT("PositionInside"), PositionInside)
			|| !ReadAttribute(this, OutPoints, TEXT("BoxesOverlap"), BoxesOverlap)
			|| !ReadAttribute(this, OutPoints, TEXT("QueryInPointBox"), QueryInPointBox)
			|| !ReadAttribute(this, OutPoints, TEXT("PositionDistance"), PositionDistance))
		{
			return false;
		}

		const FBox TargetWorldBounds = TargetBounds.TransformBy(TargetTransform);

		bool bPassed = true;
		bool bAnyRotationSensitiveMiss = false;

		for (int32 Index = 0; Index < Points.Num(); ++Index)
		{
			const FTransform& Transform = Points[Index].Transform;
			const FVector Position = Transform.GetLocation();
			const FBox Bounds = Points[Index].GetLocalBounds();

			bPassed &= CheckBool(this, TEXT("IntersectOBB position"), Index, PositionInside[Index], PCGHelpers::IsInsideBounds(TargetBounds, TargetTransform.InverseTransformPosition(Position)));
			bPassed &= CheckBool(this, TEXT("IntersectOBB box"), Index, BoxesOverlap[Index], ReferenceOBBGap(Transform, Bounds, TargetTransform, TargetBounds) < 0.0);
			bPassed &= CheckBool(this, TEXT("IntersectOBB query in point box"), Index, QueryInPointBox[Index], PCGHelpers::IsInsideBounds(Bounds, Transform.InverseTransformPosition(QueryPosition)));
			bPassed &= CheckFloat(this, TEXT("SignedDistanceToOBB position"), Index, PositionDistance[Index], ReferenceOBBDistance(TargetTransform, TargetBounds, Position), Tolerance);

			bAnyRotationSensitiveMiss |= !PositionInside[Index] && PCGHelpers::IsInsideBounds(TargetWorldBounds, Position);
		}

		bPassed &= CheckBothOutcomes(this, TEXT("IntersectOBB position"), PositionInside);
		bPassed &= CheckBothOutcomes(this, TEXT("IntersectOBB box"), BoxesOverlap);
		bPassed &= CheckBothOutcomes(this, TEXT("IntersectOBB query in point box"), QueryInPointBox);
		bPassed &= CheckBothSigns(this, TEXT("SignedDistanceToOBB position"), PositionDistance, Tolerance);

		bPassed &= TestTrue(TEXT("Some position is inside the target's world bounds but outside the oriented box"), bAnyRotationSensitiveMiss);

		return bPassed;
	});
}

#endif // WITH_EDITOR
