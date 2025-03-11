// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AudioDrivenAnimationModels.generated.h"

/** Struct for holding the audio driven animation models */
USTRUCT(BlueprintType)
struct METAHUMANSPEECH2FACE_API FAudioDrivenAnimationModels
{
	GENERATED_BODY()

	FAudioDrivenAnimationModels();

	/** The model which will be used for audio encoding */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Properties, meta = (AllowedClasses = "/Script/NNE.NNEModelData"))
	FSoftObjectPath AudioEncoder;

	/** The model which will be used for decoding the animation */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Properties, meta = (AllowedClasses = "/Script/NNE.NNEModelData"))
	FSoftObjectPath AnimationDecoder;
};
