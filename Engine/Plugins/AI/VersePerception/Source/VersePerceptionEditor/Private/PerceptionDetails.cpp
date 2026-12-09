// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PerceptionDetails.h"

#include "Common/ProviderLock.h"
#include "Containers/Map.h"

#define LOCTEXT_NAMESPACE "PerceptionDetails"

namespace UE::VersePerception::Editor
{

namespace PerceptionDetailsLocals
{
	/** Color of an Inactive or reset in the recent events. */
	const FLinearColor EndedColor(0.6f, 0.6f, 0.6f);

	/** A number formatted with Digits fractional digits. */
	FText FormatNumber(double Value, int32 Digits)
	{
		FNumberFormattingOptions Options;
		Options.SetMinimumFractionalDigits(Digits).SetMaximumFractionalDigits(Digits);
		return FText::AsNumber(Value, &Options);
	}

	/** An offered detection's payload, or a line saying the detector recorded none. */
	FText DescribeOfferedPayload(const FPerceptionTraceProvider& Provider, TOptional<ESense> Sense, uint64 DetectedEntityId, const TOptional<FDetectionPayload>& Payload, FObjectNameResolver ResolveName)
	{
		if (!Payload.IsSet() || !Sense.IsSet())
		{
			return LOCTEXT("NoPayload", "No payload recorded");
		}
		return DescribePayload(Sense.GetValue(), Payload.GetValue(), ResolveLabel(Provider, DetectedEntityId, ResolveName));
	}

