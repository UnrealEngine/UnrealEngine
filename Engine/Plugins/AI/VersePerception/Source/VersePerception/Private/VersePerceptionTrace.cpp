// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VersePerceptionTrace.h"

#include "Component.h"
#include "Entity.h"
#include "HearingPerceptionComponents.h"
#include "PerceptionTraceHook.h"
#include "Perception.perception_trace_hook.gen.ipp"
#include "Perception.sense_detection_state.gen.h"
#include "SightPerceptionComponents.h"
#include "SpatialMath/Vector3.h"
#include "TransformEntityComponent.h"
#include "VersePerception.Perception.gen.h"
#include "VerseStm.h"

#include <atomic>

#if VERSEPERCEPTION_TRACE_ENABLED
#include "AutoRTFM.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "EntityVerseEngineSubsystem.h"
#include "Engine/World.h"
#include "Features/IModularFeatures.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/IPluginManager.h"
#include "Internationalization/Regex.h"
#include "MeshEntityComponent.h"
#include "ObjectTrace.h"
#include "Perception.spatial_sense_detector.gen.h"
#include "Perception.spatial_sense_emitter.gen.h"
#include "PerceptionVolumeGeometry.h"
#include "RewindDebuggerRuntimeInterface/IRewindDebuggerRuntimeExtension.h"
#include "SightDetectorConfig.h"
#include "SimulationEntity.h"
#include "SpatialSenseProxy.h"
#include "Trace/Trace.inl"
#include "UObject/ObjectKey.h"
#include "UObject/UObjectIterator.h"
#include "Utils/ContentScopeRepository.h"

UE_TRACE_MINIMAL_CHANNEL(VersePerceptionChannel)

UE_TRACE_MINIMAL_EVENT_BEGIN(VersePerception, Transition)
	UE_TRACE_MINIMAL_EVENT_FIELD(double, RecordingTime)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, DetectorId)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, EmitterId)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, DetectedEntityId)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8, Sense)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8, State)
	UE_TRACE_MINIMAL_EVENT_FIELD(bool, bBaseline)
	UE_TRACE_MINIMAL_EVENT_FIELD(double[], Position)
	UE_TRACE_MINIMAL_EVENT_FIELD(double[], DetectorPosition)
	UE_TRACE_MINIMAL_EVENT_FIELD(float, Value)
UE_TRACE_MINIMAL_EVENT_END()

UE_TRACE_MINIMAL_EVENT_BEGIN(VersePerception, DetectionsReset)
	UE_TRACE_MINIMAL_EVENT_FIELD(double, RecordingTime)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, DetectorId)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, ReceiverId)
	UE_TRACE_MINIMAL_EVENT_FIELD(int64, SubscriptionId)
UE_TRACE_MINIMAL_EVENT_END()

UE_TRACE_MINIMAL_EVENT_BEGIN(VersePerception, Delivery)
	UE_TRACE_MINIMAL_EVENT_FIELD(double, RecordingTime)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, DetectorId)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, EmitterId)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, ReceiverId)
	UE_TRACE_MINIMAL_EVENT_FIELD(int64, SubscriptionId)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8, State)
	UE_TRACE_MINIMAL_EVENT_FIELD(bool, bDelivered)
	UE_TRACE_MINIMAL_EVENT_FIELD(bool, bBaseline)
UE_TRACE_MINIMAL_EVENT_END()

UE_TRACE_MINIMAL_EVENT_BEGIN(VersePerception, Pose)
	UE_TRACE_MINIMAL_EVENT_FIELD(double, RecordingTime)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, ObjectId)
	UE_TRACE_MINIMAL_EVENT_FIELD(double[], Location)
	UE_TRACE_MINIMAL_EVENT_FIELD(double[], Rotation)
UE_TRACE_MINIMAL_EVENT_END()

UE_TRACE_MINIMAL_EVENT_BEGIN(VersePerception, SightCone)
	UE_TRACE_MINIMAL_EVENT_FIELD(double, RecordingTime)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, DetectorId)
	UE_TRACE_MINIMAL_EVENT_FIELD(float, HalfAngle)
	UE_TRACE_MINIMAL_EVENT_FIELD(float, LoseHalfAngle)
	UE_TRACE_MINIMAL_EVENT_FIELD(float, Range)
	UE_TRACE_MINIMAL_EVENT_FIELD(float, LoseRange)
	UE_TRACE_MINIMAL_EVENT_FIELD(float, NearClipRadius)
UE_TRACE_MINIMAL_EVENT_END()

UE_TRACE_MINIMAL_EVENT_BEGIN(VersePerception, SpatialVolume)
	UE_TRACE_MINIMAL_EVENT_FIELD(double, RecordingTime)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, ParticipantId)
	UE_TRACE_MINIMAL_EVENT_FIELD(bool, bDetector)
	UE_TRACE_MINIMAL_EVENT_FIELD(bool, bQueryable)
	UE_TRACE_MINIMAL_EVENT_FIELD(double[], AabbMin)
	UE_TRACE_MINIMAL_EVENT_FIELD(double[], AabbMax)
	UE_TRACE_MINIMAL_EVENT_FIELD(double[], MeshToWorld)
	UE_TRACE_MINIMAL_EVENT_FIELD(float[], Spheres)
	UE_TRACE_MINIMAL_EVENT_FIELD(float[], Boxes)
	UE_TRACE_MINIMAL_EVENT_FIELD(float[], Sphyls)
	UE_TRACE_MINIMAL_EVENT_FIELD(float[], TaperedCapsules)
	UE_TRACE_MINIMAL_EVENT_FIELD(float[], ConvexEdges)
UE_TRACE_MINIMAL_EVENT_END()

UE_TRACE_MINIMAL_EVENT_BEGIN(VersePerception, ShapeCleared)
	UE_TRACE_MINIMAL_EVENT_FIELD(double, RecordingTime)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, ObjectId)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8, Kind)
UE_TRACE_MINIMAL_EVENT_END()

UE_TRACE_MINIMAL_EVENT_BEGIN(VersePerception, ParticipantLabel)
	UE_TRACE_MINIMAL_EVENT_FIELD(double, RecordingTime)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, ObjectId)
	UE_TRACE_MINIMAL_EVENT_FIELD(UE::Trace::WideString, Label)
UE_TRACE_MINIMAL_EVENT_END()

UE_TRACE_MINIMAL_EVENT_BEGIN(VersePerception, EngineNoise)
	UE_TRACE_MINIMAL_EVENT_FIELD(double, RecordingTime)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, InstigatorEntityId)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, EmitterId)
	UE_TRACE_MINIMAL_EVENT_FIELD(double[], Location)
	UE_TRACE_MINIMAL_EVENT_FIELD(float, Reach)
	UE_TRACE_MINIMAL_EVENT_FIELD(float, Loudness)
	UE_TRACE_MINIMAL_EVENT_FIELD(bool, bDefaultReach)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint32, DetectorsReached)
UE_TRACE_MINIMAL_EVENT_END()

UE_TRACE_MINIMAL_EVENT_BEGIN(VersePerception, Awareness)
	UE_TRACE_MINIMAL_EVENT_FIELD(double, RecordingTime)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, ReceiverId)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, EventId)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, DetectedEntityId)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8, Kind)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8, Sense)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8, State)
	UE_TRACE_MINIMAL_EVENT_FIELD(bool, bBaseline)
	UE_TRACE_MINIMAL_EVENT_FIELD(UE::Trace::WideString, EventClass)
UE_TRACE_MINIMAL_EVENT_END()

namespace UE::VersePerception::Trace
{
namespace TraceLocals
{
	/** Kill switch for perception tracing. */
	bool GTraceEnabled = true;
	FAutoConsoleVariableRef CVarTraceEnabled(
		TEXT("ai.debug.VersePerception.Trace"),
		GTraceEnabled,
		TEXT("Records Verse perception into the VersePerception trace channel while a recording runs."),
		ECVF_Default);

