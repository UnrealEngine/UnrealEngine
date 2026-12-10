// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DSP/Vbap.h"

#include "SignalProcessingModule.h"

#include "CompGeom/ConvexHull3.h"
#include "Math/Plane.h"
#include "Math/Rotator.h"
#include "Math/Sphere.h"
#include "Math/Vector4.h"
#include "Sampling/SphericalFibonacci.h"
#include "VectorUtil.h"
#include "Math/Vector2D.h"
#include "Math/Matrix.h"
#include "Math/TransformCalculus2D.h"

// We define speakers assuming the following. 
// (x-y plane, top down, +y is forwards, -y is backwards)
// We rotate -90 degrees, counter clock wise, so that 0 degrees is forward.
// This makes the most sense for listener orientated speaker definitions.
// Front Speaker for example would be -30 (left) and +30 degrees right.
//
// 
//             (y+)                        
//	  FL(-30)   |    FR (+30)            unit lengths, so h = 1.
//              |                          /|
// (-x)  _______________ (+x)       (hyp) / | (opp) = sin(phi)*h 
//              |                  (phi) /__|         
//              |                       (adj)  = cos(phi)*h
//				|
//			  (y-)

// Elevation is 0 degrees if there is no height component, i.e 2D.
// (imagine standing on floor plane (x+y)
//            (+z) (up)  
//				|      (height channels) (30 degree elevation is typical)
//              |
///   --------------------   (x+y)    (most speakers lane on the 0 degree line).
//				|	
//			    |      (there's not normally speakers below z, but they'd be negative if there are).
//              |
//			   (-z) (down)

// To adjust we do the following. This matches UE spherical convention.
//    -90 degrees from Azimuth (Phi), that makes 0 degrees in front.
//	  90 - Elevation (Theta), that puts 0 degrees on x+y plane, so that 0 degrees elevation is no height, or 2d.

namespace Audio
{
	namespace VbapPrivate
	{
		constexpr float PlaneTolerance = 1.e-4f;
		constexpr float FaceAngleToleranceDegrees = 0.8f;
		// About as far off a face's plane as the angle limit lets a merged speaker sit.
		constexpr float FaceMergeDistance = 0.01f;
		constexpr float BehindTolerance = 1.e-6f;
		constexpr int32 CubeCellsPerSide = 8;
		constexpr int32 NumCubeCells = 6 * CubeCellsPerSide * CubeCellsPerSide;
		// Well past InsideTolerance, so a triplet a source only grazes is still listed in its cell.
		constexpr float CellSlack = 0.01f;

		// The cube map cell a direction falls in: the face is its largest component's axis and sign.
		static int32 CubeCellOf(const FVector3f& InDirection)
		{
			const FVector3f Abs = InDirection.GetAbs();
			int32 Face = 0;
			float Major = 0.f;
			float U = 0.f;
			float V = 0.f;
			if (Abs.X >= Abs.Y && Abs.X >= Abs.Z)
			{
				Face = InDirection.X > 0.f ? 0 : 1;
				Major = Abs.X;
				U = InDirection.Y;
				V = InDirection.Z;
			}
			else if (Abs.Y >= Abs.Z)
			{
				Face = InDirection.Y > 0.f ? 2 : 3;
				Major = Abs.Y;
				U = InDirection.X;
				V = InDirection.Z;
			}
			else
			{
				Face = InDirection.Z > 0.f ? 4 : 5;
				Major = Abs.Z;
				U = InDirection.X;
				V = InDirection.Y;
			}

			auto ToCell = [Major](const float InCoordinate)
			{
				return FMath::Clamp(FMath::FloorToInt32((InCoordinate / Major * 0.5f + 0.5f) * CubeCellsPerSide), 0, CubeCellsPerSide - 1);
			};
			return (Face * CubeCellsPerSide + ToCell(V)) * CubeCellsPerSide + ToCell(U);
		}

		// The ball around a unit axis that holds InDirections, which on the unit sphere bounds the cap they span. Two
		// such balls can meet off the sphere where their caps don't, which only lists a few extra triplets in a cell.
		static FSphere3f BoundOnSphere(const FVector3f& InAxis, const TConstArrayView<FVector3f> InDirections, const float InSlack = 0.f)
		{
			float MaxDistanceSquared = 0.f;
			for (const FVector3f& Direction : InDirections)
			{
				MaxDistanceSquared = FMath::Max(MaxDistanceSquared, FVector3f::DistSquared(InAxis, Direction));
			}
			return FSphere3f(InAxis, FMath::Sqrt(MaxDistanceSquared) + InSlack);
		}

