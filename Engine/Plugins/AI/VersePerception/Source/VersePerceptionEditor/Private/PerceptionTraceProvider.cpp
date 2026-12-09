// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PerceptionTraceProvider.h"

#include "Algo/BinarySearch.h"

namespace TraceServices
{
	thread_local FProviderLock::FThreadLocalState GPerceptionTraceProviderLockState;
}

namespace UE::VersePerception::Editor
{

namespace PerceptionTraceProviderLocals
{
	/** The last sample in time-ordered Samples at or before Time, or null. */
	template <typename SampleType>
	const SampleType* FindSampleAt(const TArray<SampleType>& Samples, double Time)
	{
		const int32 Index = Algo::UpperBoundBy(Samples, Time, [](const SampleType& Sample) { return Sample.Time; }) - 1;
		return Samples.IsValidIndex(Index) ? &Samples[Index] : nullptr;
	}

	/** Recording times closer than this are the same instant. */
	constexpr double SameTimeTolerance = 1e-6;

	/** Poses further apart than this, in seconds, are not blended: the participant stopped, or was not recorded in between. */
	constexpr double MaxPoseBlendSeconds = 0.25;

	/** Whether Id passes an optional id filter. */
	bool PassesFilter(TOptional<uint64> Filter, uint64 Id)
	{
		return !Filter.IsSet() || Filter.GetValue() == Id;
	}
}

const FName FPerceptionTraceProvider::ProviderName("VersePerceptionProvider");

FDetectorRecord& FPerceptionTraceProvider::GetOrAddDetector(uint64 DetectorId)
{
	return Detectors.FindOrAdd(DetectorId);
}

void FPerceptionTraceProvider::NoteEmitter(FDetectorRecord& Detector, uint64 EmitterId)
{
	Detector.Emitters.AddUnique(EmitterId);
}

bool FPerceptionTraceProvider::FindOfferedDetection(const FDetectorRecord& Detector, uint64 EmitterId, EState State, uint64& OutDetectedEntityId, TOptional<FDetectionPayload>& OutPayload)
{
	// A delivery follows its transition, except replays to a new subscription and Inactives sent when one is cancelled, which both offer the open detection.
	if (const int32* OpenIndex = Detector.OpenSpans.Find(EmitterId); OpenIndex != nullptr && State != EState::Instant)
	{
		const FDetectionSpan& Span = Detector.Spans[*OpenIndex];
		OutDetectedEntityId = Span.DetectedEntityId;
		OutPayload = Span.StartPayload;
		return true;
	}

	if (State == EState::Instant)
	{
		for (int32 Index = Detector.Instants.Num() - 1; Index >= 0; --Index)
		{
			const FDetectionInstant& Instant = Detector.Instants[Index];
			if (Instant.EmitterId == EmitterId)
			{
				OutDetectedEntityId = Instant.DetectedEntityId;
				OutPayload = Instant.Payload;
				return true;
			}
		}
		return false;
	}

	for (int32 Index = Detector.Spans.Num() - 1; Index >= 0; --Index)
	{
		const FDetectionSpan& Span = Detector.Spans[Index];
		if (Span.EmitterId == EmitterId)
		{
			OutDetectedEntityId = Span.DetectedEntityId;
			OutPayload = State == EState::Inactive ? Span.EndPayload : TOptional<FDetectionPayload>(Span.StartPayload);
			return true;
		}
	}
	return false;
}

void FPerceptionTraceProvider::AppendTransition(double Time, uint64 DetectorId, uint64 EmitterId, uint64 DetectedEntityId, ESense Sense, EState State, bool bBaseline, const FDetectionPayload& Payload)
{
	EditAccessCheck();
	++ChangeSerial;

	FDetectorRecord& Detector = GetOrAddDetector(DetectorId);
	Detector.Sense = Sense;
	NoteEmitter(Detector, EmitterId);

	switch (State)
	{
	case EState::Active:
	{
		if (Detector.OpenSpans.Contains(EmitterId))
		{
			break;
		}
		FDetectionSpan& Span = Detector.Spans.AddDefaulted_GetRef();
		Span.EmitterId = EmitterId;
		Span.DetectedEntityId = DetectedEntityId;
		Span.Sense = Sense;
		Span.StartTime = Time;
		Span.StartPayload = Payload;
		Detector.OpenSpans.Add(EmitterId, Detector.Spans.Num() - 1);
		break;
	}
	case EState::Inactive:
	{
		int32 SpanIndex = INDEX_NONE;
		if (!bBaseline && Detector.OpenSpans.RemoveAndCopyValue(EmitterId, SpanIndex))
		{
			FDetectionSpan& Span = Detector.Spans[SpanIndex];
			Span.EndTime = Time;
			Span.EndPayload = Payload;
		}
		break;
	}
	case EState::Instant:
	{
		if (!bBaseline)
		{
			FDetectionInstant& Instant = Detector.Instants.AddDefaulted_GetRef();
			Instant.EmitterId = EmitterId;
			Instant.DetectedEntityId = DetectedEntityId;
			Instant.Sense = Sense;
			Instant.Time = Time;
			Instant.Payload = Payload;
		}
		break;
	}
	}
}

void FPerceptionTraceProvider::AppendDetectionsReset(double Time, uint64 DetectorId, uint64 ReceiverId, int64 SubscriptionId)
{
	EditAccessCheck();

	FDetectorRecord* DetectorPtr = Detectors.Find(DetectorId);
	if (DetectorPtr == nullptr)
	{
		return;
	}
	++ChangeSerial;
	FDetectorRecord& Detector = *DetectorPtr;
	if (ReceiverId == 0)
	{
		for (const TPair<uint64, int32>& Open : Detector.OpenSpans)
		{
			Detector.Spans[Open.Value].EndTime = Time;
		}
		Detector.OpenSpans.Reset();
	}

	for (auto It = Detector.OpenDeliverySpans.CreateIterator(); It; ++It)
	{
		if (ReceiverId == 0 || (It.Key().Get<1>() == ReceiverId && It.Key().Get<2>() == SubscriptionId))
		{
			Detector.DeliverySpans[It.Value()].EndTime = Time;
			It.RemoveCurrent();
		}
	}
}

void FPerceptionTraceProvider::AppendDelivery(double Time, uint64 DetectorId, uint64 EmitterId, uint64 ReceiverId, int64 SubscriptionId, EState State, bool bDelivered, bool bBaseline)
{
	EditAccessCheck();
	++ChangeSerial;

	FDetectorRecord& Detector = GetOrAddDetector(DetectorId);
	NoteEmitter(Detector, EmitterId);
	if (bDelivered)
	{
		ReceiverSources.FindOrAdd(ReceiverId).Add(TPair<uint64, uint64>(DetectorId, EmitterId));
	}

	uint64 DetectedEntityId = 0;
	TOptional<FDetectionPayload> Payload;
	FindOfferedDetection(Detector, EmitterId, State, DetectedEntityId, Payload);

	const TTuple<uint64, uint64, int64> Key(EmitterId, ReceiverId, SubscriptionId);
	if (bBaseline && (State != EState::Active || !bDelivered || Detector.OpenDeliverySpans.Contains(Key)))
	{
		return;
	}

	// A baseline Active was delivered before the recording started, so only its span is recorded.
	if (!bBaseline)
	{
		FDeliveryDecision& Decision = Detector.Decisions.AddDefaulted_GetRef();
		Decision.EmitterId = EmitterId;
		Decision.ReceiverId = ReceiverId;
		Decision.SubscriptionId = SubscriptionId;
		Decision.Time = Time;
		Decision.State = State;
		Decision.bDelivered = bDelivered;
		Decision.DetectedEntityId = DetectedEntityId;
		Decision.Payload = Payload;
	}

	if (!bDelivered)
	{
		return;
	}

	if (State == EState::Active && !Detector.OpenDeliverySpans.Contains(Key))
	{
		FDeliverySpan& Span = Detector.DeliverySpans.AddDefaulted_GetRef();
		Span.EmitterId = EmitterId;
		Span.ReceiverId = ReceiverId;
		Span.SubscriptionId = SubscriptionId;
		Span.StartTime = Time;
		Span.DetectedEntityId = DetectedEntityId;
		Span.Payload = MoveTemp(Payload);
		Detector.OpenDeliverySpans.Add(Key, Detector.DeliverySpans.Num() - 1);
	}
	else if (State == EState::Inactive)
	{
		int32 SpanIndex = INDEX_NONE;
		if (Detector.OpenDeliverySpans.RemoveAndCopyValue(Key, SpanIndex))
		{
			Detector.DeliverySpans[SpanIndex].EndTime = Time;
		}
	}
}

void FPerceptionTraceProvider::AppendPose(double Time, uint64 ObjectId, const FVector& Location, const FQuat& Rotation)
{
	EditAccessCheck();
	++ParticipantSerial;

	FPoseSample& Sample = Participants.FindOrAdd(ObjectId).Poses.AddDefaulted_GetRef();
	Sample.Time = Time;
	Sample.Location = Location;
	Sample.Rotation = Rotation;
}

void FPerceptionTraceProvider::AppendSightCone(double Time, uint64 DetectorId, float HalfAngle, float LoseHalfAngle, float Range, float LoseRange, float NearClipRadius)
{
	EditAccessCheck();
	++ParticipantSerial;

	FConeSample& Sample = Participants.FindOrAdd(DetectorId).Cones.AddDefaulted_GetRef();
	Sample.Time = Time;
	Sample.HalfAngle = HalfAngle;
	Sample.LoseHalfAngle = LoseHalfAngle;
	Sample.Range = Range;
	Sample.LoseRange = LoseRange;
	Sample.NearClipRadius = NearClipRadius;
}

void FPerceptionTraceProvider::AppendSpatialVolume(uint64 ParticipantId, FVolumeSample&& Sample)
{
	EditAccessCheck();
	++ParticipantSerial;

	Sample.bCleared = false;
	Participants.FindOrAdd(ParticipantId).Volumes.Add(MoveTemp(Sample));
}

void FPerceptionTraceProvider::AppendShapeCleared(double Time, uint64 ObjectId, UE::VersePerception::Trace::EShapeKind Kind)
{
	EditAccessCheck();
	++ParticipantSerial;

	FParticipantRecord& Participant = Participants.FindOrAdd(ObjectId);
	switch (Kind)
	{
	case UE::VersePerception::Trace::EShapeKind::SightCone:
	{
		FConeSample& Sample = Participant.Cones.AddDefaulted_GetRef();
		Sample.Time = Time;
		Sample.bCleared = true;
		break;
	}
	case UE::VersePerception::Trace::EShapeKind::SpatialVolume:
	{
		FVolumeSample& Sample = Participant.Volumes.AddDefaulted_GetRef();
		Sample.Time = Time;
		Sample.bCleared = true;
		break;
	}
	case UE::VersePerception::Trace::EShapeKind::Pose:
	{
		FPoseSample& Sample = Participant.Poses.AddDefaulted_GetRef();
		Sample.Time = Time;
		Sample.bCleared = true;
		break;
	}
	default:
		break;
	}
}

void FPerceptionTraceProvider::CloseAwarenessRecord(FAwarenessRecord& Record, double Time, bool bByReset)
{
	if (!Record.DetectedSpans.IsEmpty() && !Record.DetectedSpans.Last().EndTime.IsSet())
	{
		Record.DetectedSpans.Last().EndTime = Time;
	}
	Record.ForgottenTime = Time;
	Record.bForgottenByReset = bByReset;
}

void FPerceptionTraceProvider::AppendAwareness(double Time, uint64 ReceiverId, uint64 EventId, uint64 DetectedEntityId, EAwarenessKind Kind, TOptional<ESense> Sense, EState State, bool bBaseline, const FString& EventClass)
{
	EditAccessCheck();
	++ChangeSerial;

	FAwarenessReceiverRecord& Receiver = Awareness.FindOrAdd(ReceiverId);
	FAwarenessEvent Event;
	Event.Time = Time;
	Event.Kind = Kind;
	Event.DetectedEntityId = DetectedEntityId;
	Event.State = State;
	Event.bBaseline = bBaseline;

	switch (Kind)
	{
	case EAwarenessKind::Reset:
	{
		for (const TPair<uint64, int32>& Open : Receiver.OpenRecords)
		{
			CloseAwarenessRecord(Receiver.Records[Open.Value], Time, true);
		}
		Receiver.OpenRecords.Reset();
		Receiver.Resets.Add(Time);
		break;
	}
	case EAwarenessKind::ForgotEntity:
	{
		if (DetectedEntityId != 0)
		{
			Receiver.DetectedEntities.AddUnique(DetectedEntityId);
		}
		Receiver.EntityForgets.Add({ Time, DetectedEntityId });
		for (auto It = Receiver.OpenRecords.CreateIterator(); It; ++It)
		{
			FAwarenessRecord& Record = Receiver.Records[It.Value()];
			if (Record.DetectedEntityId == DetectedEntityId)
			{
				CloseAwarenessRecord(Record, Time, false);
				It.RemoveCurrent();
			}
		}
		break;
	}
	default:
	{
		const int32* OpenIndex = Receiver.OpenRecords.Find(EventId);
		// Live events already describe a record the baseline repeats.
		if (bBaseline && OpenIndex != nullptr)
		{
			return;
		}

		int32 RecordIndex = INDEX_NONE;
		if (OpenIndex != nullptr)
		{
			RecordIndex = *OpenIndex;
		}
		else
		{
			FAwarenessRecord& NewRecord = Receiver.Records.AddDefaulted_GetRef();
			NewRecord.EventId = EventId;
			NewRecord.KnownStart = Time;
			RecordIndex = Receiver.Records.Num() - 1;
			Receiver.OpenRecords.Add(EventId, RecordIndex);
		}

		FAwarenessRecord& Record = Receiver.Records[RecordIndex];
		if (Record.DetectedEntityId == 0 && DetectedEntityId != 0)
		{
			Record.DetectedEntityId = DetectedEntityId;
			Receiver.DetectedEntities.AddUnique(DetectedEntityId);
		}
		if (!Record.Sense.IsSet())
		{
			Record.Sense = Sense;
		}
		if (Record.EventClass.IsEmpty())
		{
			Record.EventClass = EventClass;
		}
		Event.DetectedEntityId = Record.DetectedEntityId;
		Event.RecordIndex = RecordIndex;

		const bool bDetected = !Record.DetectedSpans.IsEmpty() && !Record.DetectedSpans.Last().EndTime.IsSet();
		switch (Kind)
		{
		case EAwarenessKind::Received:
			Record.Received.Add({ Time, State });
			break;
		case EAwarenessKind::Began:
			if (!bDetected)
			{
				FAwarenessDetectedSpan& Span = Record.DetectedSpans.AddDefaulted_GetRef();
				Span.StartTime = Time;
				Span.bBaseline = bBaseline;
			}
			break;
		case EAwarenessKind::Ended:
			if (bDetected)
			{
				Record.DetectedSpans.Last().EndTime = Time;
			}
			else if (bBaseline)
			{
				Record.bLostAtBaseline = true;
			}
			break;
		case EAwarenessKind::Forgot:
			CloseAwarenessRecord(Record, Time, false);
			Receiver.OpenRecords.Remove(EventId);
			break;
		default:
			break;
		}
		break;
	}
	}

	Receiver.Events.Add(Event);
}

void FPerceptionTraceProvider::AppendEngineNoise(const FEngineNoise& Noise)
{
	EditAccessCheck();
	++ChangeSerial;

	const int32 Index = Algo::UpperBoundBy(EngineNoises, Noise.Time, [](const FEngineNoise& Candidate) { return Candidate.Time; });
	EngineNoises.Insert(Noise, Index);
}

void FPerceptionTraceProvider::EnumerateEngineNoises(double StartTime, double EndTime, TFunctionRef<void(const FEngineNoise&)> Callback) const
{
	ReadAccessCheck();
	for (int32 Index = Algo::LowerBoundBy(EngineNoises, StartTime, [](const FEngineNoise& Candidate) { return Candidate.Time; }); Index < EngineNoises.Num() && EngineNoises[Index].Time <= EndTime; ++Index)
	{
		Callback(EngineNoises[Index]);
	}
}

const FEngineNoise* FPerceptionTraceProvider::FindEngineNoise(uint64 EmitterId, double Time) const
{
	using namespace PerceptionTraceProviderLocals;

	ReadAccessCheck();
	if (EmitterId == 0)
	{
		return nullptr;
	}
	for (int32 Index = Algo::LowerBoundBy(EngineNoises, Time - SameTimeTolerance, [](const FEngineNoise& Candidate) { return Candidate.Time; }); Index < EngineNoises.Num() && EngineNoises[Index].Time <= Time + SameTimeTolerance; ++Index)
	{
		if (EngineNoises[Index].EmitterId == EmitterId)
		{
			return &EngineNoises[Index];
		}
	}
	return nullptr;
}

void FPerceptionTraceProvider::AppendParticipantLabel(uint64 ObjectId, const FString& Label)
{
	EditAccessCheck();

	Labels.Add(ObjectId, Label);
	++ChangeSerial;
}

const FString* FPerceptionTraceProvider::FindLabel(uint64 ObjectId) const
{
	ReadAccessCheck();
	return Labels.Find(ObjectId);
}

uint32 FPerceptionTraceProvider::GetChangeSerial() const
{
	ReadAccessCheck();
	return ChangeSerial;
}

uint32 FPerceptionTraceProvider::GetParticipantSerial() const
{
	ReadAccessCheck();
	return ParticipantSerial;
}

bool FPerceptionTraceProvider::HasAnyData() const
{
	ReadAccessCheck();
	return !Detectors.IsEmpty() || !Participants.IsEmpty() || !Awareness.IsEmpty() || !EngineNoises.IsEmpty();
}

bool FPerceptionTraceProvider::HasDetectorData(uint64 ObjectId) const
{
	ReadAccessCheck();
	return Detectors.Contains(ObjectId);
}

bool FPerceptionTraceProvider::HasReceiverData(uint64 ObjectId) const
{
	ReadAccessCheck();
	return ReceiverSources.Contains(ObjectId);
}

bool FPerceptionTraceProvider::HasAwarenessData(uint64 ObjectId) const
{
	ReadAccessCheck();
	return Awareness.Contains(ObjectId);
}

const FAwarenessReceiverRecord* FPerceptionTraceProvider::FindAwareness(uint64 ReceiverId) const
{
	ReadAccessCheck();
	return Awareness.Find(ReceiverId);
}

void FPerceptionTraceProvider::EnumerateAwarenessReceivers(TFunctionRef<void(uint64 ReceiverId, const FAwarenessReceiverRecord& Receiver)> Callback) const
{
	ReadAccessCheck();
	for (const TPair<uint64, FAwarenessReceiverRecord>& Pair : Awareness)
	{
		Callback(Pair.Key, Pair.Value);
	}
}

TConstArrayView<uint64> FPerceptionTraceProvider::GetAwarenessEntities(uint64 ReceiverId) const
{
	ReadAccessCheck();
	const FAwarenessReceiverRecord* Receiver = Awareness.Find(ReceiverId);
	return Receiver != nullptr ? TConstArrayView<uint64>(Receiver->DetectedEntities) : TConstArrayView<uint64>();
}

void FPerceptionTraceProvider::EnumerateAwarenessRecords(uint64 ReceiverId, TOptional<uint64> DetectedEntityId, double StartTime, double EndTime, TFunctionRef<void(const FAwarenessRecord&)> Callback) const
{
	ReadAccessCheck();
	if (const FAwarenessReceiverRecord* Receiver = Awareness.Find(ReceiverId))
	{
		for (const FAwarenessRecord& Record : Receiver->Records)
		{
			if (PerceptionTraceProviderLocals::PassesFilter(DetectedEntityId, Record.DetectedEntityId) && Record.OverlapsRange(StartTime, EndTime))
			{
				Callback(Record);
			}
		}
	}
}

const FDetectorRecord* FPerceptionTraceProvider::FindDetector(uint64 DetectorId) const
{
	ReadAccessCheck();
	return Detectors.Find(DetectorId);
}

const TSet<TPair<uint64, uint64>>* FPerceptionTraceProvider::FindReceiverSources(uint64 ReceiverId) const
{
	ReadAccessCheck();
	return ReceiverSources.Find(ReceiverId);
}

void FPerceptionTraceProvider::EnumerateDetectors(TFunctionRef<void(uint64 DetectorId, const FDetectorRecord& Detector)> Callback) const
{
	ReadAccessCheck();
	for (const TPair<uint64, FDetectorRecord>& Pair : Detectors)
	{
		Callback(Pair.Key, Pair.Value);
	}
}

void FPerceptionTraceProvider::EnumerateParticipants(TFunctionRef<void(uint64 ObjectId, const FParticipantRecord& Participant)> Callback) const
{
	ReadAccessCheck();
	for (const TPair<uint64, FParticipantRecord>& Pair : Participants)
	{
		Callback(Pair.Key, Pair.Value);
	}
}

TConstArrayView<uint64> FPerceptionTraceProvider::GetEmitters(uint64 DetectorId) const
{
	ReadAccessCheck();
	const FDetectorRecord* Detector = Detectors.Find(DetectorId);
	return Detector != nullptr ? TConstArrayView<uint64>(Detector->Emitters) : TConstArrayView<uint64>();
}

void FPerceptionTraceProvider::EnumerateSpans(uint64 DetectorId, TOptional<uint64> EmitterId, double StartTime, double EndTime, TFunctionRef<void(const FDetectionSpan&)> Callback) const
{
	ReadAccessCheck();
	if (const FDetectorRecord* Detector = Detectors.Find(DetectorId))
	{
		for (const FDetectionSpan& Span : Detector->Spans)
		{
			if (PerceptionTraceProviderLocals::PassesFilter(EmitterId, Span.EmitterId) && Span.OverlapsRange(StartTime, EndTime))
			{
				Callback(Span);
			}
		}
	}
}

void FPerceptionTraceProvider::EnumerateInstants(uint64 DetectorId, TOptional<uint64> EmitterId, double StartTime, double EndTime, TFunctionRef<void(const FDetectionInstant&)> Callback) const
{
	ReadAccessCheck();
	if (const FDetectorRecord* Detector = Detectors.Find(DetectorId))
	{
		const int32 First = Algo::LowerBoundBy(Detector->Instants, StartTime, &FDetectionInstant::Time);
		for (int32 Index = First; Index < Detector->Instants.Num() && Detector->Instants[Index].Time <= EndTime; ++Index)
		{
			const FDetectionInstant& Instant = Detector->Instants[Index];
			if (PerceptionTraceProviderLocals::PassesFilter(EmitterId, Instant.EmitterId))
			{
				Callback(Instant);
			}
		}
	}
}

void FPerceptionTraceProvider::EnumerateDeliverySpans(uint64 DetectorId, TOptional<uint64> EmitterId, TOptional<uint64> ReceiverId, double StartTime, double EndTime, TFunctionRef<void(const FDeliverySpan&)> Callback) const
{
	using namespace PerceptionTraceProviderLocals;

	ReadAccessCheck();
	if (const FDetectorRecord* Detector = Detectors.Find(DetectorId))
	{
		for (const FDeliverySpan& Span : Detector->DeliverySpans)
		{
			if (PassesFilter(EmitterId, Span.EmitterId) && PassesFilter(ReceiverId, Span.ReceiverId) && Span.OverlapsRange(StartTime, EndTime))
			{
				Callback(Span);
			}
		}
	}
}

void FPerceptionTraceProvider::EnumerateDecisions(uint64 DetectorId, TOptional<uint64> EmitterId, TOptional<uint64> ReceiverId, double StartTime, double EndTime, TFunctionRef<void(const FDeliveryDecision&)> Callback) const
{
	using namespace PerceptionTraceProviderLocals;

	ReadAccessCheck();
	if (const FDetectorRecord* Detector = Detectors.Find(DetectorId))
	{
		for (const FDeliveryDecision& Decision : Detector->Decisions)
		{
			if (PassesFilter(EmitterId, Decision.EmitterId) && PassesFilter(ReceiverId, Decision.ReceiverId) && Decision.Time >= StartTime && Decision.Time <= EndTime)
			{
				Callback(Decision);
			}
		}
	}
}

TArray<const FDetectionSpan*> FPerceptionTraceProvider::GetActiveDetections(uint64 DetectorId, double Time) const
{
	ReadAccessCheck();
	TArray<const FDetectionSpan*> Active;
	if (const FDetectorRecord* Detector = Detectors.Find(DetectorId))
	{
		for (const FDetectionSpan& Span : Detector->Spans)
		{
			if (Span.ContainsTime(Time))
			{
				Active.Add(&Span);
			}
		}
	}
	return Active;
}

TOptional<double> FPerceptionTraceProvider::FindAdjacentTransitionTime(uint64 DetectorId, TOptional<uint64> EmitterId, double Time, bool bForward) const
{
	ReadAccessCheck();
	const FDetectorRecord* Detector = Detectors.Find(DetectorId);
	if (Detector == nullptr)
	{
		return {};
	}

	TOptional<double> Best;
	auto Consider = [&Best, Time, bForward](double Candidate)
	{
		if (bForward ? Candidate > Time : Candidate < Time)
		{
			if (!Best.IsSet() || (bForward ? Candidate < Best.GetValue() : Candidate > Best.GetValue()))
			{
				Best = Candidate;
			}
		}
	};

	for (const FDetectionSpan& Span : Detector->Spans)
	{
		if (PerceptionTraceProviderLocals::PassesFilter(EmitterId, Span.EmitterId))
		{
			Consider(Span.StartTime);
			if (Span.EndTime.IsSet())
			{
				Consider(Span.EndTime.GetValue());
			}
		}
	}
	for (const FDetectionInstant& Instant : Detector->Instants)
	{
		if (PerceptionTraceProviderLocals::PassesFilter(EmitterId, Instant.EmitterId))
		{
			Consider(Instant.Time);
		}
	}
	return Best;
}

const FPoseSample* FPerceptionTraceProvider::FindPose(uint64 ObjectId, double Time) const
{
	ReadAccessCheck();
	const FParticipantRecord* Participant = Participants.Find(ObjectId);
	const FPoseSample* Sample = Participant != nullptr ? PerceptionTraceProviderLocals::FindSampleAt(Participant->Poses, Time) : nullptr;
	return Sample != nullptr && !Sample->bCleared ? Sample : nullptr;
}

TOptional<FPoseSample> FPerceptionTraceProvider::FindInterpolatedPose(uint64 ObjectId, double Time) const
{
	ReadAccessCheck();
	const FParticipantRecord* Participant = Participants.Find(ObjectId);
	if (Participant == nullptr)
	{
		return {};
	}

	const TArray<FPoseSample>& Poses = Participant->Poses;
	const int32 Index = Algo::UpperBoundBy(Poses, Time, [](const FPoseSample& Sample) { return Sample.Time; }) - 1;
	if (!Poses.IsValidIndex(Index) || Poses[Index].bCleared)
	{
		return {};
	}

	FPoseSample Pose = Poses[Index];
	if (Poses.IsValidIndex(Index + 1))
	{
		const FPoseSample& Next = Poses[Index + 1];
		const double Span = Next.Time - Pose.Time;
		if (!Next.bCleared && Span > PerceptionTraceProviderLocals::SameTimeTolerance && Span <= PerceptionTraceProviderLocals::MaxPoseBlendSeconds)
		{
			const double Alpha = FMath::Clamp((Time - Pose.Time) / Span, 0.0, 1.0);
			Pose.Location = FMath::Lerp(Pose.Location, Next.Location, Alpha);
			Pose.Rotation = FQuat::Slerp(Pose.Rotation, Next.Rotation, Alpha);
			Pose.Time = Time;
		}
	}
	return Pose;
}

const FConeSample* FPerceptionTraceProvider::FindCone(uint64 ObjectId, double Time) const
{
	ReadAccessCheck();
	const FParticipantRecord* Participant = Participants.Find(ObjectId);
	const FConeSample* Sample = Participant != nullptr ? PerceptionTraceProviderLocals::FindSampleAt(Participant->Cones, Time) : nullptr;
	return Sample != nullptr && !Sample->bCleared ? Sample : nullptr;
}

const FVolumeSample* FPerceptionTraceProvider::FindVolume(uint64 ObjectId, double Time) const
{
	ReadAccessCheck();
	const FParticipantRecord* Participant = Participants.Find(ObjectId);
	const FVolumeSample* Sample = Participant != nullptr ? PerceptionTraceProviderLocals::FindSampleAt(Participant->Volumes, Time) : nullptr;
	return Sample != nullptr && !Sample->bCleared ? Sample : nullptr;
}

} // namespace UE::VersePerception::Editor
