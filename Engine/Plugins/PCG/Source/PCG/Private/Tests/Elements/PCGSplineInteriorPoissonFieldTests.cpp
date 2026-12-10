// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGContext.h"
#if WITH_EDITOR

#include "Tests/PCGTestsCommon.h"

#include "Data/PCGBasePointData.h"
#include "Data/PCGSplineData.h"
#include "Elements/PCGSplineSampler.h"
#include "Helpers/PCGSplineInteriorPoissonField.h"

#include "Algo/Reverse.h"
#include "Containers/Set.h"
#include "Math/RandomStream.h"
#include "UObject/Package.h"

namespace PCGSplineInteriorPoissonFieldTests
{
	/** Offsets the shapes so that none of their points or edges are on round coordinates. */
	const FVector2D ShapeOrigin(37.5, 61.3);

	/** A location inside of a shape and the falloff expected there. */
	struct FSample
	{
		FVector2D Location = FVector2D::ZeroVector;
		double Falloff = 0.0;
	};

	/** Largest mean error and largest single error allowed over the samples of a shape. */
	struct FErrorLimits
	{
		double Mean = 0.0;
		double Max = 0.0;
	};

	/** Frame turned by an angle. Shapes are built in it so that none of their edges run along the grid. */
	struct FTurnedFrame
	{
		explicit FTurnedFrame(double AngleDegrees, const FVector2D& InOrigin = ShapeOrigin)
			: Origin(InOrigin)
			, Along(FMath::Cos(FMath::DegreesToRadians(AngleDegrees)), FMath::Sin(FMath::DegreesToRadians(AngleDegrees)))
			, Across(-Along.Y, Along.X)
		{
		}

		FVector2D GetLocation(double AlongOffset, double AcrossOffset) const
		{
			return Origin + AlongOffset * Along + AcrossOffset * Across;
		}

		FVector2D Origin;
		FVector2D Along;
		FVector2D Across;
	};

	TArray<FVector> MakeBorder(TConstArrayView<FVector2D> Corners, double Scale = 1.0)
	{
		TArray<FVector> Points;
		Points.Reserve(Corners.Num());

		for (const FVector2D& Corner : Corners)
		{
			Points.Emplace(ShapeOrigin + Scale * Corner, 0.0);
		}

		return Points;
	}