		// The direction through a point on a cube face, with U and V in [-1, 1]; the inverse of CubeCellOf.
		static FVector3f CubeFacePoint(const int32 InFace, const float InU, const float InV)
		{
			const float Sign = InFace % 2 == 0 ? 1.f : -1.f;
			switch (InFace / 2)
			{
			case 0:
				return FVector3f(Sign, InU, InV).GetSafeNormal();
			case 1:
				return FVector3f(InU, Sign, InV).GetSafeNormal();
			default:
				return FVector3f(InU, InV, Sign).GetSafeNormal();
			}
		}

		// The bounds of every cube map cell, in CubeCellOf's order. Cells are fixed, so they're built once.
		static const TArray<FSphere3f>& GetCellBounds()
		{
			static const TArray<FSphere3f> CellBounds = []()
			{
				TArray<FSphere3f> Bounds;
				Bounds.Reserve(NumCubeCells);
				constexpr float CellWidth = 2.f / CubeCellsPerSide;
				for (int32 Face = 0; Face < 6; ++Face)
				{
					for (int32 Row = 0; Row < CubeCellsPerSide; ++Row)
					{
						for (int32 Column = 0; Column < CubeCellsPerSide; ++Column)
						{
							const float U = -1.f + Column * CellWidth;
							const float V = -1.f + Row * CellWidth;
							const FVector3f Corners[] = {
								CubeFacePoint(Face, U, V),
								CubeFacePoint(Face, U + CellWidth, V),
								CubeFacePoint(Face, U, V + CellWidth),
								CubeFacePoint(Face, U + CellWidth, V + CellWidth),
							};
							Bounds.Add(BoundOnSphere(CubeFacePoint(Face, U + 0.5f * CellWidth, V + 0.5f * CellWidth), Corners, CellSlack));
						}
					}
				}
				return Bounds;
			}();
			return CellBounds;
		}
		constexpr float DeterminantTolerance = 1.e-6f;
		constexpr float InsideTolerance = -1.e-4f;
		constexpr float MinPowerFraction = 1.e-6f;
		constexpr int32 MaxGapFillers = 16;
		constexpr int32 NumCoverageSamples = 512;

		// Mirror the rear half onto the front when no speaker sits behind the listener.
		static float MirrorAzimuthIfFrontOnly(const float InAzimuthDegrees, const float InMinSpeakerAzimuth, const float InMaxSpeakerAzimuth)
		{
			if (InMinSpeakerAzimuth >= -90.f && InMaxSpeakerAzimuth <= 90.f)
			{
				if (InAzimuthDegrees > 90.f)
				{
					return 180.f - InAzimuthDegrees;
				}
				if (InAzimuthDegrees < -90.f)
				{
					return -180.f - InAzimuthDegrees;
				}
			}
			return InAzimuthDegrees;
		}
	}

	FVector3f IDiscretePanner::SphericalToUnitCartesian(const float InAzimuthDegs, const float InElevationDegs)
	{
		// To adjust we do the following. This matches UE spherical convention.
		//   -90 degrees from Azimuth (Phi), that makes 0 degrees in front.
		//	  90 - Elevation (Theta), that puts 0 degrees on x+y plane, so that 0 degrees elevation is no height, or 2d.
		
		// Convert spherical to unit vector. (rotate 90 degrees, so ahead is straight forward).
		const float AzimuthRads = FMath::DegreesToRadians(InAzimuthDegs - 90.f);
		const float ElevationRads = FMath::DegreesToRadians(90.f - InElevationDegs);
		const FVector3f Dir = FVector2f(ElevationRads,AzimuthRads).SphericalToUnitCartesian();
		return Dir;
	}

	FVBap2D::FVBap2D(const TArray<FSpeaker>& InSpeakers)
	{
		BuildSpans(InSpeakers);
	}
	
	int32 FVBap2D::FindBestSpan(const float InAzimuthDegrees) const
	{
		// Spans are sorted on azimuth. [-180 - 180].
		// So we can binary search for first spans A greater than this azimuth
		auto CompareByAzimuth = [](const FSpan& Value) -> float { return Value.A.AzimuthDegrees; }; 
		int32 Index = Algo::UpperBoundBy(Spans, InAzimuthDegrees, CompareByAzimuth);

		// Always choose previous one. UpperBound can return Num().
		// ... and handle 0 case with wrap.
		Index = (Index - 1 + Spans.Num()) % Spans.Num();
		return Index;
	} 
	
