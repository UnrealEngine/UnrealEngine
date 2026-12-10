// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavDrivablePathArcPath.h"
#include "Math/UnrealMathUtility.h"
#include "NavDrivablePathModule.h"

namespace UE::NavDrivablePath
{
	namespace
	{
		/** +1 for a turn that increases the heading angle, -1 for the other turn, 0 for a straight. */
		double GetTurnSign(const EArcPathPrimitive Type)
		{
			switch (Type)
			{
			case EArcPathPrimitive::TurnRight:
				return 1.;
			case EArcPathPrimitive::TurnLeft:
				return -1.;
			default:
				return 0.;
			}
		}
	}

	double FArcPath::GetLength() const
	{
		double Length = 0.;
		for (const FPrimitive& Primitive : Primitives)
		{
			Length += Primitive.Length;
		}

		return Length;
	}

	FDirectedLocation2D FArcPath::GetEnd() const
	{
		FDirectedLocation2D State = Start;
		for (const FPrimitive& Primitive : Primitives)
		{
			State = Advance(State, Primitive);
		}

		return State;
	}

	FDirectedLocation2D FArcPath::GetDirectedLocationAtDistance(const double Distance) const
	{
		double Remaining = FMath::Clamp(Distance, 0., GetLength());
		FDirectedLocation2D State = Start;
		for (const FPrimitive& Primitive : Primitives)
		{
			if (Remaining <= Primitive.Length)
			{
				return Advance(State, Primitive, Remaining);
			}

			Remaining -= Primitive.Length;
			State = Advance(State, Primitive);
		}

		return State;
	}

	FDirectedLocation2D FArcPath::Advance(const FDirectedLocation2D& State, const FPrimitive& Primitive, const double Length)
	{
		// A turn without the positive radius the contract requires advances as a straight instead of dividing by it.
		if (Primitive.Type == EArcPathPrimitive::Straight || !(Primitive.Radius > 0.))
		{
			return State.MovedForward(Length);
		}

		const double Sign = GetTurnSign(Primitive.Type);
		const FVector2D Center = GetArcCenter(State, Primitive.Type, Primitive.Radius);
		const double Heading = State.GetHeadingInRadians() + Sign * Length / Primitive.Radius;
		const FVector2D EndDirection(FMath::Cos(Heading), FMath::Sin(Heading));
		return FDirectedLocation2D(Center + Sign * Primitive.Radius * Planar::LeftOf(EndDirection), Heading, EndDirection);
	}

	FVector2D FArcPath::GetArcCenter(const FDirectedLocation2D& State, const EArcPathPrimitive Type, const double Radius)
	{
		// The center lies on the inside of the turn: to the driver's right for a right turn, whose sign is positive, so against the driver's left.
		const double Sign = GetTurnSign(Type);
		return State.Location - Sign * Radius * Planar::LeftOf(State.GetDirection());
	}

	FArcPath::FPrimitiveGeometry::FPrimitiveGeometry(const FDirectedLocation2D& State, const FPrimitive& Primitive)
		// A turn without the positive radius the contract requires is traced as a straight, as Advance drives it, instead of dividing by it.
		: bIsStraight(Primitive.Type == EArcPathPrimitive::Straight || !(Primitive.Radius > 0.))
		, Start(State.Location)
	{
		if (bIsStraight)
		{
			End = State.MovedForward(Primitive.Length);
			Bounds = Planar::GetSegmentBounds(Start, End.Location);
			return;
		}

		const double Sign = GetTurnSign(Primitive.Type);
		Arc.Center = GetArcCenter(State, Primitive.Type, Primitive.Radius);
		Arc.Radius = Primitive.Radius;
		// The start lies at Sign * Radius * LeftOf(State.GetDirection()) from the center, which is the direction at angle
		// State.GetHeadingInRadians() - Sign * pi / 2.
		Arc.StartAngle = Planar::WrapToPi(State.GetHeadingInRadians() - Sign * UE_DOUBLE_HALF_PI);
		Arc.SweepAngle = Sign * Primitive.Length / Primitive.Radius;
		Arc.Start = Start;
		const double EndHeading = State.GetHeadingInRadians() + Arc.SweepAngle;
		const FVector2D EndDirection(FMath::Cos(EndHeading), FMath::Sin(EndHeading));
		Arc.End = Arc.Center + Sign * Primitive.Radius * Planar::LeftOf(EndDirection);
		End = FDirectedLocation2D(Arc.End, EndHeading, EndDirection);
		Bounds = Planar::GetArcBounds(Arc);
	}

	FBox2D FArcPath::GetBounds() const
	{
		FBox2D Bounds(ForceInit);
		FDirectedLocation2D State = Start;
		Bounds += State.Location;
		for (const FPrimitive& Primitive : Primitives)
		{
			const FPrimitiveGeometry Geometry(State, Primitive);
			Bounds += Geometry.Bounds;
			State = Geometry.End;
		}

		return Bounds;
	}

	namespace
	{
		/** Returns the arc length of a chord with the given sagitta on a circle of Radius; a half circle when the sagitta reaches the radius. */
		double ChordLengthForSagitta(const double Sagitta, const double Radius)
		{
			// A chord of angular step A on a circle of radius R has sagitta R * (1 - cos(A / 2)).
			const double Ratio = FMath::Clamp(1. - Sagitta / Radius, -1., 1.);
			return Radius * 2. * FMath::Acos(Ratio);
		}