	TArray<FVector> MakeDisc(const FVector2D& Center, double Radius)
	{
		constexpr int32 NumPoints = 1024;

		TArray<FVector> Points;
		Points.Reserve(NumPoints);

		for (int32 PointIndex = 0; PointIndex < NumPoints; ++PointIndex)
		{
			const double Angle = UE_DOUBLE_TWO_PI * PointIndex / NumPoints;
			Points.Emplace(Center + Radius * FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)), 0.0);
		}

		return Points;
	}

	/** Samples of a disc, where the falloff is the distance to the center over the radius. */
	TArray<FSample> MakeDiscSamples(const FVector2D& Center, double Radius)
	{
		TArray<FSample> Samples;

		FRandomStream RandomStream(1234);
		while (Samples.Num() < 5000)
		{
			const FVector2D Offset(RandomStream.FRandRange(-Radius, Radius), RandomStream.FRandRange(-Radius, Radius));
			if (Offset.Size() < 0.98 * Radius)
			{
				Samples.Add({ Center + Offset, Offset.Size() / Radius });
			}
		}

		return Samples;
	}

	TArray<FVector> MakeStrip(const FTurnedFrame& Frame, double Length, double HalfWidth)
	{
		TArray<FVector> Points;
		Points.Emplace(Frame.GetLocation(-0.5 * Length, -HalfWidth), 0.0);
		Points.Emplace(Frame.GetLocation(0.5 * Length, -HalfWidth), 0.0);
		Points.Emplace(Frame.GetLocation(0.5 * Length, HalfWidth), 0.0);
		Points.Emplace(Frame.GetLocation(-0.5 * Length, HalfWidth), 0.0);
		return Points;
	}

	/** Falloff at an offset across a straight strip, away from its ends. */
	double GetStripFalloff(double Offset, double HalfWidth)
	{
		return FMath::Abs(Offset) * FMath::Sqrt(2.0 / (FMath::Square(HalfWidth) + FMath::Square(Offset)));
	}

	/** Samples of a strip away from its ends. */
	TArray<FSample> MakeStripSamples(const FTurnedFrame& Frame, double Length, double HalfWidth)
	{
		TArray<FSample> Samples;

		FRandomStream RandomStream(4321);
		for (int32 SampleIndex = 0; SampleIndex < 5000; ++SampleIndex)
		{
			const double Offset = RandomStream.FRandRange(-0.98, 0.98) * HalfWidth;
			Samples.Add({ Frame.GetLocation(RandomStream.FRandRange(-0.4, 0.4) * Length, Offset), GetStripFalloff(Offset, HalfWidth) });
		}

		return Samples;
	}

	/** Even-odd test. */
	bool IsInside(TConstArrayView<FVector> Border, const FVector2D& Location)
	{
		bool bInside = false;
		for (int32 PointIndex = 0, PreviousIndex = Border.Num() - 1; PointIndex < Border.Num(); PreviousIndex = PointIndex++)
		{
			const FVector& Point = Border[PointIndex];
			const FVector& Previous = Border[PreviousIndex];
			if (((Point.Y > Location.Y) != (Previous.Y > Location.Y)) && (Location.X < (Previous.X - Point.X) * (Location.Y - Point.Y) / (Previous.Y - Point.Y) + Point.X))
			{
				bInside = !bInside;
			}
		}

		return bInside;
	}

	TArray<FVector2D> MakeInteriorLocations(TConstArrayView<FVector> Border, int32 NumLocations)
	{
		FBox2D Bounds(ForceInit);
		for (const FVector& Point : Border)
		{
			Bounds += FVector2D(Point);
		}

		TArray<FVector2D> Locations;
		Locations.Reserve(NumLocations);

		FRandomStream RandomStream(1234);
		while (Locations.Num() < NumLocations)
		{
			const FVector2D Location(RandomStream.FRandRange(Bounds.Min.X, Bounds.Max.X), RandomStream.FRandRange(Bounds.Min.Y, Bounds.Max.Y));
			if (IsInside(Border, Location))
			{
				Locations.Add(Location);
			}
		}

		return Locations;
	}

	/** Field solved far more finely than the tested ones, as a reference for the shapes whose falloff has no closed form. */
	FPCGSplineInteriorPoissonField MakeReferenceField(TConstArrayView<FVector> Border)
	{
		FPCGSplineInteriorPoissonField::FParams Params;
		Params.MinNumCells = 1 << 17;

		FPCGSplineInteriorPoissonField Field;
		Field.Initialize(Border, Params);
		return Field;
	}

	TArray<FSample> MakeReferenceSamples(TConstArrayView<FVector> Border, int32 NumSamples)
	{
		const FPCGSplineInteriorPoissonField ReferenceField = MakeReferenceField(Border);

		TArray<FSample> Samples;
		Samples.Reserve(NumSamples);

		for (const FVector2D& Location : MakeInteriorLocations(Border, NumSamples))
		{
			FSample& Sample = Samples.AddDefaulted_GetRef();
			Sample.Location = Location;
			ReferenceField.FindFalloff(Location, Sample.Falloff);
		}

		return Samples;
	}

	/** Sample spacing which gives about NumPoints samples inside of a border which does not cross itself. */
	double GetSampleSpacing(TConstArrayView<FVector> Border, int32 NumPoints)
	{
		const FVector2D Origin(Border[0]);

		double TwiceArea = 0.0;
		for (int32 PointIndex = 0, PreviousIndex = Border.Num() - 1; PointIndex < Border.Num(); PreviousIndex = PointIndex++)
		{
			TwiceArea += FVector2D::CrossProduct(FVector2D(Border[PreviousIndex]) - Origin, FVector2D(Border[PointIndex]) - Origin);
		}

		return FMath::Sqrt(0.5 * FMath::Abs(TwiceArea) / NumPoints);
	}

	UPCGSplineData* MakeSplineData(TConstArrayView<FVector> Points)
	{
		TArray<FSplinePoint> SplinePoints;
		SplinePoints.Reserve(Points.Num());
		for (int32 PointIndex = 0; PointIndex < Points.Num(); ++PointIndex)
		{
			SplinePoints.Emplace_GetRef(PointIndex, Points[PointIndex]).Type = ESplinePointType::Linear;
		}

		UPCGSplineData* SplineData = NewObject<UPCGSplineData>(GetTransientPackage(), NAME_None, RF_Transient);
		SplineData->Initialize(SplinePoints, /*bInClosedLoop=*/true, FTransform::Identity);
		return SplineData;
	}
}

class FPCGSplineInteriorPoissonFieldTest : public FPCGTestBaseClass
{
	using FPCGTestBaseClass::FPCGTestBaseClass;

protected:
	using FSample = PCGSplineInteriorPoissonFieldTests::FSample;
	using FErrorLimits = PCGSplineInteriorPoissonFieldTests::FErrorLimits;

	/** Tests that the falloff of the field is within the limits of the one expected at each sample. */
	bool TestFalloff(const FString& What, const FPCGSplineInteriorPoissonField& Field, TConstArrayView<FSample> Samples, const FErrorLimits& Limits)
	{
		double MeanError = 0.0;
		double MaxError = 0.0;
		bool bFound = true;
		bool bInRange = true;

		for (const FSample& Sample : Samples)
		{
			double Falloff = 1.0;
			bFound &= Field.FindFalloff(Sample.Location, Falloff);
			bInRange &= Falloff >= 0.0 && Falloff <= 1.0;

			const double Error = FMath::Abs(Falloff - Sample.Falloff);
			MaxError = FMath::Max(MaxError, Error);
			MeanError += Error / Samples.Num();
		}

		bool bSuccess = TestTrue(FString::Printf(TEXT("%s: the falloff is found at every sample"), *What), bFound);
		bSuccess &= TestTrue(FString::Printf(TEXT("%s: the falloff is between 0 and 1"), *What), bInRange);
		bSuccess &= TestTrue(FString::Printf(TEXT("%s: the mean error of the falloff, %.5f, is at most %.5f"), *What, MeanError, Limits.Mean), MeanError <= Limits.Mean);
		bSuccess &= TestTrue(FString::Printf(TEXT("%s: the largest error of the falloff, %.5f, is at most %.5f"), *What, MaxError, Limits.Max), MaxError <= Limits.Max);
		return bSuccess;
	}

