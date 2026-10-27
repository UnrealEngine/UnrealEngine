// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "AudioInsightsQueryTypes.generated.h"

// Fields shared by every Audio Insights query filter. Per-type filters derive from it. An empty filter matches everything.
USTRUCT(BlueprintType)
struct FAudioInsightsQueryFilter
{
	GENERATED_BODY()

	// Exact object paths of the assets to match.
	UPROPERTY(BlueprintReadWrite, Category = "Audio Insights|Queries")
	TArray<FString> AssetPaths;

	// Case-insensitive substring the display name must contain.
	UPROPERTY(BlueprintReadWrite, Category = "Audio Insights|Queries")
	FString NameContains;

	// Audio device to read. INDEX_NONE is the device the UI world filter shows; an explicit id never changes the UI.
	UPROPERTY(BlueprintReadWrite, Category = "Audio Insights|Queries")
	int64 DeviceId = INDEX_NONE;
};

// One timestamped value. Time is in trace seconds, the cache clock.
USTRUCT(BlueprintType)
struct FAudioInsightsDataPoint
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	double Time = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	float Value = 0.0f;
};

// History of one parameter of one entry, oldest point first.
USTRUCT(BlueprintType)
struct FAudioInsightsHistorySeries
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	int64 Id = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	FString AssetPath;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	FString DisplayName;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	FName ParameterName;

	// True when the requested start time is earlier than the oldest data the cache still holds.
	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	bool bTruncated = false;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	TArray<FAudioInsightsDataPoint> Points;

	// Channel index for per-channel parameters such as envelopes, INDEX_NONE for every other parameter.
	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	int32 Channel = INDEX_NONE;
};

// Bounds of the Audio Insights cache in trace seconds.
USTRUCT(BlueprintType)
struct FAudioInsightsTimeInfo
{
	GENERATED_BODY()

	// Oldest cached timestamp. 0 while bHasCachedData is false.
	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	double CacheStartTime = 0.0;

	// Newest cached timestamp; "now" for history windows. 0 while bHasCachedData is false.
	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	double CacheEndTime = 0.0;

	// True while the Audio Insights time marker is paused, which freezes live values. Whether new data still enters the cache depends on the Stop Cache When Paused setting.
	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	bool bIsCachePaused = false;

	// False until the first message reaches the cache, e.g. right after StartAnalysis; the cache bounds are meaningless until then.
	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	bool bHasCachedData = false;
};

// One audio device queries can read.
USTRUCT(BlueprintType)
struct FAudioInsightsAudioDevice
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	int64 DeviceId = INDEX_NONE;

	// Worlds using the device, as shown in the UI world filter.
	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	FString DisplayName;

	// True for the device the UI world filter shows.
	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	bool bIsSelected = false;
};

// An Audio Insights bookmark found in the cache.
USTRUCT(BlueprintType)
struct FAudioInsightsBookmark
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	double Time = 0.0;

	// Label as passed to AddBookmark, without the Audio Insights prefix.
	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	FString Label;
};

// Kind of asset an active sound plays, the categories of the Sounds dashboard.
UENUM(BlueprintType)
enum class EAudioInsightsSoundCategory : uint8
{
	// Sounds the Sounds dashboard lists under Others.
	Other,
	MetaSound,
	SoundCue,
	ProceduralSource,
	SoundWave,
	SoundCueTemplate
};

// Traced values of an active sound. Amplitude is the linear source envelope.
UENUM(BlueprintType)
enum class EAudioInsightsSoundParameter : uint8
{
	Volume,
	Pitch,
	Priority,
	Distance,
	DistanceAttenuation,
	LPFFrequency,
	HPFFrequency,
	Amplitude,
	RelativeRenderCost
};

// Selects active sounds. Every non-empty field must match.
USTRUCT(BlueprintType)
struct FAudioInsightsSoundFilter : public FAudioInsightsQueryFilter
{
	GENERATED_BODY()

	// Exact labels of the actors the sounds play on.
	UPROPERTY(BlueprintReadWrite, Category = "Audio Insights|Queries")
	TArray<FString> ActorLabels;

	UPROPERTY(BlueprintReadWrite, Category = "Audio Insights|Queries")
	TArray<EAudioInsightsSoundCategory> Categories;

	// Active sound play order ids, as returned in FAudioInsightsSound::PlayOrderId and FAudioInsightsHistorySeries::Id.
	UPROPERTY(BlueprintReadWrite, Category = "Audio Insights|Queries")
	TArray<int64> PlayOrderIds;
};

// Latest values of one playing sound. Sounds with several wave instances (sound cues) combine them the way the Sounds dashboard does:
// max Volume and Priority, min Distance, summed RelativeRenderCost, every other parameter averaged.
USTRUCT(BlueprintType)
struct FAudioInsightsSound
{
	GENERATED_BODY()

