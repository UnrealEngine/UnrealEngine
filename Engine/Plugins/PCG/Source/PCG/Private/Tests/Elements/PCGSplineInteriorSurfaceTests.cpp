// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGContext.h"
#if WITH_EDITOR

#include "Tests/PCGTestsCommon.h"

#include "Data/PCGBasePointData.h"
#include "Data/PCGSplineData.h"
#include "Data/PCGSplineInteriorSurfaceData.h"
#include "Elements/PCGCreateSurfaceFromSpline.h"
#include "Elements/PCGProjectionParams.h"
#include "Elements/PCGSplineSampler.h"
#include "Helpers/PCGSplineInteriorSurface.h"

#include "Algo/Reverse.h"
#include "Async/ParallelFor.h"
#include "Serialization/ArchiveCrc32.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "UObject/Package.h"

namespace PCGSplineInteriorSurfaceTests
{
	const EPCGSplineInteriorSurfaceProjectionMethod AllMethods[] =
	{
		EPCGSplineInteriorSurfaceProjectionMethod::InverseDistanceWeighting,
		EPCGSplineInteriorSurfaceProjectionMethod::MeanValueCoordinates,
		EPCGSplineInteriorSurfaceProjectionMethod::MinimalSurface
	};

	const EPCGSplineInteriorSurfaceProjectionMethod NewMethods[] =
	{
		EPCGSplineInteriorSurfaceProjectionMethod::MeanValueCoordinates,
		EPCGSplineInteriorSurfaceProjectionMethod::MinimalSurface
	};

	/** Splines are evaluated with single precision interpolation factors, so points sampled on a flat or planar spline are only flat or planar to about this tolerance. */
	constexpr double SplineTolerance = 1.0e-3;

	/** Reference implementation of inverse distance weighting, which the legacy method must match exactly. */
	double ReferenceInverseDistanceWeighting(const TArray<FVector>& SplinePoints, const FVector& PointToProject)
	{
		double SumZ = 0.f;
		double SumWeights = 0.f;

		for (int32 PointIndex = 0; PointIndex < SplinePoints.Num(); ++PointIndex)
		{
			const FVector& Point = SplinePoints[PointIndex];
			const double DistanceSquared = FVector::DistSquaredXY(PointToProject, Point);

			if (FMath::IsNearlyZero(DistanceSquared))
			{
				return Point.Z;
			}

			const double Weight = 1.f / DistanceSquared;

			SumWeights += Weight;
			SumZ += Point.Z * Weight;
		}

		return FMath::IsNearlyZero(SumWeights) ? 0.0 : SumZ / SumWeights;
	}

	double PlaneHeight(const FVector& Location)
	{
		return 0.1 * Location.X - 0.05 * Location.Y + 120.0;
	}

	double BumpyHeight(const FVector& Location)
	{
		return 300.0 * FMath::Sin(Location.X / 900.0) + 200.0 * FMath::Cos(Location.Y / 700.0) + 2000.0;
	}

	/** Convex outline with a slightly wavy radius. None of the shapes have points or edges on round coordinates, where the rows of the interior sampler are. */
	TArray<FVector> MakeBlob(int32 NumPoints, TFunctionRef<double(const FVector&)> HeightFunction)
	{
		TArray<FVector> Points;
		Points.Reserve(NumPoints);

		for (int32 PointIndex = 0; PointIndex < NumPoints; ++PointIndex)
		{
			const double Angle = UE_DOUBLE_TWO_PI * (PointIndex + 0.37) / NumPoints;
			const double Radius = 3000.0 + 400.0 * FMath::Sin(3.0 * Angle);
			FVector& Point = Points.Emplace_GetRef(Radius * FMath::Cos(Angle), Radius * FMath::Sin(Angle), 0.0);
			Point.Z = HeightFunction(Point);
		}

		return Points;
	}

	/** Walks along a closed outline and places a point every Spacing units. */
	TArray<FVector> MakeOutline(TConstArrayView<FVector2D> Corners, double Spacing, TFunctionRef<double(const FVector&)> HeightFunction)
	{
		TArray<FVector> Points;

		for (int32 CornerIndex = 0; CornerIndex < Corners.Num(); ++CornerIndex)
		{
			const FVector2D& Start = Corners[CornerIndex];
			const FVector2D& End = Corners[(CornerIndex + 1) % Corners.Num()];
			const int32 NumSteps = FMath::Max(1, FMath::RoundToInt32(FVector2D::Distance(Start, End) / Spacing));

			for (int32 StepIndex = 0; StepIndex < NumSteps; ++StepIndex)
			{
				FVector& Point = Points.Emplace_GetRef(FMath::Lerp(Start, End, static_cast<double>(StepIndex) / NumSteps), 0.0);
				Point.Z = HeightFunction(Point);
			}
		}

		return Points;
	}

	/** Strongly concave U shape, open towards +Y. */
	TArray<FVector> MakeUShape(TFunctionRef<double(const FVector&)> HeightFunction)
	{
		const FVector2D Corners[] = { {37.5, 61.3}, {5037.5, 61.3}, {5037.5, 5061.3}, {4037.5, 5061.3}, {4037.5, 1061.3}, {1037.5, 1061.3}, {1037.5, 5061.3}, {37.5, 5061.3} };
		return MakeOutline(Corners, 250.0, HeightFunction);
	}

	/** Long thin rectangle. */
	TArray<FVector> MakeThinShape(TFunctionRef<double(const FVector&)> HeightFunction)
	{
		const FVector2D Corners[] = { {37.5, 61.3}, {12037.5, 61.3}, {12037.5, 361.3}, {37.5, 361.3} };
		return MakeOutline(Corners, 150.0, HeightFunction);
	}

	UPCGSplineData* MakeSplineData(const TArray<FVector>& Points, bool bLinear)
	{
		TArray<FSplinePoint> SplinePoints;
		SplinePoints.Reserve(Points.Num());
		for (int32 PointIndex = 0; PointIndex < Points.Num(); ++PointIndex)
		{
			SplinePoints.Emplace_GetRef(PointIndex, Points[PointIndex]).Type = bLinear ? ESplinePointType::Linear : ESplinePointType::Curve;
		}

		UPCGSplineData* SplineData = NewObject<UPCGSplineData>(GetTransientPackage(), NAME_None, RF_Transient);
		SplineData->Initialize(SplinePoints, /*bInClosedLoop=*/true, FTransform::Identity);
		return SplineData;
	}

	void GetHeightRange(const TArray<FVector>& Points, double& OutMinHeight, double& OutMaxHeight)
	{
		OutMinHeight = TNumericLimits<double>::Max();
		OutMaxHeight = TNumericLimits<double>::Lowest();
		for (const FVector& Point : Points)
		{
			OutMinHeight = FMath::Min(OutMinHeight, Point.Z);
			OutMaxHeight = FMath::Max(OutMaxHeight, Point.Z);
		}
	}

	/** Even-odd test, to tell which locations of a grid are inside of a border polygon. */
	bool IsInsidePolygon(const TArray<FVector>& Polygon, const FVector& Location)
	{
		bool bInside = false;
		for (int32 PointIndex = 0, PreviousIndex = Polygon.Num() - 1; PointIndex < Polygon.Num(); PreviousIndex = PointIndex++)
		{
			const FVector& Point = Polygon[PointIndex];
			const FVector& Previous = Polygon[PreviousIndex];
			if (((Point.Y > Location.Y) != (Previous.Y > Location.Y)) && (Location.X < (Previous.X - Point.X) * (Location.Y - Point.Y) / (Previous.Y - Point.Y) + Point.X))
			{
				bInside = !bInside;
			}
		}

		return bInside;
	}

	/** Border samples as the interior sampler computes them from the sampler params. */
	TArray<FVector> GetSamplerBorderPoints(const UPCGSplineData* SplineData, const FPCGSplineSamplerParams& Params)
	{
		TArray<FVector> BorderPoints;

		if (Params.bTreatSplineAsPolyline)
		{
			for (int32 SegmentIndex = 0; SegmentIndex < SplineData->GetNumSegments(); ++SegmentIndex)
			{
				BorderPoints.Add(SplineData->GetLocationAtDistance(SegmentIndex, 0, /*bWorldSpace=*/false));
			}
		}
		else
		{
			const FVector::FReal SplineLength = SplineData->SplineStruct.GetSplineLength();
			for (FVector::FReal Length = 0.f; Length < SplineLength; Length += Params.InteriorBorderSampleSpacing)
			{
				BorderPoints.Add(SplineData->SplineStruct.GetLocationAtDistanceAlongSpline(Length, ESplineCoordinateSpace::Local));
			}
		}

		return BorderPoints;
	}

	/** Disk whose border heights follow the given function. */
	TArray<FVector> MakeDisk(const FVector2D& Center, double Radius, int32 NumPoints, TFunctionRef<double(const FVector&)> HeightFunction)
	{
		TArray<FVector> Points;
		Points.Reserve(NumPoints);

		for (int32 PointIndex = 0; PointIndex < NumPoints; ++PointIndex)
		{
			const double Angle = UE_DOUBLE_TWO_PI * (PointIndex + 0.25) / NumPoints;
			FVector& Point = Points.Emplace_GetRef(Center.X + Radius * FMath::Cos(Angle), Center.Y + Radius * FMath::Sin(Angle), 0.0);
			Point.Z = HeightFunction(Point);
		}

		return Points;
	}

	/** Square whose border steps up by WallHeight over WallWidth, half way along two opposite sides. */
	TArray<FVector> MakeSquareWithWall(double WallWidth, double WallHeight)
	{
		TArray<FVector> Points;
		for (int32 PointIndex = 0; PointIndex < 40; ++PointIndex)
		{
			Points.Emplace(PointIndex * 100.0, 0.0, PointIndex > 20 ? WallHeight : 0.0);
			if (PointIndex == 20)
			{
				Points.Emplace(PointIndex * 100.0 + WallWidth, 0.0, WallHeight);
			}
		}

		for (int32 PointIndex = 0; PointIndex < 40; ++PointIndex)
		{
			Points.Emplace(4000.0, PointIndex * 100.0, WallHeight);
		}

		for (int32 PointIndex = 0; PointIndex < 40; ++PointIndex)
		{
			if (PointIndex == 20)
			{
				Points.Emplace(4000.0 - PointIndex * 100.0 + WallWidth, 4000.0, WallHeight);
			}

			Points.Emplace(4000.0 - PointIndex * 100.0, 4000.0, PointIndex < 20 ? WallHeight : 0.0);
		}

		for (int32 PointIndex = 0; PointIndex < 40; ++PointIndex)
		{
			Points.Emplace(0.0, 4000.0 - PointIndex * 100.0, 0.0);
		}

		return Points;
	}

	/** Area of the surface over the cells of a grid which are fully inside of the border, relative to the area of these cells. */
	double GetRelativeSurfaceArea(const FPCGSplineInteriorSurface& Surface, const TArray<FVector>& BorderPoints, double CellSize)
	{
		FBox Bounds(BorderPoints);
		const int32 NumX = FMath::CeilToInt32(Bounds.GetSize().X / CellSize) + 1;
		const int32 NumY = FMath::CeilToInt32(Bounds.GetSize().Y / CellSize) + 1;

		TArray<double> Heights;
		TArray<bool> InsideNodes;
		Heights.SetNumZeroed(NumX * NumY);
		InsideNodes.SetNumZeroed(NumX * NumY);
		for (int32 Y = 0; Y < NumY; ++Y)
		{
			for (int32 X = 0; X < NumX; ++X)
			{
				const FVector Location(Bounds.Min.X + X * CellSize, Bounds.Min.Y + Y * CellSize, 0.0);
				InsideNodes[Y * NumX + X] = IsInsidePolygon(BorderPoints, Location);
				Heights[Y * NumX + X] = InsideNodes[Y * NumX + X] ? Surface.GetHeight(Location) : 0.0;
			}
		}

		double SurfaceArea = 0.0;
		double FlatArea = 0.0;
		for (int32 Y = 0; Y + 1 < NumY; ++Y)
		{
			for (int32 X = 0; X + 1 < NumX; ++X)
			{
				const int32 Node = Y * NumX + X;
				if (InsideNodes[Node] && InsideNodes[Node + 1] && InsideNodes[Node + NumX] && InsideNodes[Node + NumX + 1])
				{
					// Two triangles per cell.
					const double FirstSlopeSquared = (FMath::Square(Heights[Node + 1] - Heights[Node]) + FMath::Square(Heights[Node + NumX] - Heights[Node])) / FMath::Square(CellSize);
					const double SecondSlopeSquared = (FMath::Square(Heights[Node + NumX + 1] - Heights[Node + NumX]) + FMath::Square(Heights[Node + NumX + 1] - Heights[Node + 1])) / FMath::Square(CellSize);
					SurfaceArea += 0.5 * (FMath::Sqrt(1.0 + FirstSlopeSquared) + FMath::Sqrt(1.0 + SecondSlopeSquared));
					FlatArea += 1.0;
				}
			}
		}

		return FlatArea > 0.0 ? SurfaceArea / FlatArea : 1.0;
	}