	/** Switch for hearing in perception recordings. */
	bool GTraceHearingEnabled = true;
	FAutoConsoleVariableRef CVarTraceHearingEnabled(
		TEXT("ai.debug.VersePerception.Trace.Hearing"),
		GTraceHearingEnabled,
		TEXT("Records hearing detections, deliveries and engine noises while a perception recording runs. Turn it off when hearing fills the recording."),
		ECVF_Default);

	/** Seconds between rescans of the world for detectors and spatial participants while recording. */
	constexpr double ParticipantRefreshSeconds = 1.0;

	/** Centimeters a participant moves before a new pose is recorded. */
	constexpr double PoseLocationTolerance = 1.0;

	/** Radians a participant turns before a new pose is recorded. */
	constexpr double PoseRotationTolerance = UE_DOUBLE_PI / 360.0;

	/** Seconds between samples of participant poses, cones and volumes while recording. */
	constexpr double SampleSeconds = 0.1;

	/** Most convex edges recorded for one volume; the AABB still bounds what is dropped. */
	constexpr int32 MaxConvexEdgesPerVolume = 1024;

	/** A detection change waiting for its transaction to commit. */
	struct FOpenDetection
	{
		/** Detector component. */
		TWeakObjectPtr<const UObject> Detector;

		/** Emitter component. */
		TWeakObjectPtr<const UObject> Emitter;

		/** Entity the detection attributes to. */
		TWeakObjectPtr<const UObject> DetectedEntity;

		/** Sense the detector belongs to. */
		ESense Sense = ESense::Sight;

		/** World position of the detected entity when the detection opened. */
		FVector Position = FVector::ZeroVector;

		/** World position of the detector when the detection opened. */
		FVector DetectorPosition = FVector::ZeroVector;

		/** Sight clarity or hearing loudness when the detection opened. */
		float Value = 0.f;

		/** Detector's world when the change was made, for a detector that leaves it before the change commits. */
		TWeakObjectPtr<const UWorld> World;
	};

	/** A delivery decision waiting for its transaction to commit. */
	struct FHeldDelivery
	{
		/** Detector component. */
		TWeakObjectPtr<const UObject> Detector;

		/** Emitter component. */
		TWeakObjectPtr<const UObject> Emitter;

		/** Entity the Active was sent down to. */
		TWeakObjectPtr<const UObject> Receiver;

		/** The receiver's subscription that holds the Active; one receiver can hold several. */
		int64 SubscriptionId = 0;

		/** Detector's world when the decision was made, for a detector that leaves it before the decision commits. */
		TWeakObjectPtr<const UWorld> World;
	};


	/** An awareness change waiting for its transaction to commit. */
	struct FAwarenessRecord
	{
		/** Entity carrying the awareness component. */
		TWeakObjectPtr<const UObject> Receiver;

		/** The sense_detection_event instance the record is keyed on. */
		TWeakObjectPtr<const UObject> Event;

		/** Entity the event attributes to. */
		TWeakObjectPtr<const UObject> DetectedEntity;

		/** Sense of the event; unset for a sense other than sight, hearing or touch. */
		TOptional<ESense> Sense;

		/** Receiver's world when the change was made, for a receiver that leaves it before the change commits. */
		TWeakObjectPtr<const UWorld> World;
	};

	/** The last shape and pose recorded for one participant, so only changes are recorded. */
	struct FParticipantRecord
	{
		/** The participant component. */
		TWeakObjectPtr<const verse::component> Participant;

		/** Last recorded world location. */
		TOptional<FVector> Location;

		/** Last recorded world rotation. */
		FQuat Rotation = FQuat::Identity;

		/** Last recorded cone, when one was recorded. */
		TOptional<FSightDetectorCone> Cone;

		/** Hash of the last recorded volume, when one was recorded. */
		TOptional<uint32> VolumeHash;

		/** Trace id of the participant, cached so its shapes can be cleared after it is destroyed. */
		uint64 ObjectId = 0;

		/** World the participant was last sampled in, for the same reason. */
		TWeakObjectPtr<const UWorld> LastWorld;
	};

	/** The label last written for an object. */
	struct FLabelRecord
	{
		/** Label text as written. */
		FString Label;

		/** Platform time to rebuild the label, as components added later can name the entity; unset once resolved. */
		TOptional<double> NextRecheck;
	};

	/** Process-wide state behind the trace: the open-detection mirror and the recording sampler. */
	struct FTraceState
	{
		/** Participants whose pose or shape is recorded, keyed by component. */
		TMap<FObjectKey, FParticipantRecord> Participants;

		/** Label written for each object this recording, with the time to look again while it is still only a generated name. */
		TMap<FObjectKey, FLabelRecord> RecordedObjects;

		/** Whether the channel was enabled on the previous tick, to find the tick recording starts. */
		bool bWasChannelEnabled = false;

		/** Platform time of the next participant rescan. */
		double NextParticipantRefresh = 0.0;

		/** Platform time of the next sample of participants. */
		double NextSample = 0.0;

		/** Whether the tick still has to write the baseline of this recording. */
		bool bBaselinePending = false;

		/** Ticker that samples while the channel is enabled. */
		FTSTicker::FDelegateHandle TickerHandle;
	};

	/** Set by the Rewind Debugger hook when a recording starts, from any thread; the game thread writes the baseline. */
	std::atomic<bool> GBaselineRequested = false;

	/** The single trace state; only touched on the game thread. */
	FTraceState& GetState()
	{
		static FTraceState State;
		return State;
	}

	/** World if it is a game world the trace filter lets through, else null. */
	const UWorld* FilterTraceableWorld(const UWorld* World)
	{
		if (World == nullptr || !World->IsGameWorld() || CANNOT_TRACE_OBJECT(World))
		{
			return nullptr;
		}
		return World;
	}

	/** Whether Object lives in a game world the trace filter lets through. */
	const UWorld* GetTraceableWorld(const UObject* Object)
	{
		return FilterTraceableWorld(Object != nullptr ? Object->GetWorld() : nullptr);
	}

	/** Object's traceable world, or Fallback's when Object has already left its world. */
	const UWorld* GetTraceableWorld(const UObject* Object, const TWeakObjectPtr<const UWorld>& Fallback)
	{
		const UWorld* World = GetTraceableWorld(Object);
		return World != nullptr ? World : FilterTraceableWorld(Fallback.Get());
	}

	/** Whether Name is a generated entity name such as entity_122, which says nothing about the entity. */
	bool IsGeneratedEntityName(const FString& Name)
	{
		const FRegexPattern Pattern(TEXT("^entity_[0-9]+$"));
		FRegexMatcher Matcher(Pattern, Name);
		return Matcher.FindNext();
	}

	/** The most readable name for Object: its name without a placed instance's generated suffix, with its Verse class when it is not a plain entity. */
	FString GetReadableName(const UObject& Object)
	{
		FString Name = Object.GetName();
		const FRegexPattern InstanceSuffix(TEXT("^(.+)_[a-z0-9]{12,}_[0-9]{6,}$"));
		FRegexMatcher Matcher(InstanceSuffix, Name);
		if (Matcher.FindNext())
		{
			Name = Matcher.GetCaptureGroup(1);
		}

		if (Object.IsA<verse::entity>() && Object.GetClass() != verse::entity::StaticClass())
		{
			FString ClassName = Object.GetClass()->GetName();
			ClassName.RemoveFromEnd(TEXT("_C"));
			return FString::Printf(TEXT("%s (%s)"), *ClassName, *Name);
		}
		return Name;
	}