	/** Lines describing the detector's recorded cone or volume at ScrubTime. */
	void AppendShapeLines(const FPerceptionTraceProvider& Provider, uint64 DetectorId, TOptional<ESense> Sense, double ScrubTime, TArray<FText>& OutLines)
	{
		if (!Sense.IsSet() || Sense.GetValue() == ESense::Touch)
		{
			return;
		}

		if (Sense.GetValue() == ESense::Sight)
		{
			const FConeSample* Cone = Provider.FindCone(DetectorId, ScrubTime);
			if (Cone == nullptr)
			{
				OutLines.Add(LOCTEXT("NoCone", "No cone recorded at this time"));
				return;
			}
			OutLines.Add(FText::Format(LOCTEXT("ConeAcquire", "Acquire: {0} deg half-angle, {1} cm range"),
				FormatNumber(FMath::RadiansToDegrees(Cone->HalfAngle), 1), FormatNumber(Cone->Range, 0)));
			OutLines.Add(FText::Format(LOCTEXT("ConeKeep", "Keep in sight: {0} deg half-angle, {1} cm range"),
				FormatNumber(FMath::RadiansToDegrees(Cone->LoseHalfAngle), 1), FormatNumber(Cone->LoseRange, 0)));
			OutLines.Add(FText::Format(LOCTEXT("ConeNearClip", "Near clip: {0} cm"), FormatNumber(Cone->NearClipRadius, 0)));
			return;
		}

		const FVolumeSample* Volume = Provider.FindVolume(DetectorId, ScrubTime);
		if (Volume == nullptr)
		{
			OutLines.Add(LOCTEXT("NoVolume", "No volume recorded at this time"));
		}
		else
		{
			OutLines.Add(Volume->bQueryable ? LOCTEXT("QueryableVolume", "Volume recorded, tested against its collision") : LOCTEXT("AabbVolume", "Volume recorded, tested against its bounds"));
		}
	}
}

void BuildDetectorDetails(const FPerceptionTraceProvider& Provider, uint64 DetectorId, TOptional<uint64> EmitterId, double ScrubTime, FObjectNameResolver ResolveName, FDetectorDetails& OutDetails)
{
	using namespace PerceptionDetailsLocals;

	OutDetails = FDetectorDetails();
	const FDetectorRecord* Detector = Provider.FindDetector(DetectorId);
	const TOptional<ESense> Sense = Detector != nullptr ? Detector->Sense : TOptional<ESense>();
	OutDetails.Title = FText::Format(LOCTEXT("Title", "{0} \u2014 {1}"), FText::FromString(ResolveLabel(Provider, DetectorId, ResolveName)), GetSenseDisplayName(Sense));
	AppendShapeLines(Provider, DetectorId, Sense, ScrubTime, OutDetails.ShapeLines);
	if (Detector == nullptr)
	{
		return;
	}

	auto PassesEmitter = [&EmitterId](uint64 Candidate) { return !EmitterId.IsSet() || EmitterId.GetValue() == Candidate; };
	auto Label = [&Provider, &ResolveName](uint64 ObjectId) { return FText::FromString(ResolveLabel(Provider, ObjectId, ResolveName)); };

	for (const FDetectionSpan& Span : Detector->Spans)
	{
		if (!PassesEmitter(Span.EmitterId))
		{
			continue;
		}

		const FLinearColor SenseColor = GetSenseColor(Span.Sense);
		if (Span.ContainsTime(ScrubTime))
		{
			OutDetails.ActiveLines.Add(FText::Format(LOCTEXT("ActiveLine", "{0}, active since {1} s\n{2}"),
				Label(Span.EmitterId), FormatNumber(Span.StartTime, 3), DescribePayload(Span.Sense, Span.StartPayload, ResolveLabel(Provider, Span.DetectedEntityId, ResolveName))));
		}
		if (Span.StartTime <= ScrubTime)
		{
			OutDetails.RecentEvents.Add({ Span.StartTime, FText::Format(LOCTEXT("ActiveEvent", "Active: {0} ({1})"), Label(Span.EmitterId), DescribeActiveDetection(Span.Sense, Span.StartPayload.Value)), SenseColor });
		}
		if (Span.EndTime.IsSet() && Span.EndTime.GetValue() <= ScrubTime)
		{
			const FText Format = Span.EndPayload.IsSet() ? LOCTEXT("InactiveEvent", "Inactive: {0}") : LOCTEXT("ResetEvent", "Reset: {0}");
			OutDetails.RecentEvents.Add({ Span.EndTime.GetValue(), FText::Format(Format, Label(Span.EmitterId)), EndedColor });
		}
	}

	for (const FDetectionInstant& Instant : Detector->Instants)
	{
		if (PassesEmitter(Instant.EmitterId) && Instant.Time <= ScrubTime)
		{
			const FText Source = Instant.Sense == ESense::Hearing ? DescribeHearingInstantSource(Provider, Instant.EmitterId, Instant.Time, ResolveName) : FText::GetEmpty();
			OutDetails.RecentEvents.Add({ Instant.Time, FText::Format(LOCTEXT("InstantEvent", "Instant: {0} ({1}){2}"), Label(Instant.EmitterId), DescribeActiveDetection(Instant.Sense, Instant.Payload.Value), Source), GetSenseColor(Instant.Sense) });
		}
	}

	TMap<TTuple<uint64, int64, uint64>, bool> Holding;
	TMap<uint64, TSet<int64>> ReceiverSubscriptions;
	for (const FDeliveryDecision& Decision : Detector->Decisions)
	{
		if (!PassesEmitter(Decision.EmitterId))
		{
			continue;
		}
		Holding.FindOrAdd(MakeTuple(Decision.ReceiverId, Decision.SubscriptionId, Decision.EmitterId), false);
		ReceiverSubscriptions.FindOrAdd(Decision.ReceiverId).Add(Decision.SubscriptionId);
		if (Decision.Time <= ScrubTime)
		{
			const FText State = GetStateDisplayName(Decision.State);
			const FText Format = Decision.bDelivered ? LOCTEXT("DeliveredEvent", "Delivered {0} of {1} to {2}") : LOCTEXT("FilteredEvent", "Filtered {0} of {1} for {2}");
			OutDetails.RecentEvents.Add({ Decision.Time, FText::Format(Format, State, Label(Decision.EmitterId), Label(Decision.ReceiverId)), Decision.bDelivered ? GetDeliveredColor() : GetFilteredColor() });
		}
	}
	for (const FDeliverySpan& Span : Detector->DeliverySpans)
	{
		if (!PassesEmitter(Span.EmitterId))
		{
			continue;
		}
		bool& bHolding = Holding.FindOrAdd(MakeTuple(Span.ReceiverId, Span.SubscriptionId, Span.EmitterId), false);
		ReceiverSubscriptions.FindOrAdd(Span.ReceiverId).Add(Span.SubscriptionId);
		bHolding |= Span.StartTime <= ScrubTime && (!Span.EndTime.IsSet() || ScrubTime < Span.EndTime.GetValue());
	}

	OutDetails.RecentEvents.StableSort([](const FDetailsEvent& Lhs, const FDetailsEvent& Rhs) { return Lhs.Time > Rhs.Time; });
	if (OutDetails.RecentEvents.Num() > MaxRecentDetailEvents)
	{
		OutDetails.RecentEvents.SetNum(MaxRecentDetailEvents);
	}

	/** One deliveries line with the labels it sorts by. */
	struct FDeliveryLine
	{
		/** Receiver label, with the subscription when the receiver has several. */
		FString Receiver;

		/** Emitter label. */
		FString Emitter;

		/** Whether the receiver holds an Active for the emitter. */
		bool bHolding = false;
	};
	TArray<FDeliveryLine> Lines;
	for (const TPair<TTuple<uint64, int64, uint64>, bool>& Pair : Holding)
	{
		const uint64 ReceiverId = Pair.Key.Get<0>();
		FDeliveryLine& Line = Lines.AddDefaulted_GetRef();
		Line.Receiver = ResolveLabel(Provider, ReceiverId, ResolveName);
		if (ReceiverSubscriptions.FindChecked(ReceiverId).Num() > 1)
		{
			Line.Receiver = FText::Format(LOCTEXT("ReceiverSubscription", "{0} (subscription {1})"), FText::FromString(Line.Receiver), FText::AsNumber(Pair.Key.Get<1>())).ToString();
		}
		Line.Emitter = ResolveLabel(Provider, Pair.Key.Get<2>(), ResolveName);
		Line.bHolding = Pair.Value;
	}
	Lines.Sort([](const FDeliveryLine& Lhs, const FDeliveryLine& Rhs) { return Lhs.Receiver != Rhs.Receiver ? Lhs.Receiver < Rhs.Receiver : Lhs.Emitter < Rhs.Emitter; });
	for (const FDeliveryLine& Line : Lines)
	{
		const FText Format = Line.bHolding ? LOCTEXT("Holding", "{0}: holds an Active for {1}") : LOCTEXT("NotHolding", "{0}: holds nothing for {1}");
		OutDetails.DeliveryLines.Add(FText::Format(Format, FText::FromString(Line.Receiver), FText::FromString(Line.Emitter)));
	}
}

FDetailsContent MakeDetectorContent(const FDetectorDetails& Details, double ScrubTime)
{
	FDetailsContent Content;
	Content.Title = Details.Title;
	Content.TitleLines = Details.ShapeLines;

	FDetailsSection& Active = Content.Sections.AddDefaulted_GetRef();
	Active.Heading = FText::Format(LOCTEXT("ActiveHeading", "Active at {0} s"), FText::AsNumber(ScrubTime));
	Active.EmptyText = LOCTEXT("NothingActive", "Nothing active at this time");
	Active.Lines = Details.ActiveLines;

	FDetailsSection& Recent = Content.Sections.AddDefaulted_GetRef();
	Recent.Heading = LOCTEXT("RecentHeading", "Recent events");
	Recent.EmptyText = LOCTEXT("NoEvents", "No events yet");
	Recent.Events = Details.RecentEvents;

	FDetailsSection& Deliveries = Content.Sections.AddDefaulted_GetRef();
	Deliveries.Heading = LOCTEXT("DeliveriesHeading", "Deliveries");
	Deliveries.EmptyText = LOCTEXT("NoDeliveries", "No deliveries recorded");
	Deliveries.Lines = Details.DeliveryLines;
	return Content;
}

void BuildReceiverDetails(const FPerceptionTraceProvider& Provider, uint64 ReceiverId, const FReceiverDetailsFilter& Filter, double ScrubTime, FObjectNameResolver ResolveName, FReceiverDetails& OutDetails)
{
	using namespace PerceptionDetailsLocals;

	OutDetails = FReceiverDetails();
	auto Label = [&Provider, &ResolveName](uint64 ObjectId) { return FText::FromString(ResolveLabel(Provider, ObjectId, ResolveName)); };

	if (!Filter.EmitterId.IsSet())
	{
		OutDetails.Title = FText::Format(LOCTEXT("ReceiverTitle", "{0} \u2014 deliveries received"), Label(ReceiverId));
	}
	else if (Filter.bFilterSense)
	{
		OutDetails.Title = FText::Format(LOCTEXT("ReceiverTargetSenseTitle", "{0} \u2014 {1} deliveries about {2}"), Label(ReceiverId), GetSenseDisplayName(Filter.Sense), Label(Filter.EmitterId.GetValue()));
	}
	else
	{
		OutDetails.Title = FText::Format(LOCTEXT("ReceiverTargetTitle", "{0} \u2014 deliveries about {1}"), Label(ReceiverId), Label(Filter.EmitterId.GetValue()));
	}

	const TSet<TPair<uint64, uint64>>* Sources = Provider.FindReceiverSources(ReceiverId);
	if (Sources == nullptr)
	{
		return;
	}

	auto PassesEmitter = [&Filter](uint64 Candidate) { return !Filter.EmitterId.IsSet() || Filter.EmitterId.GetValue() == Candidate; };
	TArray<uint64> DetectorIds;
	for (const TPair<uint64, uint64>& Source : *Sources)
	{
		if (PassesEmitter(Source.Value))
		{
			DetectorIds.AddUnique(Source.Key);
		}
	}
	DetectorIds.Sort();

	/** A subscription line with the label and id it sorts by. */
	struct FSubscriptionLine
	{
		/** Detector label. */
		FString Detector;

		/** The receiver's subscription id. */
		int64 SubscriptionId = 0;

		/** The line as shown. */
		FText Text;
	};
	TArray<FSubscriptionLine> Subscriptions;
	TSet<TPair<uint64, int64>> SeenSubscriptions;

	for (const uint64 DetectorId : DetectorIds)
	{
		const FDetectorRecord* Detector = Provider.FindDetector(DetectorId);
		if (Detector == nullptr || (Filter.bFilterSense && Detector->Sense != Filter.Sense))
		{
			continue;
		}

		const FText SenseName = GetSenseDisplayName(Detector->Sense);
		const FText DetectorLabel = Label(DetectorId);
		const FLinearColor SenseColor = Detector->Sense.IsSet() ? GetSenseColor(Detector->Sense.GetValue()) : FLinearColor::Gray;
		auto NoteSubscription = [&](int64 SubscriptionId)
		{
			bool bAlreadySeen = false;
			SeenSubscriptions.Add(TPair<uint64, int64>(DetectorId, SubscriptionId), &bAlreadySeen);
			if (!bAlreadySeen)
			{
				Subscriptions.Add({ DetectorLabel.ToString(), SubscriptionId,
					FText::Format(LOCTEXT("SubscriptionLine", "Subscription {0} to {1} ({2})"), FText::AsNumber(SubscriptionId), DetectorLabel, SenseName) });
			}
		};

		for (const FDeliverySpan& Span : Detector->DeliverySpans)
		{
			if (Span.ReceiverId != ReceiverId || !PassesEmitter(Span.EmitterId))
			{
				continue;
			}
			NoteSubscription(Span.SubscriptionId);
			if (Span.StartTime <= ScrubTime && (!Span.EndTime.IsSet() || ScrubTime < Span.EndTime.GetValue()))
			{
				OutDetails.HeldLines.Add(FText::Format(LOCTEXT("HeldLine", "{0}, held since {1} s\nFrom {2} ({3}), subscription {4}\n{5}"),
					Label(Span.EmitterId), FormatNumber(Span.StartTime, 3), DetectorLabel, SenseName, FText::AsNumber(Span.SubscriptionId),
					DescribeOfferedPayload(Provider, Detector->Sense, Span.DetectedEntityId, Span.Payload, ResolveName)));
			}
		}

		for (const FDeliveryDecision& Decision : Detector->Decisions)
		{
			if (!Decision.bDelivered || Decision.ReceiverId != ReceiverId || !PassesEmitter(Decision.EmitterId))
			{
				continue;
			}
			NoteSubscription(Decision.SubscriptionId);
			if (Decision.Time <= ScrubTime)
			{
				const FText Source = Decision.State == EState::Instant && Detector->Sense == TOptional<ESense>(ESense::Hearing)
					? DescribeHearingInstantSource(Provider, Decision.EmitterId, Decision.Time, ResolveName) : FText::GetEmpty();
				OutDetails.RecentDeliveries.Add({ Decision.Time,
					FText::Format(LOCTEXT("DeliveredDecision", "Delivered {0} of {1}{6}\nFrom {2} ({3}), subscription {4}\n{5}"),
						GetStateDisplayName(Decision.State), Label(Decision.EmitterId), DetectorLabel, SenseName, FText::AsNumber(Decision.SubscriptionId),
						DescribeOfferedPayload(Provider, Detector->Sense, Decision.DetectedEntityId, Decision.Payload, ResolveName), Source),
					SenseColor });
			}
		}
	}

	Subscriptions.Sort([](const FSubscriptionLine& Lhs, const FSubscriptionLine& Rhs) { return Lhs.Detector != Rhs.Detector ? Lhs.Detector < Rhs.Detector : Lhs.SubscriptionId < Rhs.SubscriptionId; });
	for (FSubscriptionLine& Line : Subscriptions)
	{
		OutDetails.SubscriptionLines.Add(MoveTemp(Line.Text));
	}

	OutDetails.RecentDeliveries.StableSort([](const FDetailsEvent& Lhs, const FDetailsEvent& Rhs) { return Lhs.Time > Rhs.Time; });
	if (OutDetails.RecentDeliveries.Num() > MaxRecentDetailEvents)
	{
		OutDetails.RecentDeliveries.SetNum(MaxRecentDetailEvents);
	}
}

FDetailsContent MakeReceiverContent(const FReceiverDetails& Details, double ScrubTime)
{
	FDetailsContent Content;
	Content.Title = Details.Title;

	FDetailsSection& Subscriptions = Content.Sections.AddDefaulted_GetRef();
	Subscriptions.Heading = LOCTEXT("SubscriptionsHeading", "Subscriptions");
	Subscriptions.EmptyText = LOCTEXT("NoSubscriptions", "No deliveries recorded");
	Subscriptions.Lines = Details.SubscriptionLines;

	FDetailsSection& Held = Content.Sections.AddDefaulted_GetRef();
	Held.Heading = FText::Format(LOCTEXT("HeldHeading", "Held at {0} s"), FText::AsNumber(ScrubTime));
	Held.EmptyText = LOCTEXT("NothingHeld", "Holds nothing at this time");
	Held.Lines = Details.HeldLines;

	FDetailsSection& Recent = Content.Sections.AddDefaulted_GetRef();
	Recent.Heading = LOCTEXT("RecentDeliveriesHeading", "Recent deliveries");
	Recent.EmptyText = LOCTEXT("NoRecentDeliveries", "No deliveries yet");
	Recent.Events = Details.RecentDeliveries;
	return Content;
}

void BuildAwarenessDetails(const FPerceptionTraceProvider& Provider, uint64 ReceiverId, TOptional<uint64> DetectedEntityId, double ScrubTime, FObjectNameResolver ResolveName, FAwarenessDetails& OutDetails)
{
	using namespace PerceptionDetailsLocals;

	OutDetails = FAwarenessDetails();
	auto Label = [&Provider, &ResolveName](uint64 ObjectId) { return FText::FromString(ResolveLabel(Provider, ObjectId, ResolveName)); };
	OutDetails.Title = DetectedEntityId.IsSet()
		? FText::Format(LOCTEXT("AwarenessEntityTitle", "{0} \u2014 awareness of {1}"), Label(ReceiverId), Label(DetectedEntityId.GetValue()))
		: FText::Format(LOCTEXT("AwarenessTitle", "{0} \u2014 awareness"), Label(ReceiverId));

	const FAwarenessReceiverRecord* Receiver = Provider.FindAwareness(ReceiverId);
	if (Receiver == nullptr)
	{
		return;
	}

	auto PassesEntity = [&DetectedEntityId](uint64 Candidate) { return !DetectedEntityId.IsSet() || DetectedEntityId.GetValue() == Candidate; };
	auto WithEventClass = [](const FText& Line, const FAwarenessRecord& Record)
	{
		return Record.Sense.IsSet() ? FText::Format(LOCTEXT("AwareLineClass", "{0} ({1})"), Line, GetAwarenessEventClassText(Record)) : Line;
	};

	/** One detected entity's aware entry with the label it sorts by. */
	struct FAwareEntity
	{
		/** Detected entity id. */
		uint64 EntityId = 0;

		/** Detected entity label. */
		FString EntityLabel;

		/** One line per record known at the scrub time. */
		TArray<FText> RecordLines;
	};
	TArray<FAwareEntity> Entities;
	for (const FAwarenessRecord& Record : Receiver->Records)
	{
		if (!PassesEntity(Record.DetectedEntityId) || !Record.IsKnownAt(ScrubTime))
		{
			continue;
		}

		const FAwarenessDetectedSpan* Detected = Record.FindDetectedSpan(ScrubTime);
		const int32 LostIndex = Record.DetectedSpans.FindLastByPredicate([ScrubTime](const FAwarenessDetectedSpan& Span) { return Span.EndTime.IsSet() && Span.EndTime.GetValue() <= ScrubTime; });
		FText Line;
		if (Detected != nullptr)
		{
			Line = FText::Format(LOCTEXT("AwareDetected", "Detected by {0} since {1} s"), GetAwarenessSourceName(Record), FormatNumber(Detected->StartTime, 3));
		}
		else if (LostIndex != INDEX_NONE)
		{
			Line = FText::Format(LOCTEXT("AwareLost", "{0}: lost at {1} s, retained"), GetAwarenessSourceName(Record), FormatNumber(Record.DetectedSpans[LostIndex].EndTime.GetValue(), 3));
		}
		else if (Record.bLostAtBaseline)
		{
			Line = FText::Format(LOCTEXT("AwareLostAtBaseline", "{0}: lost before {1} s, retained"), GetAwarenessSourceName(Record), FormatNumber(Record.KnownStart, 3));
		}
		else
		{
			Line = FText::Format(LOCTEXT("AwareKnown", "{0}: known since {1} s, not detected"), GetAwarenessSourceName(Record), FormatNumber(Record.KnownStart, 3));
		}

		FAwareEntity* Entity = Entities.FindByPredicate([&Record](const FAwareEntity& Candidate) { return Candidate.EntityId == Record.DetectedEntityId; });
		if (Entity == nullptr)
		{
			Entity = &Entities.AddDefaulted_GetRef();
			Entity->EntityId = Record.DetectedEntityId;
			Entity->EntityLabel = ResolveLabel(Provider, Record.DetectedEntityId, ResolveName);
		}
		Entity->RecordLines.Add(WithEventClass(Line, Record));
	}

	Entities.Sort([](const FAwareEntity& Lhs, const FAwareEntity& Rhs) { return Lhs.EntityLabel != Rhs.EntityLabel ? Lhs.EntityLabel < Rhs.EntityLabel : Lhs.EntityId < Rhs.EntityId; });
	for (const FAwareEntity& Entity : Entities)
	{
		FTextBuilder Builder;
		Builder.AppendLine(Entity.EntityLabel);
		for (const FText& RecordLine : Entity.RecordLines)
		{
			Builder.AppendLine(RecordLine);
		}
		OutDetails.AwareLines.Add(Builder.ToText());
	}

	for (int32 Index = Receiver->Events.Num() - 1; Index >= 0; --Index)
	{
		const FAwarenessEvent& Event = Receiver->Events[Index];
		if (Event.bBaseline || Event.Time > ScrubTime || (Event.Kind != EAwarenessKind::Reset && !PassesEntity(Event.DetectedEntityId)))
		{
			continue;
		}

		const FAwarenessRecord* Record = Receiver->Records.IsValidIndex(Event.RecordIndex) ? &Receiver->Records[Event.RecordIndex] : nullptr;
		const FText EventClass = Record != nullptr ? GetAwarenessEventClassText(*Record) : FText::GetEmpty();
		const FLinearColor SenseColor = Record != nullptr ? GetAwarenessColor(Record->Sense) : GetForgottenColor();
		switch (Event.Kind)
		{
		case EAwarenessKind::Received:
			OutDetails.RecentEvents.Add({ Event.Time, FText::Format(LOCTEXT("ReceivedEvent", "Received {0} of {1} ({2})"), GetStateDisplayName(Event.State), Label(Event.DetectedEntityId), EventClass), SenseColor });
			break;
		case EAwarenessKind::Began:
			OutDetails.RecentEvents.Add({ Event.Time, FText::Format(LOCTEXT("BeganEvent", "Began detecting {0} ({1})"), Label(Event.DetectedEntityId), EventClass), SenseColor });
			break;
		case EAwarenessKind::Ended:
			OutDetails.RecentEvents.Add({ Event.Time, FText::Format(LOCTEXT("EndedEvent", "Stopped detecting {0} ({1})"), Label(Event.DetectedEntityId), EventClass), GetForgottenColor() });
			break;
		case EAwarenessKind::Forgot:
			OutDetails.RecentEvents.Add({ Event.Time, FText::Format(LOCTEXT("ForgotEvent", "Forgot {0} ({1})"), Label(Event.DetectedEntityId), EventClass), GetForgottenColor() });
			break;
		case EAwarenessKind::ForgotEntity:
			OutDetails.RecentEvents.Add({ Event.Time, FText::Format(LOCTEXT("ForgotEntityEvent", "Forgot entity {0}"), Label(Event.DetectedEntityId)), GetForgottenColor() });
			break;
		case EAwarenessKind::Reset:
			OutDetails.RecentEvents.Add({ Event.Time, LOCTEXT("AwarenessResetEvent", "Reset"), GetForgottenColor() });
			break;
		default:
			break;
		}
	}

	OutDetails.RecentEvents.StableSort([](const FDetailsEvent& Lhs, const FDetailsEvent& Rhs) { return Lhs.Time > Rhs.Time; });
	if (OutDetails.RecentEvents.Num() > MaxRecentDetailEvents)
	{
		OutDetails.RecentEvents.SetNum(MaxRecentDetailEvents);
	}
}

FDetailsContent MakeAwarenessContent(const FAwarenessDetails& Details, double ScrubTime)
{
	FDetailsContent Content;
	Content.Title = Details.Title;

	FDetailsSection& Aware = Content.Sections.AddDefaulted_GetRef();
	Aware.Heading = FText::Format(LOCTEXT("AwareHeading", "Aware at {0} s"), FText::AsNumber(ScrubTime));
	Aware.EmptyText = LOCTEXT("NotAware", "Not aware of anything at this time");
	Aware.Lines = Details.AwareLines;

	FDetailsSection& Recent = Content.Sections.AddDefaulted_GetRef();
	Recent.Heading = LOCTEXT("RecentAwarenessHeading", "Recent awareness events");
	Recent.EmptyText = LOCTEXT("NoAwarenessEvents", "No awareness events yet");
	Recent.Events = Details.RecentEvents;
	return Content;
}

TArray<FDetectorSummary> GatherDetectorSummaries(const FPerceptionTraceProvider& Provider, double ScrubTime, FObjectNameResolver ResolveName)
{
	TArray<FDetectorSummary> Summaries;
	Provider.EnumerateDetectors([&](uint64 DetectorId, const FDetectorRecord& Detector)
	{
		FDetectorSummary& Summary = Summaries.AddDefaulted_GetRef();
		Summary.DetectorId = DetectorId;
		Summary.Sense = Detector.Sense;
		Summary.Label = ResolveLabel(Provider, DetectorId, ResolveName);
		Summary.DetectionCount = Detector.Spans.Num() + Detector.Instants.Num();
		Summary.bDetectingNow = Detector.Spans.ContainsByPredicate([ScrubTime](const FDetectionSpan& Span) { return Span.ContainsTime(ScrubTime); });
	});
	Provider.EnumerateAwarenessReceivers([&](uint64 ReceiverId, const FAwarenessReceiverRecord& Receiver)
	{
		FDetectorSummary& Summary = Summaries.AddDefaulted_GetRef();
		Summary.DetectorId = ReceiverId;
		Summary.bAwareness = true;
		Summary.Label = ResolveLabel(Provider, ReceiverId, ResolveName);
		Summary.DetectionCount = Receiver.Records.Num();
		Summary.bDetectingNow = Receiver.Records.ContainsByPredicate([ScrubTime](const FAwarenessRecord& Record) { return Record.FindDetectedSpan(ScrubTime) != nullptr; });
	});

	auto GetOrder = [](const FDetectorSummary& Summary)
	{
		if (Summary.bAwareness)
		{
			return MAX_int32;
		}
		return Summary.Sense.IsSet() ? static_cast<int32>(Summary.Sense.GetValue()) : MAX_int32 - 1;
	};
	Summaries.Sort([&GetOrder](const FDetectorSummary& Lhs, const FDetectorSummary& Rhs)
	{
		if (Lhs.Label != Rhs.Label)
		{
			return Lhs.Label < Rhs.Label;
		}
		const int32 LhsOrder = GetOrder(Lhs);
		const int32 RhsOrder = GetOrder(Rhs);
		return LhsOrder != RhsOrder ? LhsOrder < RhsOrder : Lhs.DetectorId < Rhs.DetectorId;
	});
	return Summaries;
}

bool IsPerceptionToolbarVisible(const FPerceptionTraceProvider* Provider, bool bEnabled)
{
	if (!bEnabled || Provider == nullptr)
	{
		return false;
	}
	TraceServices::FProviderReadScopeLock ReadScope(*Provider);
	return Provider->HasAnyData();
}

} // namespace UE::VersePerception::Editor

#undef LOCTEXT_NAMESPACE
