// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/TattooBuilder/Core/CharacterTattooBuilderUprightFrames.h"

#include "TattooBuilder/CharacterTattooBuilderState.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderSurfaceData.h"
#include "Tools/TattooBuilder/Core/CharacterTattooBuilderAnchors.h"
#include "Tools/TattooBuilder/Core/CharacterTattooBuilderSkinSurface.h"

#define LOCTEXT_NAMESPACE "CharacterTattooBuilderUprightFrames"

namespace UE::CharacterEditTools::Tattoo::UprightFrames::Private
{
	/** stamp_orientation.UprightFrames.POLE_SINE. */
	const double PoleSine = FMath::Sin(FMath::DegreesToRadians(20.0));
	/** MAX_STEP_CM. */
	constexpr double MaxStepCm = 5.0;
	/** RECOVERY_RADIANS_PER_CM. */
	const double RecoveryRadiansPerCm = FMath::DegreesToRadians(45.0);
	/** Normal z above which a turn counts as crossing a pole, and the turn that must come with it (prototype crossed_pole). */
	constexpr double CrossedPoleNormalZ = 0.85;
	const double CrossedPoleAngle = FMath::DegreesToRadians(30.0);

	/** _transport: shortest-arc rotation of InRight from InBefore to InAfter, re-projected onto the InAfter tangent plane. */
	FVector3d Transport(const FVector3d& InRight, const FVector3d& InBefore, const FVector3d& InAfter)
	{
		const FVector3d Axis = InBefore.Cross(InAfter);
		const FVector3d First = Axis.Cross(InRight);
		const FVector3d Second = Axis.Cross(First);
		const FVector3d Moved = InRight + First + Second / (1.0 + InBefore.Dot(InAfter));
		return (Moved - InAfter * Moved.Dot(InAfter)).GetSafeNormal(1e-24);
	}
}

/** The previous anchor of the history and where it was (prototype previous / point / recovering). */
struct FCharacterTattooBuilderUprightFrames::FImpl
{
	bool bHasPrevious = false;
	FCharacterTattooBuilderSurfaceAnchor Previous;
	/** Reference-space point of Previous on its snapshot. */
	FVector3d Point = FVector3d::ZeroVector;
	/** Snapshot revision Previous was made on (connected = same revision, across surfaces). */
	FString SnapshotRevision;
	bool bRecovering = false;
};

FCharacterTattooBuilderUprightFrames::FCharacterTattooBuilderUprightFrames()
	: Impl(MakePimpl<FImpl>())
{
}

FCharacterTattooBuilderUprightFrames::~FCharacterTattooBuilderUprightFrames() = default;

