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
	AutoDetect      = 255 UMETA(DisplayName = "Auto Detect"),

	Neutral         = 0 UMETA(DisplayName = "Neutral"),
	Happiness       = 1 UMETA(DisplayName = "Happy"),
	Sadness         = 2 UMETA(DisplayName = "Sad"),
	Disgust         = 3 UMETA(DisplayName = "Disgust"),
	Anger           = 4 UMETA(DisplayName = "Anger"),
	Surprise        = 5 UMETA(DisplayName = "Surprise"),
	Fear            = 6 UMETA(DisplayName = "Fear"),
	Love            = 7 UMETA(DisplayName = "Love"),
	Calm            = 8 UMETA(DisplayName = "Calm"),
	Embarrassment   = 9 UMETA(DisplayName = "Embarrassed"),
	Confidence      = 10 UMETA(DisplayName = "Confident"),
	Envy            = 11 UMETA(DisplayName = "Envy"),
	Empathy         = 12 UMETA(DisplayName = "Empathy"),
	Regret          = 13 UMETA(DisplayName = "Regret"),
	Excitement      = 14 UMETA(DisplayName = "Excited"),
	Boredom         = 15 UMETA(DisplayName = "Bored"),
	Contempt        = 16 UMETA(DisplayName = "Contempt"),
	Playfulness     = 17 UMETA(DisplayName = "Playful"),
	Sulking         = 18 UMETA(DisplayName = "Sulking"),
	Confusion       = 19 UMETA(DisplayName = "Confused"),
	Concern         = 20 UMETA(DisplayName = "Concerned")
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