		/** Splits a stretch at most this many times in a row: a radius so large that the floor's chord rounds to nothing stops here. */
		constexpr int32 MaxSplitDepth = 16;

		/**
		 * Appends the end of the arc stretch from FromLength to ToLength along Primitive, or the ends of its two halves when AcceptsChord
		 * rejects the stretch's chord and the stretch is longer than MinChordLength. OutPoints.Last() is the stretch's start.
		 */
		void AppendChords(const FDirectedLocation2D& State
			, const FArcPath::FPrimitive& Primitive
			, const int32 PrimitiveIndex
			, const double FromLength
			, const double ToLength
			, const double MinChordLength
			, const TFunctionRef<bool(const FVector2D& A, const FVector2D& B)> AcceptsChord
			, const int32 Depth
			, TArray<FVector2D>& OutPoints
			, TArray<int32>& OutPrimitiveIndexPerPoint)
		{
			const FVector2D End = FArcPath::Advance(State, Primitive, ToLength).Location;
			if (Depth < MaxSplitDepth && ToLength - FromLength > MinChordLength && !AcceptsChord(OutPoints.Last(), End))
			{
				const double MidLength = 0.5 * (FromLength + ToLength);
				AppendChords(State, Primitive, PrimitiveIndex, FromLength, MidLength, MinChordLength, AcceptsChord, Depth + 1, OutPoints
					, OutPrimitiveIndexPerPoint);
				AppendChords(State, Primitive, PrimitiveIndex, MidLength, ToLength, MinChordLength, AcceptsChord, Depth + 1, OutPoints
					, OutPrimitiveIndexPerPoint);
				return;
			}

			OutPoints.Add(End);
			OutPrimitiveIndexPerPoint.Add(PrimitiveIndex);
		}
	}

	void FArcPath::Tessellate(const double ChordTolerance, TArray<FVector2D>& OutPoints, TArray<int32>& OutPrimitiveIndexPerPoint) const
	{
		const auto AcceptsEveryChord = [](const FVector2D&, const FVector2D&) { return true; };
		Tessellate(ChordTolerance, FMath::Max(ChordTolerance, UE_DOUBLE_SMALL_NUMBER), AcceptsEveryChord, OutPoints, OutPrimitiveIndexPerPoint);
	}

	void FArcPath::Tessellate(const double ChordTolerance
		, const double MinChordTolerance
		, const TFunctionRef<bool(const FVector2D& A, const FVector2D& B)> AcceptsChord
		, TArray<FVector2D>& OutPoints
		, TArray<int32>& OutPrimitiveIndexPerPoint) const
	{
		const bool bHasTolerance = ChordTolerance > 0.;
		UE_CLOGF(!bHasTolerance, LogNavDrivablePath, Warning
			, "FArcPath::Tessellate needs a positive chord tolerance, got %f; returning the primitive end points", ChordTolerance);
		OutPoints.Reset();
		OutPrimitiveIndexPerPoint.Reset();
		OutPoints.Add(Start.Location);
		OutPrimitiveIndexPerPoint.Add(0);

		FDirectedLocation2D State = Start;
		for (int32 PrimitiveIndex = 0; PrimitiveIndex < Primitives.Num(); ++PrimitiveIndex)
		{
			const FPrimitive& Primitive = Primitives[PrimitiveIndex];
			const bool bIsArc = Primitive.Type != EArcPathPrimitive::Straight && Primitive.Radius > 0.;
			int32 NumSteps = 1;
			if (bHasTolerance && bIsArc)
			{
				const double MaxStepLength = ChordLengthForSagitta(ChordTolerance, Primitive.Radius);
				NumSteps = MaxStepLength > 0. ? FMath::Max(1, FMath::CeilToInt32(Primitive.Length / MaxStepLength)) : 1;
			}

			// A chord the caller rejects splits down to the sagitta floor; a straight never splits, since its chord is the primitive.
			const double MinChordLength = bIsArc ? ChordLengthForSagitta(FMath::Max(MinChordTolerance, UE_DOUBLE_SMALL_NUMBER), Primitive.Radius)
				: Primitive.Length;
			for (int32 Step = 1; Step <= NumSteps; ++Step)
			{
				const double FromLength = Primitive.Length * (Step - 1) / NumSteps;
				const double ToLength = Primitive.Length * Step / NumSteps;
				AppendChords(State, Primitive, PrimitiveIndex, FromLength, ToLength, MinChordLength, AcceptsChord, 0, OutPoints
					, OutPrimitiveIndexPerPoint);
			}

			State = Advance(State, Primitive);
		}
	}

	void FArcPath::Append(const FArcPath& Next)
	{
		if (Primitives.IsEmpty())
		{
			Start = Next.Start;
		}

		for (const FPrimitive& Primitive : Next.Primitives)
		{
			if (Primitive.Length <= 0.)
			{
				continue;
			}

			if (Primitives.Num() > 0)
			{
				FPrimitive& Last = Primitives.Last();
				if (Last.Type == Primitive.Type && FMath::IsNearlyEqual(Last.Radius, Primitive.Radius))
				{
					Last.Length += Primitive.Length;
					continue;
				}
			}

			Primitives.Add(Primitive);
		}
	}
}
