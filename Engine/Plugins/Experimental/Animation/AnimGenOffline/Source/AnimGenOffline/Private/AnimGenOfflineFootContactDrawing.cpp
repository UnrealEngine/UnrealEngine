// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimGenOfflineFootContactDrawing.h"
#include "AnimGenOfflineFootContactCalibration.h"
#include "AnimGenOfflineFootContactData.h"
#include "AnimGenOfflineGeneratorSection.h"
#include "DrawDebugLibrary.h"
#include "ISequencer.h"

namespace UE::AnimGenOffline
{
	namespace FootContactDrawing
	{
		constexpr float TrailColorScale = 0.35f;
		constexpr float TrailThicknessCm = 0.0f;
		constexpr float HighlightThicknessCm = 2.0f;

		// Per foot colors, cycled by foot index. By convention left foot is first (red) and right
		// second (green). Unpaired points fall back to the same table indexed by point.
		const FLinearColor ContactPointColors[] = {
			FLinearColor(1.0f, 0.0f, 0.0f), // Red.
			FLinearColor(0.0f, 1.0f, 0.0f), // Green.
			FLinearColor(0.2f, 0.4f, 1.0f), // Blue.
			FLinearColor(1.0f, 0.5f, 0.0f), // Orange.
			FLinearColor(0.0f, 1.0f, 1.0f), // Cyan.
			FLinearColor(1.0f, 0.0f, 1.0f), // Magenta.
		};

		// Ground-plane midpoint between the rear and front joints, at the marker draw height.
		FVector ComputeFootCenter(const FVector& RearPosition, const FVector& FrontPosition, float LiftZCm)
		{
			return FVector((RearPosition.X + FrontPosition.X) * 0.5,
				(RearPosition.Y + FrontPosition.Y) * 0.5, LiftZCm);
		}

		// Draw a horizontal circle on the ground plane below the given position. Used for unpaired points.
		void DrawContactCircle(const FDebugDrawer& Drawer,
		                       const FVector& ContactPosition,
		                       const FLinearColor& Color,
		                       float ThicknessCm,
		                       const FFootContactDrawParams& Params)
		{
			const FVector Center(ContactPosition.X, ContactPosition.Y, Params.CircleLiftZCm);
			// Identity rotation draws the circle in the world XY plane.
			UDrawDebugLibrary::DrawDebugCircle(Drawer, Center, FRotator::ZeroRotator,
				FDrawDebugLineStyle(Color, ThicknessCm), true, Params.CircleRadiusCm, Params.NumCircleSegments);
		}

		// Draw a horizontal circle on the ground plane that encloses both the rear and front joints. The
		// center is their midpoint and the radius covers half the span plus the marker radius for the foot width.
		void DrawEnclosingCircle(const FDebugDrawer& Drawer,
		                         const FVector& RearPosition,
		                         const FVector& FrontPosition,
		                         const FLinearColor& Color,
		                         float ThicknessCm,
		                         const FFootContactDrawParams& Params)
		{
			const FVector Center = ComputeFootCenter(RearPosition, FrontPosition, Params.CircleLiftZCm);
			const double HalfSpan = FVector::Dist2D(RearPosition, FrontPosition) * 0.5;
			const float Radius = static_cast<float>(HalfSpan) + Params.CircleRadiusCm;
			UDrawDebugLibrary::DrawDebugCircle(Drawer, Center, FRotator::ZeroRotator,
				FDrawDebugLineStyle(Color, ThicknessCm), true, Radius, Params.NumCircleSegments);
		}

		// Draw a foot shaped outline on the ground plane, centered between the rear and front joints and
		// oriented from the rear contact toward the front contact. Delegates the shape to the shared debug library.
		void DrawOrientedFoot(const FDebugDrawer& Drawer,
		                      const FVector& RearPosition,
		                      const FVector& FrontPosition,
		                      const FRotator& FootRotation,
		                      const FLinearColor& Color,
		                      float ThicknessCm,
		                      bool bMirror,
		                      const FFootContactDrawParams& Params)
		{
			const FVector Center = ComputeFootCenter(RearPosition, FrontPosition, Params.CircleLiftZCm);

			// The unmirrored outline has its big toe on local +Y, so invert bMirror to keep each toe on its inner edge.
			UDrawDebugLibrary::DrawDebugFoot(Drawer, Center, FootRotation,
				FDrawDebugLineStyle(Color, ThicknessCm), true, 1.0f, !bMirror);
		}

		// Draw a paired foot as either an oriented outline or an enclosing circle, per the draw params.
		void DrawFootPairMarker(const FDebugDrawer& Drawer,
		                        const FVector& RearPosition,
		                        const FVector& FrontPosition,
		                        const FLinearColor& Color,
		                        float ThicknessCm,
		                        bool bMirror,
		                        const FFootContactDrawParams& Params)
		{
			FRotator FootRotation;
			if (Params.bDrawFootShape && TryGetFootContactRotation(FrontPosition - RearPosition, FootRotation))
			{
				DrawOrientedFoot(Drawer, RearPosition, FrontPosition, FootRotation, Color, ThicknessCm, bMirror, Params);
			}
			else
			{
				DrawEnclosingCircle(Drawer, RearPosition, FrontPosition, Color, ThicknessCm, Params);
			}
		}
	}