	/** Runs the interior spline sampler with the falloff as density, and returns the location and the density of each point. */
	bool RunInteriorSampler(const UPCGSplineData* SplineData, const FPCGSplineSamplerParams& Params, int32 NumTasks, TArray<FVector2D>& OutLocations, TArray<float>& OutDensities)
	{
		UPCGSplineSamplerSettings* Settings = NewObject<UPCGSplineSamplerSettings>(GetTransientPackage(), NAME_None, RF_Transient);
		Settings->SamplerParams = Params;
		Settings->SamplerParams.Dimension = EPCGSplineSamplingDimension::OnInterior;
		Settings->SamplerParams.bUnbounded = true;

		FRichCurve* FalloffCurve = Settings->SamplerParams.InteriorDensityFalloffCurve.GetRichCurve();
		FalloffCurve->Reset();
		FalloffCurve->AddKey(0.0f, 0.0f);
		FalloffCurve->AddKey(1.0f, 1.0f);

		PCGTestsCommon::FTestData TestData;
		TestData.Reset(Settings);

		FPCGTaggedData& Input = TestData.InputData.TaggedData.Emplace_GetRef();
		Input.Pin = PCGSplineSamplerConstants::SplineLabel;
		Input.Data = SplineData;

		FPCGElementPtr TestElement = TestData.Settings->GetElement();
		TUniquePtr<FPCGContext> Context = TestData.InitializeTestContext();
		Context->AsyncState.NumAvailableTasks = NumTasks;

		while (!TestElement->Execute(Context.Get())) {}

		UTEST_EQUAL("The sampler has one output", Context->OutputData.TaggedData.Num(), 1);

		const UPCGBasePointData* PointData = Cast<const UPCGBasePointData>(Context->OutputData.TaggedData[0].Data);
		UTEST_NOT_NULL("The output of the sampler is point data", PointData);

		const TConstPCGValueRange<FTransform> TransformRange = PointData->GetConstTransformValueRange();
		const TConstPCGValueRange<float> DensityRange = PointData->GetConstDensityValueRange();

		const int32 NumPoints = PointData->GetNumPoints();
		OutLocations.SetNumUninitialized(NumPoints);
		OutDensities.SetNumUninitialized(NumPoints);
		for (int32 PointIndex = 0; PointIndex < NumPoints; ++PointIndex)
		{
			OutLocations[PointIndex] = FVector2D(TransformRange[PointIndex].GetLocation());
			OutDensities[PointIndex] = DensityRange[PointIndex];
		}

		return true;
	}
};

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSplineInteriorPoissonFieldTest_Disc, FPCGSplineInteriorPoissonFieldTest, "Plugins.PCG.SplineInteriorPoissonField.Disc", PCGTestsCommon::TestFlags)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSplineInteriorPoissonFieldTest_Strip, FPCGSplineInteriorPoissonFieldTest, "Plugins.PCG.SplineInteriorPoissonField.Strip", PCGTestsCommon::TestFlags)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSplineInteriorPoissonFieldTest_RoomWithCorridors, FPCGSplineInteriorPoissonFieldTest, "Plugins.PCG.SplineInteriorPoissonField.RoomWithCorridors", PCGTestsCommon::TestFlags)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSplineInteriorPoissonFieldTest_Headland, FPCGSplineInteriorPoissonFieldTest, "Plugins.PCG.SplineInteriorPoissonField.Headland", PCGTestsCommon::TestFlags)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSplineInteriorPoissonFieldTest_OtherShapes, FPCGSplineInteriorPoissonFieldTest, "Plugins.PCG.SplineInteriorPoissonField.OtherShapes", PCGTestsCommon::TestFlags)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSplineInteriorPoissonFieldTest_OutsideQueries, FPCGSplineInteriorPoissonFieldTest, "Plugins.PCG.SplineInteriorPoissonField.OutsideQueries", PCGTestsCommon::TestFlags)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSplineInteriorPoissonFieldTest_DegenerateBorders, FPCGSplineInteriorPoissonFieldTest, "Plugins.PCG.SplineInteriorPoissonField.DegenerateBorders", PCGTestsCommon::TestFlags)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSplineInteriorPoissonFieldTest_Sampler, FPCGSplineInteriorPoissonFieldTest, "Plugins.PCG.SplineInteriorPoissonField.Sampler", PCGTestsCommon::TestFlags)

