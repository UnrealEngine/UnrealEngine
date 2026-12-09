// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "ObjectTraceDefines.h"
#include "Trace/Config.h"

// Minimal trace keeps this in Shipping servers that support trace-based debuggers, such as UEFN edit sessions.
#define VERSEPERCEPTION_TRACE_ENABLED ((UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED) && OBJECT_TRACE_ENABLED)

class UObject;

namespace UE::VersePerception::Trace
{
	/** Name of the trace channel and logger that carry perception data. */
	inline constexpr const TCHAR* ChannelName = TEXT("VersePerception");

	/** The sense a detection belongs to, as written into the trace. */
	enum class ESense : uint8
	{
		Sight,
		Hearing,
		Touch,
		/** A creator spatial sense, whose detector receives OnSpatialChange directly. */
		Spatial,
	};

	/** Detection state as written into the trace; values match sense_detection_state. */
	enum class EState : uint8
	{
		Active,
		Inactive,
		Instant,
	};

	/** What happened in an awareness component, as written into the trace. */
	enum class EAwarenessKind : uint8
	{
		/** The component stored an event. */
		Received,
		/** It began detecting the event's detection. */
		Began,
		/** It stopped detecting it and keeps the record until it is forgotten. */
		Ended,
		/** It dropped the record. */
		Forgot,
		/** It no longer knows the detected entity at all. */
		ForgotEntity,
		/** It dropped every record without signals, as when it stops simulating. */
		Reset,
	};

	/** Value written for the sense of an awareness event from a sense other than sight, hearing or touch. */
	inline constexpr uint8 OtherSense = 255;

	/** Kind of shape a geometry record describes. */
	enum class EShapeKind : uint8
	{
		SightCone,
		SpatialVolume,
		/** The participant's pose: it left the scene or its entity lost its transform. */
		Pose,
	};

	/** A detection change on one detector, before any subscriber's filter. */
	struct FTransition
	{
		/** Detector component. */
		const UObject* Detector = nullptr;

		/** Emitter component. */
		const UObject* Emitter = nullptr;

		/** The emitter's entity. */
		const UObject* DetectedEntity = nullptr;

		/** Sense the detector belongs to. */
		ESense Sense = ESense::Sight;

		/** Whether the detection begins, ends, or is instant. */
		EState State = EState::Active;

		/** World position of the detected entity, in centimeters. */
		FVector Position = FVector::ZeroVector;

		/** World position of the detector, in centimeters. */
		FVector DetectorPosition = FVector::ZeroVector;

		/** Sight clarity or hearing loudness; zero for senses without one, UnknownValue when only Verse computes it. */
		float Value = 0.f;
	};

	/** Value of a transition recorded natively for a sense that computes its clarity or loudness in Verse. */
	inline constexpr float UnknownValue = -1.f;

	/** A change in what one receiver has been told about one detection. */
	struct FDelivery
	{
		/** Detector component. */
		const UObject* Detector = nullptr;

		/** Emitter component. */
		const UObject* Emitter = nullptr;

		/** Entity the event is sent down to. */
		const UObject* Receiver = nullptr;

		/** The receiver's subscription the event is offered through. */
		int64 SubscriptionId = 0;

		/** State of the event offered to the receiver. */
		EState State = EState::Active;

		/** False when the receiver's filter rejected the event. */
		bool bDelivered = true;
	};

	/** One change in an awareness component. */
	struct FAwarenessChange
	{
		/** Entity carrying the awareness component. */
		const UObject* Receiver = nullptr;

		/** The sense_detection_event instance; null for ForgotEntity and Reset. */
		const UObject* Event = nullptr;

		/** Entity the event attributes to; null for Reset. */
		const UObject* DetectedEntity = nullptr;

		/** What happened. */
		EAwarenessKind Kind = EAwarenessKind::Received;

		/** Sense of the event; unset for any sense other than sight, hearing or touch. */
		TOptional<ESense> Sense;

		/** State of the event when Kind is Received. */
		EState State = EState::Active;
	};

	/** An engine noise the hearing bridge offered to Verse hearing detectors. */
	struct FEngineNoise
	{
		/** Entity of the actor that made the noise. */
		const UObject* InstigatorEntity = nullptr;

		/** The actor_hearing_emitter_component standing in for the actor; null when the noise reached no detector. */
		const UObject* Emitter = nullptr;

		/** World position of the noise, in centimeters. */
		FVector Location = FVector::ZeroVector;

		/** Radius in centimeters within which a hearing detector's volume hears the noise. */
		float Reach = 0.f;

		/** Loudness reported to Verse, in decibels. */
		float Loudness = 0.f;

		/** Whether Reach is the bridge's default because the noise declared no range. */
		bool bDefaultReach = false;

		/** Hearing detectors the noise was delivered to. */
		int32 DetectorsReached = 0;
	};

#if VERSEPERCEPTION_TRACE_ENABLED
	/** Whether perception is being recorded. Every Output function does nothing while it is false. */
	VERSEPERCEPTION_API bool IsRecording();

	/** Whether hearing is being recorded. It is false while ai.debug.VersePerception.Trace.Hearing is off. */
	VERSEPERCEPTION_API bool IsRecordingHearing();

	/** Records a detection change. Safe to call inside a transaction: nothing is written unless it commits. */
	VERSEPERCEPTION_API void OutputTransition(const FTransition& Transition);

	/** Records that a detector dropped every open detection at once, without an Inactive for each. Commit-deferred like OutputTransition. */
	VERSEPERCEPTION_API void OutputDetectionsReset(const UObject* Detector);

	/** Records that a detector dropped every Active one subscription of a receiver held, as when it is cancelled. Commit-deferred like OutputTransition. */
	VERSEPERCEPTION_API void OutputSubscriptionReset(const UObject* Detector, const UObject* Receiver, int64 SubscriptionId);

	/** Records a delivery decision for one receiver. Commit-deferred like OutputTransition. */
	VERSEPERCEPTION_API void OutputDelivery(const FDelivery& Delivery);

	/** Records a change in an awareness component. Commit-deferred like OutputTransition. */
	VERSEPERCEPTION_API void OutputAwareness(const FAwarenessChange& Change);

	/** Records an engine noise while recording. Written at once, so call it outside any transaction. */
	VERSEPERCEPTION_API void OutputEngineNoise(const FEngineNoise& Noise);

	/** Starts the per-frame sampler and registers the Rewind Debugger recording hook. */
	void Startup();

	/** Stops everything Startup started. */
	void Shutdown();
#else
	inline bool IsRecording() { return false; }
	inline bool IsRecordingHearing() { return false; }
	inline void OutputTransition(const FTransition&) {}
	inline void OutputDetectionsReset(const UObject*) {}
	inline void OutputSubscriptionReset(const UObject*, const UObject*, int64) {}
	inline void OutputDelivery(const FDelivery&) {}
	inline void OutputAwareness(const FAwarenessChange&) {}
	inline void OutputEngineNoise(const FEngineNoise&) {}
	inline void Startup() {}
	inline void Shutdown() {}
#endif
}