	/**
	 * Rows of the interior sampler for the legacy method: an even share of the rows per dispatch, each stepped through by adding the spacing over and over.
	 * A dispatch can step once too many and repeat the first row of the next one, which existing graphs depend on.
	 */
	TArray<double> GetLegacySamplerRows(const UPCGSplineData* SplineData, const FPCGSplineSamplerParams& Params, int32 NumTasks, double& OutMinY)
	{
		const FBoxSphereBounds SplineLocalBounds = SplineData->SplineStruct.LocalBounds;
		FVector MinPoint = SplineLocalBounds.Origin - SplineLocalBounds.BoxExtent;
		FVector MaxPoint = SplineLocalBounds.Origin + SplineLocalBounds.BoxExtent;
		for (const FVector& BorderPoint : GetSamplerBorderPoints(SplineData, Params))
		{
			MinPoint = FVector::Min(MinPoint, BorderPoint);
			MaxPoint = FVector::Max(MaxPoint, BorderPoint);
		}

		const double MinY = FMath::CeilToDouble(MinPoint.Y / Params.InteriorSampleSpacing) * Params.InteriorSampleSpacing;
		const double MaxY = FMath::FloorToDouble(MaxPoint.Y / Params.InteriorSampleSpacing) * Params.InteriorSampleSpacing;
		const int32 NumIterations = (MaxY + UE_KINDA_SMALL_NUMBER - MinY) / Params.InteriorSampleSpacing;
		const int32 NumDispatch = FMath::Max(1, FMath::Min(NumTasks, NumIterations / 4));
		const int32 NumIterationsPerDispatch = NumIterations / NumDispatch;

		TArray<double> Rows;
		for (int32 DispatchIndex = 0; DispatchIndex < NumDispatch; ++DispatchIndex)
		{
			const bool bIsLastDispatch = (DispatchIndex == (NumDispatch - 1));
			const int32 StartIterationIndex = DispatchIndex * NumIterationsPerDispatch;
			const int32 EndIterationIndex = bIsLastDispatch ? NumIterations : (StartIterationIndex + NumIterationsPerDispatch);

			const double LocalMinY = MinY + StartIterationIndex * Params.InteriorSampleSpacing;
			const double LocalMaxY = bIsLastDispatch ? (MaxY + UE_KINDA_SMALL_NUMBER) : (MinY + EndIterationIndex * Params.InteriorSampleSpacing);

			for (double Y = LocalMinY; Y < LocalMaxY; Y += Params.InteriorSampleSpacing)
			{
				Rows.Add(Y);
			}
		}

		OutMinY = MinY;
		return Rows;
	}

	/** Border points as the spline interior surface data caches them. */
	TArray<FVector> GetSurfaceDataBorderPoints(const UPCGSplineData* SplineData)
	{
		FPCGSplineSamplerParams SamplerParams;
		SamplerParams.Mode = EPCGSplineSamplingMode::Subdivision;
		SamplerParams.SubdivisionsPerSegment = 5;

		UPCGBasePointData* PointData = FPCGContext::NewPointData_AnyThread(nullptr);
		PCGSplineSamplerHelpers::SampleLineData(nullptr, SplineData, /*InBoundingShape=*/nullptr, /*InProjectionTarget=*/nullptr, /*InProjectionParams=*/{}, SamplerParams, PointData);

		TArray<FVector> BorderPoints;
		for (const FTransform& Transform : PointData->GetConstTransformValueRange())
		{
			BorderPoints.Add(Transform.GetLocation());
		}

		return BorderPoints;
	}
}

class FPCGSplineInteriorSurfaceTest : public FPCGTestBaseClass
{
	using FPCGTestBaseClass::FPCGTestBaseClass;

protected:
	/** Runs the spline sampler on the interior of the spline and returns the location of the sampled points. */
	bool RunInteriorSampler(const UPCGSplineData* SplineData, const FPCGSplineSamplerParams& Params, TArray<FVector>& OutLocations, int32 NumTasks = 1)
	{
		UPCGSplineSamplerSettings* Settings = NewObject<UPCGSplineSamplerSettings>(GetTransientPackage(), NAME_None, RF_Transient);
		Settings->SamplerParams = Params;
		Settings->SamplerParams.Dimension = EPCGSplineSamplingDimension::OnInterior;
		Settings->SamplerParams.bUnbounded = true;

		PCGTestsCommon::FTestData TestData;
		TestData.Reset(Settings);

		FPCGTaggedData& Input = TestData.InputData.TaggedData.Emplace_GetRef();
		Input.Pin = PCGSplineSamplerConstants::SplineLabel;
		Input.Data = SplineData;

		FPCGElementPtr TestElement = TestData.Settings->GetElement();
		TUniquePtr<FPCGContext> Context = TestData.InitializeTestContext();
		Context->AsyncState.NumAvailableTasks = NumTasks;

		while (!TestElement->Execute(Context.Get())) {}

		UTEST_EQUAL("Sampler output has 1 data", Context->OutputData.TaggedData.Num(), 1);

		const UPCGBasePointData* PointData = Cast<const UPCGBasePointData>(Context->OutputData.TaggedData[0].Data);
		UTEST_NOT_NULL("Sampler output is point data", PointData);

		OutLocations.Reset();
		for (const FTransform& Transform : PointData->GetConstTransformValueRange())
		{
			OutLocations.Add(Transform.GetLocation());
		}

		UTEST_TRUE("Sampler generated points", OutLocations.Num() > 0);
		return true;
	}

	/** Runs the Create Surface From Spline node and returns the surface it created. */
	bool RunCreateSurface(const UPCGSplineData* SplineData, EPCGSplineInteriorSurfaceProjectionMethod Method, const UPCGSplineInteriorSurfaceData*& OutSurfaceData)
	{
		UPCGCreateSurfaceFromSplineSettings* Settings = NewObject<UPCGCreateSurfaceFromSplineSettings>(GetTransientPackage(), NAME_None, RF_Transient);
		Settings->ProjectionMethod = Method;

		PCGTestsCommon::FTestData TestData;
		TestData.Reset(Settings);

		FPCGTaggedData& Input = TestData.InputData.TaggedData.Emplace_GetRef();
		Input.Pin = PCGPinConstants::DefaultInputLabel;
		Input.Data = SplineData;

		FPCGElementPtr TestElement = TestData.Settings->GetElement();
		TUniquePtr<FPCGContext> Context = TestData.InitializeTestContext();

		while (!TestElement->Execute(Context.Get())) {}

		UTEST_EQUAL("Create surface output has 1 data", Context->OutputData.TaggedData.Num(), 1);

		OutSurfaceData = Cast<const UPCGSplineInteriorSurfaceData>(Context->OutputData.TaggedData[0].Data);
		UTEST_NOT_NULL("Create surface output is a spline interior surface", OutSurfaceData);
		return true;
	}

	/** Projects every location inside of the footprint of the surface onto it. Returns the projected locations. */
	TArray<FVector> ProjectOntoSurfaceData(const UPCGSplineInteriorSurfaceData* SurfaceData, double Spacing)
	{
		FPCGProjectionParams ProjectionParams;
		ProjectionParams.bProjectRotations = false;
		ProjectionParams.bProjectScales = false;

		// Locations must be within the bounds of the surface data to be projected, including vertically.
		const FBox Bounds = SurfaceData->GetBounds();
		const double Z = Bounds.GetCenter().Z;
		const FBox PointBounds(FVector(-1.0), FVector(1.0));

		TArray<FVector> Locations;
		for (double Y = Bounds.Min.Y; Y <= Bounds.Max.Y; Y += Spacing)
		{
			for (double X = Bounds.Min.X; X <= Bounds.Max.X; X += Spacing)
			{
				FPCGPoint Point;
				if (SurfaceData->ProjectPoint(FTransform(FVector(X, Y, Z)), PointBounds, ProjectionParams, Point, nullptr))
				{
					Locations.Add(Point.Transform.GetLocation());
				}
			}
		}

		return Locations;
	}

	/** Saves the surface data and loads it into a new object, the way it is saved and loaded with a level. */
	UPCGSplineInteriorSurfaceData* SaveAndLoadSurfaceData(const UPCGSplineInteriorSurfaceData* SourceData)
	{
		TArray<uint8> Bytes;
		FMemoryWriter Writer(Bytes, /*bIsPersistent=*/true);
		FObjectAndNameAsStringProxyArchive WriterProxy(Writer, /*bInLoadIfFindFails=*/false);
		const_cast<UPCGSplineInteriorSurfaceData*>(SourceData)->Serialize(WriterProxy);

		FMemoryReader Reader(Bytes, /*bIsPersistent=*/true);
		FObjectAndNameAsStringProxyArchive ReaderProxy(Reader, /*bInLoadIfFindFails=*/false);

		UPCGSplineInteriorSurfaceData* LoadedData = NewObject<UPCGSplineInteriorSurfaceData>(GetTransientPackage(), NAME_None, RF_Transient);
		LoadedData->Serialize(ReaderProxy);
		LoadedData->PostLoad();
		return LoadedData;
	}
};

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSplineInteriorSurfaceTest_FlatSpline, FPCGSplineInteriorSurfaceTest, "Plugins.PCG.SplineInteriorSurface.FlatSpline", PCGTestsCommon::TestFlags)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSplineInteriorSurfaceTest_TiltedPlane, FPCGSplineInteriorSurfaceTest, "Plugins.PCG.SplineInteriorSurface.TiltedPlane", PCGTestsCommon::TestFlags)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSplineInteriorSurfaceTest_BorderInterpolation, FPCGSplineInteriorSurfaceTest, "Plugins.PCG.SplineInteriorSurface.BorderInterpolation", PCGTestsCommon::TestFlags)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSplineInteriorSurfaceTest_InverseDistanceWeightingMatchesReference, FPCGSplineInteriorSurfaceTest, "Plugins.PCG.SplineInteriorSurface.InverseDistanceWeightingMatchesReference", PCGTestsCommon::TestFlags)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSplineInteriorSurfaceTest_Defaults, FPCGSplineInteriorSurfaceTest, "Plugins.PCG.SplineInteriorSurface.Defaults", PCGTestsCommon::TestFlags)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSplineInteriorSurfaceTest_ConcaveAndThinShapes, FPCGSplineInteriorSurfaceTest, "Plugins.PCG.SplineInteriorSurface.ConcaveAndThinShapes", PCGTestsCommon::TestFlags)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSplineInteriorSurfaceTest_OutsideQueries, FPCGSplineInteriorSurfaceTest, "Plugins.PCG.SplineInteriorSurface.OutsideQueries", PCGTestsCommon::TestFlags)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSplineInteriorSurfaceTest_DegenerateBorders, FPCGSplineInteriorSurfaceTest, "Plugins.PCG.SplineInteriorSurface.DegenerateBorders", PCGTestsCommon::TestFlags)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSplineInteriorSurfaceTest_CrcAndCopy, FPCGSplineInteriorSurfaceTest, "Plugins.PCG.SplineInteriorSurface.CrcAndCopy", PCGTestsCommon::TestFlags)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSplineInteriorSurfaceTest_ElementsMatchSurface, FPCGSplineInteriorSurfaceTest, "Plugins.PCG.SplineInteriorSurface.ElementsMatchSurface", PCGTestsCommon::TestFlags)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSplineInteriorSurfaceTest_MinimalSurface, FPCGSplineInteriorSurfaceTest, "Plugins.PCG.SplineInteriorSurface.MinimalSurface", PCGTestsCommon::TestFlags)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSplineInteriorSurfaceTest_MinimalSurfaceFallback, FPCGSplineInteriorSurfaceTest, "Plugins.PCG.SplineInteriorSurface.MinimalSurfaceFallback", PCGTestsCommon::TestFlags)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSplineInteriorSurfaceTest_ConcurrentQueries, FPCGSplineInteriorSurfaceTest, "Plugins.PCG.SplineInteriorSurface.ConcurrentQueries", PCGTestsCommon::TestFlags)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSplineInteriorSurfaceTest_SamplerTasks, FPCGSplineInteriorSurfaceTest, "Plugins.PCG.SplineInteriorSurface.SamplerTasks", PCGTestsCommon::TestFlags)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSplineInteriorSurfaceTest_FootprintMatchesPolygon, FPCGSplineInteriorSurfaceTest, "Plugins.PCG.SplineInteriorSurface.FootprintMatchesPolygon", PCGTestsCommon::TestFlags)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSplineInteriorSurfaceTest_SamplePoint, FPCGSplineInteriorSurfaceTest, "Plugins.PCG.SplineInteriorSurface.SamplePoint", PCGTestsCommon::TestFlags)

