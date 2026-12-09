// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PerceptionRewindOverlay.h"

#include "Containers/Set.h"
#include "PerceptionTraceProvider.h"

#define LOCTEXT_NAMESPACE "PerceptionRewindOverlay"

namespace UE::VersePerception::Editor
{

namespace PerceptionRewindOverlayLocals
{
	/** Seconds after an Inactive that the ended detection's line stays drawn. */
	constexpr double RecentlyEndedSeconds = 1.0;

	/** Pixel size of an idle detector's marker. */
	constexpr float DetectorMarkerSize = 8.f;

	/** Pixel size of an idle emitter's marker. */
	constexpr float EmitterMarkerSize = 6.f;

	/** Idle detector marker color. */
	constexpr FColor DetectorMarkerColor(230, 230, 230);

	/** Idle emitter marker color. */
	constexpr FColor EmitterMarkerColor(150, 150, 150);

	/** Pixel size of a detected emitter's marker. */
	constexpr float DetectedMarkerSize = 16.f;

	/** Radius in centimeters of the ring around a detected emitter. */
	constexpr float DetectedRingRadius = 60.f;

	/** Thickness of an active detection's line. */
	constexpr float ActiveLineThickness = 3.f;

	/** Thickness of a new engine noise's ripple. */
	constexpr float NoiseRingThickness = 2.f;

	/** Segments in an engine noise's ring. */
	constexpr int32 NoiseRingSegments = 48;

	/** Pixel size of an engine noise's center marker. */
	constexpr float NoiseMarkerSize = 6.f;

	/** Color of an engine noise's ripple. A noise that a detector heard uses the hearing color. */
	constexpr FColor NoiseRippleColor(235, 235, 235);

	/** Radius in centimeters a hearing pulse grows to around its detector. */
	constexpr float HeardPulseRadius = 120.f;

	/** Thickness of a new hearing pulse. */
	constexpr float HeardPulseThickness = 4.f;

	/** Returns Color with its alpha scaled by Fade. */
	FColor WithFade(FColor Color, float Fade)
	{
		Color.A = static_cast<uint8>(FMath::Clamp(Fade, 0.f, 1.f) * 255.f);
		return Color;
	}

	/** One active detection of an emitter, for its viewport text. */
	struct FDetectionState
	{
		/** Detector that holds the detection. */
		uint64 DetectorId = 0;

		/** Short state such as "Seen 0.85". */
		FText Text;
	};

	/** An emitter with at least one active detection at the scrub time. */
	struct FDetectedEmitter
	{
		/** Where the emitter's marker and text are drawn. */
		FVector Location = FVector::ZeroVector;

		/** Sense color of its first active detection. */
		FColor Color = FColor::White;

		/** Its active detections, in detector order. */
		TArray<FDetectionState> States;
	};

	/** A quaternion from four floats starting at Data. */
	FQuat ReadQuat(const float* Data)
	{
		return FQuat(Data[0], Data[1], Data[2], Data[3]);
	}

	/** A vector from three floats starting at Data. */
	FVector ReadVector(const float* Data)
	{
		return FVector(Data[0], Data[1], Data[2]);
	}

	/** Appends the twelve edges of Box. */
	void AppendBoxLines(const FBox& Box, const FColor& Color, TArray<FLineDrawData>& OutLines)
	{
		const FVector Corners[2] = { Box.Min, Box.Max };
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			for (int32 A = 0; A < 2; ++A)
			{
				for (int32 B = 0; B < 2; ++B)
				{
					FVector Start;
					FVector End;
					Start[Axis] = Box.Min[Axis];
					End[Axis] = Box.Max[Axis];
					Start[(Axis + 1) % 3] = End[(Axis + 1) % 3] = Corners[A][(Axis + 1) % 3];
					Start[(Axis + 2) % 3] = End[(Axis + 2) % 3] = Corners[B][(Axis + 2) % 3];
					OutLines.Add({ Start, End, Color, 0.f, false });
				}
			}
		}
	}