bool FPCGSplineInteriorPoissonFieldTest_Disc::RunTest(const FString& Parameters)
{
	using namespace PCGSplineInteriorPoissonFieldTests;

	const FErrorLimits Limits = { 0.005, 0.04 };

	// The falloff does not depend on how large the disc is or on where it is.
	struct FDisc
	{
		const TCHAR* Name = nullptr;
		FVector2D Center = FVector2D::ZeroVector;
		double Radius = 0.0;
	};

	const FDisc Discs[] =
	{
		{ TEXT("Disc"), ShapeOrigin, 1000.0 },
		{ TEXT("Small disc"), ShapeOrigin, 1.0 },
		{ TEXT("Large disc"), ShapeOrigin, 1.0e6 },
		{ TEXT("Disc far from the origin"), ShapeOrigin + FVector2D(1.0e6, -2.0e6), 1000.0 }
	};

	for (const FDisc& Disc : Discs)
	{
		FPCGSplineInteriorPoissonField Field;
		Field.Initialize(MakeDisc(Disc.Center, Disc.Radius), {});

		TestFalloff(Disc.Name, Field, MakeDiscSamples(Disc.Center, Disc.Radius), Limits);
	}

	return true;
}

bool FPCGSplineInteriorPoissonFieldTest_Strip::RunTest(const FString& Parameters)
{
	using namespace PCGSplineInteriorPoissonFieldTests;

	constexpr double Length = 6000.0;

	const FErrorLimits Limits = { 0.01, 0.08 };

	for (double Aspect : { 25.0, 200.0 })
	{
		const double HalfWidth = 0.5 * Length / Aspect;

		{
			const FTurnedFrame Frame(30.0);
			const TArray<FVector> Border = MakeStrip(Frame, Length, HalfWidth);
			const TArray<FSample> Samples = MakeStripSamples(Frame, Length, HalfWidth);

			FPCGSplineInteriorPoissonField Field;
			Field.Initialize(Border, {});
			TestFalloff(FString::Printf(TEXT("Strip %.0f times longer than wide"), Aspect), Field, Samples, Limits);

			TArray<FVector> ReversedBorder = Border;
			Algo::Reverse(ReversedBorder);
			Field.Initialize(ReversedBorder, {});
			TestFalloff(FString::Printf(TEXT("Strip %.0f times longer than wide, in the other direction"), Aspect), Field, Samples, Limits);

			// Samples further apart than the strip is wide leave it the cells every interior gets across its average width.
			FPCGSplineInteriorPoissonField::FParams Params;
			Params.SampleSpacing = 4.0 * HalfWidth;
			Field.Initialize(Border, Params);
			TestFalloff(FString::Printf(TEXT("Strip %.0f times longer than wide, with samples far apart"), Aspect), Field, Samples, Limits);
		}

		{
			const FTurnedFrame Frame(30.0, ShapeOrigin + FVector2D(1.0e6, -2.0e6));

			FPCGSplineInteriorPoissonField Field;
			Field.Initialize(MakeStrip(Frame, Length, HalfWidth), {});
			TestFalloff(FString::Printf(TEXT("Strip %.0f times longer than wide, far from the origin"), Aspect), Field, MakeStripSamples(Frame, Length, HalfWidth), Limits);
		}
	}

	// A strip which covers so little of its bounds that its thin parts are looked up through blocks of cells of the first level.
	{
		constexpr double HalfWidth = 0.5 * Length / 2000.0;
		const FTurnedFrame Frame(30.0);

		FPCGSplineInteriorPoissonField Field;
		Field.Initialize(MakeStrip(Frame, Length, HalfWidth), {});
		TestFalloff(TEXT("Strip 2000 times longer than wide"), Field, MakeStripSamples(Frame, Length, HalfWidth), Limits);
	}

	return true;
}

