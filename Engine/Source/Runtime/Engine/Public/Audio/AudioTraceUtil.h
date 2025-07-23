// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AudioMixerTrace.h"
#include "CoreMinimal.h"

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
		ENGINE_API void SendSoundAssetEventLog(const FActiveSound& InActiveSound, const FString& Event);

		ENGINE_API const FString& GetStartEventName();
		ENGINE_API const FString& GetStopEventName();
	} // namespace EventLog

} // namespace Audio::Trace

#endif // #if UE_AUDIO_PROFILERTRACE_ENABLED