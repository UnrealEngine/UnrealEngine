// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Math/Color.h"
#include "Misc/Optional.h"
#include "PerceptionTraceProvider.h"
#include "PerceptionTraceTimeline.h"
#include "Templates/Function.h"

namespace UE::VersePerception::Editor
{
	/** Most events BuildDetectorDetails lists under recent events. */
	constexpr int32 MaxRecentDetailEvents = 20;

	/** One recorded event listed in a detector's details. */
	struct FDetailsEvent
	{
		/** Recording time of the event. */
		double Time = 0.0;

		/** What happened, naming the emitter and any receiver. */
		FText Text;

		/** Color of the event's kind. */
		FLinearColor Color = FLinearColor::White;
	};

	/** What the Rewind Details panel shows for a detector at one scrub time. */
	struct FDetectorDetails
	{
		/** Detector label and sense. */
		FText Title;

		/** The recorded cone or volume valid at the scrub time. */
		TArray<FText> ShapeLines;

		/** One multi-line entry per detection active at the scrub time. */
		TArray<FText> ActiveLines;

		/** Events at or before the scrub time, newest first. */
		TArray<FDetailsEvent> RecentEvents;

		/** One entry per receiver subscription and emitter, saying whether it holds an Active at the scrub time. */
		TArray<FText> DeliveryLines;
	};

	/** What the Rewind Details panel shows for a receiver at one scrub time. */
	struct FReceiverDetails
	{
		/** Receiver label, and the target and sense the view is narrowed to. */
		FText Title;

		/** One entry per detector subscription the receiver was offered deliveries through. */
		TArray<FText> SubscriptionLines;

		/** One multi-line entry per delivered Active the receiver holds at the scrub time. */
		TArray<FText> HeldLines;

		/** Deliveries offered at or before the scrub time, newest first, each with its source and payload. */
		TArray<FDetailsEvent> RecentDeliveries;
	};

	/** What the Rewind Details panel shows for an awareness component at one scrub time. */
	struct FAwarenessDetails
	{
		/** Receiver label, and the detected entity the view is narrowed to. */
		FText Title;

		/** One multi-line entry per detected entity known at the scrub time, listing its records. */
		TArray<FText> AwareLines;

		/** Awareness events at or before the scrub time, newest first. */
		TArray<FDetailsEvent> RecentEvents;
	};

	/** Narrows a receiver's details to one target, and optionally to one sense of it. */
	struct FReceiverDetailsFilter
	{
		/** Emitter the deliveries are about; unset shows every target. */
		TOptional<uint64> EmitterId;

		/** Whether only deliveries from detectors of Sense are shown. */
		bool bFilterSense = false;

		/** Sense shown when bFilterSense is set; unset matches detectors whose sense was never recorded. */
		TOptional<ESense> Sense;
	};

	/** A titled part of the Rewind Details panel. */
	struct FDetailsSection
	{
		/** Section heading. */
		FText Heading;

		/** Line shown when the section has no lines and no events. */
		FText EmptyText;

		/** Plain lines. */
		TArray<FText> Lines;

		/** Timed events, each one scrubbable. */
		TArray<FDetailsEvent> Events;
	};

	/** Everything the Rewind Details panel shows for one perception track. */
	struct FDetailsContent
	{
		/** Bold first line. */
		FText Title;

		/** Lines under the title. */
		TArray<FText> TitleLines;

		/** Sections in display order. */
		TArray<FDetailsSection> Sections;
	};

	/** Builds a track's details content from the provider at a scrub time. */
	using FDetailsBuilder = TFunction<FDetailsContent(const FPerceptionTraceProvider& Provider, double ScrubTime, FObjectNameResolver ResolveName)>;

	/** One recorded detector, as listed by the Perception toolbar dropdown. */
	struct FDetectorSummary
	{
		/** Detector component id, or the entity for an awareness component. */
		uint64 DetectorId = 0;

		/** Whether the row is an entity's awareness component rather than a detector. */
		bool bAwareness = false;

		/** Sense of the detector, once a transition named it. */
		TOptional<ESense> Sense;

		/** Detector label. */
		FString Label;

		/** Spans and Instants recorded on the detector, or records of an awareness component. */
		int32 DetectionCount = 0;

		/** Whether the detector has an active detection, or the awareness component a detected record, at the scrub time. */
		bool bDetectingNow = false;
	};

	/** Builds DetectorId's details at ScrubTime, only EmitterId's detections and deliveries when set; ResolveName names objects with no recorded label. */
	void BuildDetectorDetails(const FPerceptionTraceProvider& Provider, uint64 DetectorId, TOptional<uint64> EmitterId, double ScrubTime, FObjectNameResolver ResolveName, FDetectorDetails& OutDetails);

	/** Lays out a detector's details as sections for the panel. */
	FDetailsContent MakeDetectorContent(const FDetectorDetails& Details, double ScrubTime);

	/** Builds ReceiverId's details at ScrubTime, narrowed by Filter; ResolveName names objects with no recorded label. */
	void BuildReceiverDetails(const FPerceptionTraceProvider& Provider, uint64 ReceiverId, const FReceiverDetailsFilter& Filter, double ScrubTime, FObjectNameResolver ResolveName, FReceiverDetails& OutDetails);

	/** Lays out a receiver's details as sections for the panel. */
	FDetailsContent MakeReceiverContent(const FReceiverDetails& Details, double ScrubTime);

	/** Builds ReceiverId's awareness details at ScrubTime, only DetectedEntityId's records and events when set; ResolveName names objects with no recorded label. */
	void BuildAwarenessDetails(const FPerceptionTraceProvider& Provider, uint64 ReceiverId, TOptional<uint64> DetectedEntityId, double ScrubTime, FObjectNameResolver ResolveName, FAwarenessDetails& OutDetails);

	/** Lays out awareness details as sections for the panel. */
	FDetailsContent MakeAwarenessContent(const FAwarenessDetails& Details, double ScrubTime);

	/** Every recorded detector and awareness component, sorted by label (its entity) then sense, awareness components last. */
	TArray<FDetectorSummary> GatherDetectorSummaries(const FPerceptionTraceProvider& Provider, double ScrubTime, FObjectNameResolver ResolveName);

	/** Whether the Rewind Debugger toolbar shows the Perception dropdown: bEnabled is set and Provider recorded perception. */
	bool IsPerceptionToolbarVisible(const FPerceptionTraceProvider* Provider, bool bEnabled);
}