bool FPCGSplineInteriorPoissonFieldTest_RoomWithCorridors::RunTest(const FString& Parameters)
{
	using namespace PCGSplineInteriorPoissonFieldTests;

	// Room of 1000 by 1000 with three corridors 1500 long, far thinner than the cells the room is solved on.
	constexpr double RoomEnd = 500.0;
	constexpr double CorridorEnd = 2000.0;

	struct FCorridor
	{
		double Center = 0.0;
		double Width = 0.0;
		TArray<FSample> Samples;
	};

	FCorridor Corridors[] = { { -300.0, 20.0 }, { 0.0, 40.0 }, { 300.0, 80.0 } };
	const FTurnedFrame Frame(30.0);

	TArray<FVector> Border;
	Border.Emplace(Frame.GetLocation(-RoomEnd, -RoomEnd), 0.0);
	Border.Emplace(Frame.GetLocation(RoomEnd, -RoomEnd), 0.0);
	for (const FCorridor& Corridor : Corridors)
	{
		Border.Emplace(Frame.GetLocation(RoomEnd, Corridor.Center - 0.5 * Corridor.Width), 0.0);
		Border.Emplace(Frame.GetLocation(CorridorEnd, Corridor.Center - 0.5 * Corridor.Width), 0.0);
		Border.Emplace(Frame.GetLocation(CorridorEnd, Corridor.Center + 0.5 * Corridor.Width), 0.0);
		Border.Emplace(Frame.GetLocation(RoomEnd, Corridor.Center + 0.5 * Corridor.Width), 0.0);
	}
	Border.Emplace(Frame.GetLocation(RoomEnd, RoomEnd), 0.0);
	Border.Emplace(Frame.GetLocation(-RoomEnd, RoomEnd), 0.0);

	// Away from its ends a corridor has the falloff of a strip.
	for (FCorridor& Corridor : Corridors)
	{
		FRandomStream RandomStream(4321);
		for (int32 SampleIndex = 0; SampleIndex < 2000; ++SampleIndex)
		{
			const double Offset = RandomStream.FRandRange(-0.98, 0.98) * 0.5 * Corridor.Width;
			const double AlongOffset = RoomEnd + RandomStream.FRandRange(0.3, 0.7) * (CorridorEnd - RoomEnd);

			FSample& Sample = Corridor.Samples.AddDefaulted_GetRef();
			Sample.Location = Frame.GetLocation(AlongOffset, Corridor.Center + Offset);
			Sample.Falloff = GetStripFalloff(Offset, 0.5 * Corridor.Width);
		}
	}

	const FErrorLimits Limits = { 0.0125, 0.09 };

	// Without a distance between the samples, every corridor is solved on cells small enough for it.
	{
		FPCGSplineInteriorPoissonField Field;
		Field.Initialize(Border, {});

		for (const FCorridor& Corridor : Corridors)
		{
			TestFalloff(FString::Printf(TEXT("Corridor %.0f wide"), Corridor.Width), Field, Corridor.Samples, Limits);
		}
	}

	// With samples 11 apart, the cells stop getting smaller before they are small enough for the thinnest corridor, which fewer than two samples fit across.
	{
		FPCGSplineInteriorPoissonField::FParams Params;
		Params.SampleSpacing = GetSampleSpacing(Border, 10000);

		FPCGSplineInteriorPoissonField Field;
		Field.Initialize(Border, Params);

		for (const FCorridor& Corridor : Corridors)
		{
			const bool bFewSamplesAcross = Corridor.Width < 3.0 * Params.SampleSpacing;
			const FErrorLimits FewSamplesLimits = { 0.07, 0.3 };

			TestFalloff(FString::Printf(TEXT("Corridor %.0f wide, with samples %.1f apart"), Corridor.Width, Params.SampleSpacing), Field, Corridor.Samples, bFewSamplesAcross ? FewSamplesLimits : Limits);
		}
	}

	return true;
}

bool FPCGSplineInteriorPoissonFieldTest_Headland::RunTest(const FString& Parameters)
{
	using namespace PCGSplineInteriorPoissonFieldTests;

	// Room of 1000 by 1000 with a headland 100 long and 40 wide: thinner than the cells the room is solved on, and short enough to stay close to the nodes deep inside of the room.
	constexpr double RoomEnd = 500.0;
	constexpr double Length = 100.0;
	constexpr double Width = 40.0;

	const FErrorLimits Limits = { 0.0125, 0.15 };

	// Locations of a grid inside of the room, around where the headland starts. The part of the room next to the headland is read from finer cells than the rest of it.
	constexpr double GridSpacing = 4.0;
	constexpr int32 NumAlong = 93;
	constexpr int32 NumAcross = 151;
	constexpr double MaxStep = 0.006;

	const FTurnedFrame Frame(30.0);

	// The headland moves along the side of the room by more than a cell, to go through the places it can have between the nodes of the grid.
	for (int32 CenterIndex = 0; CenterIndex < 10; ++CenterIndex)
	{
		const double Center = -150.0 + 7.0 * CenterIndex;

		TArray<FVector> Border;
		Border.Emplace(Frame.GetLocation(-RoomEnd, -RoomEnd), 0.0);
		Border.Emplace(Frame.GetLocation(RoomEnd, -RoomEnd), 0.0);
		Border.Emplace(Frame.GetLocation(RoomEnd, Center - 0.5 * Width), 0.0);
		Border.Emplace(Frame.GetLocation(RoomEnd + Length, Center - 0.5 * Width), 0.0);
		Border.Emplace(Frame.GetLocation(RoomEnd + Length, Center + 0.5 * Width), 0.0);
		Border.Emplace(Frame.GetLocation(RoomEnd, Center + 0.5 * Width), 0.0);
		Border.Emplace(Frame.GetLocation(RoomEnd, RoomEnd), 0.0);
		Border.Emplace(Frame.GetLocation(-RoomEnd, RoomEnd), 0.0);

		const FPCGSplineInteriorPoissonField ReferenceField = MakeReferenceField(Border);

		TArray<FSample> Samples;
		FRandomStream RandomStream(1234);
		for (int32 SampleIndex = 0; SampleIndex < 2000; ++SampleIndex)
		{
			FSample& Sample = Samples.AddDefaulted_GetRef();
			Sample.Location = Frame.GetLocation(RoomEnd + RandomStream.FRandRange(0.05, 0.95) * Length, Center + RandomStream.FRandRange(-0.48, 0.48) * Width);
			ReferenceField.FindFalloff(Sample.Location, Sample.Falloff);
		}

		FPCGSplineInteriorPoissonField Field;
		Field.Initialize(Border, {});
		TestFalloff(FString::Printf(TEXT("Headland at %.0f along the side of the room"), Center), Field, Samples, Limits);

		// The falloff does not step where the finer cells start: between two locations next to each other, its error changes by little.
		TArray<double> Errors;
		Errors.SetNumUninitialized(NumAlong * NumAcross);
		for (int32 AlongIndex = 0; AlongIndex < NumAlong; ++AlongIndex)
		{
			for (int32 AcrossIndex = 0; AcrossIndex < NumAcross; ++AcrossIndex)
			{
				const FVector2D Location = Frame.GetLocation(100.0 + GridSpacing * AlongIndex, FMath::Clamp(Center - 300.0 + GridSpacing * AcrossIndex, -470.0, 470.0));

				double Falloff = 1.0;
				double ReferenceFalloff = 1.0;
				Field.FindFalloff(Location, Falloff);
				ReferenceField.FindFalloff(Location, ReferenceFalloff);
				Errors[AlongIndex * NumAcross + AcrossIndex] = Falloff - ReferenceFalloff;
			}
		}

		double LargestStep = 0.0;
		for (int32 AlongIndex = 0; AlongIndex < NumAlong; ++AlongIndex)
		{
			for (int32 AcrossIndex = 0; AcrossIndex < NumAcross; ++AcrossIndex)
			{
				const double Error = Errors[AlongIndex * NumAcross + AcrossIndex];
				if (AlongIndex + 1 < NumAlong)
				{
					LargestStep = FMath::Max(LargestStep, FMath::Abs(Errors[(AlongIndex + 1) * NumAcross + AcrossIndex] - Error));
				}

				if (AcrossIndex + 1 < NumAcross)
				{
					LargestStep = FMath::Max(LargestStep, FMath::Abs(Errors[AlongIndex * NumAcross + AcrossIndex + 1] - Error));
				}
			}
		}

		TestTrue(FString::Printf(TEXT("Headland at %.0f along the side of the room: the largest step of the error of the falloff between two locations %.0f apart, %.5f, is at most %.5f"), Center, GridSpacing, LargestStep, MaxStep), LargestStep <= MaxStep);
	}

	return true;
}

