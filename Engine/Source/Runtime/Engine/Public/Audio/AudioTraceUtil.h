// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AudioDevice.h"
#include "AudioMixerTrace.h"
#include "CoreMinimal.h"

#define LOCTEXT_NAMESPACE "AudioTraceUtil"

#if UE_AUDIO_PROFILERTRACE_ENABLED

struct FActiveSound;

namespace Audio::Trace
{
	namespace Util
	{
		ENGINE_API FString GetSoundBaseAssetName(const TObjectPtr<UClass> SoundClass);
		ENGINE_API FString GetOwnerActorName(const FActiveSound& InActiveSound);
		ENGINE_API FString GetOwnerActorLabel(const FActiveSound& InActiveSound);
		ENGINE_API FName GetOwnerActorIconName(const FActiveSound& InActiveSound);
		ENGINE_API TObjectPtr<UObject> GetSoundObjectPointer(const FActiveSound& InActiveSound);
	} // namespace Util

	namespace EventLog
	{
		// Event Log in-built event types
		namespace ID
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
		}// namespace ID

		// Add an entry to the Audio Insights Event Log that related to an Active Sound
		// Event may be customized to post custom event types to the Event Log
		ENGINE_API void SendActiveSoundEvent(const FAudioDevice& AudioDevice, const FActiveSound& InActiveSound, const FString& Event);

		// Add an entry to the Audio Insights Event Log
		ENGINE_API void SendEvent(const Audio::FDeviceId AudioDeviceID
								, const FString& Event
								, const uint32 AudioObjectID = INDEX_NONE
								, const FString& AssetPath = FString()
								, const FString& ActorName = FString()
								, const FString& ActorIconName = FString()
								, const FString& SoundClassName = FString());

	} // namespace EventLog

} // namespace Audio::Trace

#endif // #if UE_AUDIO_PROFILERTRACE_ENABLED

#undef LOCTEXT_NAMESPACE // AudioTraceUtil