	/** How strongly Class names its entity: 2 for a creator's project or mod plugin, 1 for a game plugin, 0 for engine code. */
	int32 GetGameplayClassRank(const UClass& Class)
	{
		FString PackageRoot = Class.GetOutermost()->GetName();
		PackageRoot.RemoveFromStart(TEXT("/"));
		int32 SlashIndex = INDEX_NONE;
		if (PackageRoot.FindChar(TEXT('/'), SlashIndex))
		{
			PackageRoot.LeftInline(SlashIndex);
		}
		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(PackageRoot);
		if (!Plugin.IsValid())
		{
			return 0;
		}
		switch (Plugin->GetType())
		{
		case EPluginType::External:
		case EPluginType::Mod:
			return 2;
		case EPluginType::Project:
			return 1;
		default:
			return 0;
		}
	}

	/** Name of the component that best names Entity, without its _component suffix, or empty: a creator's own component first, ties broken by name. */
	FString FindGameplayComponentName(const verse::entity& Entity)
	{
		FString BestName;
		int32 BestRank = 0;
		for (const TNonNullPtr<verse::component>& Component : Entity.GetComponents())
		{
			const int32 Rank = GetGameplayClassRank(*Component->GetClass());
			if (Rank == 0)
			{
				continue;
			}
			FString Name = Component->GetClass()->GetName();
			Name.RemoveFromEnd(TEXT("_C"));
			Name.RemoveFromEnd(TEXT("_component"));
			if (Rank > BestRank || (Rank == BestRank && Name < BestName))
			{
				BestRank = Rank;
				BestName = MoveTemp(Name);
			}
		}
		return BestName;
	}

	/** Name for one entity in a label: a generated name gains the entity's gameplay component, as in maze_chaser (entity_2). */
	FString GetEntityLabelPart(const UObject& Entity, bool& bOutMeaningful)
	{
		const FString Name = GetReadableName(Entity);
		bOutMeaningful = !IsGeneratedEntityName(Name);
		if (!bOutMeaningful)
		{
			if (const verse::entity* VerseEntity = Cast<verse::entity>(&Entity))
			{
				const FString Gameplay = FindGameplayComponentName(*VerseEntity);
				if (!Gameplay.IsEmpty())
				{
					bOutMeaningful = true;
					return FString::Printf(TEXT("%s (%s)"), *Gameplay, *Name);
				}
			}
		}
		return Name;
	}

	/** Label for Object's entity, prefixed by ancestors until one has a meaningful name; the simulation entity is never included. bOutResolved is false while only generated names were found. */
	FString MakeParticipantLabel(const UObject& Object, bool& bOutResolved)
	{
		bOutResolved = false;
		const verse::component* Component = Cast<verse::component>(&Object);
		const UObject* Current = Component != nullptr && Component->IsInEntity() ? Component->GetEntity() : &Object;

		TArray<FString> Parts;
		constexpr int32 MaxAncestors = 4;
		for (int32 Depth = 0; Current != nullptr && Depth < MaxAncestors && !Current->IsA<verse::simulation_entity>(); ++Depth)
		{
			bool bMeaningful = false;
			Parts.Insert(GetEntityLabelPart(*Current, bMeaningful), 0);
			if (bMeaningful)
			{
				bOutResolved = true;
				break;
			}
			Current = Cast<verse::entity>(Current->GetOuter());
		}
		if (Parts.IsEmpty())
		{
			Parts.Add(GetReadableName(Object));
		}

		FString Label = FString::Join(Parts, TEXT(" > "));
		if (Component != nullptr && (Component->IsA<verse::actor_sight_emitter_component>() || Component->IsA<verse::actor_hearing_emitter_component>()))
		{
			Label += TEXT(" (actor)");
		}
		return Label;
	}

	/** On first use in a recording, writes Object's label. */
	void EnsureLabelled(const UObject& Object)
	{
		constexpr double RecheckSeconds = 1.0;
		const double Now = FPlatformTime::Seconds();
		FLabelRecord* Record = GetState().RecordedObjects.Find(FObjectKey(&Object));
		if (Record != nullptr && (!Record->NextRecheck.IsSet() || Now < Record->NextRecheck.GetValue()))
		{
			return;
		}

		const UWorld* World = GetTraceableWorld(&Object);
		if (World == nullptr)
		{
			return;
		}

		bool bResolved = false;
		FString Label = MakeParticipantLabel(Object, bResolved);
		if (Record == nullptr)
		{
			Record = &GetState().RecordedObjects.Add(FObjectKey(&Object));
		}
		Record->NextRecheck = bResolved ? TOptional<double>() : TOptional<double>(Now + RecheckSeconds);
		if (Record->Label == Label)
		{
			return;
		}
		Record->Label = MoveTemp(Label);

		UE_TRACE_MINIMAL_LOG(VersePerception, ParticipantLabel, VersePerceptionChannel)
			<< ParticipantLabel.RecordingTime(FObjectTrace::GetWorldElapsedTime(World))
			<< ParticipantLabel.ObjectId(FObjectTrace::GetObjectId(&Object))
			<< ParticipantLabel.Label(*Record->Label, Record->Label.Len());
	}

	/** Traces Object, if any, labels it on first use in a recording, and returns its trace id, or 0. */
	uint64 TraceAndGetId(const UObject* Object)
	{
		if (Object == nullptr)
		{
			return 0;
		}
		TRACE_OBJECT(Object);
		EnsureLabelled(*Object);
		return FObjectTrace::GetObjectId(Object);
	}

	/** Global transform of the participant's entity, if it has one. */
	TOptional<FTransform> GetParticipantTransform(const verse::component& Participant)
	{
		const verse::entity* Entity = Participant.IsInEntity() ? Participant.GetEntity() : nullptr;
		const verse::transform_component* Transform = Entity != nullptr ? verse::transform_component::GetNearestTransformComponent(Entity) : nullptr;
		if (Transform == nullptr)
		{
			return {};
		}
		return Transform->GetGlobalFTransformUntracked();
	}

	/** Remembers that Object takes part in perception, so its pose is recorded while recording. */
	void NoteParticipant(const UObject* Object)
	{
		if (const verse::component* Component = Cast<verse::component>(Object))
		{
			FParticipantRecord& Record = GetState().Participants.FindOrAdd(FObjectKey(Component));
			Record.Participant = Component;
		}
	}

	/** Writes a Transition event for Detection. */
	void WriteTransition(const FOpenDetection& Detection, EState State, bool bBaseline)
	{
		const UObject* Detector = Detection.Detector.Get();
		const UWorld* World = GetTraceableWorld(Detector, Detection.World);
		if (World == nullptr)
		{
			return;
		}

		const uint64 DetectorId = TraceAndGetId(Detector);
		const uint64 EmitterId = TraceAndGetId(Detection.Emitter.Get());
		const uint64 DetectedEntityId = TraceAndGetId(Detection.DetectedEntity.Get());
		const double Position[] = { Detection.Position.X, Detection.Position.Y, Detection.Position.Z };
		const double DetectorPosition[] = { Detection.DetectorPosition.X, Detection.DetectorPosition.Y, Detection.DetectorPosition.Z };
		UE_TRACE_MINIMAL_LOG(VersePerception, Transition, VersePerceptionChannel)
			<< Transition.RecordingTime(FObjectTrace::GetWorldElapsedTime(World))
			<< Transition.DetectorId(DetectorId)
			<< Transition.EmitterId(EmitterId)
			<< Transition.DetectedEntityId(DetectedEntityId)
			<< Transition.Sense(static_cast<uint8>(Detection.Sense))
			<< Transition.State(static_cast<uint8>(State))
			<< Transition.bBaseline(bBaseline)
			<< Transition.Position(Position, UE_ARRAY_COUNT(Position))
			<< Transition.DetectorPosition(DetectorPosition, UE_ARRAY_COUNT(DetectorPosition))
			<< Transition.Value(Detection.Value);
	}

