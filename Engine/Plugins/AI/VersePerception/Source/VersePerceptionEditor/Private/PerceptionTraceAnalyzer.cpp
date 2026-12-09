// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PerceptionTraceAnalyzer.h"

#include "Common/ProviderLock.h"
#include "HAL/LowLevelMemTracker.h"
#include "PerceptionTraceProvider.h"

namespace UE::VersePerception::Editor
{

namespace PerceptionTraceAnalyzerLocals
{
	/** Name of the logger the runtime writes its events under. */
	constexpr const ANSICHAR* LoggerName = "VersePerception";

	/** Reads a three-component double array field, or zero when it is short. */
	FVector ReadVector(const UE::Trace::IAnalyzer::FEventData& EventData, const ANSICHAR* FieldName)
	{
		const TArrayView<const double> Values = EventData.GetArrayView<double>(FieldName);
		return Values.Num() >= 3 ? FVector(Values[0], Values[1], Values[2]) : FVector::ZeroVector;
	}

	/** Copies a float array field. */
	TArray<float> ReadFloats(const UE::Trace::IAnalyzer::FEventData& EventData, const ANSICHAR* FieldName)
	{
		const TArrayView<const float> Values = EventData.GetArrayView<float>(FieldName);
		return TArray<float>(Values.GetData(), Values.Num());
	}

