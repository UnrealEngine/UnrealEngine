// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Common/ProviderLock.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Math/Box.h"
#include "Math/Quat.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "VersePerceptionTrace.h"

namespace TraceServices
{
	extern thread_local FProviderLock::FThreadLocalState GPerceptionTraceProviderLockState;
}

namespace UE::VersePerception::Editor
{
	using UE::VersePerception::Trace::EAwarenessKind;
	using UE::VersePerception::Trace::ESense;
	using UE::VersePerception::Trace::EState;

	/** What a transition carried about the detection. */
	struct FDetectionPayload
	{
		/** World position of the detected entity. */
		FVector Position = FVector::ZeroVector;

		/** World position of the detector. */
		FVector DetectorPosition = FVector::ZeroVector;

		/** Sight clarity or hearing loudness. */
		float Value = 0.f;
	};

	/** A detection from its Active to its Inactive or reset. */
	struct FDetectionSpan
	{
		/** Emitter component the detection is keyed on. */
		uint64 EmitterId = 0;

		/** Entity the detection attributes to. */
		uint64 DetectedEntityId = 0;

		/** Sense of the detector. */
		ESense Sense = ESense::Sight;

		/** Recording time of the Active. */
		double StartTime = 0.0;

		/** Recording time the span closed; unset while open. */
		TOptional<double> EndTime;

		/** Payload of the Active. */
		FDetectionPayload StartPayload;

		/** Payload of the Inactive; unset while open or when a reset closed the span. */
		TOptional<FDetectionPayload> EndPayload;

		/** Whether StartTime <= Time and the span has not closed by Time. */
		bool ContainsTime(double Time) const
		{
			return StartTime <= Time && (!EndTime.IsSet() || Time < EndTime.GetValue());
		}

		/** Whether the span overlaps [RangeStart, RangeEnd]. */
		bool OverlapsRange(double RangeStart, double RangeEnd) const
		{
			return StartTime <= RangeEnd && (!EndTime.IsSet() || EndTime.GetValue() >= RangeStart);
		}
	};

	/** An Instant transition. */
	struct FDetectionInstant
	{
		/** Emitter component. */
		uint64 EmitterId = 0;

		/** Entity the detection attributes to. */
		uint64 DetectedEntityId = 0;

		/** Sense of the detector. */
		ESense Sense = ESense::Sight;

		/** Recording time. */
		double Time = 0.0;

		/** Payload of the transition. */
		FDetectionPayload Payload;
	};

	/** A delivered Active held by one receiver until its Inactive or a reset. */
	struct FDeliverySpan
	{
		/** Emitter component. */
		uint64 EmitterId = 0;

		/** Entity the event was sent down to. */
		uint64 ReceiverId = 0;

		/** The receiver's subscription that holds the Active. */
		int64 SubscriptionId = 0;

		/** Recording time of the delivered Active. */
		double StartTime = 0.0;

		/** Recording time the receiver stopped holding it; unset while held. */
		TOptional<double> EndTime;

		/** Entity the delivered detection attributes to; 0 when the detector recorded no detection for the emitter. */
		uint64 DetectedEntityId = 0;

		/** Payload of the delivered Active, when the detector recorded it. */
		TOptional<FDetectionPayload> Payload;

		/** Whether the span overlaps [RangeStart, RangeEnd]. */
		bool OverlapsRange(double RangeStart, double RangeEnd) const
		{
			return StartTime <= RangeEnd && (!EndTime.IsSet() || EndTime.GetValue() >= RangeStart);
		}
	};

	/** One delivery decision. */
	struct FDeliveryDecision
	{
		/** Emitter component. */
		uint64 EmitterId = 0;

		/** Entity the event was offered to. */
		uint64 ReceiverId = 0;

		/** The receiver's subscription the event was offered through. */
		int64 SubscriptionId = 0;

		/** Recording time. */
		double Time = 0.0;

		/** State of the offered event. */
		EState State = EState::Active;

		/** False when the receiver's filter rejected the event. */
		bool bDelivered = true;

		/** Entity the offered detection attributes to; 0 when the detector recorded no detection for the emitter. */
		uint64 DetectedEntityId = 0;

		/** Payload of the offered detection, when the detector recorded it. */
		TOptional<FDetectionPayload> Payload;
	};

	/** Everything recorded about one detector. */
	struct FDetectorRecord
	{
		/** Sense of the detector, once a transition named it. */
		TOptional<ESense> Sense;

		/** Emitters in the order they first appeared. */
		TArray<uint64> Emitters;

		/** Detection spans in start order. */
		TArray<FDetectionSpan> Spans;

