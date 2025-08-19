// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "FrameAnimationData.h"

#include "AudioDrivenAnimationConfig.generated.h"

#define UE_API METAHUMANSPEECH2FACE_API

USTRUCT(BlueprintType)
struct FAudioDrivenAnimationModels
{
	GENERATED_BODY()

	UE_API FAudioDrivenAnimationModels();

	// The model which will be used for audio encoding
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Properties, meta = (AllowedClasses = "/Script/NNE.NNEModelData"))
	FSoftObjectPath AudioEncoder;

	// The model which will be used for decoding the animation
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Properties, meta = (AllowedClasses = "/Script/NNE.NNEModelData"))
	FSoftObjectPath AnimationDecoder;
};

UENUM(BlueprintType)
enum class EAudioDrivenAnimationOutputControls : uint8
{
	FullFace UMETA(DisplayName = "Default (Full Face)"),
	MouthOnly,
};

UENUM(BlueprintType)
enum class EAudioDrivenAnimationMood : uint8
{
	AutoDetect      = 255, // Auto-detect

	Neutral         = 0,
	Happiness       = 1,
	Sadness         = 2,
	Disgust         = 3,
	Anger           = 4,
	Surprise        = 5,
	Fear            = 6,
	Love            = 7,
	Calm            = 8,
	Embarrassment   = 9,
	Confidence      = 10,
	Envy            = 11,
	Empathy         = 12,
	Regret          = 13,
	Excitement      = 14,
	Boredom         = 15,
	Contempt        = 16,
	Playfulness     = 17,
	Sulking         = 18,
	Confusion       = 19,
	Concern         = 20
};

USTRUCT(BlueprintType)
struct FAudioDrivenAnimationSolveOverrides
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Properties)
	EAudioDrivenAnimationMood Mood = EAudioDrivenAnimationMood::AutoDetect;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Properties, Meta = (UIMin = 0.0, ClampMin = 0.0, UIMax = 1.0, ClampMax = 1.0, Delta = 0.01))
	float MoodIntensity = 1.0;
};

#undef UE_API
