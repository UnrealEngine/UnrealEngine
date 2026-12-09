// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Internationalization/Text.h"
#include "Math/Color.h"
#include "Misc/Optional.h"
#include "PerceptionTraceProvider.h"
#include "Templates/Function.h"

namespace UE::VersePerception::Editor
{
	/** A point on a timeline row. */
	struct FTimelinePoint
	{
		/** Recording time. */
		double Time = 0.0;

		/** Short label. */
		FText Type;

		/** Details shown when hovered. */
		FText Description;

		/** Fill color. */
		FLinearColor Color = FLinearColor::White;
	};

	/** A window on a timeline row. */
	struct FTimelineWindow
	{
		/** Recording time the window opens. */
		double StartTime = 0.0;

		/** Recording time the window closes. */
		double EndTime = 0.0;

		/** Short label. */
		FText Type;

		/** Details shown when hovered. */
		FText Description;

		/** Fill color. */
		FLinearColor Color = FLinearColor::White;
	};

	/** The points and windows of one timeline row. */
	struct FTimelineRow
	{
		/** Points in the row. */
		TArray<FTimelinePoint> Points;

		/** Windows in the row. */
		TArray<FTimelineWindow> Windows;
	};

	/** Returns a display name for a traced object id. */
	using FObjectNameResolver = TFunctionRef<FString(uint64 ObjectId)>;

	/** Color detections of Sense are drawn with. */
	FLinearColor GetSenseColor(ESense Sense);

	/** Color of a delivered decision. */
	FLinearColor GetDeliveredColor();

	/** Color of a decision the receiver's filter rejected. */
	FLinearColor GetFilteredColor();

	/** Row name for a detector of Sense, or a generic name when the sense is unknown. */
	FText GetSenseDisplayName(TOptional<ESense> Sense);

	/** Display name of an event's state. */
	FText GetStateDisplayName(EState State);

	/** Color an awareness record of Sense is drawn with; unset is a custom sense. */
	FLinearColor GetAwarenessColor(TOptional<ESense> Sense);

	/** Color of a forget or reset. */
	FLinearColor GetForgottenColor();

	/** The record's event class, or a placeholder when none was recorded. */
	FText GetAwarenessEventClassText(const FAwarenessRecord& Record);

	/** What detected the record: its sense, or its event class for a custom sense. */
	FText GetAwarenessSourceName(const FAwarenessRecord& Record);

	/** The provider's latest label for ObjectId, or ResolveFallback's name for it when none was recorded. */
	FString ResolveLabel(const FPerceptionTraceProvider& Provider, uint64 ObjectId, FObjectNameResolver ResolveFallback);

	/** Short state of an active detection, such as "Seen 0.85" or "Heard 62.0 dB". */
	FText DescribeActiveDetection(ESense Sense, float Value);

	/** Suffix for a hearing Instant of EmitterId at Time: the matching engine noise's instigator and reach, or that Verse emitted it. */
	FText DescribeHearingInstantSource(const FPerceptionTraceProvider& Provider, uint64 EmitterId, double Time, FObjectNameResolver ResolveName);

	/** Multi-line description of a detection's payload. */
	FText DescribePayload(ESense Sense, const FDetectionPayload& Payload, const FString& DetectedEntityName);

	/** Detection windows, Instant points and delivery decisions of one emitter on one detector in [StartTime, EndTime]; open windows run to RecordingEnd. */
	void BuildEmitterTimeline(const FPerceptionTraceProvider& Provider, uint64 DetectorId, uint64 EmitterId, double StartTime, double EndTime, double RecordingEnd,
		FObjectNameResolver ResolveName, FTimelineRow& OutRow);

	/** Delivered windows and decision points of one (detector, emitter) for one receiver in [StartTime, EndTime]; open windows run to RecordingEnd. */
	void BuildReceiverTimeline(const FPerceptionTraceProvider& Provider, uint64 DetectorId, uint64 EmitterId, uint64 ReceiverId, double StartTime, double EndTime, double RecordingEnd,
		FTimelineRow& OutRow);

	/** Every (detector, emitter) pair that offered ReceiverId a delivery, sorted. */
	TArray<TPair<uint64, uint64>> GetReceiverSources(const FPerceptionTraceProvider& Provider, uint64 ReceiverId);

	/** An emitter whose detections were offered to a receiver, with the senses that offered them. */
	struct FDeliveryTarget
	{
		/** Emitter the deliveries are about. */
		uint64 EmitterId = 0;

		/** Senses of the detectors that offered them, in ESense order with an unknown sense last. */
		TArray<TOptional<ESense>> Senses;
	};

	/** Every emitter whose detections were offered to ReceiverId, sorted by id. */
	TArray<FDeliveryTarget> GetReceiverTargets(const FPerceptionTraceProvider& Provider, uint64 ReceiverId);

	/** Delivered windows and filtered or Instant points offered to ReceiverId about EmitterId by every detector of Sense in [StartTime, EndTime]; descriptions name the detector. */
	void BuildReceiverSenseTimeline(const FPerceptionTraceProvider& Provider, uint64 ReceiverId, uint64 EmitterId, TOptional<ESense> Sense, double StartTime, double EndTime, double RecordingEnd,
		FObjectNameResolver ResolveName, FTimelineRow& OutRow);

	/** Detected and retained windows, received points and forget points of ReceiverId's awareness of DetectedEntityId in [StartTime, EndTime]; open windows run to RecordingEnd. */
	void BuildAwarenessTimeline(const FPerceptionTraceProvider& Provider, uint64 ReceiverId, uint64 DetectedEntityId, double StartTime, double EndTime, double RecordingEnd, FTimelineRow& OutRow);
}