	/** Writes a Delivery event for Held. */
	void WriteDelivery(const FHeldDelivery& Held, EState State, bool bDelivered, bool bBaseline)
	{
		const UObject* Detector = Held.Detector.Get();
		const UWorld* World = GetTraceableWorld(Detector, Held.World);
		if (World == nullptr)
		{
			return;
		}

		const uint64 DetectorId = TraceAndGetId(Detector);
		const uint64 EmitterId = TraceAndGetId(Held.Emitter.Get());
		const uint64 ReceiverId = TraceAndGetId(Held.Receiver.Get());
		UE_TRACE_MINIMAL_LOG(VersePerception, Delivery, VersePerceptionChannel)
			<< Delivery.RecordingTime(FObjectTrace::GetWorldElapsedTime(World))
			<< Delivery.DetectorId(DetectorId)
			<< Delivery.EmitterId(EmitterId)
			<< Delivery.ReceiverId(ReceiverId)
			<< Delivery.SubscriptionId(Held.SubscriptionId)
			<< Delivery.State(static_cast<uint8>(State))
			<< Delivery.bDelivered(bDelivered)
			<< Delivery.bBaseline(bBaseline);
	}

	/** Writes an Awareness event for Record. */
	void WriteAwareness(const FAwarenessRecord& Record, EAwarenessKind Kind, EState State, bool bBaseline)
	{
		const UObject* Receiver = Record.Receiver.Get();
		const UWorld* World = GetTraceableWorld(Receiver, Record.World);
		if (World == nullptr)
		{
			return;
		}

		const uint64 ReceiverId = TraceAndGetId(Receiver);
		const UObject* Event = Record.Event.Get();
		const uint64 EventId = Event != nullptr ? FObjectTrace::GetObjectId(Event) : 0;
		const uint64 DetectedEntityId = TraceAndGetId(Record.DetectedEntity.Get());
		const uint8 Sense = Record.Sense.IsSet() ? static_cast<uint8>(Record.Sense.GetValue()) : OtherSense;
		FString EventClass;
		if (Event != nullptr)
		{
			EventClass = Event->GetClass()->GetName();
			EventClass.RemoveFromEnd(TEXT("_C"));
		}
		UE_TRACE_MINIMAL_LOG(VersePerception, Awareness, VersePerceptionChannel)
			<< Awareness.RecordingTime(FObjectTrace::GetWorldElapsedTime(World))
			<< Awareness.ReceiverId(ReceiverId)
			<< Awareness.EventId(EventId)
			<< Awareness.DetectedEntityId(DetectedEntityId)
			<< Awareness.Kind(static_cast<uint8>(Kind))
			<< Awareness.Sense(Sense)
			<< Awareness.State(static_cast<uint8>(State))
			<< Awareness.bBaseline(bBaseline)
			<< Awareness.EventClass(*EventClass, EventClass.Len());
	}

	/** Writes a DetectionsReset event; a null Receiver means the whole detector. */
	void WriteDetectionsReset(const UObject* Detector, const UObject* Receiver, int64 SubscriptionId, const TWeakObjectPtr<const UWorld>& FallbackWorld)
	{
		const UWorld* World = GetTraceableWorld(Detector, FallbackWorld);
		if (World == nullptr)
		{
			return;
		}

		const uint64 DetectorId = TraceAndGetId(Detector);
		const uint64 ReceiverId = TraceAndGetId(Receiver);
		UE_TRACE_MINIMAL_LOG(VersePerception, DetectionsReset, VersePerceptionChannel)
			<< DetectionsReset.RecordingTime(FObjectTrace::GetWorldElapsedTime(World))
			<< DetectionsReset.DetectorId(DetectorId)
			<< DetectionsReset.ReceiverId(ReceiverId)
			<< DetectionsReset.SubscriptionId(SubscriptionId);
	}

	/** On the first tick or commit after recording starts, forgets what earlier recordings were sent and asks the tick for a baseline. */
	void BeginRecordingIfNeeded()
	{
		FTraceState& TraceState = GetState();
		const bool bBaselineRequested = GBaselineRequested.exchange(false);
		if (!TraceState.bWasChannelEnabled || bBaselineRequested)
		{
			TraceState.bWasChannelEnabled = true;
			TraceState.Participants.Reset();
			TraceState.RecordedObjects.Reset();
			TraceState.NextParticipantRefresh = 0.0;
			TraceState.NextSample = 0.0;
			TraceState.bBaselinePending = true;
		}
	}

	/** Writes a committed transition. */
	void CommitTransition(const FOpenDetection& Detection, EState State, bool bBaseline)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(VersePerceptionTrace_CommitTransition);
		BeginRecordingIfNeeded();
		NoteParticipant(Detection.Detector.Get());
		NoteParticipant(Detection.Emitter.Get());
		WriteTransition(Detection, State, bBaseline);
	}