bool FPCGSplineInteriorSurfaceTest_FlatSpline::RunTest(const FString& Parameters)
{
	using namespace PCGSplineInteriorSurfaceTests;

	constexpr double FlatHeight = 250.0;
	const TArray<FVector> ControlPoints = MakeBlob(12, [FlatHeight](const FVector&) { return FlatHeight; });
	const UPCGSplineData* SplineData = MakeSplineData(ControlPoints, /*bLinear=*/false);

	for (EPCGSplineInteriorSurfaceProjectionMethod Method : AllMethods)
	{
		const FString MethodName = StaticEnum<EPCGSplineInteriorSurfaceProjectionMethod>()->GetNameStringByValue(static_cast<int64>(Method));

		// Surface built directly from border points.
		FPCGSplineInteriorSurface Surface;
		Surface.Initialize(ControlPoints, Method);

		bool bAllFinite = true;
		double MaxError = 0.0;
		for (double Y = -3500.0; Y <= 3500.0; Y += 175.0)
		{
			for (double X = -3500.0; X <= 3500.0; X += 175.0)
			{
				const FVector Location(X, Y, 0.0);
				if (IsInsidePolygon(ControlPoints, Location))
				{
					const double Height = Surface.GetHeight(Location);
					bAllFinite &= FMath::IsFinite(Height);
					MaxError = FMath::Max(MaxError, FMath::Abs(Height - FlatHeight));
				}
			}
		}

		UTEST_TRUE(*FString::Printf(TEXT("%s: heights of a flat border are finite"), *MethodName), bAllFinite);
		UTEST_LESS_EQUAL_TOLERANCE(*FString::Printf(TEXT("%s: surface of a flat border is flat"), *MethodName), MaxError, 1.0e-9, 0.0);

		// Spline sampler.
		FPCGSplineSamplerParams Params;
		Params.bProjectOntoSurface = true;
		Params.InteriorSampleSpacing = 200.0f;
		Params.InteriorSurfaceProjectionMethod = Method;

		TArray<FVector> Locations;
		UTEST_TRUE("Sampler ran", RunInteriorSampler(SplineData, Params, Locations));

		MaxError = 0.0;
		for (const FVector& Location : Locations)
		{
			MaxError = FMath::Max(MaxError, FMath::Abs(Location.Z - FlatHeight));
		}

		UTEST_LESS_EQUAL_TOLERANCE(*FString::Printf(TEXT("%s: sampled points of a flat spline are at the height of the spline"), *MethodName), MaxError, SplineTolerance, 0.0);

		// Surface data.
		const UPCGSplineInteriorSurfaceData* SurfaceData = nullptr;
		UTEST_TRUE("Create surface ran", RunCreateSurface(SplineData, Method, SurfaceData));

		const TArray<FVector> ProjectedLocations = ProjectOntoSurfaceData(SurfaceData, 200.0);
		UTEST_TRUE("Points were projected onto the surface data", ProjectedLocations.Num() > 0);

		MaxError = 0.0;
		for (const FVector& Location : ProjectedLocations)
		{
			MaxError = FMath::Max(MaxError, FMath::Abs(Location.Z - FlatHeight));
		}

		UTEST_LESS_EQUAL_TOLERANCE(*FString::Printf(TEXT("%s: points projected on the surface data of a flat spline are at the height of the spline"), *MethodName), MaxError, SplineTolerance, 0.0);
	}

	return true;
}

bool FPCGSplineInteriorSurfaceTest_TiltedPlane::RunTest(const FString& Parameters)
{
	using namespace PCGSplineInteriorSurfaceTests;

	for (int32 ShapeIndex = 0; ShapeIndex < 2; ++ShapeIndex)
	{
		const TArray<FVector> ControlPoints = (ShapeIndex == 0) ? MakeBlob(12, &PlaneHeight) : MakeUShape(&PlaneHeight);
		const UPCGSplineData* SplineData = MakeSplineData(ControlPoints, /*bLinear=*/ShapeIndex == 1);

		for (EPCGSplineInteriorSurfaceProjectionMethod Method : NewMethods)
		{
			const FString CaseName = FString::Printf(TEXT("%s on shape %d"), *StaticEnum<EPCGSplineInteriorSurfaceProjectionMethod>()->GetNameStringByValue(static_cast<int64>(Method)), ShapeIndex);

			// Surface built directly from border points, inside and around the border.
			// The plane is reproduced on both sides of the border, as long as it stays within the height range of the border.
			FPCGSplineInteriorSurface Surface;
			Surface.Initialize(ControlPoints, Method);

			double MinBorderHeight, MaxBorderHeight;
			GetHeightRange(ControlPoints, MinBorderHeight, MaxBorderHeight);

			bool bAllFinite = true;
			double MaxError = 0.0;
			int32 NumInside = 0;
			int32 NumOutside = 0;
			for (double Y = -6000.0; Y <= 8000.0; Y += 175.0)
			{
				for (double X = -6000.0; X <= 8000.0; X += 175.0)
				{
					const FVector Location(X, Y, 0.0);
					const bool bInside = IsInsidePolygon(ControlPoints, Location);
					if (bInside || (PlaneHeight(Location) >= MinBorderHeight && PlaneHeight(Location) <= MaxBorderHeight))
					{
						NumInside += bInside ? 1 : 0;
						NumOutside += bInside ? 0 : 1;
						const double Height = Surface.GetHeight(Location);
						bAllFinite &= FMath::IsFinite(Height);
						MaxError = FMath::Max(MaxError, FMath::Abs(Height - PlaneHeight(Location)));
					}
				}
			}

			UTEST_TRUE(*FString::Printf(TEXT("%s: locations were tested on both sides of the border"), *CaseName), NumInside > 100 && NumOutside > 100);
			UTEST_TRUE(*FString::Printf(TEXT("%s: heights of a planar border are finite"), *CaseName), bAllFinite);
			UTEST_LESS_EQUAL_TOLERANCE(*FString::Printf(TEXT("%s: surface of a planar border is the plane"), *CaseName), MaxError, 1.0e-6, 0.0);

			// Spline sampler.
			FPCGSplineSamplerParams Params;
			Params.bProjectOntoSurface = true;
			Params.InteriorSampleSpacing = 200.0f;
			Params.InteriorSurfaceProjectionMethod = Method;

			TArray<FVector> Locations;
			UTEST_TRUE("Sampler ran", RunInteriorSampler(SplineData, Params, Locations));

			MaxError = 0.0;
			for (const FVector& Location : Locations)
			{
				MaxError = FMath::Max(MaxError, FMath::Abs(Location.Z - PlaneHeight(Location)));
			}

			UTEST_LESS_EQUAL_TOLERANCE(*FString::Printf(TEXT("%s: sampled points of a planar spline are on the plane"), *CaseName), MaxError, SplineTolerance, 0.0);

			// Surface data.
			const UPCGSplineInteriorSurfaceData* SurfaceData = nullptr;
			UTEST_TRUE("Create surface ran", RunCreateSurface(SplineData, Method, SurfaceData));

			const TArray<FVector> ProjectedLocations = ProjectOntoSurfaceData(SurfaceData, 200.0);
			UTEST_TRUE("Points were projected onto the surface data", ProjectedLocations.Num() > 0);

			MaxError = 0.0;
			for (const FVector& Location : ProjectedLocations)
			{
				MaxError = FMath::Max(MaxError, FMath::Abs(Location.Z - PlaneHeight(Location)));
			}

			UTEST_LESS_EQUAL_TOLERANCE(*FString::Printf(TEXT("%s: points projected on the surface data of a planar spline are on the plane"), *CaseName), MaxError, SplineTolerance, 0.0);

			// Converting the surface data to points goes through the interior sampler.
			const UPCGBasePointData* PointData = SurfaceData->ToBasePointData(nullptr);
			UTEST_NOT_NULL("Surface data converts to points", PointData);
			UTEST_TRUE("Surface data converts to at least one point", PointData->GetNumPoints() > 0);

			MaxError = 0.0;
			for (const FTransform& Transform : PointData->GetConstTransformValueRange())
			{
				MaxError = FMath::Max(MaxError, FMath::Abs(Transform.GetLocation().Z - PlaneHeight(Transform.GetLocation())));
			}

			UTEST_LESS_EQUAL_TOLERANCE(*FString::Printf(TEXT("%s: points created from the surface data of a planar spline are on the plane"), *CaseName), MaxError, SplineTolerance, 0.0);
		}
	}

	return true;
}

bool FPCGSplineInteriorSurfaceTest_BorderInterpolation::RunTest(const FString& Parameters)
{
	using namespace PCGSplineInteriorSurfaceTests;

	for (int32 ShapeIndex = 0; ShapeIndex < 3; ++ShapeIndex)
	{
		const TArray<FVector> BorderPoints = (ShapeIndex == 0) ? MakeBlob(48, &BumpyHeight) : ((ShapeIndex == 1) ? MakeUShape(&BumpyHeight) : MakeThinShape(&BumpyHeight));

		for (EPCGSplineInteriorSurfaceProjectionMethod Method : AllMethods)
		{
			const FString CaseName = FString::Printf(TEXT("%s on shape %d"), *StaticEnum<EPCGSplineInteriorSurfaceProjectionMethod>()->GetNameStringByValue(static_cast<int64>(Method)), ShapeIndex);

			FPCGSplineInteriorSurface Surface;
			Surface.Initialize(BorderPoints, Method);

			double MaxVertexError = 0.0;
			double MaxEdgeError = 0.0;
			double MaxNearEdgeError = 0.0;
			bool bAllFinite = true;

			for (int32 PointIndex = 0; PointIndex < BorderPoints.Num(); ++PointIndex)
			{
				const FVector& Point = BorderPoints[PointIndex];
				const FVector& NextPoint = BorderPoints[(PointIndex + 1) % BorderPoints.Num()];

				const double VertexHeight = Surface.GetHeight(Point);
				bAllFinite &= FMath::IsFinite(VertexHeight);
				MaxVertexError = FMath::Max(MaxVertexError, FMath::Abs(VertexHeight - Point.Z));

				const FVector EdgeNormal = FVector(NextPoint.Y - Point.Y, Point.X - NextPoint.X, 0.0).GetSafeNormal();

				for (double Alpha : { 1.0e-6, 0.25, 0.5, 0.75, 1.0 - 1.0e-6 })
				{
					const FVector EdgeLocation = FMath::Lerp(Point, NextPoint, Alpha);
					const double EdgeHeight = Surface.GetHeight(EdgeLocation);
					bAllFinite &= FMath::IsFinite(EdgeHeight);
					MaxEdgeError = FMath::Max(MaxEdgeError, FMath::Abs(EdgeHeight - EdgeLocation.Z));

					// The surface must also be continuous when stepping off the border on either side.
					for (double Offset : { -1.0e-3, -1.0e-7, 1.0e-7, 1.0e-3 })
					{
						const double NearEdgeHeight = Surface.GetHeight(EdgeLocation + Offset * EdgeNormal);
						bAllFinite &= FMath::IsFinite(NearEdgeHeight);
						MaxNearEdgeError = FMath::Max(MaxNearEdgeError, FMath::Abs(NearEdgeHeight - EdgeLocation.Z));
					}
				}
			}

			UTEST_TRUE(*FString::Printf(TEXT("%s: heights on the border are finite"), *CaseName), bAllFinite);
			UTEST_LESS_EQUAL_TOLERANCE(*FString::Printf(TEXT("%s: surface goes through the border points"), *CaseName), MaxVertexError, 1.0e-9, 0.0);

			// Inverse distance weighting only goes through the border points, not through the edges between them.
			if (Method != EPCGSplineInteriorSurfaceProjectionMethod::InverseDistanceWeighting)
			{
				UTEST_LESS_EQUAL_TOLERANCE(*FString::Printf(TEXT("%s: surface goes through the border edges"), *CaseName), MaxEdgeError, 1.0e-3, 0.0);
				UTEST_LESS_EQUAL_TOLERANCE(*FString::Printf(TEXT("%s: surface is continuous across the border edges"), *CaseName), MaxNearEdgeError, 1.0e-1, 0.0);
			}
		}
	}

	return true;
}

