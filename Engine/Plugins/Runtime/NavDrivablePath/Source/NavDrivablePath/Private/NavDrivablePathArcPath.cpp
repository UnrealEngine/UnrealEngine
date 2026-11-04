// Copyright Epic Games, Inc. All Rights Reserved.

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

	void FArcPath::Tessellate(const double ChordTolerance, TArray<FVector2D>& OutPoints, TArray<int32>& OutPrimitiveIndexPerPoint) const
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
			int32 NumSteps = 1;
			if (bHasTolerance && Primitive.Type != EArcPathPrimitive::Straight && Primitive.Radius > 0.)
			{
				// A chord of angular step A on a circle of radius R has sagitta R * (1 - cos(A / 2)).
				const double Ratio = FMath::Clamp(1. - ChordTolerance / Primitive.Radius, -1., 1.);
				const double MaxStepAngle = 2. * FMath::Acos(Ratio);
				const double SweepAngle = Primitive.Length / Primitive.Radius;
				NumSteps = MaxStepAngle > 0. ? FMath::Max(1, FMath::CeilToInt32(SweepAngle / MaxStepAngle)) : 1;
			}

			for (int32 Step = 1; Step <= NumSteps; ++Step)
			{
				const FDirectedLocation2D Sample = Advance(State, Primitive, Primitive.Length * Step / NumSteps);
				OutPoints.Add(Sample.Location);
				OutPrimitiveIndexPerPoint.Add(PrimitiveIndex);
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