		/** Instant transitions in time order. */
		TArray<FDetectionInstant> Instants;

		/** Delivered Actives in start order. */
		TArray<FDeliverySpan> DeliverySpans;

		/** Every delivery decision in time order. */
		TArray<FDeliveryDecision> Decisions;

		/** Index into Spans of the open span for each emitter. */
		TMap<uint64, int32> OpenSpans;

		/** Index into DeliverySpans of the open span for each emitter and receiver. */
		TMap<TTuple<uint64, uint64, int64>, int32> OpenDeliverySpans;
	};

	/** A participant's world pose from Time on. */
	struct FPoseSample
	{
		/** Recording time. */
		double Time = 0.0;

		/** World location. */
		FVector Location = FVector::ZeroVector;

		/** World rotation. */
		FQuat Rotation = FQuat::Identity;

		/** True when the participant has no pose from Time on. */
		bool bCleared = false;
	};

	/** A sight cone from Time on, in radians and centimeters. */
	struct FConeSample
	{
		/** Recording time. */
		double Time = 0.0;

		/** Whether the cone stopped existing at Time. */
		bool bCleared = false;

		/** Acquire half-angle. */
		float HalfAngle = 0.f;

		/** Keep-in-sight half-angle. */
		float LoseHalfAngle = 0.f;

		/** Acquire range. */
		float Range = 0.f;

		/** Keep-in-sight range. */
		float LoseRange = 0.f;

		/** Radius within which nothing is perceived. */
		float NearClipRadius = 0.f;
	};

	/** A spatial volume from Time on; shapes are unscaled and in mesh space. */
	struct FVolumeSample
	{
		/** Recording time. */
		double Time = 0.0;

		/** Whether the volume stopped existing at Time. */
		bool bCleared = false;

		/** Whether the participant is a spatial detector; false for an emitter. */
		bool bDetector = false;

		/** Whether containment also tests the collision, beyond the AABB. */
		bool bQueryable = false;

		/** World-axis-aligned culling box. */
		FBox WorldAabb = FBox(ForceInit);

		/** Mesh transform including scale. */
		FTransform MeshToWorld = FTransform::Identity;

		/** Spheres as (cx, cy, cz, radius) runs. */
		TArray<float> Spheres;

		/** Boxes as (cx, cy, cz, qx, qy, qz, qw, X, Y, Z) runs. */
		TArray<float> Boxes;

		/** Capsules as (cx, cy, cz, qx, qy, qz, qw, radius, length) runs. */
		TArray<float> Sphyls;

		/** Tapered capsules as (cx, cy, cz, qx, qy, qz, qw, radius0, radius1, length) runs. */
		TArray<float> TaperedCapsules;

		/** Convex edges as (ax, ay, az, bx, by, bz) runs. */
		TArray<float> ConvexEdges;
	};

	/** Pose and shape timelines of one participant. */
	struct FParticipantRecord
	{
		/** Poses in time order. */
		TArray<FPoseSample> Poses;

		/** Cone samples and clears in time order. */
		TArray<FConeSample> Cones;

		/** Volume samples and clears in time order. */
		TArray<FVolumeSample> Volumes;
	};

	/** An engine noise UHearingNoiseBridge delivered to every hearing detector whose volume overlaps its reach sphere. */
	struct FEngineNoise
	{
		/** Recording time. */
		double Time = 0.0;

		/** Entity of the actor that made the noise. */
		uint64 InstigatorEntityId = 0;

		/** The actor_hearing_emitter_component stand-in; 0 when the noise reached no detector. */
		uint64 EmitterId = 0;

		/** World location in centimeters. */
		FVector Location = FVector::ZeroVector;

		/** Reach sphere radius in centimeters. */
		float Reach = 0.f;

		/** Loudness in dB reported to Verse. */
		float Loudness = 0.f;

		/** Whether the noise declared no MaxRange and the bridge's default reach was used. */
		bool bDefaultReach = false;

		/** Hearing detectors the noise was delivered to. */
		uint32 DetectorsReached = 0;
	};

	/** A time an awareness component detected one of its records. */
	struct FAwarenessDetectedSpan
	{
		/** Recording time of the Began. */
		double StartTime = 0.0;

		/** Recording time of the Ended, forget or reset; unset while detected. */
		TOptional<double> EndTime;

		/** Whether the recording started with the record already detected. */
		bool bBaseline = false;

		/** Whether StartTime <= Time and the span has not closed by Time. */
		bool ContainsTime(double Time) const
		{
			return StartTime <= Time && (!EndTime.IsSet() || Time < EndTime.GetValue());
		}
	};