	bool FVBap2D::ComputeGains(const FInputParams& InParams, FOutputParams& OutResults) const
	{
		OutResults.Reset();
		
		// Edge case no spans
		if (Spans.Num() == 0)
		{
			return false;
		}

		// Single speaker? 
		if (Spans.Num() == 1 && Spans[0].A.ChannelID == Spans[0].B.ChannelID)
		{
			// Ignore params, return full gain.
			OutResults.Results.Emplace(Spans[0].A.ChannelID, Spans[0].A.ChannelIndex, 1.f);
			return true;
		}

		// Clamp incoming Azimuth to valid range. (-180 to +180)
		float AzimuthClamped = FMath::Clamp(InParams.AzimuthDegrees, -180.f, 180.f);

		// This MUST happen before span selection: the span we solve against has to be the one
		// that actually contains the mirrored direction, otherwise the active pair and the solved
		// source disagree and the result collapses onto the wrong speakers.
		if (InParams.bAllowAzimuthMirroring)
		{
			AzimuthClamped = VbapPrivate::MirrorAzimuthIfFrontOnly(AzimuthClamped, MinAzimuth, MaxAzimuth);
		}

		// Find span that contains azimuth
		const int32 BestSpan = FindBestSpan(AzimuthClamped);
		if (BestSpan == INDEX_NONE)
		{
			return false;
		}

		check(Spans.IsValidIndex(BestSpan));
		const FSpan& Span = Spans[BestSpan];

		// Vector Based Amplitude Panning in 2D.
		// Source Direction (p) is Linear Combination of the Both Speakers (l1 and l2) and two gains (g1 and g2). p = l1*g1 + l2*g2
		// We know p and we know l1 and l2, so we solve for g1 and g2.
		// L(l1,l2) = Matrix of both Speaker Directions.
		// g(g1,g2) = Resulting Vector of both gains.
		// g = L(-1) * p (Transform vector with inverse of L)

		// Edge cases:
		// If span is > 180 the math will fail.

		const FVector3f SourceDir = SphericalToUnitCartesian(AzimuthClamped, 0.f);
		
		FVector2f P(SourceDir.X, SourceDir.Y);															// P = Source dir 2d.
		P = P.GetSafeNormal();																			// Safely normalize.
		const TMatrix2x2 L(
			Span.DirA.X, Span.DirA.Y, 
			Span.DirB.X, Span.DirB.Y);																	// L = 2x2 Matrix of Speaker Directions A+B.
		const float LDet = L.Determinant();
		if (!ensure(!FMath::IsNearlyZero(LDet)))
		{
			return false;																				// We reject large span, should this shouldn't happen
		}
		const TMatrix2x2 Li = L.Inverse();																// LI = Inverted L.
		
		FVector2f G = Li.TransformVector(P);															// Produce gains.
		G = FVector2f::Clamp(G, FVector2f::ZeroVector,FVector2f::UnitVector);		// Possible to get -0.
		G = G.GetSafeNormal();																			// Normalize. (gives us equal power).
		
		OutResults.Results.Emplace( Span.A.ChannelID, Span.A.ChannelIndex, G.X);
		OutResults.Results.Emplace( Span.B.ChannelID, Span.B.ChannelIndex, G.Y);

		// Stabilize results by always sorting on Channel ID
		OutResults.Results.Sort([](const FPanResult& A, const FPanResult& B)
		{
			return A.ChannelID.FastLess(B.ChannelID);
		});
		
		return true;
	}
	