bool FPCGSplineInteriorPoissonFieldTest_OtherShapes::RunTest(const FString& Parameters)
{
	using namespace PCGSplineInteriorPoissonFieldTests;

	struct FShape
	{
		const TCHAR* Name = nullptr;
		TArray<FVector> Border;
		int32 NumSamplesInside = 0;
		FErrorLimits Limits;
	};

	const FVector2D UShape[] = { {0.0, 0.0}, {5000.0, 0.0}, {5000.0, 5000.0}, {4000.0, 5000.0}, {4000.0, 1000.0}, {1000.0, 1000.0}, {1000.0, 5000.0}, {0.0, 5000.0} };
	const FVector2D SharpTriangle[] = { {-300.0, -80.0}, {300.0, 0.0}, {-300.0, 80.0} };
	const FVector2D Pentagon[] = { {-250.0, 200.0}, {210.0, 190.0}, {265.0, -240.0}, {0.0, -300.0}, {-300.0, -215.0} };
	const FVector2D RoomAndCorridor[] = { {-450.0, -200.0}, {-50.0, -201.0}, {-49.0, -30.0}, {450.0, -31.0}, {451.0, 30.0}, {-50.0, 31.0}, {-51.0, 200.0}, {-451.0, 201.0} };

	// Border which crosses itself, with a lobe larger than the other: its signed area is less than half of the area inside of it.
	const FVector2D BowTie[] = { {-600.0, -300.0}, {400.0, 200.0}, {400.0, -200.0}, {-600.0, 300.0} };

	// Disc whose border goes in and out at every point: ten times the perimeter of the disc for about the same interior.
	TArray<FVector2D> JaggedDisc;
	for (int32 PointIndex = 0; PointIndex < 1024; ++PointIndex)
	{
		const double Angle = UE_DOUBLE_TWO_PI * PointIndex / 1024;
		JaggedDisc.Add((PointIndex % 2 == 0 ? 1030.0 : 970.0) * FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)));
	}

	// The falloff of the jagged disc goes from 0 to 1 within every tooth of its border, where no error is small.
	const FShape Shapes[] =
	{
		{ TEXT("U shape"), MakeBorder(UShape), 0, { 0.015, 0.2 } },
		{ TEXT("Sharp triangle"), MakeBorder(SharpTriangle, 4.0), 0, { 0.01, 0.15 } },
		{ TEXT("Pentagon"), MakeBorder(Pentagon, 4.0), 0, { 0.01, 0.15 } },
		{ TEXT("Room and corridor"), MakeBorder(RoomAndCorridor, 4.0), 0, { 0.01, 0.15 } },
		{ TEXT("Bow tie"), MakeBorder(BowTie, 2.0), 0, { 0.01, 0.3 } },
		{ TEXT("Jagged disc"), MakeBorder(JaggedDisc), 10000, { 0.03, 1.0 } }
	};

	for (const FShape& Shape : Shapes)
	{
		FPCGSplineInteriorPoissonField::FParams Params;
		Params.SampleSpacing = (Shape.NumSamplesInside > 0) ? GetSampleSpacing(Shape.Border, Shape.NumSamplesInside) : 0.0;

		FPCGSplineInteriorPoissonField Field;
		Field.Initialize(Shape.Border, Params);

		TestFalloff(Shape.Name, Field, MakeReferenceSamples(Shape.Border, 5000), Shape.Limits);
	}

	return true;
}