bool FCharacterTattooBuilderUprightFrames::Make(const FCharacterTattooBuilderSkinSnapshot& InSnapshot, FName InSurface, int32 InTriangle, const FVector& InBarycentric,
	bool bInContinue, FCharacterTattooBuilderSurfaceAnchor& OutAnchor, FText& OutError)
{
	using namespace UE::CharacterEditTools::Tattoo::UprightFrames::Private;

	// The seed: Surface.anchor_at + the single-sample upright rule (validates surface, triangle, barycentric and the normal).
	FCharacterTattooBuilderSurfaceAnchor Seed;
	if (!UE::CharacterEditTools::Tattoo::Anchors::MakeFromSurfacePoint(InSnapshot, InSurface, InTriangle, InBarycentric, Seed, OutError))
	{
		return false;
	}
	const int32 SurfaceIndex = InSnapshot.FindSurface(InSurface);
	const FVector3d Point = InSnapshot.Surfaces[SurfaceIndex]->PointAt(InTriangle, FVector3d(InBarycentric));
	const FVector3d Normal(Seed.Normal);
	const FVector3d Horizontal = Normal.Cross(FVector3d::UnitZ());
	const bool bPole = Horizontal.Dot(Horizontal) < PoleSine * PoleSine;

	if (!bInContinue)
	{
		// Single sample: a new history starts at this anchor, as a fresh prototype UprightFrames would.
		Impl->bHasPrevious = true;
		Impl->Previous = Seed;
		Impl->Point = Point;
		Impl->SnapshotRevision = InSnapshot.Revision;
		Impl->bRecovering = bPole;
		OutAnchor = MoveTemp(Seed);
		OutError = FText::GetEmpty();
		return true;
	}

	const FCharacterTattooBuilderSurfaceAnchor& Previous = Impl->Previous;
	const bool bSameSnapshot = Impl->bHasPrevious && Impl->SnapshotRevision == InSnapshot.Revision;
	// An identical query (hover refresh, then the click at the same point) returns the cached frame: no tick drift.
	if (bSameSnapshot && Previous.Surface == InSurface && Previous.Triangle == InTriangle && Previous.Barycentric == InBarycentric
		&& Previous.Normal == Seed.Normal && Previous.SurfaceRevision == Seed.SurfaceRevision)
	{
		OutAnchor = Previous;
		OutError = FText::GetEmpty();
		return true;
	}

	const double Distance = Impl->bHasPrevious ? FVector3d::Distance(Point, Impl->Point) : TNumericLimits<double>::Max();
	const FVector3d PreviousNormal(Previous.Normal);
	// One history across surfaces: connected = same snapshot (seams included), a short step and a similar normal.
	const bool bConnected = bSameSnapshot && Distance <= MaxStepCm && PreviousNormal.Dot(Normal) > 0.5;
	const FVector3d Carried = bConnected ? Transport(FVector3d(Previous.Right), PreviousNormal, Normal) : FVector3d(Seed.Right);

	FVector3d Right;
	bool bRecovering = false;
	if (bPole)
	{
		// Vertical is ambiguous: keep the carried heading (the seed's deterministic heading without a preceding surface).
		Right = Carried;
		bRecovering = true;
	}
	else
	{
		Right = Horizontal.GetSafeNormal(1e-24);
		if (bConnected)
		{
			const double Angle = FMath::Atan2(Carried.Cross(Right).Dot(Normal), Carried.Dot(Right));
			const bool bCrossedPole = FMath::Max(FMath::Abs(PreviousNormal.Z), FMath::Abs(Normal.Z)) > CrossedPoleNormalZ && FMath::Abs(Angle) > CrossedPoleAngle;
			if (Impl->bRecovering || bCrossedPole)
			{
				// Back to upright at a bounded rate per centimetre (not per hover update).
				const double Limit = RecoveryRadiansPerCm * Distance;
				if (FMath::Abs(Angle) > Limit + 1e-10)
				{
					const double Turn = Angle < 0.0 ? -Limit : Limit;
					const FVector3d Side = Normal.Cross(Carried);
					Right = (Carried * FMath::Cos(Turn) + Side * FMath::Sin(Turn)).GetSafeNormal(1e-24);
					bRecovering = true;
				}
			}
		}
	}
	if (Right.IsNearlyZero(1e-12))
	{
		OutError = LOCTEXT("DegenerateRight", "The stamp orientation is degenerate at this point.");
		return false;
	}
	// Handedness -1, as the single-sample rule: up = unit(cross(right, normal)).
	const FVector3d Up = Right.Cross(Normal).GetSafeNormal(1e-24);

	FCharacterTattooBuilderSurfaceAnchor Result = Seed;
	Result.Right = Right;
	Result.Up = Up;
	if (!UE::CharacterEditTools::Tattoo::Anchors::Resolve(InSnapshot, Result, OutError))
	{
		return false;
	}

	Impl->bHasPrevious = true;
	Impl->Previous = Result;
	Impl->Point = Point;
	Impl->SnapshotRevision = InSnapshot.Revision;
	Impl->bRecovering = bRecovering;
	OutAnchor = MoveTemp(Result);
	OutError = FText::GetEmpty();
	return true;
}

void FCharacterTattooBuilderUprightFrames::Reset()
{
	*Impl = FImpl();
}

void FCharacterTattooBuilderUprightFrames::Seed(const FCharacterTattooBuilderSkinSnapshot& InSnapshot, const FCharacterTattooBuilderSurfaceAnchor& InAnchor)
{
	Reset();
	FText Error;
	if (!UE::CharacterEditTools::Tattoo::Anchors::Resolve(InSnapshot, InAnchor, Error))
	{
		return;
	}
	const int32 SurfaceIndex = InSnapshot.FindSurface(InAnchor.Surface);
	FCharacterTattooBuilderSurfaceAnchor Seeded = InAnchor;
	// Native frames are left-handed (up = right x normal); a saved right-handed (prototype v1) frame continues with up flipped.
	const FVector Native = InAnchor.Right.Cross(InAnchor.Normal);
	if (Native.Dot(InAnchor.Up) < 0.0)
	{
		Seeded.Up = -InAnchor.Up;
	}
	Impl->bHasPrevious = true;
	Impl->Previous = MoveTemp(Seeded);
	Impl->Point = InSnapshot.Surfaces[SurfaceIndex]->PointAt(InAnchor.Triangle, FVector3d(InAnchor.Barycentric));
	Impl->SnapshotRevision = InSnapshot.Revision;
	// A saved frame may be anywhere between upright and carried: limit the next turn as after a pole (prototype resume).
	const FVector3d Normal(InAnchor.Normal);
	const FVector3d Horizontal = Normal.Cross(FVector3d::UnitZ());
	const FVector3d Upright = Horizontal.GetSafeNormal(1e-24);
	Impl->bRecovering = Horizontal.Dot(Horizontal) < UE::CharacterEditTools::Tattoo::UprightFrames::Private::PoleSine * UE::CharacterEditTools::Tattoo::UprightFrames::Private::PoleSine
		|| FVector3d(InAnchor.Right).Dot(Upright) < 1.0 - 1e-9;
}

#undef LOCTEXT_NAMESPACE