bool FPCGSplineInteriorSurfaceTest_InverseDistanceWeightingMatchesReference::RunTest(const FString& Parameters)
{
	using namespace PCGSplineInteriorSurfaceTests;

	const EPCGSplineInteriorSurfaceProjectionMethod Method = EPCGSplineInteriorSurfaceProjectionMethod::InverseDistanceWeighting;

	for (int32 ShapeIndex = 0; ShapeIndex < 3; ++ShapeIndex)
	{
		const TArray<FVector> ControlPoints = (ShapeIndex == 0) ? MakeBlob(16, &BumpyHeight) : ((ShapeIndex == 1) ? MakeUShape(&BumpyHeight) : MakeThinShape(&BumpyHeight));
		const UPCGSplineData* SplineData = MakeSplineData(ControlPoints, /*bLinear=*/ShapeIndex != 0);

		// Surface built directly from border points, inside and outside of the border.
		{
			FPCGSplineInteriorSurface Surface;
			Surface.Initialize(ControlPoints, Method);

			int32 NumMismatches = 0;
			for (double Y = -4000.0; Y <= 6000.0; Y += 250.0)
			{
				for (double X = -4000.0; X <= 13000.0; X += 250.0)
				{
					const FVector Location(X, Y, 0.0);
					NumMismatches += (Surface.GetHeight(Location) == ReferenceInverseDistanceWeighting(ControlPoints, Location)) ? 0 : 1;
				}
			}

			UTEST_EQUAL(*FString::Printf(TEXT("Shape %d: legacy surface matches the reference exactly"), ShapeIndex), NumMismatches, 0);
		}

		// Spline sampler, with border samples along the spline and with the spline as a polyline.
		for (bool bTreatSplineAsPolyline : { false, true })
		{
			FPCGSplineSamplerParams Params;
			Params.bProjectOntoSurface = true;
			Params.InteriorSampleSpacing = 150.0f;
			Params.InteriorBorderSampleSpacing = 400.0f;
			Params.bTreatSplineAsPolyline = bTreatSplineAsPolyline;
			Params.InteriorSurfaceProjectionMethod = Method;

			TArray<FVector> Locations;
			UTEST_TRUE("Sampler ran", RunInteriorSampler(SplineData, Params, Locations));

			const TArray<FVector> BorderPoints = GetSamplerBorderPoints(SplineData, Params);

			int32 NumMismatches = 0;
			for (const FVector& Location : Locations)
			{
				NumMismatches += (Location.Z == ReferenceInverseDistanceWeighting(BorderPoints, Location)) ? 0 : 1;
			}

			UTEST_EQUAL(*FString::Printf(TEXT("Shape %d, polyline %d: legacy sampled points match the reference exactly"), ShapeIndex, bTreatSplineAsPolyline ? 1 : 0), NumMismatches, 0);
		}

		// Surface data.
		{
			const UPCGSplineInteriorSurfaceData* SurfaceData = nullptr;
			UTEST_TRUE("Create surface ran", RunCreateSurface(SplineData, Method, SurfaceData));

			const TArray<FVector> BorderPoints = GetSurfaceDataBorderPoints(SplineData);
			const TArray<FVector> ProjectedLocations = ProjectOntoSurfaceData(SurfaceData, 150.0);
			UTEST_TRUE("Points were projected onto the surface data", ProjectedLocations.Num() > 0);

			int32 NumMismatches = 0;
			for (const FVector& Location : ProjectedLocations)
			{
				NumMismatches += (Location.Z == ReferenceInverseDistanceWeighting(BorderPoints, Location)) ? 0 : 1;
			}

			UTEST_EQUAL(*FString::Printf(TEXT("Shape %d: legacy surface data matches the reference exactly"), ShapeIndex), NumMismatches, 0);
		}
	}

	return true;
}

bool FPCGSplineInteriorSurfaceTest_Defaults::RunTest(const FString& Parameters)
{
	using namespace PCGSplineInteriorSurfaceTests;

	const EPCGSplineInteriorSurfaceProjectionMethod NewMethod = EPCGSplineInteriorSurfaceProjectionMethod::MeanValueCoordinates;
	const EPCGSplineInteriorSurfaceProjectionMethod LegacyMethod = EPCGSplineInteriorSurfaceProjectionMethod::InverseDistanceWeighting;

	// Settings saved without a projection method load with the class default, which must therefore be the legacy method. Only new settings start on mean value coordinates.
	// A duplicate must take the method of its source, including when that method is the class default.
	{
		UTEST_TRUE("Class default spline sampler settings use the legacy projection", GetDefault<UPCGSplineSamplerSettings>()->SamplerParams.InteriorSurfaceProjectionMethod == LegacyMethod);
		UTEST_TRUE("Default spline sampler params use the legacy projection", FPCGSplineSamplerParams().InteriorSurfaceProjectionMethod == LegacyMethod);

		UPCGSplineSamplerSettings* Settings = NewObject<UPCGSplineSamplerSettings>(GetTransientPackage(), NAME_None, RF_Transient);
		UTEST_TRUE("New spline sampler settings use mean value coordinates", Settings->SamplerParams.InteriorSurfaceProjectionMethod == NewMethod);

		for (EPCGSplineInteriorSurfaceProjectionMethod Method : AllMethods)
		{
			Settings->SamplerParams.InteriorSurfaceProjectionMethod = Method;
			const UPCGSplineSamplerSettings* DuplicatedSettings = DuplicateObject<UPCGSplineSamplerSettings>(Settings, GetTransientPackage());
			UTEST_TRUE("Duplicated spline sampler settings keep their projection", DuplicatedSettings->SamplerParams.InteriorSurfaceProjectionMethod == Method);
		}
	}

	{
		UTEST_TRUE("Class default create surface settings use the legacy projection", GetDefault<UPCGCreateSurfaceFromSplineSettings>()->ProjectionMethod == LegacyMethod);

		UPCGCreateSurfaceFromSplineSettings* Settings = NewObject<UPCGCreateSurfaceFromSplineSettings>(GetTransientPackage(), NAME_None, RF_Transient);
		UTEST_TRUE("New create surface settings use mean value coordinates", Settings->ProjectionMethod == NewMethod);

		for (EPCGSplineInteriorSurfaceProjectionMethod Method : AllMethods)
		{
			Settings->ProjectionMethod = Method;
			const UPCGCreateSurfaceFromSplineSettings* DuplicatedSettings = DuplicateObject<UPCGCreateSurfaceFromSplineSettings>(Settings, GetTransientPackage());
			UTEST_TRUE("Duplicated create surface settings keep their projection", DuplicatedSettings->ProjectionMethod == Method);
		}
	}

	// Surface data only saves its method when it is not the default one. Data built with the legacy method is therefore saved like data which has no method at all,
	// and both must load as the legacy method. Data built with another method must keep it.
	{
		const TArray<FVector> ControlPoints = MakeBlob(12, &BumpyHeight);
		const UPCGSplineData* SplineData = MakeSplineData(ControlPoints, /*bLinear=*/false);
		const TArray<FVector> BorderPoints = GetSurfaceDataBorderPoints(SplineData);

		for (EPCGSplineInteriorSurfaceProjectionMethod Method : AllMethods)
		{
			FPCGSplineInteriorSurface ExpectedSurface;
			ExpectedSurface.Initialize(BorderPoints, Method);
			UTEST_TRUE("Surface uses the requested method", ExpectedSurface.GetMethod() == Method);

			UPCGSplineInteriorSurfaceData* SourceData = NewObject<UPCGSplineInteriorSurfaceData>(GetTransientPackage(), NAME_None, RF_Transient);
			SourceData->Initialize(nullptr, SplineData, Method);

			const UPCGSplineInteriorSurfaceData* LoadedData = SaveAndLoadSurfaceData(SourceData);

			const TArray<FVector> ProjectedLocations = ProjectOntoSurfaceData(LoadedData, 300.0);
			UTEST_TRUE("Points were projected onto the loaded surface data", ProjectedLocations.Num() > 0);

			int32 NumExpectedMatches = 0;
			int32 NumLegacyMatches = 0;
			for (const FVector& Location : ProjectedLocations)
			{
				NumExpectedMatches += (Location.Z == ExpectedSurface.GetHeight(Location)) ? 1 : 0;
				NumLegacyMatches += (Location.Z == ReferenceInverseDistanceWeighting(BorderPoints, Location)) ? 1 : 0;
			}

			UTEST_EQUAL("Loaded surface data keeps the projection of its source", NumExpectedMatches, ProjectedLocations.Num());

			if (Method == LegacyMethod)
			{
				UTEST_EQUAL("Surface data saved without a method uses the legacy projection", NumLegacyMatches, ProjectedLocations.Num());
			}
			else
			{
				UTEST_TRUE("Surface data saved with another method does not use the legacy projection", NumLegacyMatches < ProjectedLocations.Num() / 10);
			}
		}
	}

	return true;
}

bool FPCGSplineInteriorSurfaceTest_ConcaveAndThinShapes::RunTest(const FString& Parameters)
{
	using namespace PCGSplineInteriorSurfaceTests;

	for (int32 ShapeIndex = 0; ShapeIndex < 2; ++ShapeIndex)
	{
		const TArray<FVector> ControlPoints = (ShapeIndex == 0) ? MakeUShape(&BumpyHeight) : MakeThinShape(&BumpyHeight);
		const UPCGSplineData* SplineData = MakeSplineData(ControlPoints, /*bLinear=*/true);

		for (EPCGSplineInteriorSurfaceProjectionMethod Method : AllMethods)
		{
			const FString CaseName = FString::Printf(TEXT("%s on shape %d"), *StaticEnum<EPCGSplineInteriorSurfaceProjectionMethod>()->GetNameStringByValue(static_cast<int64>(Method)), ShapeIndex);

			for (bool bTreatSplineAsPolyline : { false, true })
			{
				FPCGSplineSamplerParams Params;
				Params.bProjectOntoSurface = true;
				Params.InteriorSampleSpacing = 50.0f;
				Params.InteriorBorderSampleSpacing = 200.0f;
				Params.bTreatSplineAsPolyline = bTreatSplineAsPolyline;
				Params.InteriorSurfaceProjectionMethod = Method;

				TArray<FVector> Locations;
				UTEST_TRUE("Sampler ran", RunInteriorSampler(SplineData, Params, Locations));

				double MinBorderHeight, MaxBorderHeight;
				GetHeightRange(GetSamplerBorderPoints(SplineData, Params), MinBorderHeight, MaxBorderHeight);

				// A surface under tension stays within the heights of its border. Leave some slack since mean value coordinates only approximate that.
				const double Slack = 0.05 * (MaxBorderHeight - MinBorderHeight);

				bool bAllFinite = true;
				double MinHeight, MaxHeight;
				GetHeightRange(Locations, MinHeight, MaxHeight);
				for (const FVector& Location : Locations)
				{
					bAllFinite &= FMath::IsFinite(Location.Z);
				}

				UTEST_TRUE(*FString::Printf(TEXT("%s: sampled heights are finite"), *CaseName), bAllFinite);
				UTEST_GREATER_EQUAL_TOLERANCE(*FString::Printf(TEXT("%s: sampled heights are not below the border"), *CaseName), MinHeight, MinBorderHeight - Slack, 0.0);
				UTEST_LESS_EQUAL_TOLERANCE(*FString::Printf(TEXT("%s: sampled heights are not above the border"), *CaseName), MaxHeight, MaxBorderHeight + Slack, 0.0);
			}

			// Surface data.
			const UPCGSplineInteriorSurfaceData* SurfaceData = nullptr;
			UTEST_TRUE("Create surface ran", RunCreateSurface(SplineData, Method, SurfaceData));

			double MinBorderHeight, MaxBorderHeight;
			GetHeightRange(GetSurfaceDataBorderPoints(SplineData), MinBorderHeight, MaxBorderHeight);
			const double Slack = 0.05 * (MaxBorderHeight - MinBorderHeight);

			const TArray<FVector> ProjectedLocations = ProjectOntoSurfaceData(SurfaceData, 50.0);
			UTEST_TRUE("Points were projected onto the surface data", ProjectedLocations.Num() > 0);

			bool bAllFinite = true;
			double MinHeight, MaxHeight;
			GetHeightRange(ProjectedLocations, MinHeight, MaxHeight);
			for (const FVector& Location : ProjectedLocations)
			{
				bAllFinite &= FMath::IsFinite(Location.Z);
			}

			UTEST_TRUE(*FString::Printf(TEXT("%s: projected heights are finite"), *CaseName), bAllFinite);
			UTEST_GREATER_EQUAL_TOLERANCE(*FString::Printf(TEXT("%s: projected heights are not below the border"), *CaseName), MinHeight, MinBorderHeight - Slack, 0.0);
			UTEST_LESS_EQUAL_TOLERANCE(*FString::Printf(TEXT("%s: projected heights are not above the border"), *CaseName), MaxHeight, MaxBorderHeight + Slack, 0.0);
		}
	}

	return true;
}