bool FPCGSplineInteriorPoissonFieldTest_OutsideQueries::RunTest(const FString& Parameters)
{
	using namespace PCGSplineInteriorPoissonFieldTests;

	const FVector2D UShape[] = { {0.0, 0.0}, {5000.0, 0.0}, {5000.0, 5000.0}, {4000.0, 5000.0}, {4000.0, 1000.0}, {1000.0, 1000.0}, {1000.0, 5000.0}, {0.0, 5000.0} };
	const TArray<FVector> Border = MakeBorder(UShape);

	FPCGSplineInteriorPoissonField Field;

	double Falloff = -1.0;
	UTEST_FALSE("No falloff is found in a field which is not initialized", Field.FindFalloff(ShapeOrigin + FVector2D(500.0, 500.0), Falloff));

	Field.Initialize(Border, {});

	// Between the arms of the U, inside of its bounds, then outside of its bounds on every side.
	const FVector2D OutsideOffsets[] = { {2500.0, 3000.0}, {-500.0, 2500.0}, {5500.0, 2500.0}, {2500.0, -500.0}, {2500.0, 5500.0}, {-1.0e6, 2500.0}, {2500.0, 1.0e9} };

	// Outside of the border, in the grid cells the border goes through.
	const FVector2D BorderOffsets[] = { {2500.0, 1010.0}, {-10.0, 2500.0}, {5010.0, 2500.0}, {2500.0, -10.0} };

	for (const FVector2D& OutsideOffset : OutsideOffsets)
	{
		Falloff = -1.0;
		UTEST_TRUE("A falloff is found outside of the border", Field.FindFalloff(ShapeOrigin + OutsideOffset, Falloff));
		UTEST_EQUAL("The falloff is 1 outside of the border", Falloff, 1.0);
	}

	for (const FVector2D& BorderOffset : BorderOffsets)
	{
		Falloff = -1.0;
		UTEST_TRUE("A falloff is found just outside of the border", Field.FindFalloff(ShapeOrigin + BorderOffset, Falloff));
		UTEST_TRUE("The falloff is close to 1 just outside of the border", Falloff > 0.9 && Falloff <= 1.0);
	}

	// The middle of the base of the U is the middle of a part 1000 wide, away from where it meets the arms.
	Falloff = -1.0;
	UTEST_TRUE("A falloff is found inside of the border", Field.FindFalloff(ShapeOrigin + FVector2D(2500.0, 500.0), Falloff));
	UTEST_TRUE("The falloff is low through the middle of a part of the interior", Falloff >= 0.0 && Falloff < 0.1);

	Falloff = -1.0;
	UTEST_TRUE("A falloff is found next to the border", Field.FindFalloff(ShapeOrigin + FVector2D(2500.0, 5.0), Falloff));
	UTEST_TRUE("The falloff is high next to the border", Falloff > 0.9 && Falloff <= 1.0);

	return true;
}

bool FPCGSplineInteriorPoissonFieldTest_DegenerateBorders::RunTest(const FString& Parameters)
{
	using namespace PCGSplineInteriorPoissonFieldTests;

	struct FBorder
	{
		const TCHAR* Name = nullptr;
		TArray<FVector2D> Corners;
	};

	const FBorder Borders[] =
	{
		{ TEXT("No point"), {} },
		{ TEXT("One point"), { {100.0, 200.0} } },
		{ TEXT("Two points"), { {100.0, 200.0}, {500.0, 300.0} } },
		{ TEXT("One point given three times"), { {100.0, 200.0}, {100.0, 200.0}, {100.0, 200.0} } },
		{ TEXT("Points on a line"), { {0.0, 0.0}, {100.0, 50.0}, {200.0, 100.0}, {300.0, 150.0} } },
		{ TEXT("Line there and back"), { {0.0, 0.0}, {1000.0, 0.0}, {2000.0, 0.0}, {1000.0, 0.0} } }
	};

	for (const FBorder& Border : Borders)
	{
		FPCGSplineInteriorPoissonField Field;
		Field.Initialize(MakeBorder(Border.Corners), {});

		double Falloff = -1.0;
		UTEST_FALSE(FString::Printf(TEXT("%s: no falloff is found"), Border.Name), Field.FindFalloff(ShapeOrigin + FVector2D(100.0, 200.0), Falloff));
	}

	// Consecutive points at the same location do not change the shape.
	{
		const FVector2D Center = ShapeOrigin;
		constexpr double Radius = 1000.0;

		TArray<FVector> Border;
		for (const FVector& Point : MakeDisc(Center, Radius))
		{
			Border.Add(Point);
			Border.Add(Point);
		}

		FPCGSplineInteriorPoissonField Field;
		Field.Initialize(Border, {});

		const FErrorLimits Limits = { 0.005, 0.04 };
		TestFalloff(TEXT("Disc with every point given twice"), Field, MakeDiscSamples(Center, Radius), Limits);
	}

	return true;
}

