// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGContext.h"
#if WITH_EDITOR

#include "Tests/PCGTestsCommon.h"

#include "Data/PCGBasePointData.h"
#include "Data/PCGSplineData.h"
#include "Elements/PCGSplineSampler.h"

#include "HAL/IConsoleManager.h"
#include "UObject/Package.h"

namespace PCGSplineSamplerInteriorRowsTests
{
	/**
	 * Closed outline with straight edges, and the number of points the interior sampler makes on each of its rows, from the lowest row up.
	 * A point is expected wherever the sampling grid is inside of the outline or on it, in a stretch of the row which holds at least two points of the grid.
	 */
	struct FShape
	{
		const TCHAR* Name = nullptr;
		TArray<FVector2D> Corners;
		float Spacing = 0.0f;
		TArray<int32> NumPointsPerRow;
	};

	/** Corners on the sampling grid, with an edge along the lowest row, the highest row, and a row through the middle. */
	FShape MakeLShape()
	{
		FShape Shape;
		Shape.Name = TEXT("L shape");
		Shape.Corners = { { -600.0, -600.0 }, { 600.0, -600.0 }, { 600.0, -200.0 }, { -200.0, -200.0 }, { -200.0, 600.0 }, { -600.0, 600.0 } };
		Shape.Spacing = 50.0f;
		Shape.NumPointsPerRow = { 25, 25, 25, 25, 25, 25, 25, 25, 25, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9 };
		return Shape;
	}

	/** Corners on the sampling grid. The edge between the two uprights is along a row, and is only a part of the outline on that row. */
	FShape MakeUShape()
	{
		FShape Shape;
		Shape.Name = TEXT("U shape");
		Shape.Corners = { { -300.0, -300.0 }, { 300.0, -300.0 }, { 300.0, 300.0 }, { 100.0, 300.0 }, { 100.0, -100.0 }, { -100.0, -100.0 }, { -100.0, 300.0 }, { -300.0, 300.0 } };
		Shape.Spacing = 50.0f;
		Shape.NumPointsPerRow = { 13, 13, 13, 13, 13, 10, 10, 10, 10, 10, 10, 10, 10 };
		return Shape;
	}

	/** Sides on the sampling grid. Sampled as a spline, the border has a sample every 100 units, so a side has an even or an odd number of border samples depending on its length. */
	FShape MakeRectangle(const TCHAR* Name, int32 NumColumns, int32 NumRows)
	{
		const double Width = 100.0 * (NumColumns - 1);
		const double Height = 100.0 * (NumRows - 1);

		FShape Shape;
		Shape.Name = Name;
		Shape.Corners = { { 0.0, 0.0 }, { Width, 0.0 }, { Width, Height }, { 0.0, Height } };
		Shape.Spacing = 100.0f;
		Shape.NumPointsPerRow.Init(NumColumns, NumRows);
		return Shape;
	}

	/** The lowest and the highest corner are each on a row, which the outline only touches. The other two corners are on a row which the outline crosses. */
	FShape MakeDiamond()
	{
		FShape Shape;
		Shape.Name = TEXT("Diamond");
		Shape.Corners = { { 0.0, -200.0 }, { 300.0, 0.0 }, { 0.0, 200.0 }, { -300.0, 0.0 } };
		Shape.Spacing = 50.0f;
		Shape.NumPointsPerRow = { 0, 3, 7, 9, 13, 9, 7, 3, 0 };
		return Shape;
	}

	/** No edge is along a row. A corner pointing down is on the lowest row, and the corner of the notch between the two legs, pointing up, is on a row through the interior. */
	FShape MakeCrown()
	{
		FShape Shape;
		Shape.Name = TEXT("Crown");
		Shape.Corners = { { -310.0, 20.0 }, { -150.0, -300.0 }, { 10.0, -50.0 }, { 170.0, -280.0 }, { 330.0, 20.0 }, { 10.0, 260.0 } };
		Shape.Spacing = 50.0f;
		Shape.NumPointsPerRow = { 0, 0, 5, 6, 10, 11, 13, 11, 9, 6, 3, 0 };
		return Shape;
	}