	// Active sound play order id, unique per playback.
	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	int64 PlayOrderId = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	int64 DeviceId = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	FString AssetPath;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	FString DisplayName;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	FString ActorLabel;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	FString AudioComponentName;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	EAudioInsightsSoundCategory Category = EAudioInsightsSoundCategory::Other;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	float Volume = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	float Pitch = 1.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	float Priority = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	float Distance = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	float DistanceAttenuation = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	float LPFFrequency = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	float HPFFrequency = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	float Amplitude = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	float RelativeRenderCost = 0.0f;
};

// Traced values of a submix. Activity values are 1 while the signal is not silent and 0 otherwise. Envelope is the linear output envelope
// scaled by the submix output volume, with one series per channel.
UENUM(BlueprintType)
enum class EAudioInsightsSubmixParameter : uint8
{
	// Input of the submix (child submixes and sources) before its effect chain.
	HasInputActivity,
	HasActivity,
	Envelope
};

// Selects submixes. Every non-empty field must match.
USTRUCT(BlueprintType)
struct FAudioInsightsSubmixFilter : public FAudioInsightsQueryFilter
{
	GENERATED_BODY()

	// Submix ids, as returned in FAudioInsightsSubmix::SubmixId and FAudioInsightsHistorySeries::Id.
	UPROPERTY(BlueprintReadWrite, Category = "Audio Insights|Queries")
	TArray<int64> SubmixIds;
};

// Latest values of one submix.
USTRUCT(BlueprintType)
struct FAudioInsightsSubmix
{
	GENERATED_BODY()

	// Hash of the submix object path, the same on every device.
	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	int64 SubmixId = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	int64 DeviceId = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	FString AssetPath;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	FString DisplayName;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	bool bIsMainSubmix = false;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	int32 NumChannels = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	bool bHasInputActivity = false;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	bool bHasActivity = false;

	// Envelope only updates while this is true.
	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	bool bEnvelopeFollowerEnabled = false;

	// Linear envelope per channel, scaled by the submix output volume.
	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	TArray<float> Envelope;
};

// Traced values of an audio bus. HasActivity is 1 while the bus is not silent and 0 otherwise. Envelope is the linear envelope, with one series per channel.
UENUM(BlueprintType)
enum class EAudioInsightsAudioBusParameter : uint8
{
	HasActivity,
	Envelope
};

// Selects audio buses. Every non-empty field must match. Code-generated buses have no asset path, so AssetPaths only matches asset-based buses.
USTRUCT(BlueprintType)
struct FAudioInsightsAudioBusFilter : public FAudioInsightsQueryFilter
{
	GENERATED_BODY()

	// Audio bus ids, as returned in FAudioInsightsAudioBus::AudioBusId and FAudioInsightsHistorySeries::Id.
	UPROPERTY(BlueprintReadWrite, Category = "Audio Insights|Queries")
	TArray<int64> AudioBusIds;
};

// Latest values of one audio bus.
USTRUCT(BlueprintType)
struct FAudioInsightsAudioBus
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	int64 AudioBusId = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	int64 DeviceId = INDEX_NONE;

	// Empty for code-generated buses.
	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	FString AssetPath;

	// Asset name for asset-based buses, the traced bus name for code-generated ones.
	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	FString DisplayName;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	bool bIsAssetBased = false;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	int32 NumChannels = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	bool bHasActivity = false;

	// Envelope only updates while this is true.
	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	bool bEnvelopeFollowerEnabled = false;

	// Linear envelope per channel.
	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	TArray<float> Envelope;
};

// Traced output loudness values, measured on the main submix. TruePeak is in dBTP; loudness values and range bounds are in LUFS.
UENUM(BlueprintType)
enum class EAudioInsightsOutputLoudnessParameter : uint8
{
	TruePeak,
	MomentaryLoudness,
	ShortTermLoudness,
	// Gated integrated loudness over at most the last 30 minutes.
	LongTermLoudness,
	LoudnessRangeLowerBound,
	LoudnessRangeUpperBound
};

// Selects the output loudness of one device. The output meter measures each device's main submix and has no asset or name to match.
USTRUCT(BlueprintType)
struct FAudioInsightsOutputLoudnessFilter
{
	GENERATED_BODY()

	// Audio device to read. INDEX_NONE is the device the UI world filter shows; an explicit id never changes the UI.
	UPROPERTY(BlueprintReadWrite, Category = "Audio Insights|Queries")
	int64 DeviceId = INDEX_NONE;
};

// Latest output loudness of one device, measured on its main submix. TruePeak is in dBTP; loudness values and range bounds are in LUFS.
USTRUCT(BlueprintType)
struct FAudioInsightsOutputLoudness
{
	GENERATED_BODY()

	// Id of the measured main submix, the same as its FAudioInsightsSubmix::SubmixId.
	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	int64 SubmixId = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	int64 DeviceId = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	float TruePeak = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	float MomentaryLoudness = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	float ShortTermLoudness = 0.0f;

	// Gated integrated loudness over at most the last 30 minutes.
	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	float LongTermLoudness = 0.0f;

	// Both bounds are 0 until enough audio was measured for a loudness range.
	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	float LoudnessRangeLowerBound = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries")
	float LoudnessRangeUpperBound = 0.0f;
};