bool FPCGSplineInteriorPoissonFieldTest_Sampler::RunTest(const FString& Parameters)
{
	using namespace PCGSplineInteriorPoissonFieldTests;

	const FVector2D UShape[] = { {0.0, 0.0}, {5000.0, 0.0}, {5000.0, 5000.0}, {4000.0, 5000.0}, {4000.0, 1000.0}, {1000.0, 1000.0}, {1000.0, 5000.0}, {0.0, 5000.0} };
	const TArray<FVector> Border = MakeBorder(UShape);
	const UPCGSplineData* SplineData = MakeSplineData(Border);

	{
		const UPCGSplineSamplerSettings* NewSettings = NewObject<UPCGSplineSamplerSettings>(GetTransientPackage(), NAME_None, RF_Transient);
		UTEST_EQUAL("A new spline sampler uses the Poisson falloff", NewSettings->SamplerParams.InteriorDensityFalloffMethod, EPCGSplineInteriorDensityFalloffMethod::Poisson);
		UTEST_EQUAL("A spline sampler saved without a falloff method keeps the legacy one", FPCGSplineSamplerParams().InteriorDensityFalloffMethod, EPCGSplineInteriorDensityFalloffMethod::ControlPointVoronoi);
	}

	const FPCGSplineInteriorPoissonField ReferenceField = MakeReferenceField(Border);

	FPCGSplineSamplerParams Params;
	Params.InteriorSampleSpacing = 100.0f;
	Params.InteriorBorderSampleSpacing = 100.0f;
	Params.InteriorDensityFalloffMethod = EPCGSplineInteriorDensityFalloffMethod::Poisson;

	TArray<FVector2D> SingleTaskLocations;
	TArray<float> SingleTaskDensities;

	for (int32 NumTasks : { 1, 8 })
	{
		const FString What = FString::Printf(TEXT("Sampler with the Poisson falloff and %d tasks"), NumTasks);

		TArray<FVector2D> Locations;
		TArray<float> Densities;
		UTEST_TRUE(FString::Printf(TEXT("%s: the sampler ran"), *What), RunInteriorSampler(SplineData, Params, NumTasks, Locations, Densities));
		UTEST_TRUE(FString::Printf(TEXT("%s: points are sampled"), *What), Locations.Num() > 1000);

		double MeanError = 0.0;
		bool bFoundReferenceFalloffs = true;
		for (int32 PointIndex = 0; PointIndex < Locations.Num(); ++PointIndex)
		{
			double Falloff = 1.0;
			bFoundReferenceFalloffs &= ReferenceField.FindFalloff(Locations[PointIndex], Falloff);
			MeanError += FMath::Abs(static_cast<double>(Densities[PointIndex]) - Falloff) / Locations.Num();
		}

		UTEST_TRUE(FString::Printf(TEXT("%s: the reference field has a falloff at every point"), *What), bFoundReferenceFalloffs);
		UTEST_TRUE(FString::Printf(TEXT("%s: the mean error of the density, %.5f, is at most 0.015"), *What, MeanError), MeanError <= 0.015);

		// The falloff of a location does not depend on which task samples it.
		if (NumTasks == 1)
		{
			SingleTaskLocations = MoveTemp(Locations);
			SingleTaskDensities = MoveTemp(Densities);
		}
		else
		{
			TMap<FIntPoint, float> SingleTaskDensityOfLocation;
			for (int32 PointIndex = 0; PointIndex < SingleTaskLocations.Num(); ++PointIndex)
			{
				SingleTaskDensityOfLocation.Add(FIntPoint(FMath::RoundToInt32(SingleTaskLocations[PointIndex].X), FMath::RoundToInt32(SingleTaskLocations[PointIndex].Y)), SingleTaskDensities[PointIndex]);
			}

			UTEST_EQUAL(FString::Printf(TEXT("%s: as many points as with one task"), *What), Locations.Num(), SingleTaskLocations.Num());

			bool bSameDensities = true;
			TSet<FIntPoint> SampledLocations;
			for (int32 PointIndex = 0; PointIndex < Locations.Num(); ++PointIndex)
			{
				const FIntPoint Location(FMath::RoundToInt32(Locations[PointIndex].X), FMath::RoundToInt32(Locations[PointIndex].Y));
				const float* SingleTaskDensity = SingleTaskDensityOfLocation.Find(Location);
				bSameDensities &= SingleTaskDensity && *SingleTaskDensity == Densities[PointIndex];
				SampledLocations.Add(Location);
			}

			UTEST_TRUE(FString::Printf(TEXT("%s: same density at every location as with one task"), *What), bSameDensities);
			UTEST_EQUAL(FString::Printf(TEXT("%s: every location is sampled once"), *What), SampledLocations.Num(), SingleTaskLocations.Num());
		}
	}

	return true;
}

#endif // WITH_EDITOR