bool FPCGSplineInteriorSurfaceTest_OutsideQueries::RunTest(const FString& Parameters)
{
	using namespace PCGSplineInteriorSurfaceTests;

	for (EPCGSplineInteriorSurfaceProjectionMethod Method : NewMethods)
	{
		const FString MethodName = StaticEnum<EPCGSplineInteriorSurfaceProjectionMethod>()->GetNameStringByValue(static_cast<int64>(Method));

		// Far from a planar border, its plane has left the height range of the border and the surface has leveled off: exactly half that range beyond it,
		// on the side the plane goes. This holds up to ten thousand kilometers away. Much further than that, the border cannot be told apart from
		// a point anymore, and the surface is the mean height of the border.
		{
			const TArray<FVector> BorderPoints = MakeUShape(&PlaneHeight);

			FPCGSplineInteriorSurface Surface;
			Surface.Initialize(BorderPoints, Method);

			double MinBorderHeight, MaxBorderHeight;
			GetHeightRange(BorderPoints, MinBorderHeight, MaxBorderHeight);
			const double HeightRange = MaxBorderHeight - MinBorderHeight;

			double MaxError = 0.0;
			int32 NumLocations = 0;
			for (double Distance : { 1.0e7, 1.0e8, 1.0e9 })
			{
				for (int32 DirectionIndex = 0; DirectionIndex < 64; ++DirectionIndex)
				{
					const double Angle = UE_DOUBLE_TWO_PI * DirectionIndex / 64.0 + 0.1;
					const FVector Location(2500.0 + Distance * FMath::Cos(Angle), 2500.0 + Distance * FMath::Sin(Angle), 0.0);
					const double Height = Surface.GetHeight(Location);

					// Directions along which the plane is close to level are left out, as the plane is not far from the height range there.
					if (PlaneHeight(Location) > MaxBorderHeight + 100.0 * HeightRange)
					{
						++NumLocations;
						MaxError = FMath::Max(MaxError, FMath::Abs(Height - (MaxBorderHeight + 0.5 * HeightRange)));
					}
					else if (PlaneHeight(Location) < MinBorderHeight - 100.0 * HeightRange)
					{
						++NumLocations;
						MaxError = FMath::Max(MaxError, FMath::Abs(Height - (MinBorderHeight - 0.5 * HeightRange)));
					}
				}
			}

			UTEST_TRUE(*FString::Printf(TEXT("%s: the plane of a planar border is far from its height range in most directions"), *MethodName), NumLocations > 150);
			UTEST_LESS_EQUAL_TOLERANCE(*FString::Printf(TEXT("%s: heights far from a planar border level off half its height range beyond it"), *MethodName), MaxError, 1.0e-6, 0.0);
		}

		// A planar border is extended by its plane until the plane leaves the height range of the border. Further away the height levels off, within half that range.
		{
			const TArray<FVector> BorderPoints = MakeUShape(&PlaneHeight);

			FPCGSplineInteriorSurface Surface;
			Surface.Initialize(BorderPoints, Method);

			double MinBorderHeight, MaxBorderHeight;
			GetHeightRange(BorderPoints, MinBorderHeight, MaxBorderHeight);
			const double HeightRange = MaxBorderHeight - MinBorderHeight;

			double MaxPlaneError = 0.0;
			double MaxOvershoot = 0.0;
			int32 NumOnPlane = 0;
			for (double Distance : { 1.0e1, 1.0e2, 1.0e3, 1.0e4, 1.0e5, 1.0e7, 1.0e9 })
			{
				for (int32 DirectionIndex = 0; DirectionIndex < 64; ++DirectionIndex)
				{
					const double Angle = UE_DOUBLE_TWO_PI * DirectionIndex / 64.0 + 0.1;
					const FVector Location(2500.0 + (5000.0 + Distance) * FMath::Cos(Angle), 2500.0 + (5000.0 + Distance) * FMath::Sin(Angle), 0.0);
					const double Height = Surface.GetHeight(Location);

					if (PlaneHeight(Location) >= MinBorderHeight && PlaneHeight(Location) <= MaxBorderHeight)
					{
						++NumOnPlane;
						MaxPlaneError = FMath::Max(MaxPlaneError, FMath::Abs(Height - PlaneHeight(Location)) / FMath::Max(1.0, FMath::Abs(PlaneHeight(Location))));
					}

					MaxOvershoot = FMath::Max3(MaxOvershoot, Height - MaxBorderHeight, MinBorderHeight - Height);
				}
			}

			UTEST_TRUE(*FString::Printf(TEXT("%s: some locations outside of the border are within its height range"), *MethodName), NumOnPlane > 10);
			UTEST_LESS_EQUAL_TOLERANCE(*FString::Printf(TEXT("%s: planar border is extended by its plane"), *MethodName), MaxPlaneError, 1.0e-6, 0.0);
			UTEST_LESS_EQUAL_TOLERANCE(*FString::Printf(TEXT("%s: heights far from a planar border stay within half its height range"), *MethodName), MaxOvershoot, 0.5 * HeightRange + 1.0e-6, 0.0);
		}

		// A bumpy border gives finite heights everywhere, which change continuously when walking away from the border and never jump to zero.
		for (int32 ShapeIndex = 0; ShapeIndex < 3; ++ShapeIndex)
		{
			const TArray<FVector> BorderPoints = (ShapeIndex == 0) ? MakeBlob(48, &BumpyHeight) : ((ShapeIndex == 1) ? MakeUShape(&BumpyHeight) : MakeThinShape(&BumpyHeight));

			FPCGSplineInteriorSurface Surface;
			Surface.Initialize(BorderPoints, Method);

			double MinBorderHeight, MaxBorderHeight;
			GetHeightRange(BorderPoints, MinBorderHeight, MaxBorderHeight);
			const double HeightRange = MaxBorderHeight - MinBorderHeight;

			bool bAllFinite = true;
			double MaxStepRatio = 0.0;
			double MaxOvershoot = 0.0;

			for (int32 PointIndex = 0; PointIndex < BorderPoints.Num(); ++PointIndex)
			{
				const FVector& Point = BorderPoints[PointIndex];
				const FVector& NextPoint = BorderPoints[(PointIndex + 1) % BorderPoints.Num()];
				const FVector EdgeLocation = FMath::Lerp(Point, NextPoint, 0.37);
				const FVector EdgeNormal = FVector(NextPoint.Y - Point.Y, Point.X - NextPoint.X, 0.0).GetSafeNormal();

				// Walk away from the border on both sides, with steps growing geometrically from a tenth of a millimeter to a thousand kilometers.
				for (double Side : { -1.0, 1.0 })
				{
					double PreviousDistance = 0.0;
					double PreviousHeight = EdgeLocation.Z;

					for (double Distance = 1.0e-2; Distance < 1.0e8; Distance *= 1.25)
					{
						const double Height = Surface.GetHeight(EdgeLocation + Side * Distance * EdgeNormal);
						bAllFinite &= FMath::IsFinite(Height);

						// Change in height relative to the step taken. A jump would make this ratio explode for the smallest steps.
						MaxStepRatio = FMath::Max(MaxStepRatio, FMath::Abs(Height - PreviousHeight) / (Distance - PreviousDistance));

						MaxOvershoot = FMath::Max3(MaxOvershoot, Height - MaxBorderHeight, MinBorderHeight - Height);

						PreviousDistance = Distance;
						PreviousHeight = Height;
					}
				}
			}

			UTEST_TRUE(*FString::Printf(TEXT("%s on shape %d: heights are finite inside and outside of the border"), *MethodName, ShapeIndex), bAllFinite);

			// The slope of the border is at most 0.5 here, and the surface is not expected to be much steeper than its border.
			UTEST_LESS_EQUAL_TOLERANCE(*FString::Printf(TEXT("%s on shape %d: heights change continuously across and away from the border"), *MethodName, ShapeIndex), MaxStepRatio, 5.0, 0.0);

			// The surface extrapolates the slope of the border, but levels off within half the height range of the border.
			UTEST_LESS_EQUAL_TOLERANCE(*FString::Printf(TEXT("%s on shape %d: heights stay within half the height range of the border"), *MethodName, ShapeIndex), MaxOvershoot, 0.5 * HeightRange + 1.0e-6, 0.0);

			// Inverse distance weighting collapses to zero once its weights underflow, a few kilometers away. The other methods must instead keep
			// the height they leveled off at, half the height range beyond the border on either side.
			int32 NumLeveledOff = 0;
			bool bAllFarFinite = true;
			double MaxFarError = 0.0;
			for (int32 DirectionIndex = 0; DirectionIndex < 64; ++DirectionIndex)
			{
				const double Angle = UE_DOUBLE_TWO_PI * DirectionIndex / 64.0;
				const FVector Center(2500.0, 2500.0, 0.0);
				const FVector Direction(FMath::Cos(Angle), FMath::Sin(Angle), 0.0);

				const double Height = Surface.GetHeight(Center + 1.0e7 * Direction);
				bAllFarFinite &= FMath::IsFinite(Height);
				if (FMath::Abs(Height - (MaxBorderHeight + 0.5 * HeightRange)) < 1.0e-6 || FMath::Abs(Height - (MinBorderHeight - 0.5 * HeightRange)) < 1.0e-6)
				{
					++NumLeveledOff;
					for (double Distance : { 1.0e8, 1.0e9 })
					{
						const double FarHeight = Surface.GetHeight(Center + Distance * Direction);
						bAllFarFinite &= FMath::IsFinite(FarHeight);
						MaxFarError = FMath::Max(MaxFarError, FMath::Abs(FarHeight - Height));
					}
				}
			}

			UTEST_TRUE(*FString::Printf(TEXT("%s on shape %d: heights have leveled off a hundred kilometers away in most directions"), *MethodName, ShapeIndex), NumLeveledOff > 32);
			UTEST_TRUE(*FString::Printf(TEXT("%s on shape %d: heights far away are finite"), *MethodName, ShapeIndex), bAllFarFinite);
			UTEST_LESS_EQUAL_TOLERANCE(*FString::Printf(TEXT("%s on shape %d: heights far away stay where they leveled off"), *MethodName, ShapeIndex), MaxFarError, 1.0e-6, 0.0);
		}
	}

	return true;
}

bool FPCGSplineInteriorSurfaceTest_DegenerateBorders::RunTest(const FString& Parameters)
{
	using namespace PCGSplineInteriorSurfaceTests;

	for (EPCGSplineInteriorSurfaceProjectionMethod Method : NewMethods)
	{
		const FString MethodName = StaticEnum<EPCGSplineInteriorSurfaceProjectionMethod>()->GetNameStringByValue(static_cast<int64>(Method));

		// Square whose corners alternate between two heights, which is not planar, so that each method has a surface of its own to keep.
		// With duplicated corners, a closing point which repeats the first point, and both windings.
		const TArray<FVector> Square = { {0.0, 0.0, 0.0}, {1000.0, 0.0, 300.0}, {1000.0, 1000.0, 0.0}, {0.0, 1000.0, 300.0} };
		const TArray<FVector> SquareWithDuplicates = { {0.0, 0.0, 0.0}, {0.0, 0.0, 0.0}, {1000.0, 0.0, 300.0}, {1000.0, 0.0, 300.0}, {1000.0, 0.0, 300.0}, {1000.0, 1000.0, 0.0}, {0.0, 1000.0, 300.0}, {0.0, 1000.0, 300.0}, {0.0, 0.0, 0.0} };
		TArray<FVector> ReversedSquare = Square;
		Algo::Reverse(ReversedSquare);

		FPCGSplineInteriorSurface Surface;
		FPCGSplineInteriorSurface SurfaceWithDuplicates;
		FPCGSplineInteriorSurface ReversedSurface;
		Surface.Initialize(Square, Method);
		SurfaceWithDuplicates.Initialize(SquareWithDuplicates, Method);
		ReversedSurface.Initialize(ReversedSquare, Method);

		UTEST_TRUE(*FString::Printf(TEXT("%s: surfaces of a square use the requested method"), *MethodName), Surface.GetMethod() == Method && SurfaceWithDuplicates.GetMethod() == Method && ReversedSurface.GetMethod() == Method);

		bool bAllFinite = true;
		double MaxDuplicateError = 0.0;
		double MaxWindingError = 0.0;
		for (double Y = -500.0; Y <= 1500.0; Y += 50.0)
		{
			for (double X = -500.0; X <= 1500.0; X += 50.0)
			{
				const FVector Location(X, Y, 0.0);
				const double Height = Surface.GetHeight(Location);
				bAllFinite &= FMath::IsFinite(Height);
				MaxDuplicateError = FMath::Max(MaxDuplicateError, FMath::Abs(SurfaceWithDuplicates.GetHeight(Location) - Height));
				MaxWindingError = FMath::Max(MaxWindingError, FMath::Abs(ReversedSurface.GetHeight(Location) - Height));
			}
		}

		UTEST_TRUE(*FString::Printf(TEXT("%s: heights of a square are finite, including on its corners and edges"), *MethodName), bAllFinite);
		UTEST_LESS_EQUAL_TOLERANCE(*FString::Printf(TEXT("%s: duplicate border points do not change the surface"), *MethodName), MaxDuplicateError, 1.0e-9, 0.0);
		UTEST_LESS_EQUAL_TOLERANCE(*FString::Printf(TEXT("%s: winding of the border does not change the surface"), *MethodName), MaxWindingError, 1.0e-9, 0.0);
		// By symmetry, the center is half way between the two heights. The minimal surface is solved iteratively, to a tolerance relative to the height range of the border.
		UTEST_EQUAL_TOLERANCE(*FString::Printf(TEXT("%s: center of a square with alternating corner heights"), *MethodName), Surface.GetHeight(FVector(500.0, 500.0, 0.0)), 150.0, 1.0e-2);

		// Borders which enclose no area, or next to none, still give finite heights near the heights of their points.
		const TArray<TArray<FVector>> DegenerateBorders =
		{
			{},
			{ {100.0, 100.0, 50.0} },
			{ {0.0, 0.0, 10.0}, {100.0, 0.0, 30.0} },
			{ {0.0, 0.0, 10.0}, {100.0, 0.0, 30.0}, {200.0, 0.0, 50.0}, {300.0, 0.0, 20.0} },
			{ {100.0, 100.0, 50.0}, {100.0, 100.0, 70.0}, {100.0, 100.0, 90.0} },
			// Sliver which is a billion times longer than it is wide.
			{ {0.0, 0.0, 10.0}, {1.0e6, 0.0, 30.0}, {1.0e6, 1.0e-3, 50.0}, {0.0, 1.0e-3, 20.0} }
		};

		for (int32 BorderIndex = 0; BorderIndex < DegenerateBorders.Num(); ++BorderIndex)
		{
			const TArray<FVector>& Border = DegenerateBorders[BorderIndex];

			double MinBorderHeight = 0.0;
			double MaxBorderHeight = 0.0;
			if (!Border.IsEmpty())
			{
				GetHeightRange(Border, MinBorderHeight, MaxBorderHeight);
			}

			FPCGSplineInteriorSurface DegenerateSurface;
			DegenerateSurface.Initialize(Border, Method);

			bool bAllValid = true;
			for (const FVector& Location : { FVector(0.0, 0.0, 0.0), FVector(100.0, 100.0, 0.0), FVector(50.0, 0.0, 0.0), FVector(150.0, 20.0, 0.0), FVector(-1.0e6, 3.0e5, 0.0), FVector(5.0e5, 5.0e-4, 0.0) })
			{
				// Heights can leave the height range of the border outside of it, by at most half that range.
				const double Height = DegenerateSurface.GetHeight(Location);
				const double Slack = 0.5 * (MaxBorderHeight - MinBorderHeight) + 1.0e-9;
				bAllValid &= FMath::IsFinite(Height) && Height >= MinBorderHeight - Slack && Height <= MaxBorderHeight + Slack;
			}

			UTEST_TRUE(*FString::Printf(TEXT("%s: degenerate border %d gives finite heights near the heights of its points"), *MethodName, BorderIndex), bAllValid);
		}
	}

	return true;
}