	void DrawFootContactDebugData(const FDebugDrawer& Drawer,
	                              const FAnimGenOfflineFootContactDebugData& FootContactData,
	                              const UAnimGenOfflineGeneratorSection& Section,
	                              const TSharedPtr<ISequencer>& Sequencer,
	                              FFootContactDrawScratch& Scratch,
	                              const FFootContactDrawParams& Params)
	{
		using namespace FootContactDrawing;

		if (!FootContactData.IsValid())
		{
			return;
		}

		// Map the current playhead to a contact frame (frame 0 = section start) so we can brighten
		// the contact points planted right now. Stays INDEX_NONE when no sequencer is available.
		int32 HighlightFrame = INDEX_NONE;
		if (Sequencer.IsValid())
		{
			const FQualifiedFrameTime LocalTime = Sequencer->GetLocalTime();
			const FFrameNumber SectionStart = Section.GetInclusiveStartFrame();
			const FFrameTime RelativeTicks = LocalTime.Time - FFrameTime(SectionStart);
			HighlightFrame = FFrameRate::TransformTime(RelativeTicks, LocalTime.Rate,
				FootContactData.GetFrameRate()).FloorToFrame().Value;
			if (HighlightFrame < 0 || HighlightFrame >= FootContactData.GetNumFrames())
			{
				HighlightFrame = INDEX_NONE;
			}
		}

		const int32 NumContactPoints = FootContactData.GetNumContactPoints();

		// Track which points a foot pair already drew so unpaired points still get a single marker.
		// Reuse the caller's buffer, Reset keeps its capacity across frames.
		TArray<bool>& PointDrawnByPair = Scratch.PointDrawnByPair;
		PointDrawnByPair.Reset();
		PointDrawnByPair.SetNumZeroed(NumContactPoints);

		// Oriented feet from paired contact points. The rear point drives the frames and the front
		// position is looked up at the same frame, so a foot draws only when both joints are planted.
		const int32 NumFootPairs = FootContactData.GetNumFootPairs();
		for (int32 PairIndex = 0; PairIndex < NumFootPairs; ++PairIndex)
		{
			const FAnimGenOfflineFootContactPair& FootPair = FootContactData.GetFootPair(PairIndex);

			// The pairs are serialized, so an older or truncated payload can name points that are gone.
			if (!PointDrawnByPair.IsValidIndex(FootPair.RearPointIndex) ||
				!PointDrawnByPair.IsValidIndex(FootPair.FrontPointIndex))
			{
				continue;
			}
			PointDrawnByPair[FootPair.RearPointIndex] = true;
			PointDrawnByPair[FootPair.FrontPointIndex] = true;

			const FLinearColor FootColor = ContactPointColors[PairIndex % UE_ARRAY_COUNT(ContactPointColors)];
			const FLinearColor TrailColor = FootColor * TrailColorScale;

			// Mirror every other foot (left by convention) so the big toe sits on its inner side.
			const bool bMirror = (PairIndex % 2) == 0;

			const FAnimGenOfflineFootContactPoint& RearPoint = FootContactData.GetContactPoint(FootPair.RearPointIndex);
			for (const FAnimGenOfflineFootContact& Contact : RearPoint.Contacts)
			{
				FVector FrontPosition;
				if (!FootContactData.TryGetContactPosition(FootPair.FrontPointIndex, Contact.Frame, FrontPosition))
				{
					continue;
				}

				if (Contact.Frame == HighlightFrame)
				{
					DrawFootPairMarker(Drawer, Contact.WorldPosition, FrontPosition, FootColor, HighlightThicknessCm, bMirror, Params);
				}
				else
				{
					DrawFootPairMarker(Drawer, Contact.WorldPosition, FrontPosition, TrailColor, TrailThicknessCm, bMirror, Params);
				}
			}
		}

		// Fallback for unpaired points (no ball/toe pairing supplied): a single circle per contact.
		for (int32 PointIndex = 0; PointIndex < NumContactPoints; ++PointIndex)
		{
			if (PointDrawnByPair[PointIndex])
			{
				continue;
			}

			const FAnimGenOfflineFootContactPoint& ContactPoint = FootContactData.GetContactPoint(PointIndex);
			const FLinearColor PointColor = ContactPointColors[PointIndex % UE_ARRAY_COUNT(ContactPointColors)];
			const FLinearColor TrailColor = PointColor * TrailColorScale;

			for (const FAnimGenOfflineFootContact& Contact : ContactPoint.Contacts)
			{
				if (Contact.Frame == HighlightFrame)
				{
					DrawContactCircle(Drawer, Contact.WorldPosition, PointColor, HighlightThicknessCm, Params);
				}
				else
				{
					DrawContactCircle(Drawer, Contact.WorldPosition, TrailColor, TrailThicknessCm, Params);
				}
			}
		}
	}
}