	/** Writes a committed delivery decision. */
	void CommitDelivery(const FHeldDelivery& Held, EState State, bool bDelivered, bool bBaseline)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(VersePerceptionTrace_CommitDelivery);
		BeginRecordingIfNeeded();
		WriteDelivery(Held, State, bDelivered, bBaseline);
	}

	/** Writes a committed reset. Without bWholeDetector only one subscription's deliveries are dropped. */
	void CommitReset(const TWeakObjectPtr<const UObject>& WeakDetector, const TWeakObjectPtr<const UObject>& WeakReceiver, int64 SubscriptionId, bool bWholeDetector, const TWeakObjectPtr<const UWorld>& FallbackWorld)
	{
		BeginRecordingIfNeeded();
		WriteDetectionsReset(WeakDetector.Get(), bWholeDetector ? nullptr : WeakReceiver.Get(), bWholeDetector ? 0 : SubscriptionId, FallbackWorld);
	}

	/** Writes a committed awareness change. */
	void CommitAwareness(const FAwarenessRecord& Change, EAwarenessKind Kind, EState State, bool bBaseline)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(VersePerceptionTrace_CommitAwareness);
		BeginRecordingIfNeeded();
		WriteAwareness(Change, Kind, State, bBaseline);
	}

	/** Sets the Recording flag on every trace hook. Hooks made during a recording are set by the next participant scan. */
	void SetHooksRecording(bool bRecording)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(VersePerceptionTrace_SetHooksRecording);
		AutoRTFM::Transact([bRecording]
		{
			ForEachObjectOfClass(verse::perception_trace_hook::StaticClass(), [bRecording](UObject* Object)
			{
				verse::perception_trace_hook* Hook = static_cast<verse::perception_trace_hook*>(Object);
				const bool bHearing = Hook->Owner->IsA<verse::hearing_detector_component>();
				Hook->Recording.Set(bRecording && (GTraceHearingEnabled || !bHearing), Hook);
			}, /*bIncludeDerivedClasses*/ true);
		});
	}

	/** True while WriteBaseline runs, so the changes it records are marked as the state the recording started with. */
	bool GWritingBaseline = false;

	bool IsSpatialParticipant(const verse::component& Component, bool& bOutDetector);

	/** Asks every baseline helper to record what its component holds, and records the open overlaps of creator spatial senses. */
	void WriteBaseline()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(VersePerceptionTrace_WriteBaseline);
		TGuardValue<bool> BaselineGuard(GWritingBaseline, true);
		UContentScopeRepository* ScopeRepository = UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository();
		const verse::FExecutionContext& Context = verse::FExecutionContext::GetActiveContext();
		ForEachObjectOfClass(verse::perception_trace_hook::StaticClass(), [&](UObject* Object)
		{
			verse::perception_trace_hook* Writer = static_cast<verse::perception_trace_hook*>(Object);
			const verse::component* Owner = Writer->Owner;
			verse::entity* Entity = Owner->IsInEntity() ? Owner->GetEntity() : nullptr;
			if (GetTraceableWorld(Owner) == nullptr || Entity == nullptr || (!GTraceHearingEnabled && Owner->IsA<verse::hearing_detector_component>()))
			{
				return;
			}
			UContentScopeRepository::FScopeGuard ScopeGuard(ScopeRepository, ASimulationEntity::GetEntityOwner(Entity));
			AutoRTFM::Transact([&]
			{
				Writer->WriteTraceBaseline(Context);
			});
		}, /*bIncludeDerivedClasses*/ true);

		TArray<TNonNullPtr<verse::component>> Overlaps;
		for (TObjectIterator<verse::component> It; It; ++It)
		{
			verse::component* Component = *It;
			const UWorld* World = GetTraceableWorld(Component);
			if (World == nullptr || !Component->IsInEntity())
			{
				continue;
			}

			bool bDetector = false;
			const USpatialSenseProxyRegistry* Registry = World->GetSubsystem<USpatialSenseProxyRegistry>();
			if (Registry != nullptr && IsSpatialParticipant(*Component, bDetector) && bDetector && !Component->IsA<verse::hearing_detector_component>())
			{
				Overlaps.Reset();
				Registry->GetDetectorOverlaps(Component, Overlaps);
				const TOptional<FTransform> DetectorTransform = GetParticipantTransform(*Component);
				for (const TNonNullPtr<verse::component>& Emitter : Overlaps)
				{
					const TOptional<FTransform> EmitterTransform = GetParticipantTransform(*Emitter);
					FOpenDetection Detection;
					Detection.Detector = Component;
					Detection.Emitter = Emitter.Get();
					Detection.DetectedEntity = Emitter->IsInEntity() ? Emitter->GetEntity() : nullptr;
					Detection.Sense = ESense::Spatial;
					Detection.Position = EmitterTransform.IsSet() ? EmitterTransform->GetLocation() : FVector::ZeroVector;
					Detection.DetectorPosition = DetectorTransform.IsSet() ? DetectorTransform->GetLocation() : FVector::ZeroVector;
					Detection.World = World;
					CommitTransition(Detection, EState::Active, /*bBaseline*/ true);
				}
			}
		}
	}

	/** Whether Component takes part in the spatial sense as an emitter or a detector. */
	bool IsSpatialParticipant(const verse::component& Component, bool& bOutDetector)
	{
		const UClass* Class = Component.GetClass();
		bOutDetector = Class->ImplementsInterface(verse::spatial_sense_detector::StaticClass());
		return bOutDetector || Class->ImplementsInterface(verse::spatial_sense_emitter::StaticClass());
	}

	/** Adds every sight and spatial participant in a traced game world to the sampled set. */
	void ScanParticipants()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(VersePerceptionTrace_ScanParticipants);
		FTraceState& TraceState = GetState();
		TMap<const UClass*, bool> ParticipantClassCache;
		ForEachObjectOfClass(verse::component::StaticClass(), [&TraceState, &ParticipantClassCache](UObject* Object)
		{
			const verse::component* Component = static_cast<const verse::component*>(Object);
			if (Component->IsTemplate() || !Component->IsInEntity() || GetTraceableWorld(Component) == nullptr)
			{
				return;
			}

			const UClass* Class = Component->GetClass();
			bool* bCachedParticipant = ParticipantClassCache.Find(Class);
			if (bCachedParticipant == nullptr)
			{
				bool bDetector = false;
				const bool bParticipant = Component->IsA<verse::sight_detector_component>()
					|| Component->IsA<verse::sight_emitter_component>()
					|| IsSpatialParticipant(*Component, bDetector);
				bCachedParticipant = &ParticipantClassCache.Add(Class, bParticipant);
			}
			if (*bCachedParticipant)
			{
				FParticipantRecord& Record = TraceState.Participants.FindOrAdd(FObjectKey(Component));
				Record.Participant = Component;
			}
		}, /*bIncludeDerivedClasses*/ true, RF_ClassDefaultObject, EInternalObjectFlags::Garbage);
	}

	/** Writes a ShapeCleared event. */
	void WriteShapeCleared(const UWorld& World, uint64 ObjectId, EShapeKind Kind)
	{
		UE_TRACE_MINIMAL_LOG(VersePerception, ShapeCleared, VersePerceptionChannel)
			<< ShapeCleared.RecordingTime(FObjectTrace::GetWorldElapsedTime(&World))
			<< ShapeCleared.ObjectId(ObjectId)
			<< ShapeCleared.Kind(static_cast<uint8>(Kind));
	}

	/** Writes a Pose event when the participant moved or turned past the tolerances since its last one. */
	void SamplePose(const UWorld& World, uint64 ObjectId, const FTransform& Transform, FParticipantRecord& Record)
	{
		const FVector Location = Transform.GetLocation();
		const FQuat Rotation = Transform.GetRotation();
		if (Record.Location.IsSet()
			&& FVector::DistSquared(Location, Record.Location.GetValue()) <= FMath::Square(PoseLocationTolerance)
			&& Rotation.AngularDistance(Record.Rotation) <= PoseRotationTolerance)
		{
			return;
		}
		Record.Location = Location;
		Record.Rotation = Rotation;

		const double LocationArray[] = { Location.X, Location.Y, Location.Z };
		const double RotationArray[] = { Rotation.X, Rotation.Y, Rotation.Z, Rotation.W };
		UE_TRACE_MINIMAL_LOG(VersePerception, Pose, VersePerceptionChannel)
			<< Pose.RecordingTime(FObjectTrace::GetWorldElapsedTime(&World))
			<< Pose.ObjectId(ObjectId)
			<< Pose.Location(LocationArray, UE_ARRAY_COUNT(LocationArray))
			<< Pose.Rotation(RotationArray, UE_ARRAY_COUNT(RotationArray));
	}

	/** Writes a SightCone event when the detector's cone changed, or ShapeCleared when it can no longer be read. */
	void SampleCone(const UWorld& World, uint64 ObjectId, const verse::component& Participant, FParticipantRecord& Record)
	{
		FSightDetectorCone Cone;
		if (!ReadSightDetectorCone(&Participant, Cone))
		{
			if (Record.Cone.IsSet())
			{
				Record.Cone.Reset();
				WriteShapeCleared(World, ObjectId, EShapeKind::SightCone);
			}
			return;
		}

		if (Record.Cone.IsSet()
			&& Record.Cone->PeripheralVisionAngleDegrees == Cone.PeripheralVisionAngleDegrees
			&& Record.Cone->LosePeripheralVisionAngleDegrees == Cone.LosePeripheralVisionAngleDegrees
			&& Record.Cone->SightRadius == Cone.SightRadius
			&& Record.Cone->LoseSightRadius == Cone.LoseSightRadius
			&& Record.Cone->NearClippingRadius == Cone.NearClippingRadius)
		{
			return;
		}
		Record.Cone = Cone;

		UE_TRACE_MINIMAL_LOG(VersePerception, SightCone, VersePerceptionChannel)
			<< SightCone.RecordingTime(FObjectTrace::GetWorldElapsedTime(&World))
			<< SightCone.DetectorId(ObjectId)
			<< SightCone.HalfAngle(FMath::DegreesToRadians(Cone.PeripheralVisionAngleDegrees))
			<< SightCone.LoseHalfAngle(FMath::Min(FMath::DegreesToRadians(Cone.LosePeripheralVisionAngleDegrees), UE_PI))
			<< SightCone.Range(Cone.SightRadius)
			<< SightCone.LoseRange(Cone.LoseSightRadius)
			<< SightCone.NearClipRadius(Cone.NearClippingRadius);
	}

	/** Appends a transform as location, rotation quaternion and optional scale. */
	void AppendTransform(TArray<float>& Out, const FVector& Center, const FQuat& Rotation)
	{
		Out.Append({ static_cast<float>(Center.X), static_cast<float>(Center.Y), static_cast<float>(Center.Z),
			static_cast<float>(Rotation.X), static_cast<float>(Rotation.Y), static_cast<float>(Rotation.Z), static_cast<float>(Rotation.W) });
	}

	/** Writes a SpatialVolume event when the participant's region changed, or ShapeCleared when it has no volume. */
	void SampleVolume(const UWorld& World, uint64 ObjectId, const verse::component& Participant, bool bDetector, FParticipantRecord& Record)
	{
		FSenseRegion Region;
		TOptional<verse::mesh_component*> VolumeMesh;
		const bool bResolved = ResolveSpatialSenseRegion(Participant, Region, VolumeMesh);
		if (!bResolved || (!Region.bVolume && !Region.bRadius))
		{
			if (Record.VolumeHash.IsSet())
			{
				Record.VolumeHash.Reset();
				WriteShapeCleared(World, ObjectId, EShapeKind::SpatialVolume);
			}
			return;
		}

		FTransform MeshToWorld(FVector(Region.Point));
		TArray<float> Spheres;
		TArray<float> Boxes;
		TArray<float> Sphyls;
		TArray<float> TaperedCapsules;
		TArray<float> ConvexEdges;
		if (Region.bRadius)
		{
			Spheres.Append({ 0.f, 0.f, 0.f, static_cast<float>(Region.Radius) });
		}
		else if (VolumeMesh.IsSet())
		{
			verse::mesh_component& Mesh = *VolumeMesh.GetValue();
			MeshToWorld = Mesh.GetTransform();
			if (Region.bQueryable && Mesh.IsEnabled().IsSet())
			{
				FVolumeCollision Collision;
				GatherQueryCollision(Mesh, Collision);
				for (const FKSphereElem& Elem : Collision.Spheres)
				{
					Spheres.Append({ static_cast<float>(Elem.Center.X), static_cast<float>(Elem.Center.Y), static_cast<float>(Elem.Center.Z), static_cast<float>(Elem.Radius) });
				}
				for (const FKBoxElem& Elem : Collision.Boxes)
				{
					AppendTransform(Boxes, Elem.Center, Elem.Rotation.Quaternion());
					Boxes.Append({ static_cast<float>(Elem.X), static_cast<float>(Elem.Y), static_cast<float>(Elem.Z) });
				}
				for (const FKSphylElem& Elem : Collision.Sphyls)
				{
					AppendTransform(Sphyls, Elem.Center, Elem.Rotation.Quaternion());
					Sphyls.Append({ static_cast<float>(Elem.Radius), static_cast<float>(Elem.Length) });
				}
				for (const FKTaperedCapsuleElem& Elem : Collision.TaperedCapsules)
				{
					AppendTransform(TaperedCapsules, Elem.Center, Elem.Rotation.Quaternion());
					TaperedCapsules.Append({ static_cast<float>(Elem.Radius0), static_cast<float>(Elem.Radius1), static_cast<float>(Elem.Length) });
				}
				TArray<TPair<FVector, FVector>> Edges;
				for (const Chaos::FConvexPtr& Convex : Collision.Convexes)
				{
					GatherConvexEdges(*Convex, Edges);
				}
				for (int32 EdgeIndex = 0; EdgeIndex < FMath::Min(Edges.Num(), MaxConvexEdgesPerVolume); ++EdgeIndex)
				{
					const TPair<FVector, FVector>& Edge = Edges[EdgeIndex];
					ConvexEdges.Append({ static_cast<float>(Edge.Key.X), static_cast<float>(Edge.Key.Y), static_cast<float>(Edge.Key.Z),
						static_cast<float>(Edge.Value.X), static_cast<float>(Edge.Value.Y), static_cast<float>(Edge.Value.Z) });
				}
			}
		}

		const FVector MeshLocation = MeshToWorld.GetLocation();
		const FQuat MeshRotation = MeshToWorld.GetRotation();
		const FVector MeshScale = MeshToWorld.GetScale3D();
		const double MeshArray[] = { MeshLocation.X, MeshLocation.Y, MeshLocation.Z, MeshRotation.X, MeshRotation.Y, MeshRotation.Z, MeshRotation.W, MeshScale.X, MeshScale.Y, MeshScale.Z };
		const double AabbMin[] = { Region.AabbMin.X, Region.AabbMin.Y, Region.AabbMin.Z };
		const double AabbMax[] = { Region.AabbMax.X, Region.AabbMax.Y, Region.AabbMax.Z };

		uint32 Hash = GetTypeHash(Region.bQueryable);
		Hash = FCrc::MemCrc32(MeshArray, sizeof(MeshArray), Hash);
		Hash = FCrc::MemCrc32(AabbMin, sizeof(AabbMin), Hash);
		Hash = FCrc::MemCrc32(AabbMax, sizeof(AabbMax), Hash);
		for (const TArray<float>* Shapes : { &Spheres, &Boxes, &Sphyls, &TaperedCapsules, &ConvexEdges })
		{
			Hash = FCrc::MemCrc32(Shapes->GetData(), Shapes->Num() * sizeof(float), Hash);
		}
		if (Record.VolumeHash.IsSet() && Record.VolumeHash.GetValue() == Hash)
		{
			return;
		}
		Record.VolumeHash = Hash;

		UE_TRACE_MINIMAL_LOG(VersePerception, SpatialVolume, VersePerceptionChannel)
			<< SpatialVolume.RecordingTime(FObjectTrace::GetWorldElapsedTime(&World))
			<< SpatialVolume.ParticipantId(ObjectId)
			<< SpatialVolume.bDetector(bDetector)
			<< SpatialVolume.bQueryable(Region.bQueryable)
			<< SpatialVolume.AabbMin(AabbMin, UE_ARRAY_COUNT(AabbMin))
			<< SpatialVolume.AabbMax(AabbMax, UE_ARRAY_COUNT(AabbMax))
			<< SpatialVolume.MeshToWorld(MeshArray, UE_ARRAY_COUNT(MeshArray))
			<< SpatialVolume.Spheres(Spheres.GetData(), Spheres.Num())
			<< SpatialVolume.Boxes(Boxes.GetData(), Boxes.Num())
			<< SpatialVolume.Sphyls(Sphyls.GetData(), Sphyls.Num())
			<< SpatialVolume.TaperedCapsules(TaperedCapsules.GetData(), TaperedCapsules.Num())
			<< SpatialVolume.ConvexEdges(ConvexEdges.GetData(), ConvexEdges.Num());
	}

	/** Records the pose and shape of every sampled participant that changed since it was last recorded. */
	void SampleParticipants()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(VersePerceptionTrace_SampleParticipants);
		FTraceState& TraceState = GetState();
		for (auto It = TraceState.Participants.CreateIterator(); It; ++It)
		{
			FParticipantRecord& Record = It.Value();
			const verse::component* Participant = Record.Participant.Get();
			const UWorld* World = GetTraceableWorld(Participant);
			const TOptional<FTransform> Transform = World != nullptr ? GetParticipantTransform(*Participant) : TOptional<FTransform>();
			if (!Transform.IsSet())
			{
				// A participant that left the scene has no world of its own any more, so the last one it was sampled in is used.
				const UWorld* ClearWorld = World != nullptr ? World : Record.LastWorld.Get();
				if (ClearWorld != nullptr && Record.ObjectId != 0)
				{
					if (Record.Cone.IsSet())
					{
						WriteShapeCleared(*ClearWorld, Record.ObjectId, EShapeKind::SightCone);
					}
					if (Record.VolumeHash.IsSet())
					{
						WriteShapeCleared(*ClearWorld, Record.ObjectId, EShapeKind::SpatialVolume);
					}
					if (Record.Location.IsSet())
					{
						WriteShapeCleared(*ClearWorld, Record.ObjectId, EShapeKind::Pose);
					}
				}
				It.RemoveCurrent();
				continue;
			}

			const uint64 ObjectId = TraceAndGetId(Participant);
			Record.ObjectId = ObjectId;
			Record.LastWorld = World;
			SamplePose(*World, ObjectId, Transform.GetValue(), Record);
			if (Participant->IsA<verse::sight_detector_component>())
			{
				SampleCone(*World, ObjectId, *Participant, Record);
			}
			bool bDetector = false;
			if (IsSpatialParticipant(*Participant, bDetector))
			{
				SampleVolume(*World, ObjectId, *Participant, bDetector, Record);
			}
		}
	}

	/** While recording, writes the baseline once and samples participants at a fixed rate. */
	bool Tick(float DeltaTime)
	{
		FTraceState& TraceState = GetState();
		if (!IsRecording())
		{
			if (TraceState.bWasChannelEnabled)
			{
				TraceState.Participants.Reset();
				TraceState.bWasChannelEnabled = false;
				SetHooksRecording(false);
			}
			return true;
		}

		TRACE_CPUPROFILER_EVENT_SCOPE(VersePerceptionTrace_Tick);
		BeginRecordingIfNeeded();
		if (TraceState.bBaselinePending)
		{
			TraceState.bBaselinePending = false;
			SetHooksRecording(true);
			WriteBaseline();
		}

		const double Now = FPlatformTime::Seconds();
		if (Now >= TraceState.NextParticipantRefresh)
		{
			SetHooksRecording(true);
			ScanParticipants();
			TraceState.NextParticipantRefresh = Now + ParticipantRefreshSeconds;
		}
		if (Now >= TraceState.NextSample)
		{
			SampleParticipants();
			TraceState.NextSample = Now + SampleSeconds;
		}
		return true;
	}

	/** Turns the channel on and off with Rewind Debugger recordings. */
	class FRewindDebuggerPerceptionRuntime final : public IRewindDebuggerRuntimeExtension
	{
	public:
		//~ Begin IRewindDebuggerRuntimeExtension Interface
		virtual void RecordingStarted() override
		{
			GBaselineRequested = true;
			UE::Trace::ToggleChannel(ChannelName, true);
		}

		virtual void RecordingStopped() override
		{
			UE::Trace::ToggleChannel(ChannelName, false);
		}
		//~ End IRewindDebuggerRuntimeExtension Interface
	};

	/** The registered recording hook. */
	FRewindDebuggerPerceptionRuntime GRewindDebuggerRuntime;

	/** Runs Body once the enclosing Verse or AutoRTFM transaction commits, or now outside one. */
	template <typename BodyType>
	void OnCommit(BodyType&& Body)
	{
		::Verse::Stm::OnCommit(Forward<BodyType>(Body));
	}
}