bool FPCGSplineInteriorSurfaceTest_CrcAndCopy::RunTest(const FString& Parameters)
{
	using namespace PCGSplineInteriorSurfaceTests;

	const TArray<FVector> ControlPoints = MakeBlob(12, &BumpyHeight);
	const UPCGSplineData* SplineData = MakeSplineData(ControlPoints, /*bLinear=*/false);

	TArray<uint32> Crcs;

	for (EPCGSplineInteriorSurfaceProjectionMethod Method : AllMethods)
	{
		const FString MethodName = StaticEnum<EPCGSplineInteriorSurfaceProjectionMethod>()->GetNameStringByValue(static_cast<int64>(Method));

		const UPCGSplineInteriorSurfaceData* SurfaceData = nullptr;
		UTEST_TRUE("Create surface ran", RunCreateSurface(SplineData, Method, SurfaceData));

		FArchiveCrc32 Ar;
		SurfaceData->AddToCrc(Ar, /*bFullDataCrc=*/true);
		Crcs.Add(Ar.GetCrc());

		const UPCGSplineInteriorSurfaceData* CopiedData = Cast<UPCGSplineInteriorSurfaceData>(SurfaceData->DuplicateData(nullptr));
		UTEST_NOT_NULL("Surface data was copied", CopiedData);

		FArchiveCrc32 CopyAr;
		CopiedData->AddToCrc(CopyAr, /*bFullDataCrc=*/true);
		UTEST_EQUAL(*FString::Printf(TEXT("%s: copy has the same CRC"), *MethodName), CopyAr.GetCrc(), Ar.GetCrc());

		const TArray<FVector> ProjectedLocations = ProjectOntoSurfaceData(SurfaceData, 300.0);
		const TArray<FVector> CopiedLocations = ProjectOntoSurfaceData(CopiedData, 300.0);
		UTEST_TRUE("Points were projected onto the surface data", ProjectedLocations.Num() > 0);
		UTEST_EQUAL(*FString::Printf(TEXT("%s: copy projects as many points"), *MethodName), CopiedLocations.Num(), ProjectedLocations.Num());

		int32 NumMismatches = 0;
		for (int32 LocationIndex = 0; LocationIndex < ProjectedLocations.Num(); ++LocationIndex)
		{
			NumMismatches += (ProjectedLocations[LocationIndex] == CopiedLocations[LocationIndex]) ? 0 : 1;
		}

		UTEST_EQUAL(*FString::Printf(TEXT("%s: copy projects points to the same locations"), *MethodName), NumMismatches, 0);
	}

	UTEST_NOT_EQUAL("Inverse distance weighting and mean value coordinates have different CRCs", Crcs[0], Crcs[1]);
	UTEST_NOT_EQUAL("Mean value coordinates and minimal surface have different CRCs", Crcs[1], Crcs[2]);
	UTEST_NOT_EQUAL("Inverse distance weighting and minimal surface have different CRCs", Crcs[0], Crcs[2]);

	// The settings CRC must also change with the projection method, since it drives the caching of the node results.
	{
		UPCGSplineSamplerSettings* Settings = NewObject<UPCGSplineSamplerSettings>(GetTransientPackage(), NAME_None, RF_Transient);
		const uint32 DefaultCrc = Settings->GetSettingsCrc().GetValue();

		Settings->SamplerParams.InteriorSurfaceProjectionMethod = EPCGSplineInteriorSurfaceProjectionMethod::MinimalSurface;
		Settings->PostEditChange();
		UTEST_NOT_EQUAL("Spline sampler settings CRC changes with the projection method", Settings->GetSettingsCrc().GetValue(), DefaultCrc);

		Settings->SamplerParams.InteriorSurfaceProjectionMethod = EPCGSplineInteriorSurfaceProjectionMethod::MeanValueCoordinates;
		Settings->PostEditChange();
		UTEST_EQUAL("Spline sampler settings CRC is restored with the projection method", Settings->GetSettingsCrc().GetValue(), DefaultCrc);
	}

	{
		UPCGCreateSurfaceFromSplineSettings* Settings = NewObject<UPCGCreateSurfaceFromSplineSettings>(GetTransientPackage(), NAME_None, RF_Transient);
		const uint32 DefaultCrc = Settings->GetSettingsCrc().GetValue();

		Settings->ProjectionMethod = EPCGSplineInteriorSurfaceProjectionMethod::MinimalSurface;
		Settings->PostEditChange();
		UTEST_NOT_EQUAL("Create surface settings CRC changes with the projection method", Settings->GetSettingsCrc().GetValue(), DefaultCrc);

		Settings->ProjectionMethod = EPCGSplineInteriorSurfaceProjectionMethod::MeanValueCoordinates;
		Settings->PostEditChange();
		UTEST_EQUAL("Create surface settings CRC is restored with the projection method", Settings->GetSettingsCrc().GetValue(), DefaultCrc);
	}

	return true;
}

bool FPCGSplineInteriorSurfaceTest_ElementsMatchSurface::RunTest(const FString& Parameters)
{
	using namespace PCGSplineInteriorSurfaceTests;

	// The spline sampler and the surface data must give the heights of the surface built from their border points, with the method they were given.
	const TArray<FVector> ControlPoints = MakeBlob(14, &BumpyHeight);
	const UPCGSplineData* SplineData = MakeSplineData(ControlPoints, /*bLinear=*/false);

	for (EPCGSplineInteriorSurfaceProjectionMethod Method : AllMethods)
	{
		const FString MethodName = StaticEnum<EPCGSplineInteriorSurfaceProjectionMethod>()->GetNameStringByValue(static_cast<int64>(Method));

		for (bool bTreatSplineAsPolyline : { false, true })
		{
			FPCGSplineSamplerParams Params;
			Params.bProjectOntoSurface = true;
			Params.InteriorSampleSpacing = 150.0f;
			Params.InteriorBorderSampleSpacing = 300.0f;
			Params.bTreatSplineAsPolyline = bTreatSplineAsPolyline;
			Params.InteriorSurfaceProjectionMethod = Method;

			TArray<FVector> Locations;
			UTEST_TRUE("Sampler ran", RunInteriorSampler(SplineData, Params, Locations));

			FPCGSplineInteriorSurface Surface;
			Surface.Initialize(GetSamplerBorderPoints(SplineData, Params), Method);
			UTEST_TRUE(*FString::Printf(TEXT("%s: surface uses the requested method"), *MethodName), Surface.GetMethod() == Method);

			int32 NumMismatches = 0;
			for (const FVector& Location : Locations)
			{
				NumMismatches += (Location.Z == Surface.GetHeight(Location)) ? 0 : 1;
			}

			UTEST_EQUAL(*FString::Printf(TEXT("%s, polyline %d: sampled points are on the surface of the border samples"), *MethodName, bTreatSplineAsPolyline ? 1 : 0), NumMismatches, 0);
		}

		const UPCGSplineInteriorSurfaceData* SurfaceData = nullptr;
		UTEST_TRUE("Create surface ran", RunCreateSurface(SplineData, Method, SurfaceData));

		FPCGSplineInteriorSurface Surface;
		Surface.Initialize(GetSurfaceDataBorderPoints(SplineData), Method);

		const TArray<FVector> ProjectedLocations = ProjectOntoSurfaceData(SurfaceData, 150.0);
		UTEST_TRUE("Points were projected onto the surface data", ProjectedLocations.Num() > 0);

		int32 NumMismatches = 0;
		for (const FVector& Location : ProjectedLocations)
		{
			NumMismatches += (Location.Z == Surface.GetHeight(Location)) ? 0 : 1;
		}

		UTEST_EQUAL(*FString::Printf(TEXT("%s: projected points are on the surface of the cached border points"), *MethodName), NumMismatches, 0);
	}

	return true;
}

bool FPCGSplineInteriorSurfaceTest_MinimalSurface::RunTest(const FString& Parameters)
{
	using namespace PCGSplineInteriorSurfaceTests;

	// Surfaces which are known to be minimal: when the border follows one of them, the minimal surface must reproduce it.
	struct FKnownSurface
	{
		const TCHAR* Name;
		TFunction<double(const FVector&)> HeightFunction;
		FVector2D Center;
		double Radius;
	};

	const FKnownSurface KnownSurfaces[] =
	{
		{ TEXT("Scherk surface"), [](const FVector& Location) { return 1000.0 * FMath::Loge(FMath::Cos(Location.Y / 1000.0) / FMath::Cos(Location.X / 1000.0)); }, FVector2D(0.0, 0.0), 800.0 },
		{ TEXT("Steep Scherk surface"), [](const FVector& Location) { return 1000.0 * FMath::Loge(FMath::Cos(Location.Y / 1000.0) / FMath::Cos(Location.X / 1000.0)); }, FVector2D(0.0, 0.0), 1200.0 },
		{ TEXT("Helicoid"), [](const FVector& Location) { return 800.0 * FMath::Atan2(Location.Y, Location.X); }, FVector2D(3000.0, 0.0), 1500.0 },
		{ TEXT("Catenoid"), [](const FVector& Location) { return 1000.0 * FMath::Loge(Location.Size2D() / 1000.0 + FMath::Sqrt(FMath::Square(Location.Size2D() / 1000.0) - 1.0)); }, FVector2D(3000.0, 0.0), 1500.0 }
	};

	for (const FKnownSurface& KnownSurface : KnownSurfaces)
	{
		const TArray<FVector> BorderPoints = MakeDisk(KnownSurface.Center, KnownSurface.Radius, 256, KnownSurface.HeightFunction);

		double MinBorderHeight, MaxBorderHeight;
		GetHeightRange(BorderPoints, MinBorderHeight, MaxBorderHeight);
		const double HeightRange = MaxBorderHeight - MinBorderHeight;

		FPCGSplineInteriorSurface MinimalSurface;
		FPCGSplineInteriorSurface MeanValueSurface;
		MinimalSurface.Initialize(BorderPoints, EPCGSplineInteriorSurfaceProjectionMethod::MinimalSurface);
		MeanValueSurface.Initialize(BorderPoints, EPCGSplineInteriorSurfaceProjectionMethod::MeanValueCoordinates);
		UTEST_TRUE(*FString::Printf(TEXT("%s: minimal surface is solved"), KnownSurface.Name), MinimalSurface.GetMethod() == EPCGSplineInteriorSurfaceProjectionMethod::MinimalSurface);

		bool bAllFinite = true;
		double MaxMinimalError = 0.0;
		double MaxMeanValueError = 0.0;
		for (double Y = -KnownSurface.Radius; Y <= KnownSurface.Radius; Y += KnownSurface.Radius / 60.0)
		{
			for (double X = -KnownSurface.Radius; X <= KnownSurface.Radius; X += KnownSurface.Radius / 60.0)
			{
				const FVector Location(KnownSurface.Center.X + X, KnownSurface.Center.Y + Y, 0.0);
				if (IsInsidePolygon(BorderPoints, Location))
				{
					const double MinimalHeight = MinimalSurface.GetHeight(Location);
					const double MeanValueHeight = MeanValueSurface.GetHeight(Location);
					bAllFinite &= FMath::IsFinite(MinimalHeight) && FMath::IsFinite(MeanValueHeight);
					MaxMinimalError = FMath::Max(MaxMinimalError, FMath::Abs(MinimalHeight - KnownSurface.HeightFunction(Location)));
					MaxMeanValueError = FMath::Max(MaxMeanValueError, FMath::Abs(MeanValueHeight - KnownSurface.HeightFunction(Location)));
				}
			}
		}

		UTEST_TRUE(*FString::Printf(TEXT("%s: heights of both methods are finite"), KnownSurface.Name), bAllFinite);

		// The border is a polygon whose edges cut the known surface short, so the result cannot be exact. A thousandth of the height range is well under what can be seen.
		UTEST_LESS_EQUAL_TOLERANCE(*FString::Printf(TEXT("%s: minimal surface reproduces a known minimal surface"), KnownSurface.Name), MaxMinimalError, 1.0e-3 * HeightRange, 0.0);
		UTEST_TRUE(*FString::Printf(TEXT("%s: minimal surface is much closer to a known minimal surface than mean value coordinates"), KnownSurface.Name), MaxMinimalError < 0.1 * MaxMeanValueError);
	}

	// On bumpy borders, the minimal surface must have less area than the mean value surface of the same border, and stay within the heights of the border.
	for (int32 ShapeIndex = 0; ShapeIndex < 3; ++ShapeIndex)
	{
		const TArray<FVector> BorderPoints = (ShapeIndex == 0) ? MakeBlob(48, &BumpyHeight) : ((ShapeIndex == 1) ? MakeUShape(&BumpyHeight) : MakeThinShape(&BumpyHeight));

		FPCGSplineInteriorSurface MinimalSurface;
		FPCGSplineInteriorSurface MeanValueSurface;
		MinimalSurface.Initialize(BorderPoints, EPCGSplineInteriorSurfaceProjectionMethod::MinimalSurface);
		MeanValueSurface.Initialize(BorderPoints, EPCGSplineInteriorSurfaceProjectionMethod::MeanValueCoordinates);
		UTEST_TRUE(*FString::Printf(TEXT("Shape %d: minimal surface is solved"), ShapeIndex), MinimalSurface.GetMethod() == EPCGSplineInteriorSurfaceProjectionMethod::MinimalSurface);

		const double MinimalArea = GetRelativeSurfaceArea(MinimalSurface, BorderPoints, 20.0);
		const double MeanValueArea = GetRelativeSurfaceArea(MeanValueSurface, BorderPoints, 20.0);
		UTEST_TRUE(*FString::Printf(TEXT("Shape %d: minimal surface has less area than mean value coordinates (%.6f against %.6f)"), ShapeIndex, MinimalArea, MeanValueArea), MinimalArea < MeanValueArea);
	}

	return true;
}