	void FVBap2D::BuildSpans(const TArray<FSpeaker>& InSpeakers)
	{
		// We need at least one speaker.
		check(InSpeakers.Num() >= 1);
		
		struct FSortedSpeaker
		{
			FSpeaker Speaker;
			FVector2f Dir; 
		};

		// Filter speakers for everything on the ground, no height channels. (i.e. anything off of the 0 elevation line).
		TArray<FSortedSpeaker> SortedSpeakers;
		for (int32 i = 0; i < InSpeakers.Num(); ++i)
		{
			const FSpeaker& Speaker = InSpeakers[i];

			// Filter out any speakers that have a height component.
			if (!FMath::IsNearlyZero(Speaker.ElevationDegrees))
			{
				continue;
			}

			// Convert from polar/spherical into unit cartesian.
			check(Speaker.AzimuthDegrees <= 180.f);
			check(Speaker.AzimuthDegrees >= -180.f);
			FVector2f Dir2D(SphericalToUnitCartesian(Speaker.AzimuthDegrees, 0.f)); Dir2D.Normalize();
			check(FMath::IsNearlyEqual(Dir2D.Length(), 1, KINDA_SMALL_NUMBER));
			check(!SortedSpeakers.ContainsByPredicate([&](const FSortedSpeaker& Value) { return Value.Speaker.ChannelID == Speaker.ChannelID; }));
			check(!SortedSpeakers.ContainsByPredicate([&](const FSortedSpeaker& Value) { return FMath::IsNearlyEqual(Value.Speaker.AzimuthDegrees,Speaker.AzimuthDegrees); }));
			SortedSpeakers.Emplace(Speaker, Dir2D);
			MinAzimuth = FMath::Min(MinAzimuth, Speaker.AzimuthDegrees);
			MaxAzimuth = FMath::Max(MaxAzimuth, Speaker.AzimuthDegrees);
		}
		
		// Sort on Azimuth.
		SortedSpeakers.Sort([](const FSortedSpeaker& A, const FSortedSpeaker& B) -> bool { return A.Speaker.AzimuthDegrees < B.Speaker.AzimuthDegrees; });

		// From spans consecutive pairs around circle.
		Spans.Empty();
		for (int32 i = 0; i < SortedSpeakers.Num(); i++)
		{
			const int32 NextIndex = (i + 1) % SortedSpeakers.Num(); // Wrap around
			const FSortedSpeaker& Speaker = SortedSpeakers[i];
			const FSortedSpeaker& NextSpeaker = SortedSpeakers[NextIndex];

			// Check we don't have any spans bigger than 180.
			const float SpanWidth = FRotator3f::ClampAxis(NextSpeaker.Speaker.AzimuthDegrees - Speaker.Speaker.AzimuthDegrees);
			
			// Only add spans that are less than 180. 
			// In the single speaker special case, that'll be > 180, but allow it anyway.
			if (FMath::Abs(SpanWidth) < 180.f || SortedSpeakers.Num() == 1)
			{
				Spans.Add(
					{
						.A = Speaker.Speaker,
						.B = NextSpeaker.Speaker,
						.DirA = Speaker.Dir,
						.DirB = NextSpeaker.Dir
					});
			}
			else 
			{
				// Don't warn about the wrap span if it's too wide.
				//UE_CLOGF(NextIndex != 0, LogTemp, Warning, "Speaker A=%d,Az=%.2f and Speaker B=%d,Az=%.2f has Width %.2f",
				//	Speaker.Speaker.ChannelID,
				//	Speaker.Speaker.AzimuthDegrees,
				//	NextSpeaker.Speaker.ChannelID,
				//	NextSpeaker.Speaker.AzimuthDegrees,
				//	SpanWidth );
			}
		}
			
	}

	// FVBap3D treats the speakers as points on the unit sphere around the listener. Their convex hull, split into
	// triangles, tiles the sphere: a source direction lands in one triangle, and the 3x3 inverse of its corners
	// gives that triangle's three gains.
	//
	// A face with four or more coplanar speakers (a height ring) is fanned around a virtual centroid C rather than
	// split along a diagonal, so a source over its middle doesn't lean towards one pair. C's power goes to the face
	// evenly.
	//
	//     TFL +-------+ TFR
	//         | \   / |
	//         |   C   |
	//         | /   \ |
	//     TBL +-------+ TBR
	//
	// A ring with nothing below it leaves the listener on the hull's floor, where no triangle can be inverted, so a
	// virtual pole P closes it. Any other hole gets a gap filler the same way. A filler's power stays with its
	// triangle's real corners, and spreads over every speaker around it only as the source nears it.
	//
	//     FL    FR    SR    BR    BL    SL      (the ring, seen from the side)
	//      *-----*-----*-----*-----*-----*
	//          \    \    |    /    /
	//              \  \  |  /  /
	//                  \ | /
	//                    P

	FVBap3D::FVBap3D(const TArray<FSpeaker>& InSpeakers)
	{
		check(InSpeakers.Num() >= 1);

		bool bIsHorizontalOnly = true;
		for (const FSpeaker& Speaker : InSpeakers)
		{
			check(Speaker.AzimuthDegrees >= -180.f && Speaker.AzimuthDegrees <= 180.f);
			check(!Speakers.ContainsByPredicate([&Speaker](const FSpeaker& Value) { return Value.ChannelID == Speaker.ChannelID; }));

			// Two speakers in one direction can't both be hull corners, so one would never sound.
			const FVector3f NewDirection = SphericalToUnitCartesian(Speaker.AzimuthDegrees, Speaker.ElevationDegrees);
			check(!Directions.ContainsByPredicate([&NewDirection](const FVector3f& Direction) { return Direction.Equals(NewDirection, VbapPrivate::PlaneTolerance); }));

			Speakers.Add(Speaker);
			const FVector3f& Direction = Directions.Add_GetRef(NewDirection);

			// Forward is -Y; a speaker to the side or straight up isn't behind.
			bIsFrontOnly &= Direction.Y <= VbapPrivate::BehindTolerance;

			// Same test FVBap2D filters on, so any layout it can pan in full goes to it.
			bIsHorizontalOnly &= FMath::IsNearlyZero(Speaker.ElevationDegrees);
		}
		NumRealSpeakers = Speakers.Num();
		NumHullSpeakers = NumRealSpeakers;

		if (bIsHorizontalOnly)
		{
			Fallback2D.Emplace(InSpeakers);
			return;
		}

		CloseGaps();
	}