	/** Converts a recorded volume into draw data, with its convex edges as world lines; returns false when only the lines draw it. */
	bool MakeVolumeDrawData(const FVolumeSample& Sample, FVolumeDrawData& OutVolume, TArray<FLineDrawData>& OutLines)
	{
		OutVolume.MeshToWorld = Sample.MeshToWorld;
		OutVolume.WorldAabb = Sample.WorldAabb;
		// The trace only records spheres without query collision for a radius region, whose sphere is the region.
		OutVolume.bQueryable = Sample.bQueryable || !Sample.Spheres.IsEmpty();

		FVolumeCollision& Collision = OutVolume.Collision;
		for (int32 Index = 0; Index + 4 <= Sample.Spheres.Num(); Index += 4)
		{
			FKSphereElem& Elem = Collision.Spheres.Add_GetRef(FKSphereElem(Sample.Spheres[Index + 3]));
			Elem.Center = ReadVector(&Sample.Spheres[Index]);
		}
		for (int32 Index = 0; Index + 10 <= Sample.Boxes.Num(); Index += 10)
		{
			FKBoxElem& Elem = Collision.Boxes.Add_GetRef(FKBoxElem(Sample.Boxes[Index + 7], Sample.Boxes[Index + 8], Sample.Boxes[Index + 9]));
			Elem.Center = ReadVector(&Sample.Boxes[Index]);
			Elem.Rotation = ReadQuat(&Sample.Boxes[Index + 3]).Rotator();
		}
		for (int32 Index = 0; Index + 9 <= Sample.Sphyls.Num(); Index += 9)
		{
			FKSphylElem& Elem = Collision.Sphyls.Add_GetRef(FKSphylElem(Sample.Sphyls[Index + 7], Sample.Sphyls[Index + 8]));
			Elem.Center = ReadVector(&Sample.Sphyls[Index]);
			Elem.Rotation = ReadQuat(&Sample.Sphyls[Index + 3]).Rotator();
		}
		for (int32 Index = 0; Index + 10 <= Sample.TaperedCapsules.Num(); Index += 10)
		{
			FKTaperedCapsuleElem& Elem = Collision.TaperedCapsules.Add_GetRef(
				FKTaperedCapsuleElem(Sample.TaperedCapsules[Index + 7], Sample.TaperedCapsules[Index + 8], Sample.TaperedCapsules[Index + 9]));
			Elem.Center = ReadVector(&Sample.TaperedCapsules[Index]);
			Elem.Rotation = ReadQuat(&Sample.TaperedCapsules[Index + 3]).Rotator();
		}

		FBox EdgeBounds(ForceInit);
		for (int32 Index = 0; Index + 6 <= Sample.ConvexEdges.Num(); Index += 6)
		{
			const FVector Start = Sample.MeshToWorld.TransformPosition(ReadVector(&Sample.ConvexEdges[Index]));
			const FVector End = Sample.MeshToWorld.TransformPosition(ReadVector(&Sample.ConvexEdges[Index + 3]));
			OutLines.Add({ Start, End, GetVolumeColor(), 0.f, false });
			EdgeBounds += Start;
			EdgeBounds += End;
		}

		if (!EdgeBounds.IsValid || !Collision.IsEmpty())
		{
			return true;
		}

		// An edge-only volume draws its AABB only when the AABB clips the edges.
		if (Sample.WorldAabb.IsValid && !Sample.WorldAabb.ExpandBy(1.0).IsInsideOrOn(EdgeBounds))
		{
			AppendBoxLines(Sample.WorldAabb, GetVolumeAabbClipColor(), OutLines);
		}
		return false;
	}

	/** Color scaled toward black, for ended detections. */
	FColor Dim(const FColor& Color)
	{
		return FColor(Color.R / 2, Color.G / 2, Color.B / 2, Color.A);
	}
}

void AppendNoiseRingDrawData(const FNoiseRingDrawData& Ring, TArray<FLineDrawData>& OutLines, TArray<FMarkerDrawData>& OutMarkers)
{
	using namespace PerceptionRewindOverlayLocals;

	FVector Previous = Ring.Location + FVector(Ring.Radius, 0.0, 0.0);
	for (int32 Segment = 1; Segment <= NoiseRingSegments; ++Segment)
	{
		const double Angle = UE_TWO_PI * Segment / NoiseRingSegments;
		const FVector Next = Ring.Location + FVector(Ring.Radius * FMath::Cos(Angle), Ring.Radius * FMath::Sin(Angle), 0.0);
		OutLines.Add({ Previous, Next, Ring.Color, Ring.Thickness, false });
		Previous = Next;
	}
	OutMarkers.Add({ Ring.Location, Ring.Color, NoiseMarkerSize, 0.f });
}

