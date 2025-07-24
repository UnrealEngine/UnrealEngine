// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Trace/Trace.h"

#ifndef	UE_AUDIO_PROFILERTRACE_ENABLED
	#define UE_AUDIO_PROFILERTRACE_ENABLED UE_TRACE_ENABLED && !UE_BUILD_SHIPPING
#endif // UE_AUDIO_PROFILERTRACE_ENABLED

#if	UE_AUDIO_PROFILERTRACE_ENABLED
	#define AUDIO_MIXER_TRACE_CPUPROFILER_EVENT_SCOPE(Name) TRACE_CPUPROFILER_EVENT_SCOPE(Name)
	AUDIOMIXERCORE_API UE_TRACE_CHANNEL_EXTERN(AudioChannel);
	AUDIOMIXERCORE_API UE_TRACE_CHANNEL_EXTERN(AudioMixerChannel);
#else
	#if CPUPROFILERTRACE_ENABLED
		#define AUDIO_MIXER_TRACE_CPUPROFILER_EVENT_SCOPE(Name) TRACE_CPUPROFILER_EVENT_SCOPE(Name)
	#else // !CPUPROFILERTRACE_ENABLED
		#define AUDIO_MIXER_TRACE_CPUPROFILER_EVENT_SCOPE(Name)
	#endif
#endif

#define LOCTEXT_NAMESPACE "AudioInsightsEventLog"

// Audio Insights Event Log in-built event types
namespace Audio::Trace::EventLog::ID
{
	// Active Sound : Playing Audio
	const FString SoundStart = LOCTEXT("EventLogTraceMessage_Playing", "Playing").ToString();
	const FString SoundStop = LOCTEXT("EventLogTraceMessage_Stopped", "Stopped").ToString();

	// Virtualization
	const FString SoundVirtualized = LOCTEXT("EventLogTraceMessage_Virtualize", "Virtualized").ToString();
	const FString SoundRealized = LOCTEXT("EventLogTraceMessage_Realize", "Realized").ToString();

	// Triggers
	const FString PlayRequestSoundHandle = LOCTEXT("EventLogTraceMessage_PlayRequestedSoundHandle", "Play Request : Sound Handle").ToString();
	const FString StopRequestedSoundHandle = LOCTEXT("EventLogTraceMessage_StopRequestedSoundHandle", "Stop Request : Sound Handle").ToString();

	const FString PlayRequestAudioComponent = LOCTEXT("EventLogTraceMessage_PlayRequestedAudioComponent", "Play Request : Audio Component").ToString();
	const FString StopRequestAudioComponent = LOCTEXT("EventLogTraceMessage_StopRequestedAudioComponent", "Stop Request : Audio Component").ToString();

	const FString PlayRequestOneShot = LOCTEXT("EventLogTraceMessage_PlayRequestedOneShot", "Play Request : One shot").ToString();
	const FString PlayRequestSoundAtLocation = LOCTEXT("EventLogTraceMessage_PlayRequestedSoundAtLocation", "Play Request : Sound at location").ToString();
	const FString PlayRequestSound2D = LOCTEXT("EventLogTraceMessage_PlayRequested2DSound", "Play Request : Play Sound 2D").ToString();
	const FString PlayRequestSlateSound = LOCTEXT("EventLogTraceMessage_PlayRequestedSlateSound", "Play Request : Slate Sound").ToString();

	const FString StopRequestActiveSound = LOCTEXT("EventLogTraceMessage_StopRequestedActiveSound", "Stop Request : Active Sound").ToString();
	const FString StopRequestSoundsUsingResource = LOCTEXT("EventLogTraceMessage_StopRequestedSoundsUsingResource", "Stop Request : Sounds using resource").ToString();
	const FString StopRequestConcurrency = LOCTEXT("EventLogTraceMessage_StopRequestedConcurrency", "Stop Request : Concurrency").ToString();

	const FString PauseSoundRequested = LOCTEXT("EventLogTraceMessage_PauseSoundRequested", "Paused").ToString();
	const FString ResumeSoundRequested = LOCTEXT("EventLogTraceMessage_ResumeSoundRequested", "Resumed").ToString();

	const FString StopAllRequested = LOCTEXT("EventLogTraceMessage_StopAllRequested", "Stop All").ToString();
	const FString FlushAudioDeviceRequested = LOCTEXT("EventLogTraceMessage_FlushAudioDeviceRequested", "Flush Audio Device").ToString();
}

#undef LOCTEXT_NAMESPACE // AudioInsightsEventLog