	void FVBap3D::AddVirtualSpeaker(const FVector3f& InDirection, const bool bInIsGapFiller)
	{
		// Gap fillers are hull input and sit before the centroids, which BuildTriplets adds again each time.
		if (bInIsGapFiller)
		{
			Speakers.SetNum(NumHullSpeakers);
			Directions.SetNum(NumHullSpeakers);
			VirtualSpeakers.SetNum(NumHullSpeakers - NumRealSpeakers);
		}

		Speakers.AddDefaulted();
		Directions.Add(InDirection);
		VirtualSpeakers.AddDefaulted_GetRef().bIsGapFiller = bInIsGapFiller;
		if (bInIsGapFiller)
		{
			++NumHullSpeakers;
		}
	}

	void FVBap3D::CloseGaps()
	{
		BuildTriplets();

		// A source moving through a hole would jump between whichever triangles it is least outside of. A filler on a
		// hole always covers at least that direction, so this converges; the cap only guards against a bug.
		const FVector3f Down = SphericalToUnitCartesian(0.f, -90.f);
		const FVector3f Up = SphericalToUnitCartesian(0.f, 90.f);
		FVector3f AwayFromSpeakers = FVector3f::ZeroVector;
		for (int32 Index = 0; Index < NumRealSpeakers; ++Index)
		{
			AwayFromSpeakers -= Directions[Index];
		}
		AwayFromSpeakers = AwayFromSpeakers.GetSafeNormal();

		auto IsOpen = [this](const FVector3f& Candidate)
		{
			const bool bIsTaken = Directions.ContainsByPredicate([&Candidate](const FVector3f& Direction)
			{
				return FVector3f::DotProduct(Direction, Candidate) > 1.f - VbapPrivate::PlaneTolerance;
			});
			return !Candidate.IsZero() && !bIsTaken && !IsInsideAnyTriplet(Candidate);
		};

		// Evenly spread directions to find the holes a layout leaves.
		const UE::Geometry::TSphericalFibonacci<float> Samples(VbapPrivate::NumCoverageSamples);
		for (int32 NumFillers = 0; ; ++NumFillers)
		{
			// The poles and the point opposite the speakers go first: they keep a symmetric layout's fillers symmetric.
			FVector3f Filler = FVector3f::ZeroVector;
			for (const FVector3f& Candidate : { Down, Up, AwayFromSpeakers })
			{
				if (IsOpen(Candidate))
				{
					Filler = Candidate;
					break;
				}
			}

			if (Filler.IsZero())
			{
				float BestNearestSpeaker = TNumericLimits<float>::Max();
				for (int32 SampleIndex = 0; SampleIndex < Samples.Num(); ++SampleIndex)
				{
					const FVector3f Sample = Samples.Point(SampleIndex);
					if (!IsOpen(Sample))
					{
						continue;
					}

					// Middle of the hole: the sample farthest from every speaker.
					float NearestSpeaker = TNumericLimits<float>::Lowest();
					for (const FVector3f& Direction : Directions)
					{
						NearestSpeaker = FMath::Max(NearestSpeaker, FVector3f::DotProduct(Direction, Sample));
					}
					if (NearestSpeaker < BestNearestSpeaker)
					{
						BestNearestSpeaker = NearestSpeaker;
						Filler = Sample;
					}
				}
			}

			if (Filler.IsZero())
			{
				return;
			}
			if (NumFillers == VbapPrivate::MaxGapFillers)
			{
				UE_LOGF(LogSignalProcessing, Warning, "FVBap3D: a %d speaker layout still has holes after %d gap fillers; sources in them pan to the nearest triangle.", NumRealSpeakers, NumFillers);
				return;
			}

			AddVirtualSpeaker(Filler, true);
			BuildTriplets();
		}
	}