	UPCGSplineData* MakeSplineData(TConstArrayView<FVector2D> Corners)
	{
		TArray<FSplinePoint> SplinePoints;
		SplinePoints.Reserve(Corners.Num());
		for (int32 CornerIndex = 0; CornerIndex < Corners.Num(); ++CornerIndex)
		{
			SplinePoints.Emplace_GetRef(CornerIndex, FVector(Corners[CornerIndex], 0.0)).Type = ESplinePointType::Linear;
		}

		UPCGSplineData* SplineData = NewObject<UPCGSplineData>(GetTransientPackage(), NAME_None, RF_Transient);
		SplineData->Initialize(SplinePoints, /*bInClosedLoop=*/true, FTransform::Identity);
		return SplineData;
	}

	/**
	 * Makes the splines created and read in its scope use the spline curves, or the spline which replaces them.
	 * Projects choose one or the other, and the two do not give the same positions along a spline.
	 */
	class FScopedSplineBackend
	{
	public:
		explicit FScopedSplineBackend(bool bInUseSplineCurves)
			: UseSplineCurvesVariable(IConsoleManager::Get().FindConsoleVariable(TEXT("PCGSplineStruct.UseSplineCurves")))
			, bUseSplineCurves(bInUseSplineCurves)
		{
			if (UseSplineCurvesVariable)
			{
				UseSplineCurvesVariable->Set(bUseSplineCurves, ECVF_SetByCode);
			}
		}

		~FScopedSplineBackend()
		{
			if (UseSplineCurvesVariable)
			{
				UseSplineCurvesVariable->Unset(ECVF_SetByCode);
			}
		}

		FScopedSplineBackend(const FScopedSplineBackend&) = delete;
		FScopedSplineBackend& operator=(const FScopedSplineBackend&) = delete;

		/** False when the variable is missing, or is held to the other value by a setter with a higher priority, such as the console. */
		bool IsApplied() const
		{
			return UseSplineCurvesVariable && UseSplineCurvesVariable->GetBool() == bUseSplineCurves;
		}

	private:
		IConsoleVariable* UseSplineCurvesVariable = nullptr;
		bool bUseSplineCurves = false;
	};
}

class FPCGSplineSamplerInteriorRowsTest : public FPCGTestBaseClass
{
	using FPCGTestBaseClass::FPCGTestBaseClass;

protected:
	/** Samples the interior of the shape with each of the spline backends. */
	bool TestShape(const PCGSplineSamplerInteriorRowsTests::FShape& Shape, bool bTreatSplineAsPolyline)
	{
		bool bAllBackendsMatch = true;
		for (bool bUseSplineCurves : { true, false })
		{
			bAllBackendsMatch &= TestShapeWithSplineBackend(Shape, bTreatSplineAsPolyline, bUseSplineCurves);
		}

		return bAllBackendsMatch;
	}