bool IsRecording()
{
	return TraceLocals::GTraceEnabled && UE_TRACE_MINIMAL_CHANNELEXPR_IS_ENABLED(VersePerceptionChannel);
}

bool IsRecordingHearing()
{
	return TraceLocals::GTraceHearingEnabled && IsRecording();
}

void OutputTransition(const FTransition& Transition)
{
	using namespace TraceLocals;
	if (!IsRecording() || Transition.Detector == nullptr || Transition.Emitter == nullptr)
	{
		return;
	}

	FOpenDetection Detection;
	Detection.Detector = Transition.Detector;
	Detection.Emitter = Transition.Emitter;
	Detection.DetectedEntity = Transition.DetectedEntity;
	Detection.Sense = Transition.Sense;
	Detection.Position = Transition.Position;
	Detection.DetectorPosition = Transition.DetectorPosition;
	Detection.Value = Transition.Value;
	Detection.World = Transition.Detector->GetWorld();
	OnCommit([Detection = MoveTemp(Detection), State = Transition.State, bBaseline = GWritingBaseline]()
	{
		if (Detection.Detector.IsValid() && Detection.Emitter.IsValid())
		{
			CommitTransition(Detection, State, bBaseline);
		}
	});
}

void OutputDetectionsReset(const UObject* Detector)
{
	using namespace TraceLocals;
	if (!IsRecording() || Detector == nullptr)
	{
		return;
	}

	OnCommit([WeakDetector = TWeakObjectPtr<const UObject>(Detector), WeakWorld = TWeakObjectPtr<const UWorld>(Detector->GetWorld())]()
	{
		if (WeakDetector.IsValid())
		{
			CommitReset(WeakDetector, nullptr, /*SubscriptionId*/ 0, /*bWholeDetector*/ true, WeakWorld);
		}
	});
}