	void FVBap3D::BuildTriplets()
	{
		Speakers.SetNum(NumHullSpeakers);
		Directions.SetNum(NumHullSpeakers);
		VirtualSpeakers.SetNum(NumHullSpeakers - NumRealSpeakers);
		for (FVirtualSpeaker& Virtual : VirtualSpeakers)
		{
			Virtual.Neighbors.Reset();
		}
		Triplets.Reset();

		// Hull faces of the speaker directions, with near-coplanar triangles (a ring of height speakers) merged into one
		// polygon so it is split into triplets exactly once. Speakers all on one great circle leave no hull.
		UE::Geometry::TConvexHull3<double> Hull;
		Hull.bSaveTriangleNeighbors = true;
		TArray<UE::Geometry::TConvexHull3<double>::FPolygonFace> Faces;
		TArray<FVector3d> FaceNormals;
		auto GetDirection = [this](const int32 Index) { return FVector3d(Directions[Index]); };
		if (Hull.Solve(Directions.Num(), GetDirection))
		{
			Hull.GetSimplifiedFaces(Faces, GetDirection, VbapPrivate::FaceAngleToleranceDegrees, VbapPrivate::FaceMergeDistance, &FaceNormals);

			// Simplifying keeps only corners of three or more merged faces, so speakers close together on a nearly flat
			// stretch of the hull can drop out. Every speaker has to stay reachable, so use the unmerged triangles then.
			TBitArray<> IsOnAFace(false, Directions.Num());
			for (const UE::Geometry::TConvexHull3<double>::FPolygonFace& Face : Faces)
			{
				for (const int32 Vertex : Face)
				{
					IsOnAFace[Vertex] = true;
				}
			}
			if (IsOnAFace.Contains(false))
			{
				Faces.Reset();
				FaceNormals.Reset();
				for (const UE::Geometry::FIndex3i& Triangle : Hull.GetTriangles())
				{
					Faces.Add({ Triangle.A, Triangle.B, Triangle.C });
					FaceNormals.Add(UE::Geometry::VectorUtil::Normal(GetDirection(Triangle.A), GetDirection(Triangle.B), GetDirection(Triangle.C)));
				}
			}
		}

		auto AddTriplet = [this](const int32 A, const int32 B, const int32 C)
		{
			const FVector3f& DirA = Directions[A];
			const FVector3f& DirB = Directions[B];
			const FVector3f& DirC = Directions[C];
			if (FMath::Abs(FVector3f::Triple(DirA, DirB, DirC)) < VbapPrivate::DeterminantTolerance)
			{
				return;
			}

			FTriplet& Triplet = Triplets.AddDefaulted_GetRef();
			Triplet.Speakers[0] = A;
			Triplet.Speakers[1] = B;
			Triplet.Speakers[2] = C;
			Triplet.Inverse = FMatrix44f(DirA, DirB, DirC, FVector3f::ZeroVector).Inverse();

			for (const int32 Vertex : Triplet.Speakers)
			{
				if (Vertex < NumRealSpeakers)
				{
					continue;
				}
				for (const int32 Neighbor : Triplet.Speakers)
				{
					if (Neighbor < NumRealSpeakers)
					{
						VirtualSpeakers[Vertex - NumRealSpeakers].Neighbors.AddUnique(Neighbor);
					}
				}
			}
		};

		for (int32 FaceIndex = 0; FaceIndex < Faces.Num(); ++FaceIndex)
		{
			const UE::Geometry::TConvexHull3<double>::FPolygonFace& Face = Faces[FaceIndex];

			// A face that looks at the listener, or passes through it, gives negative or singular triplets.
			const FPlane4f Plane(Directions[Face[0]], FVector3f(FaceNormals[FaceIndex]));
			if (Plane.W < VbapPrivate::PlaneTolerance)
			{
				continue;
			}

			if (Face.Num() == 3)
			{
				AddTriplet(Face[0], Face[1], Face[2]);
				continue;
			}

			// Splitting along a diagonal would lean a source over the face's middle towards one corner pair (straight
			// up on 7.1.4), so fan around a virtual centroid instead.
			FVector3f Centroid = FVector3f::ZeroVector;
			for (const int32 Vertex : Face)
			{
				Centroid += Directions[Vertex];
			}
			Centroid /= static_cast<float>(Face.Num());

			const int32 CentroidIndex = Directions.Num();
			AddVirtualSpeaker(Centroid.GetSafeNormal(), false);
			for (int32 Index = 0; Index < Face.Num(); ++Index)
			{
				AddTriplet(CentroidIndex, Face[Index], Face[(Index + 1) % Face.Num()]);
			}
		}

		// A virtual speaker whose triplets hold no real speaker hands its power on through the virtual ones it touches.
		for (bool bChanged = true; bChanged; )
		{
			TArray<TArray<int32>> Inherited;
			Inherited.SetNum(VirtualSpeakers.Num());
			for (const FTriplet& Triplet : Triplets)
			{
				for (const int32 Vertex : Triplet.Speakers)
				{
					if (Vertex < NumRealSpeakers || VirtualSpeakers[Vertex - NumRealSpeakers].Neighbors.Num() > 0)
					{
						continue;
					}
					for (const int32 Other : Triplet.Speakers)
					{
						if (Other >= NumRealSpeakers && Other != Vertex)
						{
							for (const int32 Neighbor : VirtualSpeakers[Other - NumRealSpeakers].Neighbors)
							{
								Inherited[Vertex - NumRealSpeakers].AddUnique(Neighbor);
							}
						}
					}
				}
			}

			bChanged = false;
			for (int32 Index = 0; Index < VirtualSpeakers.Num(); ++Index)
			{
				if (Inherited[Index].Num() > 0)
				{
					VirtualSpeakers[Index].Neighbors = MoveTemp(Inherited[Index]);
					bChanged = true;
				}
			}
		}

		BuildLookup();
	}