	/** Samples the interior of the shape and compares the number of points on each row of the sampling grid with the expected number. */
	bool TestShapeWithSplineBackend(const PCGSplineSamplerInteriorRowsTests::FShape& Shape, bool bTreatSplineAsPolyline, bool bUseSplineCurves)
	{
		const FString CaseName = FString::Printf(TEXT("%s, %s, %s"), Shape.Name, bTreatSplineAsPolyline ? TEXT("polyline") : TEXT("spline"), bUseSplineCurves ? TEXT("spline curves") : TEXT("tangent spline"));

		const PCGSplineSamplerInteriorRowsTests::FScopedSplineBackend ScopedSplineBackend(bUseSplineCurves);
		UTEST_TRUE(*FString::Printf(TEXT("%s: spline backend is in use"), *CaseName), ScopedSplineBackend.IsApplied());

		UPCGSplineSamplerSettings* Settings = NewObject<UPCGSplineSamplerSettings>(GetTransientPackage(), NAME_None, RF_Transient);
		Settings->SamplerParams.Dimension = EPCGSplineSamplingDimension::OnInterior;
		Settings->SamplerParams.bUnbounded = true;
		Settings->SamplerParams.bTreatSplineAsPolyline = bTreatSplineAsPolyline;
		Settings->SamplerParams.InteriorSampleSpacing = Shape.Spacing;
		Settings->SamplerParams.InteriorBorderSampleSpacing = 100.0f;
		Settings->SamplerParams.InteriorSurfaceProjectionMethod = EPCGSplineInteriorSurfaceProjectionMethod::MeanValueCoordinates;

		PCGTestsCommon::FTestData TestData;
		TestData.Reset(Settings);

		FPCGTaggedData& Input = TestData.InputData.TaggedData.Emplace_GetRef();
		Input.Pin = PCGSplineSamplerConstants::SplineLabel;
		Input.Data = PCGSplineSamplerInteriorRowsTests::MakeSplineData(Shape.Corners);

		FPCGElementPtr TestElement = TestData.Settings->GetElement();
		TUniquePtr<FPCGContext> Context = TestData.InitializeTestContext();

		while (!TestElement->Execute(Context.Get())) {}

		UTEST_EQUAL(*FString::Printf(TEXT("%s: sampler output has 1 data"), *CaseName), Context->OutputData.TaggedData.Num(), 1);

		const UPCGBasePointData* PointData = Cast<const UPCGBasePointData>(Context->OutputData.TaggedData[0].Data);
		UTEST_NOT_NULL(*FString::Printf(TEXT("%s: sampler output is point data"), *CaseName), PointData);

		double MinY = TNumericLimits<double>::Max();
		for (const FVector2D& Corner : Shape.Corners)
		{
			MinY = FMath::Min(MinY, Corner.Y);
		}

		const double Spacing = Shape.Spacing;
		const double FirstRowY = FMath::CeilToDouble(MinY / Spacing) * Spacing;

		TArray<int32> NumPointsPerRow;
		NumPointsPerRow.SetNumZeroed(Shape.NumPointsPerRow.Num());

		for (const FTransform& Transform : PointData->GetConstTransformValueRange())
		{
			const FVector Location = Transform.GetLocation();
			const int32 RowIndex = FMath::RoundToInt32((Location.Y - FirstRowY) / Spacing);
			UTEST_TRUE(*FString::Printf(TEXT("%s: point is on a row of the sampling grid"), *CaseName), NumPointsPerRow.IsValidIndex(RowIndex) && Location.Y == FirstRowY + RowIndex * Spacing);
			++NumPointsPerRow[RowIndex];
		}

		// Every row is compared, so that a failure lists all of the rows which are wrong.
		bool bAllRowsMatch = true;
		for (int32 RowIndex = 0; RowIndex < NumPointsPerRow.Num(); ++RowIndex)
		{
			bAllRowsMatch &= TestEqual(*FString::Printf(TEXT("%s: number of points on the row at Y = %.0f"), *CaseName, FirstRowY + RowIndex * Spacing), NumPointsPerRow[RowIndex], Shape.NumPointsPerRow[RowIndex]);
		}

		return bAllRowsMatch;
	}
};

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSplineSamplerInteriorRowsTest_EdgesAlongRows, FPCGSplineSamplerInteriorRowsTest, "Plugins.PCG.SplineSampler.InteriorRows.EdgesAlongRows", PCGTestsCommon::TestFlags)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSplineSamplerInteriorRowsTest_CornersOnRows, FPCGSplineSamplerInteriorRowsTest, "Plugins.PCG.SplineSampler.InteriorRows.CornersOnRows", PCGTestsCommon::TestFlags)

bool FPCGSplineSamplerInteriorRowsTest_EdgesAlongRows::RunTest(const FString& Parameters)
{
	using namespace PCGSplineSamplerInteriorRowsTests;

	const FShape Shapes[] =
	{
		MakeLShape(),
		MakeUShape(),
		MakeRectangle(TEXT("Rectangle with 4 by 3 points"), 4, 3),
		MakeRectangle(TEXT("Rectangle with 5 by 4 points"), 5, 4),
		MakeRectangle(TEXT("Square with 4 by 4 points"), 4, 4),
		MakeRectangle(TEXT("Square with 5 by 5 points"), 5, 5)
	};

	bool bAllShapesMatch = true;
	for (const FShape& Shape : Shapes)
	{
		for (bool bTreatSplineAsPolyline : { false, true })
		{
			bAllShapesMatch &= TestShape(Shape, bTreatSplineAsPolyline);
		}
	}

	return bAllShapesMatch;
}

bool FPCGSplineSamplerInteriorRowsTest_CornersOnRows::RunTest(const FString& Parameters)
{
	using namespace PCGSplineSamplerInteriorRowsTests;

	// As a polyline, so that the border the sampler works with has exactly the corners of the shape.
	bool bAllShapesMatch = true;
	for (const FShape& Shape : { MakeDiamond(), MakeCrown() })
	{
		bAllShapesMatch &= TestShape(Shape, /*bTreatSplineAsPolyline=*/true);
	}

	return bAllShapesMatch;
}

#endif // WITH_EDITOR