	/** The traced sense of an awareness event, unset for a custom sense. */
	TOptional<ESense> ReadAwarenessSense(uint8 Value)
	{
		if (Value == UE::VersePerception::Trace::OtherSense || Value > static_cast<uint8>(ESense::Touch))
		{
			return {};
		}
		return static_cast<ESense>(Value);
	}
}

FPerceptionTraceAnalyzer::FPerceptionTraceAnalyzer(FPerceptionTraceProvider& InProvider)
	: Provider(InProvider)
{
}

void FPerceptionTraceAnalyzer::OnAnalysisBegin(const FOnAnalysisContext& Context)
{
	using namespace PerceptionTraceAnalyzerLocals;

	FInterfaceBuilder& Builder = Context.InterfaceBuilder;
	Builder.RouteEvent(RouteId_Transition, LoggerName, "Transition");
	Builder.RouteEvent(RouteId_DetectionsReset, LoggerName, "DetectionsReset");
	Builder.RouteEvent(RouteId_Delivery, LoggerName, "Delivery");
	Builder.RouteEvent(RouteId_Pose, LoggerName, "Pose");
	Builder.RouteEvent(RouteId_SightCone, LoggerName, "SightCone");
	Builder.RouteEvent(RouteId_SpatialVolume, LoggerName, "SpatialVolume");
	Builder.RouteEvent(RouteId_ShapeCleared, LoggerName, "ShapeCleared");
	Builder.RouteEvent(RouteId_ParticipantLabel, LoggerName, "ParticipantLabel");
	Builder.RouteEvent(RouteId_Awareness, LoggerName, "Awareness");
	Builder.RouteEvent(RouteId_EngineNoise, LoggerName, "EngineNoise");
}

bool FPerceptionTraceAnalyzer::OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context)
{
	using namespace PerceptionTraceAnalyzerLocals;

	LLM_SCOPE_BYNAME(TEXT("Insights/FPerceptionTraceAnalyzer"));

	TraceServices::FProviderEditScopeLock ProviderEditScope(Provider);

	const FEventData& EventData = Context.EventData;
	const double RecordingTime = EventData.GetValue<double>("RecordingTime");
	switch (RouteId)
	{
	case RouteId_Transition:
	{
		FDetectionPayload Payload;
		Payload.Position = ReadVector(EventData, "Position");
		Payload.DetectorPosition = ReadVector(EventData, "DetectorPosition");
		Payload.Value = EventData.GetValue<float>("Value");
		Provider.AppendTransition(RecordingTime,
			EventData.GetValue<uint64>("DetectorId"),
			EventData.GetValue<uint64>("EmitterId"),
			EventData.GetValue<uint64>("DetectedEntityId"),
			static_cast<ESense>(EventData.GetValue<uint8>("Sense")),
			static_cast<EState>(EventData.GetValue<uint8>("State")),
			EventData.GetValue<bool>("bBaseline"),
			Payload);
		break;
	}
	case RouteId_DetectionsReset:
	{
		Provider.AppendDetectionsReset(RecordingTime, EventData.GetValue<uint64>("DetectorId"), EventData.GetValue<uint64>("ReceiverId"), EventData.GetValue<int64>("SubscriptionId"));
		break;
	}
	case RouteId_Delivery:
	{
		Provider.AppendDelivery(RecordingTime,
			EventData.GetValue<uint64>("DetectorId"),
			EventData.GetValue<uint64>("EmitterId"),
			EventData.GetValue<uint64>("ReceiverId"),
			EventData.GetValue<int64>("SubscriptionId"),
			static_cast<EState>(EventData.GetValue<uint8>("State")),
			EventData.GetValue<bool>("bDelivered"),
			EventData.GetValue<bool>("bBaseline"));
		break;
	}
	case RouteId_Pose:
	{
		const TArrayView<const double> Rotation = EventData.GetArrayView<double>("Rotation");
		const FQuat Quat = Rotation.Num() >= 4 ? FQuat(Rotation[0], Rotation[1], Rotation[2], Rotation[3]) : FQuat::Identity;
		Provider.AppendPose(RecordingTime, EventData.GetValue<uint64>("ObjectId"), ReadVector(EventData, "Location"), Quat);
		break;
	}
	case RouteId_SightCone:
	{
		Provider.AppendSightCone(RecordingTime,
			EventData.GetValue<uint64>("DetectorId"),
			EventData.GetValue<float>("HalfAngle"),
			EventData.GetValue<float>("LoseHalfAngle"),
			EventData.GetValue<float>("Range"),
			EventData.GetValue<float>("LoseRange"),
			EventData.GetValue<float>("NearClipRadius"));
		break;
	}
	case RouteId_SpatialVolume:
	{
		FVolumeSample Sample;
		Sample.Time = RecordingTime;
		Sample.bDetector = EventData.GetValue<bool>("bDetector");
		Sample.bQueryable = EventData.GetValue<bool>("bQueryable");
		Sample.WorldAabb = FBox(ReadVector(EventData, "AabbMin"), ReadVector(EventData, "AabbMax"));
		const TArrayView<const double> MeshToWorld = EventData.GetArrayView<double>("MeshToWorld");
		if (MeshToWorld.Num() >= 10)
		{
			Sample.MeshToWorld = FTransform(
				FQuat(MeshToWorld[3], MeshToWorld[4], MeshToWorld[5], MeshToWorld[6]),
				FVector(MeshToWorld[0], MeshToWorld[1], MeshToWorld[2]),
				FVector(MeshToWorld[7], MeshToWorld[8], MeshToWorld[9]));
		}
		Sample.Spheres = ReadFloats(EventData, "Spheres");
		Sample.Boxes = ReadFloats(EventData, "Boxes");
		Sample.Sphyls = ReadFloats(EventData, "Sphyls");
		Sample.TaperedCapsules = ReadFloats(EventData, "TaperedCapsules");
		Sample.ConvexEdges = ReadFloats(EventData, "ConvexEdges");
		Provider.AppendSpatialVolume(EventData.GetValue<uint64>("ParticipantId"), MoveTemp(Sample));
		break;
	}
	case RouteId_ShapeCleared:
	{
		Provider.AppendShapeCleared(RecordingTime, EventData.GetValue<uint64>("ObjectId"), static_cast<UE::VersePerception::Trace::EShapeKind>(EventData.GetValue<uint8>("Kind")));
		break;
	}
	case RouteId_ParticipantLabel:
	{
		FString Label;
		if (EventData.GetString("Label", Label))
		{
			Provider.AppendParticipantLabel(EventData.GetValue<uint64>("ObjectId"), Label);
		}
		break;
	}
	case RouteId_EngineNoise:
	{
		FEngineNoise Noise;
		Noise.Time = RecordingTime;
		Noise.InstigatorEntityId = EventData.GetValue<uint64>("InstigatorEntityId");
		Noise.EmitterId = EventData.GetValue<uint64>("EmitterId");
		Noise.Location = ReadVector(EventData, "Location");
		Noise.Reach = EventData.GetValue<float>("Reach");
		Noise.Loudness = EventData.GetValue<float>("Loudness");
		Noise.bDefaultReach = EventData.GetValue<bool>("bDefaultReach");
		Noise.DetectorsReached = EventData.GetValue<uint32>("DetectorsReached");
		Provider.AppendEngineNoise(Noise);
		break;
	}
	case RouteId_Awareness:
	{
		FString EventClass;
		EventData.GetString("EventClass", EventClass);
		Provider.AppendAwareness(RecordingTime,
			EventData.GetValue<uint64>("ReceiverId"),
			EventData.GetValue<uint64>("EventId"),
			EventData.GetValue<uint64>("DetectedEntityId"),
			static_cast<EAwarenessKind>(EventData.GetValue<uint8>("Kind")),
			ReadAwarenessSense(EventData.GetValue<uint8>("Sense")),
			static_cast<EState>(EventData.GetValue<uint8>("State")),
			EventData.GetValue<bool>("bBaseline"),
			EventClass);
		break;
	}
	}

	return true;
}

} // namespace UE::VersePerception::Editor