	void FVBap3D::BuildLookup()
	{
		// A cube map beats the engine's spatial maps here: FSparseDynamicOctree3 and TOctree2 walk a tree per query, and
		// TSphericalFibonacci::FindIndex needs trig and a neighbour search, where picking a cube cell is a few flops.
		TArray<FSphere3f, TInlineAllocator<64>> TripletBounds;
		for (const FTriplet& Triplet : Triplets)
		{
			const FVector3f Corners[] = { Directions[Triplet.Speakers[0]], Directions[Triplet.Speakers[1]], Directions[Triplet.Speakers[2]] };
			const FVector3f Axis = (Corners[0] + Corners[1] + Corners[2]).GetSafeNormal();

			// Past a hemisphere (a chord over sqrt 2) a cap no longer holds everything between its corners, so bound the
			// whole sphere.
			const FSphere3f Bounds = VbapPrivate::BoundOnSphere(Axis, Corners);
			TripletBounds.Add(Axis.IsZero() || Bounds.W >= UE_SQRT_2 ? FSphere3f(FVector3f::ZeroVector, 1.f) : Bounds);
		}

		CellStarts.Reset(VbapPrivate::NumCubeCells + 1);
		CellTriplets.Reset();
		for (const FSphere3f& CellBounds : VbapPrivate::GetCellBounds())
		{
			CellStarts.Add(CellTriplets.Num());
			for (int32 Index = 0; Index < TripletBounds.Num(); ++Index)
			{
				if (CellBounds.Intersects(TripletBounds[Index]))
				{
					CellTriplets.Add(Index);
				}
			}
		}
		CellStarts.Add(CellTriplets.Num());
	}

	int32 FVBap3D::FindTriplet(const FVector3f& InSource, FVector3f& OutGains) const
	{
		// Triplets only overlap on shared edges, where both give the same gains, so the first that contains the
		// source will do. A layout with a gap can leave a source in none of them; take the least negative.
		// Every triplet that can hold the source is listed in its cell, in the same order, so this finds the same one as
		// the full scan, which is only left for a source in a hole.
		if (CellStarts.Num() == VbapPrivate::NumCubeCells + 1)
		{
			const int32 Cell = VbapPrivate::CubeCellOf(InSource);
			for (int32 Slot = CellStarts[Cell]; Slot < CellStarts[Cell + 1]; ++Slot)
			{
				const int32 Index = CellTriplets[Slot];
				const FVector3f Gains(Triplets[Index].Inverse.TransformVector(InSource));
				if (Gains.GetMin() >= VbapPrivate::InsideTolerance)
				{
					OutGains = Gains;
					return Index;
				}
			}
		}

		int32 BestTriplet = INDEX_NONE;
		float BestMinGain = TNumericLimits<float>::Lowest();
		OutGains = FVector3f::ZeroVector;
		for (int32 Index = 0; Index < Triplets.Num(); ++Index)
		{
			const FTriplet& Triplet = Triplets[Index];
			const FVector3f Gains(Triplet.Inverse.TransformVector(InSource));
			const float MinGain = Gains.GetMin();
			if (MinGain > BestMinGain)
			{
				BestTriplet = Index;
				BestMinGain = MinGain;
				OutGains = Gains;
			}
			if (MinGain >= VbapPrivate::InsideTolerance)
			{
				break;
			}
		}
		return BestTriplet;
	}

	bool FVBap3D::IsInsideAnyTriplet(const FVector3f& InSource) const
	{
		FVector3f Gains;
		return FindTriplet(InSource, Gains) != INDEX_NONE && Gains.GetMin() >= VbapPrivate::InsideTolerance;
	}