void OutputSubscriptionReset(const UObject* Detector, const UObject* Receiver, int64 SubscriptionId)
{
	using namespace TraceLocals;
	if (!IsRecording() || Detector == nullptr || Receiver == nullptr)
	{
		return;
	}

	OnCommit([WeakDetector = TWeakObjectPtr<const UObject>(Detector), WeakReceiver = TWeakObjectPtr<const UObject>(Receiver), SubscriptionId,
		WeakWorld = TWeakObjectPtr<const UWorld>(Detector->GetWorld())]()
	{
		if (WeakDetector.IsValid() && WeakReceiver.IsValid())
		{
			CommitReset(WeakDetector, WeakReceiver, SubscriptionId, /*bWholeDetector*/ false, WeakWorld);
		}
	});
}

void OutputDelivery(const FDelivery& Delivery)
{
	using namespace TraceLocals;
	if (!IsRecording() || Delivery.Detector == nullptr || Delivery.Emitter == nullptr || Delivery.Receiver == nullptr)
	{
		return;
	}

	FHeldDelivery Held;
	Held.Detector = Delivery.Detector;
	Held.Emitter = Delivery.Emitter;
	Held.Receiver = Delivery.Receiver;
	Held.SubscriptionId = Delivery.SubscriptionId;
	Held.World = Delivery.Detector->GetWorld();
	OnCommit([Held = MoveTemp(Held), State = Delivery.State, bDelivered = Delivery.bDelivered, bBaseline = GWritingBaseline]()
	{
		if (Held.Detector.IsValid() && Held.Emitter.IsValid() && Held.Receiver.IsValid())
		{
			CommitDelivery(Held, State, bDelivered, bBaseline);
		}
	});
}

void OutputAwareness(const FAwarenessChange& Change)
{
	using namespace TraceLocals;
	if (!IsRecording() || Change.Receiver == nullptr)
	{
		return;
	}

	FAwarenessRecord Record;
	Record.Receiver = Change.Receiver;
	Record.Event = Change.Event;
	Record.DetectedEntity = Change.DetectedEntity;
	Record.Sense = Change.Sense;
	Record.World = Change.Receiver->GetWorld();
	OnCommit([Record = MoveTemp(Record), Kind = Change.Kind, State = Change.State, bBaseline = GWritingBaseline]()
	{
		if (Record.Receiver.IsValid())
		{
			CommitAwareness(Record, Kind, State, bBaseline);
		}
	});
}

void OutputEngineNoise(const FEngineNoise& Noise)
{
	using namespace TraceLocals;
	if (!IsRecording() || Noise.InstigatorEntity == nullptr)
	{
		return;
	}
	BeginRecordingIfNeeded();
	const UWorld* World = GetTraceableWorld(Noise.InstigatorEntity);
	if (World == nullptr)
	{
		return;
	}

	const uint64 InstigatorEntityId = TraceAndGetId(Noise.InstigatorEntity);
	const uint64 EmitterId = TraceAndGetId(Noise.Emitter);
	const double Location[] = { Noise.Location.X, Noise.Location.Y, Noise.Location.Z };
	UE_TRACE_MINIMAL_LOG(VersePerception, EngineNoise, VersePerceptionChannel)
		<< EngineNoise.RecordingTime(FObjectTrace::GetWorldElapsedTime(World))
		<< EngineNoise.InstigatorEntityId(InstigatorEntityId)
		<< EngineNoise.EmitterId(EmitterId)
		<< EngineNoise.Location(Location, UE_ARRAY_COUNT(Location))
		<< EngineNoise.Reach(Noise.Reach)
		<< EngineNoise.Loudness(Noise.Loudness)
		<< EngineNoise.bDefaultReach(Noise.bDefaultReach)
		<< EngineNoise.DetectorsReached(static_cast<uint32>(FMath::Max(Noise.DetectorsReached, 0)));
}

