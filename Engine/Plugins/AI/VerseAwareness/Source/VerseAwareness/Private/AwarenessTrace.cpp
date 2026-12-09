// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Entity.h"
#include "InterfaceInstance.h"
#include "Perception.sense_detection_state.gen.h"
#include "VerseAwareness.Perception.gen.h"
#include "VerseAwareness.Perception.gen.ipp"
#include "VersePerceptionTrace.h"

namespace verse
{
namespace Perception
{
namespace AwarenessTraceLocals
{
	/** Trace state for a Verse detection state. */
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
}

	void TraceAwarenessEvent(TNonNullPtr<entity> Receiver, TInterfaceInstance<scene_event> Event, TNonNullPtr<entity> DetectedEntity, int64 Kind, int64 Sense, Esense_detection_state State)
	{
#if VERSEPERCEPTION_TRACE_ENABLED
		if (!UE::VersePerception::Trace::IsRecording())
		{
			return;
		}
		using namespace UE::VersePerception::Trace;
		FAwarenessChange Change;
		Change.Receiver = Receiver.Get();
		Change.Event = Event.GetObject().Get();
		Change.DetectedEntity = DetectedEntity.Get();
		Change.Kind = static_cast<EAwarenessKind>(FMath::Clamp<int64>(Kind, static_cast<int64>(EAwarenessKind::Received), static_cast<int64>(EAwarenessKind::Forgot)));
		if (Sense >= static_cast<int64>(ESense::Sight) && Sense <= static_cast<int64>(ESense::Touch))
		{
			Change.Sense = static_cast<ESense>(Sense);
		}
		Change.State = AwarenessTraceLocals::ToTraceState(State);
		OutputAwareness(Change);
#endif
	}

	void TraceAwarenessForgetEntity(TNonNullPtr<entity> Receiver, TNonNullPtr<entity> Subject)
	{
#if VERSEPERCEPTION_TRACE_ENABLED
		if (!UE::VersePerception::Trace::IsRecording())
		{
			return;
		}
		UE::VersePerception::Trace::FAwarenessChange Change;
		Change.Receiver = Receiver.Get();
		Change.DetectedEntity = Subject.Get();
		Change.Kind = UE::VersePerception::Trace::EAwarenessKind::ForgotEntity;
		UE::VersePerception::Trace::OutputAwareness(Change);
#endif
	}

	void TraceAwarenessReset(TNonNullPtr<entity> Receiver)
	{
#if VERSEPERCEPTION_TRACE_ENABLED
		if (!UE::VersePerception::Trace::IsRecording())
		{
			return;
		}
		UE::VersePerception::Trace::FAwarenessChange Change;
		Change.Receiver = Receiver.Get();
		Change.Kind = UE::VersePerception::Trace::EAwarenessKind::Reset;
		UE::VersePerception::Trace::OutputAwareness(Change);
#endif
	}
}
}
