// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PerceptionTraceTimeline.h"

#define LOCTEXT_NAMESPACE "PerceptionTraceTimeline"

namespace UE::VersePerception::Editor
{

namespace PerceptionTraceTimelineLocals
{
	/** Formats a world position to the nearest centimeter. */
	FText FormatPosition(const FVector& Position)
	{
		return FText::FromString(FString::Printf(TEXT("(%.0f, %.0f, %.0f)"), Position.X, Position.Y, Position.Z));
	}

	/** Label of a delivery decision. */
	FText GetDecisionType(const FDeliveryDecision& Decision)
	{
		if (!Decision.bDelivered)
		{
			return LOCTEXT("Filtered", "Filtered");
		}
		return Decision.State == EState::Instant ? LOCTEXT("DeliveredInstant", "Delivered (Instant)") : LOCTEXT("Delivered", "Delivered");
	}
}

FLinearColor GetSenseColor(ESense Sense)
{
	switch (Sense)
	{
	case ESense::Sight:
		return FLinearColor(FColor(255, 220, 0));
	case ESense::Hearing:
		return FLinearColor(FColor(190, 130, 255));
	case ESense::Touch:
		return FLinearColor(FColor(255, 130, 40));
	default:
		return FLinearColor(FColor(0, 230, 255));
	}
}

FLinearColor GetDeliveredColor()
{
	return FLinearColor(FColor(40, 220, 60));
}

FLinearColor GetFilteredColor()
{
	return FLinearColor(FColor(128, 128, 128));
}

FText GetSenseDisplayName(TOptional<ESense> Sense)
{
	if (!Sense.IsSet())
	{
		return LOCTEXT("UnknownSense", "Perception");
	}
	switch (Sense.GetValue())
	{
	case ESense::Sight:
		return LOCTEXT("Sight", "Sight");
	case ESense::Hearing:
		return LOCTEXT("Hearing", "Hearing");
	case ESense::Touch:
		return LOCTEXT("Touch", "Touch");
	default:
		return LOCTEXT("Spatial", "Spatial");
	}
}

FText GetStateDisplayName(EState State)
{
	switch (State)
	{
	case EState::Active:
		return LOCTEXT("StateActive", "Active");
	case EState::Inactive:
		return LOCTEXT("StateInactive", "Inactive");
	default:
		return LOCTEXT("StateInstant", "Instant");
	}
}

FLinearColor GetAwarenessColor(TOptional<ESense> Sense)
{
	return Sense.IsSet() ? GetSenseColor(Sense.GetValue()) : FLinearColor(FColor(255, 150, 210));
}

FLinearColor GetForgottenColor()
{
	return FLinearColor(FColor(128, 128, 128));
}

FText GetAwarenessEventClassText(const FAwarenessRecord& Record)
{
	return Record.EventClass.IsEmpty() ? LOCTEXT("UnknownEventClass", "unknown event class") : FText::FromString(Record.EventClass);
}

FText GetAwarenessSourceName(const FAwarenessRecord& Record)
{
	return Record.Sense.IsSet() ? GetSenseDisplayName(Record.Sense) : GetAwarenessEventClassText(Record);
}

FString ResolveLabel(const FPerceptionTraceProvider& Provider, uint64 ObjectId, FObjectNameResolver ResolveFallback)
{
	const FString* Label = Provider.FindLabel(ObjectId);
	return Label != nullptr ? *Label : ResolveFallback(ObjectId);
}

FText DescribeActiveDetection(ESense Sense, float Value)
{
	FNumberFormattingOptions Options;
	const bool bValueKnown = Value >= 0.f;
	switch (Sense)
	{
	case ESense::Sight:
		Options.SetMinimumFractionalDigits(2).SetMaximumFractionalDigits(2);
		return bValueKnown ? FText::Format(LOCTEXT("SeenState", "Seen {0}"), FText::AsNumber(Value, &Options)) : LOCTEXT("SeenStateNoValue", "Seen");
	case ESense::Hearing:
		Options.SetMinimumFractionalDigits(1).SetMaximumFractionalDigits(1);
		return bValueKnown ? FText::Format(LOCTEXT("HeardState", "Heard {0} dB"), FText::AsNumber(Value, &Options)) : LOCTEXT("HeardStateNoValue", "Heard");
	case ESense::Touch:
		return LOCTEXT("TouchingState", "Touching");
	default:
		return LOCTEXT("InsideState", "Inside");
	}
}

FText DescribeHearingInstantSource(const FPerceptionTraceProvider& Provider, uint64 EmitterId, double Time, FObjectNameResolver ResolveName)
{
	const FEngineNoise* Noise = Provider.FindEngineNoise(EmitterId, Time);
	if (Noise == nullptr)
	{
		return LOCTEXT("EmittedByVerse", " \u2014 emitted by Verse");
	}
	FNumberFormattingOptions Options;
	Options.SetMaximumFractionalDigits(0);
	const FText Instigator = FText::FromString(ResolveLabel(Provider, Noise->InstigatorEntityId, ResolveName));
	return Noise->bDefaultReach
		? FText::Format(LOCTEXT("EngineNoiseDefaultReach", " \u2014 engine noise from {0}, reach {1} cm (default reach)"), Instigator, FText::AsNumber(Noise->Reach, &Options))
		: FText::Format(LOCTEXT("EngineNoise", " \u2014 engine noise from {0}, reach {1} cm"), Instigator, FText::AsNumber(Noise->Reach, &Options));
}

FText DescribePayload(ESense Sense, const FDetectionPayload& Payload, const FString& DetectedEntityName)
{
	using namespace PerceptionTraceTimelineLocals;

	FTextBuilder Builder;
	Builder.AppendLineFormat(LOCTEXT("DetectedEntity", "Detected entity: {0}"), FText::FromString(DetectedEntityName));
	if (Sense == ESense::Sight)
	{
		if (Payload.Value >= 0.f)
		{
			Builder.AppendLineFormat(LOCTEXT("Clarity", "Clarity: {0}"), FText::AsNumber(Payload.Value));
		}
	}
	else if (Sense == ESense::Hearing)
	{
		if (Payload.Value >= 0.f)
		{
			Builder.AppendLineFormat(LOCTEXT("Loudness", "Loudness: {0}"), FText::AsNumber(Payload.Value));
		}
	}
	Builder.AppendLineFormat(LOCTEXT("Position", "Position: {0}"), FormatPosition(Payload.Position));
	Builder.AppendLineFormat(LOCTEXT("DetectorPosition", "Detector position: {0}"), FormatPosition(Payload.DetectorPosition));
	return Builder.ToText();
}

void BuildEmitterTimeline(const FPerceptionTraceProvider& Provider, uint64 DetectorId, uint64 EmitterId, double StartTime, double EndTime, double RecordingEnd,
	FObjectNameResolver ResolveName, FTimelineRow& OutRow)
{
	using namespace PerceptionTraceTimelineLocals;

	OutRow.Points.Reset();
	OutRow.Windows.Reset();

	Provider.EnumerateSpans(DetectorId, EmitterId, StartTime, EndTime, [&OutRow, &ResolveName, RecordingEnd](const FDetectionSpan& Span)
	{
		const FString EntityName = ResolveName(Span.DetectedEntityId);
		FTextBuilder Description;
		Description.AppendLine(DescribePayload(Span.Sense, Span.StartPayload, EntityName));
		if (Span.EndPayload.IsSet())
		{
			Description.AppendLine(LOCTEXT("AtInactive", "At Inactive:"));
			Description.AppendLine(DescribePayload(Span.Sense, Span.EndPayload.GetValue(), EntityName));
		}
		else if (Span.EndTime.IsSet())
		{
			Description.AppendLine(LOCTEXT("ClosedByReset", "Closed by a detections reset."));
		}

		FTimelineWindow& Window = OutRow.Windows.AddDefaulted_GetRef();
		Window.StartTime = Span.StartTime;
		Window.EndTime = Span.EndTime.Get(FMath::Max(RecordingEnd, Span.StartTime));
		Window.Type = LOCTEXT("ActiveWindow", "Active");
		Window.Description = Description.ToText();
		Window.Color = GetSenseColor(Span.Sense);
	});

	Provider.EnumerateInstants(DetectorId, EmitterId, StartTime, EndTime, [&OutRow, &ResolveName, &Provider](const FDetectionInstant& Instant)
	{
		FTimelinePoint& Point = OutRow.Points.AddDefaulted_GetRef();
		Point.Time = Instant.Time;
		Point.Type = Instant.Sense == ESense::Hearing
			? FText::Format(LOCTEXT("HearingInstantPoint", "Instant{0}"), DescribeHearingInstantSource(Provider, Instant.EmitterId, Instant.Time, ResolveName))
			: LOCTEXT("InstantPoint", "Instant");
		Point.Description = DescribePayload(Instant.Sense, Instant.Payload, ResolveName(Instant.DetectedEntityId));
		Point.Color = GetSenseColor(Instant.Sense);
	});

	Provider.EnumerateDecisions(DetectorId, EmitterId, {}, StartTime, EndTime, [&OutRow, &ResolveName](const FDeliveryDecision& Decision)
	{
		if (Decision.bDelivered && Decision.State == EState::Inactive)
		{
			return;
		}
		FTimelinePoint& Point = OutRow.Points.AddDefaulted_GetRef();
		Point.Time = Decision.Time;
		Point.Type = GetDecisionType(Decision);
		Point.Description = FText::Format(LOCTEXT("DecisionReceiver", "Receiver: {0}"), FText::FromString(ResolveName(Decision.ReceiverId)));
		Point.Color = Decision.bDelivered ? GetDeliveredColor() : GetFilteredColor();
	});

	OutRow.Points.StableSort([](const FTimelinePoint& Lhs, const FTimelinePoint& Rhs) { return Lhs.Time < Rhs.Time; });
}

void BuildReceiverTimeline(const FPerceptionTraceProvider& Provider, uint64 DetectorId, uint64 EmitterId, uint64 ReceiverId, double StartTime, double EndTime, double RecordingEnd,
	FTimelineRow& OutRow)
{
	using namespace PerceptionTraceTimelineLocals;

	OutRow.Points.Reset();
	OutRow.Windows.Reset();

	Provider.EnumerateDeliverySpans(DetectorId, EmitterId, ReceiverId, StartTime, EndTime, [&OutRow, RecordingEnd](const FDeliverySpan& Span)
	{
		FTimelineWindow& Window = OutRow.Windows.AddDefaulted_GetRef();
		Window.StartTime = Span.StartTime;
		Window.EndTime = Span.EndTime.Get(FMath::Max(RecordingEnd, Span.StartTime));
		Window.Type = LOCTEXT("HeldWindow", "Delivered");
		Window.Color = GetDeliveredColor();
	});

	Provider.EnumerateDecisions(DetectorId, EmitterId, ReceiverId, StartTime, EndTime, [&OutRow](const FDeliveryDecision& Decision)
	{
		if (!Decision.bDelivered || Decision.State != EState::Instant)
		{
			return;
		}
		FTimelinePoint& Point = OutRow.Points.AddDefaulted_GetRef();
		Point.Time = Decision.Time;
		Point.Type = GetDecisionType(Decision);
		Point.Color = GetDeliveredColor();
	});
}

TArray<TPair<uint64, uint64>> GetReceiverSources(const FPerceptionTraceProvider& Provider, uint64 ReceiverId)
{
	TArray<TPair<uint64, uint64>> Sources;
	if (const TSet<TPair<uint64, uint64>>* SourceSet = Provider.FindReceiverSources(ReceiverId))
	{
		Sources = SourceSet->Array();
	}
	Sources.Sort([](const TPair<uint64, uint64>& Lhs, const TPair<uint64, uint64>& Rhs)
	{
		return Lhs.Key != Rhs.Key ? Lhs.Key < Rhs.Key : Lhs.Value < Rhs.Value;
	});
	return Sources;
}

TArray<FDeliveryTarget> GetReceiverTargets(const FPerceptionTraceProvider& Provider, uint64 ReceiverId)
{
	TArray<FDeliveryTarget> Targets;
	for (const TPair<uint64, uint64>& Source : GetReceiverSources(Provider, ReceiverId))
	{
		const FDetectorRecord* Detector = Provider.FindDetector(Source.Key);
		const TOptional<ESense> Sense = Detector != nullptr ? Detector->Sense : TOptional<ESense>();
		FDeliveryTarget* Target = Targets.FindByPredicate([&Source](const FDeliveryTarget& Candidate) { return Candidate.EmitterId == Source.Value; });
		if (Target == nullptr)
		{
			Target = &Targets.AddDefaulted_GetRef();
			Target->EmitterId = Source.Value;
		}
		Target->Senses.AddUnique(Sense);
	}

	for (FDeliveryTarget& Target : Targets)
	{
		Target.Senses.Sort([](const TOptional<ESense>& Lhs, const TOptional<ESense>& Rhs)
		{
			const int32 LhsOrder = Lhs.IsSet() ? static_cast<int32>(Lhs.GetValue()) : MAX_int32;
			const int32 RhsOrder = Rhs.IsSet() ? static_cast<int32>(Rhs.GetValue()) : MAX_int32;
			return LhsOrder < RhsOrder;
		});
	}
	Targets.Sort([](const FDeliveryTarget& Lhs, const FDeliveryTarget& Rhs) { return Lhs.EmitterId < Rhs.EmitterId; });
	return Targets;
}

void BuildReceiverSenseTimeline(const FPerceptionTraceProvider& Provider, uint64 ReceiverId, uint64 EmitterId, TOptional<ESense> Sense, double StartTime, double EndTime, double RecordingEnd,
	FObjectNameResolver ResolveName, FTimelineRow& OutRow)
{
	OutRow.Points.Reset();
	OutRow.Windows.Reset();

	for (const TPair<uint64, uint64>& Source : GetReceiverSources(Provider, ReceiverId))
	{
		const FDetectorRecord* Detector = Provider.FindDetector(Source.Key);
		if (Source.Value != EmitterId || Detector == nullptr || Detector->Sense != Sense)
		{
			continue;
		}

		FTimelineRow DetectorRow;
		BuildReceiverTimeline(Provider, Source.Key, EmitterId, ReceiverId, StartTime, EndTime, RecordingEnd, DetectorRow);
		const FText From = FText::Format(LOCTEXT("FromDetector", "From {0}"), FText::FromString(ResolveLabel(Provider, Source.Key, ResolveName)));
		for (FTimelineWindow& Window : DetectorRow.Windows)
		{
			Window.Description = From;
			OutRow.Windows.Add(MoveTemp(Window));
		}
		for (FTimelinePoint& Point : DetectorRow.Points)
		{
			Point.Description = From;
			OutRow.Points.Add(MoveTemp(Point));
		}
	}

	OutRow.Points.StableSort([](const FTimelinePoint& Lhs, const FTimelinePoint& Rhs) { return Lhs.Time < Rhs.Time; });
}

void BuildAwarenessTimeline(const FPerceptionTraceProvider& Provider, uint64 ReceiverId, uint64 DetectedEntityId, double StartTime, double EndTime, double RecordingEnd, FTimelineRow& OutRow)
{
	OutRow.Points.Reset();
	OutRow.Windows.Reset();

	const FAwarenessReceiverRecord* Receiver = Provider.FindAwareness(ReceiverId);
	if (Receiver == nullptr)
	{
		return;
	}

	Provider.EnumerateAwarenessRecords(ReceiverId, DetectedEntityId, StartTime, EndTime, [&OutRow, RecordingEnd](const FAwarenessRecord& Record)
	{
		const FText EventClass = GetAwarenessEventClassText(Record);
		const FLinearColor Color = GetAwarenessColor(Record.Sense);
		const FLinearColor RetainedColor = (Color * 0.4f).CopyWithNewOpacity(1.f);
		const FText DetectedType = FText::Format(LOCTEXT("DetectedWindow", "Detected by {0}"), GetAwarenessSourceName(Record));
		const FText RetainedDescription = FText::Format(LOCTEXT("RetainedDescription", "{0}\nKnown, not detected"), EventClass);

		auto AddRetained = [&OutRow, &RetainedDescription, &RetainedColor](double From, double To)
		{
			if (To > From)
			{
				OutRow.Windows.Add({ From, To, LOCTEXT("RetainedWindow", "Retained"), RetainedDescription, RetainedColor });
			}
		};

		double Cursor = Record.KnownStart;
		for (const FAwarenessDetectedSpan& Span : Record.DetectedSpans)
		{
			AddRetained(Cursor, Span.StartTime);
			const double SpanEnd = Span.EndTime.Get(FMath::Max(RecordingEnd, Span.StartTime));
			OutRow.Windows.Add({ Span.StartTime, SpanEnd, DetectedType, EventClass, Color });
			Cursor = SpanEnd;
		}
		AddRetained(Cursor, Record.ForgottenTime.Get(FMath::Max(RecordingEnd, Record.KnownStart)));

		for (const FAwarenessReceivedPoint& Received : Record.Received)
		{
			OutRow.Points.Add({ Received.Time, FText::Format(LOCTEXT("ReceivedPoint", "Received {0}"), GetStateDisplayName(Received.State)), EventClass, Color });
		}
		if (Record.bForgottenByReset && Record.ForgottenTime.IsSet())
		{
			OutRow.Points.Add({ Record.ForgottenTime.GetValue(), LOCTEXT("ResetPoint", "Reset"), EventClass, GetForgottenColor() });
		}
	});

	for (const FAwarenessEvent& Event : Receiver->Events)
	{
		if (Event.Kind == EAwarenessKind::Forgot && Event.DetectedEntityId == DetectedEntityId && Event.Time >= StartTime && Event.Time <= EndTime && Receiver->Records.IsValidIndex(Event.RecordIndex))
		{
			OutRow.Points.Add({ Event.Time, LOCTEXT("ForgotPoint", "Forgot"), GetAwarenessEventClassText(Receiver->Records[Event.RecordIndex]), GetForgottenColor() });
		}
	}
	for (const FAwarenessEntityForget& Forget : Receiver->EntityForgets)
	{
		if (Forget.DetectedEntityId == DetectedEntityId && Forget.Time >= StartTime && Forget.Time <= EndTime)
		{
			OutRow.Points.Add({ Forget.Time, LOCTEXT("ForgotEntityPoint", "Forgot entity"), LOCTEXT("ForgotEntityDescription", "No longer knows this entity"), GetForgottenColor() });
		}
	}

	OutRow.Points.StableSort([](const FTimelinePoint& Lhs, const FTimelinePoint& Rhs) { return Lhs.Time < Rhs.Time; });
}

} // namespace UE::VersePerception::Editor

#undef LOCTEXT_NAMESPACE