bool FPCGSplineInteriorSurfaceTest_MinimalSurfaceFallback::RunTest(const FString& Parameters)
{
	using namespace PCGSplineInteriorSurfaceTests;

	// A border which climbs ten kilometers within a centimeter, on a square of forty meters: there is no reasonable minimal surface to find.
	const TArray<FVector> BorderPoints = MakeSquareWithWall(1.0, 1.0e6);

	FPCGSplineInteriorSurface MinimalSurface;
	FPCGSplineInteriorSurface MeanValueSurface;
	MinimalSurface.Initialize(BorderPoints, EPCGSplineInteriorSurfaceProjectionMethod::MinimalSurface);
	MeanValueSurface.Initialize(BorderPoints, EPCGSplineInteriorSurfaceProjectionMethod::MeanValueCoordinates);
	UTEST_TRUE("Minimal surface of a border with a wall is not solved and uses mean value coordinates", MinimalSurface.GetMethod() == EPCGSplineInteriorSurfaceProjectionMethod::MeanValueCoordinates);

	bool bAllFinite = true;
	int32 NumMismatches = 0;
	for (double Y = -500.0; Y <= 4500.0; Y += 100.0)
	{
		for (double X = -500.0; X <= 4500.0; X += 100.0)
		{
			const FVector Location(X + 13.0, Y + 7.0, 0.0);
			const double Height = MinimalSurface.GetHeight(Location);
			bAllFinite &= FMath::IsFinite(Height);
			NumMismatches += (Height == MeanValueSurface.GetHeight(Location)) ? 0 : 1;
		}
	}

	UTEST_TRUE("Heights are finite when the minimal surface is not solved", bAllFinite);
	UTEST_EQUAL("Mean value coordinates are used when the minimal surface is not solved", NumMismatches, 0);

	// Both elements must warn about it, and still produce points. Their warning names no data, unlike the warning of loaded data further down.
	AddExpectedMessage(TEXT("The minimal surface of the spline interior could not be solved(?![\\s\\S]*Data: )"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, /*Occurrences=*/2);

	const UPCGSplineData* SplineData = MakeSplineData(BorderPoints, /*bLinear=*/true);

	FPCGSplineSamplerParams Params;
	Params.bProjectOntoSurface = true;
	Params.InteriorSampleSpacing = 130.0f;
	Params.bTreatSplineAsPolyline = true;
	Params.InteriorSurfaceProjectionMethod = EPCGSplineInteriorSurfaceProjectionMethod::MinimalSurface;

	TArray<FVector> Locations;
	UTEST_TRUE("Sampler ran", RunInteriorSampler(SplineData, Params, Locations));

	NumMismatches = 0;
	for (const FVector& Location : Locations)
	{
		NumMismatches += (Location.Z == MeanValueSurface.GetHeight(Location)) ? 0 : 1;
	}

	UTEST_EQUAL("Sampled points use mean value coordinates when the minimal surface is not solved", NumMismatches, 0);

	const UPCGSplineInteriorSurfaceData* SurfaceData = nullptr;
	UTEST_TRUE("Create surface ran", RunCreateSurface(SplineData, EPCGSplineInteriorSurfaceProjectionMethod::MinimalSurface, SurfaceData));

	const TArray<FVector> ProjectedLocations = ProjectOntoSurfaceData(SurfaceData, 130.0);
	UTEST_TRUE("Points were projected onto the surface data", ProjectedLocations.Num() > 0);

	bAllFinite = true;
	for (const FVector& Location : ProjectedLocations)
	{
		bAllFinite &= FMath::IsFinite(Location.Z);
	}

	UTEST_TRUE("Projected heights are finite when the minimal surface is not solved", bAllFinite);

	// Loaded data finds out on its first query. No node is running then, so the warning must name the data, and it must come only once.
	const UPCGSplineInteriorSurfaceData* LoadedData = SaveAndLoadSurfaceData(SurfaceData);
	AddExpectedMessagePlain(*FString::Printf(TEXT("could not be solved, mean value coordinates are used instead. This happens when the spline is close to vertical in places, or too thin. Data: %s"), *LoadedData->GetPathName()), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, /*Occurrences=*/1);

	const TArray<FVector> LoadedLocations = ProjectOntoSurfaceData(LoadedData, 130.0);
	UTEST_EQUAL("Loaded surface data projects as many points when the minimal surface is not solved", LoadedLocations.Num(), ProjectedLocations.Num());

	NumMismatches = 0;
	for (int32 LocationIndex = 0; LocationIndex < LoadedLocations.Num(); ++LocationIndex)
	{
		NumMismatches += (LoadedLocations[LocationIndex] == ProjectedLocations[LocationIndex]) ? 0 : 1;
	}

	UTEST_EQUAL("Loaded surface data projects points to the same locations when the minimal surface is not solved", NumMismatches, 0);

	return true;
}

bool FPCGSplineInteriorSurfaceTest_ConcurrentQueries::RunTest(const FString& Parameters)
{
	using namespace PCGSplineInteriorSurfaceTests;

	// The surface of data created by a node is built up front, so querying it from many threads must give the same heights as querying it from one.
	const TArray<FVector> ControlPoints = MakeBlob(14, &BumpyHeight);
	const UPCGSplineData* SplineData = MakeSplineData(ControlPoints, /*bLinear=*/false);

	FPCGProjectionParams ProjectionParams;
	ProjectionParams.bProjectRotations = false;
	ProjectionParams.bProjectScales = false;

	for (EPCGSplineInteriorSurfaceProjectionMethod Method : AllMethods)
	{
		const FString MethodName = StaticEnum<EPCGSplineInteriorSurfaceProjectionMethod>()->GetNameStringByValue(static_cast<int64>(Method));

		const UPCGSplineInteriorSurfaceData* SurfaceData = nullptr;
		UTEST_TRUE("Create surface ran", RunCreateSurface(SplineData, Method, SurfaceData));

		const FBox Bounds = SurfaceData->GetBounds();
		const FBox PointBounds(FVector(-1.0), FVector(1.0));

		TArray<FTransform> Queries;
		for (double Y = Bounds.Min.Y; Y <= Bounds.Max.Y; Y += 40.0)
		{
			for (double X = Bounds.Min.X; X <= Bounds.Max.X; X += 40.0)
			{
				Queries.Emplace(FVector(X, Y, Bounds.GetCenter().Z));
			}
		}

		TArray<double> ExpectedHeights;
		ExpectedHeights.Reserve(Queries.Num());
		int32 NumProjected = 0;
		for (const FTransform& Query : Queries)
		{
			FPCGPoint Point;
			const bool bProjected = SurfaceData->ProjectPoint(Query, PointBounds, ProjectionParams, Point, nullptr);
			NumProjected += bProjected ? 1 : 0;
			ExpectedHeights.Add(bProjected ? Point.Transform.GetLocation().Z : TNumericLimits<double>::Max());
		}

		UTEST_TRUE(*FString::Printf(TEXT("%s: points were projected onto the surface data"), *MethodName), NumProjected > 1000);

		TArray<double> Heights;
		Heights.SetNumUninitialized(Queries.Num());
		ParallelFor(Queries.Num(), [&Queries, &Heights, &PointBounds, &ProjectionParams, SurfaceData](int32 QueryIndex)
		{
			FPCGPoint Point;
			const bool bProjected = SurfaceData->ProjectPoint(Queries[QueryIndex], PointBounds, ProjectionParams, Point, nullptr);
			Heights[QueryIndex] = bProjected ? Point.Transform.GetLocation().Z : TNumericLimits<double>::Max();
		});

		int32 NumMismatches = 0;
		for (int32 QueryIndex = 0; QueryIndex < Queries.Num(); ++QueryIndex)
		{
			NumMismatches += (Heights[QueryIndex] == ExpectedHeights[QueryIndex]) ? 0 : 1;
		}

		UTEST_EQUAL(*FString::Printf(TEXT("%s: heights queried from many threads match heights queried from one"), *MethodName), NumMismatches, 0);

		// Loaded data builds its surface on its first query instead, and that query can come from many threads at once.
		// A copy made before the first query builds its own surface.
		const UPCGSplineInteriorSurfaceData* LoadedData = SaveAndLoadSurfaceData(SurfaceData);
		const UPCGSplineInteriorSurfaceData* CopiedData = Cast<UPCGSplineInteriorSurfaceData>(LoadedData->DuplicateData(nullptr));
		UTEST_NOT_NULL("Loaded surface data was copied", CopiedData);

		const UPCGSplineInteriorSurfaceData* const QueriedData[] = { LoadedData, CopiedData };
		for (const UPCGSplineInteriorSurfaceData* Data : QueriedData)
		{
			ParallelFor(Queries.Num(), [&Queries, &Heights, &PointBounds, &ProjectionParams, Data](int32 QueryIndex)
			{
				FPCGPoint Point;
				const bool bProjected = Data->ProjectPoint(Queries[QueryIndex], PointBounds, ProjectionParams, Point, nullptr);
				Heights[QueryIndex] = bProjected ? Point.Transform.GetLocation().Z : TNumericLimits<double>::Max();
			});

			NumMismatches = 0;
			for (int32 QueryIndex = 0; QueryIndex < Queries.Num(); ++QueryIndex)
			{
				NumMismatches += (Heights[QueryIndex] == ExpectedHeights[QueryIndex]) ? 0 : 1;
			}

			UTEST_EQUAL(*FString::Printf(TEXT("%s: first heights queried from many threads on %s match"), *MethodName, (Data == LoadedData) ? TEXT("loaded data") : TEXT("a copy of loaded data")), NumMismatches, 0);
		}
	}

	return true;
}

bool FPCGSplineInteriorSurfaceTest_FootprintMatchesPolygon::RunTest(const FString& Parameters)
{
	using namespace PCGSplineInteriorSurfaceTests;

	// The surface data only looks at part of its polygon to tell if a location is inside of it. It must agree with the test against the whole polygon.
	FPCGProjectionParams ProjectionParams;
	ProjectionParams.bProjectRotations = false;
	ProjectionParams.bProjectScales = false;

	for (int32 ShapeIndex = 0; ShapeIndex < 4; ++ShapeIndex)
	{
		// The last shape is a triangle, which has more bands than it has edges per band.
		const TArray<FVector> ControlPoints = (ShapeIndex == 0) ? MakeBlob(14, &BumpyHeight) : ((ShapeIndex == 1) ? MakeUShape(&BumpyHeight) : ((ShapeIndex == 2) ? MakeThinShape(&BumpyHeight) : MakeBlob(3, &BumpyHeight)));
		const UPCGSplineData* SplineData = MakeSplineData(ControlPoints, /*bLinear=*/ShapeIndex != 0);

		const UPCGSplineInteriorSurfaceData* SurfaceData = nullptr;
		UTEST_TRUE("Create surface ran", RunCreateSurface(SplineData, EPCGSplineInteriorSurfaceProjectionMethod::MeanValueCoordinates, SurfaceData));

		const TArray<FVector> BorderPoints = GetSurfaceDataBorderPoints(SplineData);
		TArray<FVector2D> BorderPoints2D;
		for (const FVector& BorderPoint : BorderPoints)
		{
			BorderPoints2D.Add(FVector2D(BorderPoint));
		}

		UE::Geometry::FPolygon2d Polygon(MoveTemp(BorderPoints2D));
		if (Polygon.IsClockwise())
		{
			Polygon.Reverse();
		}

		const FBox Bounds = SurfaceData->GetBounds();
		const FBox PointBounds(FVector(-1.0), FVector(1.0));

		// Locations on a grid, then on the border points themselves and half way between them, where the test is the most sensitive.
		TArray<FVector2D> Locations;
		for (double Y = Bounds.Min.Y - 100.0; Y <= Bounds.Max.Y + 100.0; Y += 23.0)
		{
			for (double X = Bounds.Min.X - 100.0; X <= Bounds.Max.X + 100.0; X += 23.0)
			{
				Locations.Emplace(X, Y);
			}
		}

		for (int32 PointIndex = 0; PointIndex < BorderPoints.Num(); ++PointIndex)
		{
			const FVector2D Point(BorderPoints[PointIndex]);
			const FVector2D NextPoint(BorderPoints[(PointIndex + 1) % BorderPoints.Num()]);
			Locations.Add(Point);
			Locations.Add(0.5 * (Point + NextPoint));
			Locations.Add(Point + FVector2D(0.0, 1.0e-9));
			Locations.Add(Point - FVector2D(0.0, 1.0e-9));
		}

		int32 NumInside = 0;
		int32 NumMismatches = 0;
		for (const FVector2D& Location : Locations)
		{
			FPCGPoint Point;
			const bool bProjected = SurfaceData->ProjectPoint(FTransform(FVector(Location, Bounds.GetCenter().Z)), PointBounds, ProjectionParams, Point, nullptr);

			// Locations outside of the bounds are rejected before the polygon is looked at.
			const bool bInBounds = Location.X >= Bounds.Min.X - 1.0 && Location.X <= Bounds.Max.X + 1.0 && Location.Y >= Bounds.Min.Y - 1.0 && Location.Y <= Bounds.Max.Y + 1.0;
			const bool bExpected = bInBounds && PCGSplineSamplerHelpers::PointInsidePolygon2D(Polygon, Location);

			NumInside += bProjected ? 1 : 0;
			NumMismatches += (bProjected == bExpected) ? 0 : 1;
		}

		UTEST_TRUE(*FString::Printf(TEXT("Shape %d: some locations are inside of the footprint"), ShapeIndex), NumInside > 100);
		UTEST_EQUAL(*FString::Printf(TEXT("Shape %d: footprint of the surface data matches its polygon"), ShapeIndex), NumMismatches, 0);
	}

	return true;
}

bool FPCGSplineInteriorSurfaceTest_SamplerTasks::RunTest(const FString& Parameters)
{
	using namespace PCGSplineInteriorSurfaceTests;

	// The interior sampler shares the rows of its sampling grid between tasks.
	// The legacy method must keep sampling exactly the rows it always did, in the same order, which depend on the number of tasks.
	// The other methods must sample every row once, whatever the number of tasks.
	for (int32 ShapeIndex = 0; ShapeIndex < 2; ++ShapeIndex)
	{
		const TArray<FVector> ControlPoints = (ShapeIndex == 0) ? MakeBlob(14, &BumpyHeight) : MakeUShape(&BumpyHeight);
		const UPCGSplineData* SplineData = MakeSplineData(ControlPoints, /*bLinear=*/ShapeIndex != 0);

		FPCGSplineSamplerParams Params;
		Params.bProjectOntoSurface = true;
		Params.InteriorSampleSpacing = 33.3f;
		Params.InteriorBorderSampleSpacing = 300.0f;
		Params.InteriorSurfaceProjectionMethod = EPCGSplineInteriorSurfaceProjectionMethod::InverseDistanceWeighting;

		const TArray<FVector> BorderPoints = GetSamplerBorderPoints(SplineData, Params);

		// With one task, the legacy method samples every row once. Its points give the locations of every row of the grid.
		TArray<FVector> LegacyLocations;
		UTEST_TRUE("Sampler ran", RunInteriorSampler(SplineData, Params, LegacyLocations, /*NumTasks=*/1));

		double MinY = 0.0;
		const TArray<double> SingleTaskRows = GetLegacySamplerRows(SplineData, Params, /*NumTasks=*/1, MinY);

		// Sampled X of every row of the grid, by row index.
		TArray<TArray<double>> RowXs;
		RowXs.SetNum(SingleTaskRows.Num());
		for (const FVector& Location : LegacyLocations)
		{
			const int32 RowIndex = FMath::RoundToInt32((Location.Y - MinY) / Params.InteriorSampleSpacing);
			UTEST_TRUE(*FString::Printf(TEXT("Shape %d: legacy point is on a row of the grid"), ShapeIndex), RowXs.IsValidIndex(RowIndex) && Location.Y == SingleTaskRows[RowIndex]);
			RowXs[RowIndex].Add(Location.X);
		}

		for (int32 NumTasks : { 2, 7, 16 })
		{
			// Expected points: the rows of every dispatch in order, duplicates included, with the legacy height at each location.
			double UnusedMinY = 0.0;
			const TArray<double> Rows = GetLegacySamplerRows(SplineData, Params, NumTasks, UnusedMinY);

			TArray<FVector> ExpectedLocations;
			for (double Y : Rows)
			{
				const int32 RowIndex = FMath::RoundToInt32((Y - MinY) / Params.InteriorSampleSpacing);
				UTEST_TRUE(*FString::Printf(TEXT("Shape %d, %d tasks: legacy row is a row of the grid"), ShapeIndex, NumTasks), RowXs.IsValidIndex(RowIndex));

				for (double X : RowXs[RowIndex])
				{
					FVector& ExpectedLocation = ExpectedLocations.Emplace_GetRef(X, Y, 0.0);
					ExpectedLocation.Z = ReferenceInverseDistanceWeighting(BorderPoints, ExpectedLocation);
				}
			}

			TArray<FVector> TaskLocations;
			UTEST_TRUE("Sampler ran", RunInteriorSampler(SplineData, Params, TaskLocations, NumTasks));
			UTEST_EQUAL(*FString::Printf(TEXT("Shape %d, %d tasks: legacy samples the same number of points as it always did"), ShapeIndex, NumTasks), TaskLocations.Num(), ExpectedLocations.Num());

			int32 NumMismatches = 0;
			for (int32 LocationIndex = 0; LocationIndex < FMath::Min(TaskLocations.Num(), ExpectedLocations.Num()); ++LocationIndex)
			{
				NumMismatches += (TaskLocations[LocationIndex] == ExpectedLocations[LocationIndex]) ? 0 : 1;
			}

			UTEST_EQUAL(*FString::Printf(TEXT("Shape %d, %d tasks: legacy samples the same points in the same order as it always did"), ShapeIndex, NumTasks), NumMismatches, 0);
		}

		for (EPCGSplineInteriorSurfaceProjectionMethod Method : NewMethods)
		{
			const FString CaseName = FString::Printf(TEXT("%s on shape %d"), *StaticEnum<EPCGSplineInteriorSurfaceProjectionMethod>()->GetNameStringByValue(static_cast<int64>(Method)), ShapeIndex);
			Params.InteriorSurfaceProjectionMethod = Method;

			TArray<FVector> Locations;
			UTEST_TRUE("Sampler ran", RunInteriorSampler(SplineData, Params, Locations, /*NumTasks=*/1));

			// Same grid as the legacy method with one task: no row lost, none sampled twice. Only the heights differ.
			UTEST_EQUAL(*FString::Printf(TEXT("%s: samples every row of the grid once"), *CaseName), Locations.Num(), LegacyLocations.Num());

			double MaxOffset = 0.0;
			for (int32 LocationIndex = 0; LocationIndex < FMath::Min(Locations.Num(), LegacyLocations.Num()); ++LocationIndex)
			{
				MaxOffset = FMath::Max3(MaxOffset, FMath::Abs(Locations[LocationIndex].X - LegacyLocations[LocationIndex].X), FMath::Abs(Locations[LocationIndex].Y - LegacyLocations[LocationIndex].Y));
			}

			UTEST_LESS_EQUAL_TOLERANCE(*FString::Printf(TEXT("%s: samples the same locations as the legacy method with one task"), *CaseName), MaxOffset, 1.0e-6, 0.0);

			for (int32 NumTasks : { 2, 7, 16 })
			{
				TArray<FVector> TaskLocations;
				UTEST_TRUE("Sampler ran", RunInteriorSampler(SplineData, Params, TaskLocations, NumTasks));
				UTEST_EQUAL(*FString::Printf(TEXT("%s, %d tasks: same number of points as with one task"), *CaseName, NumTasks), TaskLocations.Num(), Locations.Num());

				int32 NumMismatches = 0;
				for (int32 LocationIndex = 0; LocationIndex < FMath::Min(Locations.Num(), TaskLocations.Num()); ++LocationIndex)
				{
					NumMismatches += (TaskLocations[LocationIndex] == Locations[LocationIndex]) ? 0 : 1;
				}

				UTEST_EQUAL(*FString::Printf(TEXT("%s, %d tasks: same points in the same order as with one task"), *CaseName, NumTasks), NumMismatches, 0);
			}
		}
	}

	return true;
}

bool FPCGSplineInteriorSurfaceTest_SamplePoint::RunTest(const FString& Parameters)
{
	using namespace PCGSplineInteriorSurfaceTests;

	const TArray<FVector> ControlPoints = MakeBlob(14, &BumpyHeight);
	const UPCGSplineData* SplineData = MakeSplineData(ControlPoints, /*bLinear=*/false);
	const TArray<FVector> BorderPoints = GetSurfaceDataBorderPoints(SplineData);

	for (EPCGSplineInteriorSurfaceProjectionMethod Method : AllMethods)
	{
		const FString MethodName = StaticEnum<EPCGSplineInteriorSurfaceProjectionMethod>()->GetNameStringByValue(static_cast<int64>(Method));

		const UPCGSplineInteriorSurfaceData* SurfaceData = nullptr;
		UTEST_TRUE("Create surface ran", RunCreateSurface(SplineData, Method, SurfaceData));

		FPCGSplineInteriorSurface ExpectedSurface;
		ExpectedSurface.Initialize(BorderPoints, Method);

		// A point is sampled when it is inside of the border and the surface passes through its bounds.
		const FBox Bounds = SurfaceData->GetBounds();
		const FBox PointBounds(FVector(-1.0), FVector(1.0));
		const FBox TallPointBounds(FVector(-1.0, -1.0, -20.0), FVector(1.0));

		int32 NumInside = 0;
		int32 NumOnSurfaceMismatches = 0;
		int32 NumSampledAboveSurface = 0;
		int32 NumReachingSurfaceMismatches = 0;
		int32 NumPointMismatches = 0;
		for (double Y = Bounds.Min.Y - 100.0; Y <= Bounds.Max.Y + 100.0; Y += 137.0)
		{
			for (double X = Bounds.Min.X - 100.0; X <= Bounds.Max.X + 100.0; X += 137.0)
			{
				const FVector Location(X, Y, ExpectedSurface.GetHeight(FVector(X, Y, 0.0)));
				const bool bInside = IsInsidePolygon(BorderPoints, Location);
				NumInside += bInside ? 1 : 0;

				FPCGPoint Point;
				const bool bSampledOnSurface = SurfaceData->SamplePoint(FTransform(Location), PointBounds, Point, nullptr);
				NumOnSurfaceMismatches += (bSampledOnSurface == bInside) ? 0 : 1;
				if (bSampledOnSurface)
				{
					NumPointMismatches += (Point.Transform.GetLocation() == Location && Point.GetLocalBounds() == PointBounds) ? 0 : 1;
				}

				// Ten units above the surface, only bounds which reach down to it are sampled.
				const FTransform AboveSurface(Location + FVector(0.0, 0.0, 10.0));
				NumSampledAboveSurface += SurfaceData->SamplePoint(AboveSurface, PointBounds, Point, nullptr) ? 1 : 0;
				NumReachingSurfaceMismatches += (SurfaceData->SamplePoint(AboveSurface, TallPointBounds, Point, nullptr) == bInside) ? 0 : 1;
			}
		}

		UTEST_TRUE(*FString::Printf(TEXT("%s: some locations are inside of the border"), *MethodName), NumInside > 100);
		UTEST_EQUAL(*FString::Printf(TEXT("%s: points on the surface are sampled inside of the border only"), *MethodName), NumOnSurfaceMismatches, 0);
		UTEST_EQUAL(*FString::Printf(TEXT("%s: sampled points keep their transform and bounds"), *MethodName), NumPointMismatches, 0);
		UTEST_EQUAL(*FString::Printf(TEXT("%s: points whose bounds are above the surface are not sampled"), *MethodName), NumSampledAboveSurface, 0);
		UTEST_EQUAL(*FString::Printf(TEXT("%s: points whose bounds reach the surface are sampled inside of the border only"), *MethodName), NumReachingSurfaceMismatches, 0);
	}

	return true;
}

#endif // WITH_EDITOR