void BuildOverlayFrame(const FPerceptionTraceProvider& Provider, double ScrubTime, FObjectAliveFilter IsAlive, FObjectNameResolver ResolveName, FOverlayFrame& OutFrame, bool bDrawNoises,
	const FObjectSelectedFilter& IsSelected)
{
	using namespace PerceptionRewindOverlayLocals;

	OutFrame = FOverlayFrame();

	TMap<uint64, bool> SelectedCache;
	auto Selected = [&IsSelected, &SelectedCache](uint64 ObjectId)
	{
		if (!IsSelected)
		{
			return true;
		}
		if (const bool* Found = SelectedCache.Find(ObjectId))
		{
			return *Found;
		}
		return SelectedCache.Add(ObjectId, ObjectId != 0 && IsSelected(ObjectId));
	};

	TSet<uint64> AlertDetectors;
	TMap<uint64, FDetectedEmitter> DetectedEmitters;
	TSet<const FEngineNoise*> NoisesHeardBySelected;
	Provider.EnumerateDetectors([&](uint64 DetectorId, const FDetectorRecord& Detector)
	{
		const TOptional<FPoseSample> DetectorPose = Provider.FindInterpolatedPose(DetectorId, ScrubTime);
		const bool bDetectorSelected = Selected(DetectorId);
		const FDetectionSpan* FirstActive = nullptr;
		FVector FirstActiveStart = FVector::ZeroVector;
		for (const FDetectionSpan& Span : Detector.Spans)
		{
			const bool bActive = Span.ContainsTime(ScrubTime);
			const bool bRecentlyEnded = !bActive && Span.EndTime.IsSet() && Span.EndTime.GetValue() <= ScrubTime && ScrubTime - Span.EndTime.GetValue() < RecentlyEndedSeconds;
			const bool bInvolved = bDetectorSelected || Selected(Span.EmitterId);
			if ((!bActive && !bRecentlyEnded) || (!bActive && !bInvolved))
			{
				continue;
			}

			const FDetectionPayload& Payload = bRecentlyEnded && Span.EndPayload.IsSet() ? Span.EndPayload.GetValue() : Span.StartPayload;
			const TOptional<FPoseSample> EmitterPose = Provider.FindInterpolatedPose(Span.EmitterId, ScrubTime);
			const FVector Start = DetectorPose.IsSet() ? DetectorPose->Location : Payload.DetectorPosition;
			const FVector End = EmitterPose.IsSet() ? EmitterPose->Location : Payload.Position;
			const FColor SenseColor = GetSenseColor(Span.Sense).ToFColor(true);
			const bool bBright = bActive && bInvolved;
			OutFrame.Lines.Add({ Start, End, bBright ? SenseColor : Dim(SenseColor), bBright ? ActiveLineThickness : 0.f, !bActive });

			if (!bActive || !bInvolved)
			{
				continue;
			}
			if (FirstActive == nullptr)
			{
				FirstActive = &Span;
				FirstActiveStart = Start;
			}
			FDetectedEmitter* Detected = DetectedEmitters.Find(Span.EmitterId);
			if (Detected == nullptr)
			{
				Detected = &DetectedEmitters.Add(Span.EmitterId);
				Detected->Location = End;
				Detected->Color = SenseColor;
			}
			Detected->States.Add({ DetectorId, DescribeActiveDetection(Span.Sense, Span.StartPayload.Value) });
		}

		FOverlayLabel* DetectorLabel = nullptr;
		if (FirstActive != nullptr)
		{
			AlertDetectors.Add(DetectorId);
			DetectorLabel = &OutFrame.Labels.AddDefaulted_GetRef();
			DetectorLabel->Location = FirstActiveStart;
			DetectorLabel->Lines.Add(FText::Format(LOCTEXT("DetectorText", "{0} \u2014 {1}"),
				FText::FromString(ResolveLabel(Provider, DetectorId, ResolveName)), GetSenseDisplayName(FirstActive->Sense)).ToString());
			DetectorLabel->Color = GetSenseColor(FirstActive->Sense).ToFColor(true);
			DetectorLabel->bAbove = true;
		}

		// Hearing does not need a line of sight. A hearing Instant draws a pulse at the detector and a label that names the source.
		const FDetectionInstant* LastHeard = nullptr;
		Provider.EnumerateInstants(DetectorId, {}, ScrubTime - HeardSeconds, ScrubTime, [&](const FDetectionInstant& Instant)
		{
			if (Instant.Sense != ESense::Hearing)
			{
				return;
			}
			LastHeard = &Instant;
			// A selected detector shows the ripples of the engine noises it heard, even from an instigator that is not selected.
			if (IsSelected && bDetectorSelected)
			{
				if (const FEngineNoise* Noise = Provider.FindEngineNoise(Instant.EmitterId, Instant.Time))
				{
					NoisesHeardBySelected.Add(Noise);
				}
			}
		});
		const uint64 SourceId = LastHeard != nullptr && LastHeard->DetectedEntityId != 0 ? LastHeard->DetectedEntityId : (LastHeard != nullptr ? LastHeard->EmitterId : 0);
		if (LastHeard != nullptr && (bDetectorSelected || Selected(SourceId) || Selected(LastHeard->EmitterId)))
		{
			const double Age = ScrubTime - LastHeard->Time;
			const float Fade = 1.f - static_cast<float>(Age / HeardSeconds);
			const FColor HearingColor = GetSenseColor(ESense::Hearing).ToFColor(true);
			const FVector Location = DetectorPose.IsSet() ? DetectorPose->Location : LastHeard->Payload.DetectorPosition;
			OutFrame.HeardPulses.Add({ Location, HeardPulseRadius * (1.f - 0.75f * Fade), WithFade(HearingColor, Fade), HeardPulseThickness * Fade, Age });

			if (DetectorLabel == nullptr)
			{
				DetectorLabel = &OutFrame.Labels.AddDefaulted_GetRef();
				DetectorLabel->Location = Location;
				DetectorLabel->Lines.Add(FText::Format(LOCTEXT("DetectorText", "{0} \u2014 {1}"),
					FText::FromString(ResolveLabel(Provider, DetectorId, ResolveName)), GetSenseDisplayName(ESense::Hearing)).ToString());
				DetectorLabel->Color = WithFade(HearingColor, Fade);
				DetectorLabel->bAbove = true;
			}
			DetectorLabel->Lines.Add(FText::Format(LOCTEXT("HeardFrom", "{0} from {1}"),
				DescribeActiveDetection(ESense::Hearing, LastHeard->Payload.Value), FText::FromString(ResolveLabel(Provider, SourceId, ResolveName))).ToString());
		}
	});

	Provider.EnumerateParticipants([&](uint64 ObjectId, const FParticipantRecord& Participant)
	{
		if (!IsAlive(ObjectId) || !Selected(ObjectId))
		{
			return;
		}

		const TOptional<FPoseSample> Pose = Provider.FindInterpolatedPose(ObjectId, ScrubTime);
		const FConeSample* Cone = Provider.FindCone(ObjectId, ScrubTime);
		if (Cone != nullptr && Pose.IsSet())
		{
			FSightConeDrawData& ConeData = OutFrame.Cones.AddDefaulted_GetRef();
			ConeData.ConeToWorld = FTransform(Pose->Rotation, Pose->Location);
			ConeData.HalfAngle = Cone->HalfAngle;
			ConeData.LoseHalfAngle = Cone->LoseHalfAngle;
			ConeData.Range = Cone->Range;
			ConeData.LoseRange = Cone->LoseRange;
			ConeData.NearClipRadius = Cone->NearClipRadius;
			ConeData.bAlert = AlertDetectors.Contains(ObjectId);
		}

		const FVolumeSample* Volume = Provider.FindVolume(ObjectId, ScrubTime);
		if (Volume != nullptr)
		{
			FVolumeDrawData VolumeData;
			if (MakeVolumeDrawData(*Volume, VolumeData, OutFrame.Lines))
			{
				OutFrame.Volumes.Add(MoveTemp(VolumeData));
			}
		}

		if (Pose.IsSet() && !DetectedEmitters.Contains(ObjectId))
		{
			const bool bDetector = Cone != nullptr || (Volume != nullptr && Volume->bDetector) || Provider.HasDetectorData(ObjectId);
			OutFrame.Markers.Add({ Pose->Location, bDetector ? DetectorMarkerColor : EmitterMarkerColor, bDetector ? DetectorMarkerSize : EmitterMarkerSize, 0.f });
		}
	});

	for (const TPair<uint64, FDetectedEmitter>& Pair : DetectedEmitters)
	{
		const FDetectedEmitter& Detected = Pair.Value;
		OutFrame.Markers.Add({ Detected.Location, Detected.Color, DetectedMarkerSize, DetectedRingRadius });

		FOverlayLabel& Label = OutFrame.Labels.AddDefaulted_GetRef();
		Label.Location = Detected.Location;
		Label.Color = Detected.Color;
		for (const FDetectionState& State : Detected.States)
		{
			Label.Lines.Add(Detected.States.Num() > 1
				? FText::Format(LOCTEXT("StateByDetector", "{0} ({1})"), State.Text, FText::FromString(ResolveLabel(Provider, State.DetectorId, ResolveName))).ToString()
				: State.Text.ToString());
		}
		Label.Lines.Add(ResolveLabel(Provider, Pair.Key, ResolveName));
	}

	if (bDrawNoises)
	{
		// A pawn makes a noise almost every frame. Each instigator gets one ripple per time slot of NoiseRippleSpacingSeconds.
		// The slots are fixed in recording time. A ripple keeps growing while the scrub time moves.
		TMap<TPair<uint64, int64>, const FEngineNoise*> RippleBySlot;
		Provider.EnumerateEngineNoises(ScrubTime - NoiseRingSeconds, ScrubTime, [&RippleBySlot, &Selected, &NoisesHeardBySelected, ScrubTime](const FEngineNoise& Noise)
		{
			const double Age = ScrubTime - Noise.Time;
			if (Age < 0.0 || Age >= NoiseRingSeconds || (!Selected(Noise.InstigatorEntityId) && !NoisesHeardBySelected.Contains(&Noise)))
			{
				return;
			}
			const TPair<uint64, int64> Slot(Noise.InstigatorEntityId, FMath::FloorToInt64(Noise.Time / NoiseRippleSpacingSeconds));
			const FEngineNoise*& Ripple = RippleBySlot.FindOrAdd(Slot, nullptr);
			// The first noise of the slot draws it, unless a later one in the slot was heard.
			if (Ripple == nullptr || (Ripple->DetectorsReached == 0 && Noise.DetectorsReached > 0))
			{
				Ripple = &Noise;
			}
		});
		const FColor HearingColor = GetSenseColor(ESense::Hearing).ToFColor(true);
		for (const TPair<TPair<uint64, int64>, const FEngineNoise*>& Pair : RippleBySlot)
		{
			const FEngineNoise& Noise = *Pair.Value;
			const double Age = ScrubTime - Noise.Time;
			const float Progress = static_cast<float>(Age / NoiseRingSeconds);
			const FColor Color = WithFade(Noise.DetectorsReached > 0 ? HearingColor : NoiseRippleColor, 1.f - Progress);
			OutFrame.NoiseRings.Add({ Noise.Location, Noise.Reach * Progress, Color, NoiseRingThickness * (1.f - Progress), Age });
		}
		OutFrame.NoiseRings.Sort([](const FNoiseRingDrawData& Lhs, const FNoiseRingDrawData& Rhs) { return Lhs.Age < Rhs.Age; });
		if (OutFrame.NoiseRings.Num() > MaxNoiseRings)
		{
			OutFrame.NoiseRings.SetNum(MaxNoiseRings);
		}
	}

	// Detectors on one entity share its location, such as a sight and a hearing detector. Their labels are stacked so they do not overlap.
	TMap<FIntVector, int32> LinesAbove;
	for (FOverlayLabel& Label : OutFrame.Labels)
	{
		if (Label.bAbove)
		{
			int32& Lines = LinesAbove.FindOrAdd(FIntVector(FMath::RoundToInt(Label.Location.X), FMath::RoundToInt(Label.Location.Y), FMath::RoundToInt(Label.Location.Z)), 0);
			Label.StackedLines = Lines;
			Lines += Label.Lines.Num();
		}
	}
}

} // namespace UE::VersePerception::Editor

#undef LOCTEXT_NAMESPACE