	bool FVBap3D::ComputeGains(const FInputParams& InParams, FOutputParams& OutResults) const
	{
		OutResults.Reset();
		if (!FMath::IsFinite(InParams.AzimuthDegrees) || !FMath::IsFinite(InParams.ElevationDegrees))
		{
			return false;
		}

		FVector3f Source = SphericalToUnitCartesian(InParams.AzimuthDegrees, InParams.ElevationDegrees);
		if (InParams.bAllowAzimuthMirroring && bIsFrontOnly)
		{
			Source.Y = -FMath::Abs(Source.Y);
		}

		auto EmitNearestSpeaker = [this, &Source, &OutResults]()
		{
			int32 Nearest = 0;
			for (int32 Index = 1; Index < NumRealSpeakers; ++Index)
			{
				if (FVector3f::DotProduct(Directions[Index], Source) > FVector3f::DotProduct(Directions[Nearest], Source))
				{
					Nearest = Index;
				}
			}
			OutResults.Results.Emplace(Speakers[Nearest].ChannelID, Speakers[Nearest].ChannelIndex, 1.f);
		};

		if (Fallback2D.IsSet())
		{
			// Its azimuth comes from the mirrored direction, so one written past a pole lands where it points. Forward
			// is -Y.
			const float AzimuthDegrees = FMath::RadiansToDegrees(FMath::Atan2(Source.X, -Source.Y));

			// FVBap2D emits both ends of its span, one at zero or float dust when the source sits on a speaker. The
			// power it drops is too small to renormalise for.
			if (Fallback2D->ComputeGains({ .AzimuthDegrees = AzimuthDegrees, .ElevationDegrees = 0.f }, OutResults))
			{
				OutResults.Results.RemoveAll([](const FPanResult& Result) { return FMath::Square(Result.Gain) <= VbapPrivate::MinPowerFraction; });
			}
			else
			{
				OutResults.Reset();
			}

			// FVBap2D has no span for a source behind a front pair it may not mirror, nor any between two opposite speakers.
			if (OutResults.Results.IsEmpty())
			{
				EmitNearestSpeaker();
			}
			return true;
		}

		FVector3f TripletGains;
		const int32 BestTriplet = FindTriplet(Source, TripletGains);
		const FVector3f Gains = FVector3f::Max(TripletGains, FVector3f::ZeroVector).GetSafeNormal();

		// No triplets (speakers all on one great circle, say), or a source in none of them that clamps to nothing.
		if (BestTriplet == INDEX_NONE || Gains.IsNearlyZero())
		{
			EmitNearestSpeaker();
			return true;
		}

		const FTriplet& Triplet = Triplets[BestTriplet];
		TArray<float, TInlineAllocator<32>> SquaredGains;
		SquaredGains.SetNumZeroed(NumRealSpeakers);

		float RealCornerPower = 0.f;
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			if (Triplet.Speakers[Corner] < NumRealSpeakers)
			{
				SquaredGains[Triplet.Speakers[Corner]] = FMath::Square(Gains[Corner]);
				RealCornerPower += FMath::Square(Gains[Corner]);
			}
		}

		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			const int32 Vertex = Triplet.Speakers[Corner];
			const float Power = FMath::Square(Gains[Corner]);
			if (Vertex < NumRealSpeakers || Power <= 0.f)
			{
				continue;
			}

			// A centroid stands for its face, so its power goes to the face evenly. A gap filler's neighbors ring the
			// hole, so spreading all of it would put a low front source in the rear speakers. Most stays on the
			// triplet's real corners instead, fading out with their power so a source on an edge between two virtual
			// speakers, or at a filler, spreads it all and the gains stay continuous.
			const FVirtualSpeaker& Virtual = VirtualSpeakers[Vertex - NumRealSpeakers];
			const float KeptPower = Virtual.bIsGapFiller ? Power * RealCornerPower * (1.f + Power) : 0.f;
			const float SpreadPower = Power - KeptPower;
			if (KeptPower > 0.f)
			{
				for (int32 Other = 0; Other < 3; ++Other)
				{
					if (Triplet.Speakers[Other] < NumRealSpeakers)
					{
						SquaredGains[Triplet.Speakers[Other]] += KeptPower * FMath::Square(Gains[Other]) / RealCornerPower;
					}
				}
			}

			if (Virtual.Neighbors.Num() > 0)
			{
				const float Share = SpreadPower / static_cast<float>(Virtual.Neighbors.Num());
				for (const int32 Neighbor : Virtual.Neighbors)
				{
					SquaredGains[Neighbor] += Share;
				}
			}
		}

		// Float error leaves dust on speakers a source isn't near; dropping it keeps a flat source identical to FVBap2D.
		float TotalPower = 0.f;
		for (int32 Index = 0; Index < NumRealSpeakers; ++Index)
		{
			TotalPower += SquaredGains[Index];
		}
		const float PowerFloor = TotalPower * VbapPrivate::MinPowerFraction;
		float KeptTotalPower = 0.f;
		for (int32 Index = 0; Index < NumRealSpeakers; ++Index)
		{
			if (SquaredGains[Index] > PowerFloor)
			{
				KeptTotalPower += SquaredGains[Index];
			}
		}
		if (KeptTotalPower <= 0.f)
		{
			EmitNearestSpeaker();
			return true;
		}

		const float Scale = 1.f / FMath::Sqrt(KeptTotalPower);
		for (int32 Index = 0; Index < NumRealSpeakers; ++Index)
		{
			if (SquaredGains[Index] > PowerFloor)
			{
				OutResults.Results.Emplace(Speakers[Index].ChannelID, Speakers[Index].ChannelIndex, FMath::Sqrt(SquaredGains[Index]) * Scale);
			}
		}

		OutResults.Results.Sort([](const FPanResult& A, const FPanResult& B)
		{
			return A.ChannelID.FastLess(B.ChannelID);
		});

		return true;
	}
}