	/** An event an awareness component stored. */
	struct FAwarenessReceivedPoint
	{
		/** Recording time. */
		double Time = 0.0;

		/** State of the stored event. */
		EState State = EState::Active;
	};

	/** One sense_detection_event an awareness component knew, from it being stored until it was forgotten. */
	struct FAwarenessRecord
	{
		/** The sense_detection_event instance. */
		uint64 EventId = 0;

		/** Entity the event attributes to. */
		uint64 DetectedEntityId = 0;

		/** Sense of the event; unset for a custom sense. */
		TOptional<ESense> Sense;

		/** Verse class name of the event. */
		FString EventClass;

		/** Recording time the record became known. */
		double KnownStart = 0.0;

		/** Whether the recording started with the record known but no longer detected. */
		bool bLostAtBaseline = false;

		/** Detected spans in start order. */
		TArray<FAwarenessDetectedSpan> DetectedSpans;

		/** Recording time the record was dropped; unset while known. */
		TOptional<double> ForgottenTime;

		/** Whether a Reset dropped the record. */
		bool bForgottenByReset = false;

		/** Stored events in time order. */
		TArray<FAwarenessReceivedPoint> Received;

		/** Whether the record is known at Time. */
		bool IsKnownAt(double Time) const
		{
			return KnownStart <= Time && (!ForgottenTime.IsSet() || Time < ForgottenTime.GetValue());
		}

		/** Whether the record is known at some point in [RangeStart, RangeEnd]. */
		bool OverlapsRange(double RangeStart, double RangeEnd) const
		{
			return KnownStart <= RangeEnd && (!ForgottenTime.IsSet() || ForgottenTime.GetValue() >= RangeStart);
		}

		/** The detected span containing Time, or null. */
		const FAwarenessDetectedSpan* FindDetectedSpan(double Time) const
		{
			return DetectedSpans.FindByPredicate([Time](const FAwarenessDetectedSpan& Span) { return Span.ContainsTime(Time); });
		}
	};

	/** One Awareness event as applied, in arrival order. */
	struct FAwarenessEvent
	{
		/** Recording time. */
		double Time = 0.0;

		/** What happened. */
		EAwarenessKind Kind = EAwarenessKind::Received;

		/** Entity the event attributes to; 0 for Reset. */
		uint64 DetectedEntityId = 0;

		/** Index into the receiver's Records; INDEX_NONE for ForgotEntity and Reset. */
		int32 RecordIndex = INDEX_NONE;

		/** State of the stored event when Kind is Received. */
		EState State = EState::Active;

		/** Whether the event describes the state when the recording started. */
		bool bBaseline = false;
	};

	/** A ForgotEntity event. */
	struct FAwarenessEntityForget
	{
		/** Recording time. */
		double Time = 0.0;

		/** Entity the component no longer knows. */
		uint64 DetectedEntityId = 0;
	};

	/** Everything recorded about the awareness component of one entity. */
	struct FAwarenessReceiverRecord
	{
		/** Records in the order they became known. */
		TArray<FAwarenessRecord> Records;

		/** Detected entities in first-seen order. */
		TArray<uint64> DetectedEntities;

		/** ForgotEntity events in time order. */
		TArray<FAwarenessEntityForget> EntityForgets;

		/** Recording times of Reset events. */
		TArray<double> Resets;

		/** Every applied event in arrival order. */
		TArray<FAwarenessEvent> Events;

		/** Index into Records of the known record of each event id. */
		TMap<uint64, int32> OpenRecords;
	};

	/** Holds the analysed VersePerception trace: detections, deliveries, poses and shapes. */
	class FPerceptionTraceProvider : public TraceServices::IProvider, public TraceServices::IEditableProvider
	{
	public:
		/** Name the provider is registered under in the analysis session. */
		static const FName ProviderName;

		//~ Begin IProvider Interface
		virtual void BeginRead() const override { Lock.BeginRead(TraceServices::GPerceptionTraceProviderLockState); }
		virtual void EndRead() const override { Lock.EndRead(TraceServices::GPerceptionTraceProviderLockState); }
		virtual void ReadAccessCheck() const override { Lock.ReadAccessCheck(TraceServices::GPerceptionTraceProviderLockState); }
		//~ End IProvider Interface

		//~ Begin IEditableProvider Interface
		virtual void BeginEdit() const override { Lock.BeginWrite(TraceServices::GPerceptionTraceProviderLockState); }
		virtual void EndEdit() const override { Lock.EndWrite(TraceServices::GPerceptionTraceProviderLockState); }
		virtual void EditAccessCheck() const override { Lock.WriteAccessCheck(TraceServices::GPerceptionTraceProviderLockState); }
		//~ End IEditableProvider Interface

