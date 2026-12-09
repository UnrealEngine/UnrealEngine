// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"

#define UE_API PIXELSTREAMING2RTC_API

/**
 * Stat categories used by Pixel Streaming.
 *
 * These are category stems. The category keys reported by IPixelStreaming2Stats::QueryPeerStat are these
 * stems decorated with the track index and, for tracks, the rid or ssrc, for example
 * "video-track-outbound [0] (high)". Match a key against a stem with FString::StartsWith, not ==.
 */
namespace PixelStreaming2StatCategories
{
	UE_API extern const FString LocalVideoTrack;
	UE_API extern const FString LocalAudioTrack;
	UE_API extern const FString VideoSource;
	UE_API extern const FString AudioSource;
	UE_API extern const FString VideoCodec;
	UE_API extern const FString AudioCodec;
	UE_API extern const FString DataChannel;
	UE_API extern const FString RemoteVideoTrack;
	UE_API extern const FString RemoteAudioTrack;
	UE_API extern const FString CandidatePair;
} // namespace PixelStreaming2StatCategories

#undef UE_API
