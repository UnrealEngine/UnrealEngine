// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GeometryScript/PolyPathFunctions.h"

#include "Curve/CurveUtil.h"
#include "SplineSamplingUtil.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PolyPathFunctions)

#define LOCTEXT_NAMESPACE "UGeometryScriptLibrary_PolyPathFunctions"


int UGeometryScriptLibrary_PolyPathFunctions::GetPolyPathNumVertices(FGeometryScriptPolyPath PolyPath)
{
	return (PolyPath.Path.IsValid()) ? PolyPath.Path->Num() : 0;
}

int UGeometryScriptLibrary_PolyPathFunctions::GetPolyPathLastIndex(FGeometryScriptPolyPath PolyPath)
{
	return (PolyPath.Path.IsValid()) ? FMath::Max(PolyPath.Path->Num()-1,0) : 0;
}

FVector UGeometryScriptLibrary_PolyPathFunctions::GetPolyPathVertex(FGeometryScriptPolyPath PolyPath, int Index, bool& bIsValidIndex)
{
	bIsValidIndex = false;
	if (PolyPath.Path.IsValid() && Index >= 0 && Index < PolyPath.Path->Num())
	{
		bIsValidIndex = true;
		return (*PolyPath.Path)[Index];
	}
	return FVector::ZeroVector;
}

FVector UGeometryScriptLibrary_PolyPathFunctions::GetPolyPathTangent(FGeometryScriptPolyPath PolyPath, int Index, bool& bIsValidIndex)
{
	bIsValidIndex = false;
	if (PolyPath.Path.IsValid() && Index >= 0 && Index < PolyPath.Path->Num())
	{
		bIsValidIndex = true;
		FVector Tangent = UE::Geometry::CurveUtil::Tangent<double, FVector>(*PolyPath.Path, Index, PolyPath.bClosedLoop);
		return Tangent;
	}
	return FVector::ZeroVector;
}

double UGeometryScriptLibrary_PolyPathFunctions::GetPolyPathArcLength(FGeometryScriptPolyPath PolyPath)
{
	if (PolyPath.Path.IsValid())
	{
		return UE::Geometry::CurveUtil::ArcLength<double, FVector>(*PolyPath.Path, PolyPath.bClosedLoop);
	}
	return 0;
}

int32 UGeometryScriptLibrary_PolyPathFunctions::GetNearestVertexIndex(FGeometryScriptPolyPath PolyPath, FVector Point)
{
	if (PolyPath.Path.IsValid())
	{
		return UE::Geometry::CurveUtil::FindNearestIndex<double, FVector>(*PolyPath.Path, Point);
	}
	return -1;
}

FGeometryScriptPolyPath UGeometryScriptLibrary_PolyPathFunctions::FlattenTo2DOnAxis(FGeometryScriptPolyPath PolyPath, EGeometryScriptAxis DropAxis)
{
	FGeometryScriptPolyPath ToReturn;
	ToReturn.Reset();
	if (PolyPath.Path.IsValid())
	{
		ToReturn.bClosedLoop = PolyPath.bClosedLoop;

		int32 Keep0 = int32(DropAxis == EGeometryScriptAxis::X);
		int32 Keep1 = 1 + int32(DropAxis != EGeometryScriptAxis::Z);
		ToReturn.Path->Reserve(PolyPath.Path->Num());
		for (const FVector& V : *PolyPath.Path)
		{
			ToReturn.Path->Emplace(V[Keep0], V[Keep1], 0.0);
		}
	}
	return ToReturn;
}

namespace PolyPathInternal
{
	
TArray<FVector> CreateArcPoints(FTransform Transform, float Radius, int NumPoints, float StartAngle, float EndAngle, bool bIncludeEndPoint)
{
	TArray<FVector> Points;
	NumPoints = FMath::Clamp(NumPoints, 2, 1000000);
	Points.Reserve(NumPoints);

	double AngleStartRad = FMathd::DegToRad * double(StartAngle);
	double AngleRangeRad = FMathd::DegToRad * double(EndAngle) - AngleStartRad;
	double ToAngle = AngleRangeRad / double(NumPoints - (int)bIncludeEndPoint); // if bIncludeEndPoint, adjust fraction to reach end at PtIdx = NumPoints-1
	for (int PtIdx = 0; PtIdx < NumPoints; PtIdx++)
	{
		double Angle = AngleStartRad + PtIdx * ToAngle;
		Points.Emplace(Transform.TransformPosition(FVector3d(FMathd::Cos(Angle) * (double)Radius, FMathd::Sin(Angle) * (double)Radius, 0.0)));
	}

	return Points;
}

}