		/** Applies a Transition event. */
		void AppendTransition(double Time, uint64 DetectorId, uint64 EmitterId, uint64 DetectedEntityId, ESense Sense, EState State, bool bBaseline, const FDetectionPayload& Payload);

		/** Applies a DetectionsReset event; ReceiverId 0 resets the whole detector, otherwise only that receiver's subscription. */
		void AppendDetectionsReset(double Time, uint64 DetectorId, uint64 ReceiverId, int64 SubscriptionId);

		/** Applies a Delivery event. */
		void AppendDelivery(double Time, uint64 DetectorId, uint64 EmitterId, uint64 ReceiverId, int64 SubscriptionId, EState State, bool bDelivered, bool bBaseline);

		/** Applies a Pose event. */
		void AppendPose(double Time, uint64 ObjectId, const FVector& Location, const FQuat& Rotation);

		/** Applies a SightCone event. */
		void AppendSightCone(double Time, uint64 DetectorId, float HalfAngle, float LoseHalfAngle, float Range, float LoseRange, float NearClipRadius);

		/** Applies a SpatialVolume event; Sample.bCleared is ignored. */
		void AppendSpatialVolume(uint64 ParticipantId, FVolumeSample&& Sample);

		/** Applies a ShapeCleared event. */
		void AppendShapeCleared(double Time, uint64 ObjectId, UE::VersePerception::Trace::EShapeKind Kind);

		/** Applies an Awareness event; an unset Sense means a custom sense. */
		void AppendAwareness(double Time, uint64 ReceiverId, uint64 EventId, uint64 DetectedEntityId, EAwarenessKind Kind, TOptional<ESense> Sense, EState State, bool bBaseline, const FString& EventClass);

		/** Applies an EngineNoise event, keeping noises in time order. */
		void AppendEngineNoise(const FEngineNoise& Noise);

		/** Calls Callback for each engine noise in [StartTime, EndTime], in time order. */
		void EnumerateEngineNoises(double StartTime, double EndTime, TFunctionRef<void(const FEngineNoise&)> Callback) const;

		/** The engine noise whose stand-in emitter is EmitterId at Time, or null; 0 never matches. */
		const FEngineNoise* FindEngineNoise(uint64 EmitterId, double Time) const;

		/** Applies a ParticipantLabel event; a later label replaces an earlier one. */
		void AppendParticipantLabel(uint64 ObjectId, const FString& Label);

		/** The latest label recorded for ObjectId, or null. */
		const FString* FindLabel(uint64 ObjectId) const;

		/** Changes whenever a detection, delivery, awareness event, engine noise or label is appended; poses and shapes leave it unchanged. */
		uint32 GetChangeSerial() const;

		/** Changes whenever a pose, cone, volume or shape clear is appended. */
		uint32 GetParticipantSerial() const;

		/** Whether anything perception-related was recorded. */
		bool HasAnyData() const;

		/** Whether ObjectId has detections or deliveries as a detector. */
		bool HasDetectorData(uint64 ObjectId) const;

		/** Whether ObjectId was delivered anything as a receiver; offers its filters rejected do not count. */
		bool HasReceiverData(uint64 ObjectId) const;

		/** Whether ObjectId recorded awareness events. */
		bool HasAwarenessData(uint64 ObjectId) const;

		/** Everything recorded about ReceiverId's awareness component, or null. */
		const FAwarenessReceiverRecord* FindAwareness(uint64 ReceiverId) const;

		/** Calls Callback for every entity with awareness events. */
		void EnumerateAwarenessReceivers(TFunctionRef<void(uint64 ReceiverId, const FAwarenessReceiverRecord& Receiver)> Callback) const;

		/** Entities ReceiverId's awareness component recorded events about, in first-seen order. */
		TConstArrayView<uint64> GetAwarenessEntities(uint64 ReceiverId) const;

		/** Calls Callback for each of ReceiverId's awareness records known during [StartTime, EndTime], optionally only DetectedEntityId's. */
		void EnumerateAwarenessRecords(uint64 ReceiverId, TOptional<uint64> DetectedEntityId, double StartTime, double EndTime, TFunctionRef<void(const FAwarenessRecord&)> Callback) const;

		/** Everything recorded for a detector, or null. */
		const FDetectorRecord* FindDetector(uint64 DetectorId) const;

		/** Every (detector, emitter) pair that delivered ReceiverId an event. */
		const TSet<TPair<uint64, uint64>>* FindReceiverSources(uint64 ReceiverId) const;