void Startup()
{
	using namespace TraceLocals;
	IModularFeatures::Get().RegisterModularFeature(IRewindDebuggerRuntimeExtension::ModularFeatureName, &GRewindDebuggerRuntime);
	GetState().TickerHandle = FTSTicker::GetCoreTicker().AddTicker(TEXT("VersePerceptionTrace"), 0.f, &Tick);
}

void Shutdown()
{
	using namespace TraceLocals;
	FTSTicker::RemoveTicker(GetState().TickerHandle);
	GetState() = FTraceState();
	IModularFeatures::Get().UnregisterModularFeature(IRewindDebuggerRuntimeExtension::ModularFeatureName, &GRewindDebuggerRuntime);
}
}
namespace
{
	/** The trace's state for a Verse sense_detection_state. */
	UE::VersePerception::Trace::EState ToTraceState(Esense_detection_state State)
	{
		switch (State)
		{
		case Esense_detection_state::Inactive:
			return UE::VersePerception::Trace::EState::Inactive;
		case Esense_detection_state::Instant:
			return UE::VersePerception::Trace::EState::Instant;
		default:
			return UE::VersePerception::Trace::EState::Active;
		}
	}

	/** World location of Component's entity, or zero when it has none. */
	FVector GetEntityLocation(const verse::component& Component)
	{
		const verse::entity* Entity = Component.IsInEntity() ? Component.GetEntity() : nullptr;
		const verse::transform_component* Transform = Entity != nullptr ? verse::transform_component::GetNearestTransformComponent(Entity) : nullptr;
		return Transform != nullptr ? Transform->GetGlobalFTransformUntracked().GetLocation() : FVector::ZeroVector;
	}
}
#endif // VERSEPERCEPTION_TRACE_ENABLED

namespace verse
{
namespace Perception
{
	void TraceSightTransition(TNonNullPtr<sight_detector_component> Detector, TNonNullPtr<sight_emitter_component> Emitter, TNonNullPtr<entity> DetectedEntity,
		Esense_detection_state State, double Clarity, ::FVVector3 const& Position, ::FVVector3 const& DetectorPosition)
	{
#if VERSEPERCEPTION_TRACE_ENABLED
		if (!UE::VersePerception::Trace::IsRecording())
		{
			return;
		}
		UE::VersePerception::Trace::FTransition Transition;
		Transition.Detector = Detector.Get();
		Transition.Emitter = Emitter.Get();
		Transition.DetectedEntity = DetectedEntity.Get();
		Transition.Sense = UE::VersePerception::Trace::ESense::Sight;
		Transition.State = ToTraceState(State);
		Transition.Position = VerseSpatialMath::ToFVector(Position);
		Transition.DetectorPosition = VerseSpatialMath::ToFVector(DetectorPosition);
		Transition.Value = static_cast<float>(Clarity);
		UE::VersePerception::Trace::OutputTransition(Transition);
#endif
	}

	void TraceHearingTransition(TNonNullPtr<hearing_detector_component> Detector, TNonNullPtr<hearing_emitter_component> Emitter, TNonNullPtr<entity> DetectedEntity,
		Esense_detection_state State, double Loudness, ::FVVector3 const& Position)
	{
#if VERSEPERCEPTION_TRACE_ENABLED
		if (!UE::VersePerception::Trace::IsRecording())
		{
			return;
		}
		UE::VersePerception::Trace::FTransition Transition;
		Transition.Detector = Detector.Get();
		Transition.Emitter = Emitter.Get();
		Transition.DetectedEntity = DetectedEntity.Get();
		Transition.Sense = UE::VersePerception::Trace::ESense::Hearing;
		Transition.State = ToTraceState(State);
		Transition.Position = VerseSpatialMath::ToFVector(Position);
		Transition.DetectorPosition = GetEntityLocation(*Detector);
		Transition.Value = static_cast<float>(Loudness);
		UE::VersePerception::Trace::OutputTransition(Transition);
#endif
	}

	void TraceTouchTransition(TNonNullPtr<component> Detector, TNonNullPtr<component> Emitter, TNonNullPtr<entity> DetectedEntity, Esense_detection_state State)
	{
#if VERSEPERCEPTION_TRACE_ENABLED
		if (!UE::VersePerception::Trace::IsRecording())
		{
			return;
		}
		UE::VersePerception::Trace::FTransition Transition;
		Transition.Detector = Detector.Get();
		Transition.Emitter = Emitter.Get();
		Transition.DetectedEntity = DetectedEntity.Get();
		Transition.Sense = UE::VersePerception::Trace::ESense::Touch;
		Transition.State = ToTraceState(State);
		Transition.Position = GetEntityLocation(*Emitter);
		Transition.DetectorPosition = GetEntityLocation(*Detector);
		UE::VersePerception::Trace::OutputTransition(Transition);
#endif
	}

	void TraceDetectionsReset(TNonNullPtr<component> Detector)
	{
#if VERSEPERCEPTION_TRACE_ENABLED
		if (!UE::VersePerception::Trace::IsRecording())
		{
			return;
		}
		UE::VersePerception::Trace::OutputDetectionsReset(Detector.Get());
#endif
	}

	void TraceSubscriptionReset(TNonNullPtr<component> Detector, TNonNullPtr<entity> Receiver, int64 SubscriptionId)
	{
#if VERSEPERCEPTION_TRACE_ENABLED
		if (!UE::VersePerception::Trace::IsRecording())
		{
			return;
		}
		UE::VersePerception::Trace::OutputSubscriptionReset(Detector.Get(), Receiver.Get(), SubscriptionId);
#endif
	}

	void TraceSenseDelivery(TNonNullPtr<component> Detector, TNonNullPtr<component> Emitter, TNonNullPtr<entity> Receiver, int64 SubscriptionId, Esense_detection_state State, bool bDelivered)
	{
#if VERSEPERCEPTION_TRACE_ENABLED
		if (!UE::VersePerception::Trace::IsRecording())
		{
			return;
		}
		UE::VersePerception::Trace::FDelivery Delivery;
		Delivery.Detector = Detector.Get();
		Delivery.Emitter = Emitter.Get();
		Delivery.Receiver = Receiver.Get();
		Delivery.SubscriptionId = SubscriptionId;
		Delivery.State = ToTraceState(State);
		Delivery.bDelivered = bDelivered;
		UE::VersePerception::Trace::OutputDelivery(Delivery);
#endif
	}

	void TraceSenseDeliveries(TNonNullPtr<component> Detector, TNonNullPtr<component> Emitter, Esense_detection_state State,
		TArray<TNonNullPtr<entity>> const& Receivers, TArray<int64> const& SubscriptionIds, TArray<bool> const& Delivered)
	{
#if VERSEPERCEPTION_TRACE_ENABLED
		if (!UE::VersePerception::Trace::IsRecording())
		{
			return;
		}
		const int32 Count = FMath::Min3(Receivers.Num(), SubscriptionIds.Num(), Delivered.Num());
		for (int32 Index = 0; Index < Count; ++Index)
		{
			UE::VersePerception::Trace::FDelivery Delivery;
			Delivery.Detector = Detector.Get();
			Delivery.Emitter = Emitter.Get();
			Delivery.Receiver = Receivers[Index].Get();
			Delivery.SubscriptionId = SubscriptionIds[Index];
			Delivery.State = ToTraceState(State);
			Delivery.bDelivered = Delivered[Index];
			UE::VersePerception::Trace::OutputDelivery(Delivery);
		}
#endif
	}
}
}

namespace verse
{
	PERCEPTION_TRACE_HOOK_IMPL();
}