FGeometryScriptPolyPath UGeometryScriptLibrary_PolyPathFunctions::CreateCirclePath3D(FTransform Transform, float Radius, int NumPoints)
{
	FGeometryScriptPolyPath PolyPath;
	PolyPath.Reset();
	PolyPath.bClosedLoop = true;

	*PolyPath.Path = PolyPathInternal::CreateArcPoints(Transform, Radius, NumPoints, 0, 360, false);

	return PolyPath;
}

FGeometryScriptPolyPath UGeometryScriptLibrary_PolyPathFunctions::CreateArcPath3D(FTransform Transform, float Radius, int NumPoints, float StartAngle, float EndAngle)
{
	FGeometryScriptPolyPath PolyPath;
	PolyPath.Reset();

	PolyPath.bClosedLoop = false;

	*PolyPath.Path = PolyPathInternal::CreateArcPoints(Transform, Radius, NumPoints, StartAngle, EndAngle, true);

	return PolyPath;
}

FGeometryScriptPolyPath UGeometryScriptLibrary_PolyPathFunctions::CreateCirclePath2D(FVector2D Center, float Radius, int NumPoints)
{
	FGeometryScriptPolyPath PolyPath;
	PolyPath.Reset();

	PolyPath.bClosedLoop = true;

	FTransform TransformCenter(FVector(Center.X, Center.Y, 0));
	*PolyPath.Path = PolyPathInternal::CreateArcPoints(TransformCenter, Radius, NumPoints, 0, 360, false);

	return PolyPath;
}

FGeometryScriptPolyPath UGeometryScriptLibrary_PolyPathFunctions::CreateArcPath2D(FVector2D Center, float Radius, int NumPoints, float StartAngle, float EndAngle)
{
	FGeometryScriptPolyPath PolyPath;
	PolyPath.Reset();

	PolyPath.bClosedLoop = false;

	FTransform TransformCenter(FVector(Center.X, Center.Y, 0));
	*PolyPath.Path = PolyPathInternal::CreateArcPoints(TransformCenter, Radius, NumPoints, StartAngle, EndAngle, true);

	return PolyPath;
}

void UGeometryScriptLibrary_PolyPathFunctions::ConvertPolyPathToArray(FGeometryScriptPolyPath PolyPath, TArray<FVector>& PathVertices)
{
	PathVertices.Reset();
	if (PolyPath.Path.IsValid())
	{
		PathVertices.Append(*PolyPath.Path);
	}
}

void UGeometryScriptLibrary_PolyPathFunctions::ConvertArrayToPolyPath(const TArray<FVector>& PathVertices, FGeometryScriptPolyPath& PolyPath)
{
	PolyPath.Reset();
	PolyPath.Path->Append(PathVertices);
}

void UGeometryScriptLibrary_PolyPathFunctions::ConvertPolyPathToArrayOfVector2D(FGeometryScriptPolyPath PolyPath, TArray<FVector2D>& PathVertices)
{
	PathVertices.Reset();
	if (PolyPath.Path.IsValid())
	{
		PathVertices.Reserve(PolyPath.Path->Num());
		for (const FVector& V : *PolyPath.Path)
		{
			PathVertices.Emplace(V.X, V.Y);
		}
	}
}

void UGeometryScriptLibrary_PolyPathFunctions::ConvertArrayOfVector2DToPolyPath(const TArray<FVector2D>& PathVertices, FGeometryScriptPolyPath& PolyPath)
{
	PolyPath.Reset();
	PolyPath.Path->Reserve(PathVertices.Num());
	for (const FVector2D& V : PathVertices)
	{
		PolyPath.Path->Emplace(V.X, V.Y, 0);
	}
}

void UGeometryScriptLibrary_PolyPathFunctions::ConvertSplineToPolyPath(const USplineComponent* Spline, FGeometryScriptPolyPath& PolyPath, FGeometryScriptSplineSamplingOptions SamplingOptions)
{
	PolyPath.Reset();
	if (Spline)
	{
		PolyPath.bClosedLoop = Spline->IsClosedLoop() && SamplingOptions.RangeMethod == EGeometryScriptEvaluateSplineRange::FullSpline;
		UE::Private::SplineSampling::SampleSplinePositions(Spline, SamplingOptions, *PolyPath.Path);
	}
}