		/** Calls Callback for every detector. */
		void EnumerateDetectors(TFunctionRef<void(uint64 DetectorId, const FDetectorRecord& Detector)> Callback) const;

		/** Calls Callback for every participant with a pose or shape timeline. */
		void EnumerateParticipants(TFunctionRef<void(uint64 ObjectId, const FParticipantRecord& Participant)> Callback) const;

		/** Emitters a detector has recorded detections or deliveries for, in first-seen order. */
		TConstArrayView<uint64> GetEmitters(uint64 DetectorId) const;

		/** Calls Callback for each of the detector's spans that overlap [StartTime, EndTime], optionally only EmitterId's. */
		void EnumerateSpans(uint64 DetectorId, TOptional<uint64> EmitterId, double StartTime, double EndTime, TFunctionRef<void(const FDetectionSpan&)> Callback) const;

		/** Calls Callback for each of the detector's Instants in [StartTime, EndTime], optionally only EmitterId's. */
		void EnumerateInstants(uint64 DetectorId, TOptional<uint64> EmitterId, double StartTime, double EndTime, TFunctionRef<void(const FDetectionInstant&)> Callback) const;

		/** Calls Callback for each delivered span of the detector overlapping [StartTime, EndTime], optionally only one emitter's or one receiver's. */
		void EnumerateDeliverySpans(uint64 DetectorId, TOptional<uint64> EmitterId, TOptional<uint64> ReceiverId, double StartTime, double EndTime, TFunctionRef<void(const FDeliverySpan&)> Callback) const;

		/** Calls Callback for each delivery decision of the detector in [StartTime, EndTime], optionally only one emitter's or one receiver's. */
		void EnumerateDecisions(uint64 DetectorId, TOptional<uint64> EmitterId, TOptional<uint64> ReceiverId, double StartTime, double EndTime, TFunctionRef<void(const FDeliveryDecision&)> Callback) const;

		/** Spans of the detector open at Time. */
		TArray<const FDetectionSpan*> GetActiveDetections(uint64 DetectorId, double Time) const;

		/** The nearest transition strictly before or after Time on the detector, optionally only EmitterId's. */
		TOptional<double> FindAdjacentTransitionTime(uint64 DetectorId, TOptional<uint64> EmitterId, double Time, bool bForward) const;

		/** The latest pose at or before Time. */
		const FPoseSample* FindPose(uint64 ObjectId, double Time) const;

		/** The pose at Time, blended between the samples either side of it when they are close enough to be one movement. */
		TOptional<FPoseSample> FindInterpolatedPose(uint64 ObjectId, double Time) const;

		/** The cone valid at Time, or null when none was recorded yet or it was cleared. */
		const FConeSample* FindCone(uint64 ObjectId, double Time) const;

		/** The volume valid at Time, or null when none was recorded yet or it was cleared. */
		const FVolumeSample* FindVolume(uint64 ObjectId, double Time) const;

	private:
		/** Returns the detector's record, creating it. */
		FDetectorRecord& GetOrAddDetector(uint64 DetectorId);

		/** Adds EmitterId to the detector's emitter list if new. */
		static void NoteEmitter(FDetectorRecord& Detector, uint64 EmitterId);

		/** The detection a delivery of State about EmitterId carries: the open span, else the latest Inactive or Instant; false when none was recorded. */
		static bool FindOfferedDetection(const FDetectorRecord& Detector, uint64 EmitterId, EState State, uint64& OutDetectedEntityId, TOptional<FDetectionPayload>& OutPayload);

		/** Ends the record's open detected span and marks it forgotten at Time; the caller removes it from OpenRecords. */
		static void CloseAwarenessRecord(FAwarenessRecord& Record, double Time, bool bByReset);

		/** Detectors by id. */
		TMap<uint64, FDetectorRecord> Detectors;

		/** Awareness components' records by the id of their entity. */
		TMap<uint64, FAwarenessReceiverRecord> Awareness;

		/** Engine noises in time order. */
		TArray<FEngineNoise> EngineNoises;

		/** (Detector, emitter) pairs that delivered an event, by receiver id. */
		TMap<uint64, TSet<TPair<uint64, uint64>>> ReceiverSources;

		/** Participants' pose and shape timelines by id. */
		TMap<uint64, FParticipantRecord> Participants;

		/** Latest label of each labelled object, by id. */
		TMap<uint64, FString> Labels;

		/** Incremented by every append that GetChangeSerial reports. */
		uint32 ChangeSerial = 0;

		/** Incremented by every append that GetParticipantSerial reports. */
		uint32 ParticipantSerial = 0;

		/** Read/write lock of the provider. */
		mutable TraceServices::FProviderLock Lock;
	};
}