bool UGeometryScriptLibrary_PolyPathFunctions::SampleSplineToTransforms(
	const USplineComponent* Spline, 
	TArray<FTransform>& Frames, 
	TArray<double>& FrameTimes,
	FGeometryScriptSplineSamplingOptions SamplingOptions,
	FTransform RelativeTransform,
	bool bIncludeScale
)
{
	Frames.Reset();
	FrameTimes.Reset();

	// If we're using a time-based sampling method, times are constant-speed only if the sampling also is
	// (Note: This is how the time values are generated in IterateSamplesInRange, so if we want to change this, we'd need to also change their generation there.
	//   ... also, if this is changed, it should be done in a way that doesn't break the behavior of existing scripts that used this function.)
	bool bOutputConstantSpeed = SamplingOptions.SampleSpacing == EGeometryScriptSampleSpacing::UniformDistance;
	// If we're using error-tolerance-based sampling, we can match output time values to the input range time values
	if (SamplingOptions.SampleSpacing == EGeometryScriptSampleSpacing::ErrorTolerance)
	{
		bOutputConstantSpeed = SamplingOptions.RangeMethod != EGeometryScriptEvaluateSplineRange::TimeRange_VariableSpeed;
	}
	
	if (!Spline)
	{
		return bOutputConstantSpeed;
	}

	auto AddAtTime = [Spline, &Frames, &FrameTimes, &SamplingOptions, &RelativeTransform, bIncludeScale, bOutputConstantSpeed](float Time)
	{
		FTransform Transform = Spline->GetTransformAtTime(Time, SamplingOptions.CoordinateSpace, bOutputConstantSpeed, bIncludeScale);
		FTransform::Multiply(&Transform, &RelativeTransform, &Transform);
		Frames.Add(Transform);
		FrameTimes.Add(Time);
	};

	bool bIsLoop = Spline->IsClosedLoop() && SamplingOptions.RangeMethod == EGeometryScriptEvaluateSplineRange::FullSpline;
	if (SamplingOptions.SampleSpacing == EGeometryScriptSampleSpacing::ErrorTolerance)
	{
		TArray<double> Distances;
		TArray<FVector> Positions_Unused;
		UE::Private::SplineSampling::ErrorBasedSampleInRange(Spline, SamplingOptions, Positions_Unused, Distances);
		Frames.Reserve(Distances.Num());
		FrameTimes.Reserve(Distances.Num());
		for (float Dist : Distances)
		{
			float Time = UE::Private::SplineSampling::DistanceToTime(Spline, Dist, bOutputConstantSpeed);
			AddAtTime(Time);
		}
	}
	else
	{
		int32 ExpectSamples = FMath::Max(2, SamplingOptions.NumSamples);
		Frames.Reserve(ExpectSamples);
		FrameTimes.Reserve(ExpectSamples);
		UE::Private::SplineSampling::IterateSamplesInRange(
			Spline,
			SamplingOptions,
			false,
			[](FVector Pos) {},
			true,
			[&](float Time) 
			{
				AddAtTime(Time);
			});
	}

	return bOutputConstantSpeed;
}



TArray<FVector> UGeometryScriptLibrary_PolyPathFunctions::Conv_GeometryScriptPolyPathToArray(FGeometryScriptPolyPath PolyPath)
{
	TArray<FVector> PathVertices;
	ConvertPolyPathToArray(PolyPath, PathVertices);
	return PathVertices;
}

TArray<FVector2D> UGeometryScriptLibrary_PolyPathFunctions::Conv_GeometryScriptPolyPathToArrayOfVector2D(FGeometryScriptPolyPath PolyPath)
{
	TArray<FVector2D> PathVertices;
	ConvertPolyPathToArrayOfVector2D(PolyPath, PathVertices);
	return PathVertices;
}

FGeometryScriptPolyPath UGeometryScriptLibrary_PolyPathFunctions::Conv_ArrayToGeometryScriptPolyPath(const TArray<FVector>& PathVertices)
{
	FGeometryScriptPolyPath PolyPath;
	ConvertArrayToPolyPath(PathVertices, PolyPath);
	return PolyPath;
}

FGeometryScriptPolyPath UGeometryScriptLibrary_PolyPathFunctions::Conv_ArrayOfVector2DToGeometryScriptPolyPath(const TArray<FVector2D>& PathVertices)
{
	FGeometryScriptPolyPath PolyPath;
	ConvertArrayOfVector2DToPolyPath(PathVertices, PolyPath);
	return PolyPath;
}


#undef LOCTEXT_NAMESPACE
