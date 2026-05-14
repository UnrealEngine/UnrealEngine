// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Curves/CurveFloat.h"
#include "Sound/SoundSubmixSend.h"
#include "SoundSourceBusSend.generated.h"

class USoundSourceBus;
class UAudioBus;

UENUM(BlueprintType)
enum class ESourceBusSendLevelControlMethod : uint8
{
	// A send based on linear interpolation between a distance range and a remapped range
	Linear  UMETA(DisplayName = "Distance Linear"),

	// A send based on a supplied curve mapping (distance = X, send level = Y)
	CustomCurve UMETA(DisplayName = "Distance Custom"),

	// A constant send level (Uses the specified constant send level value. Useful for 2D sounds.)
	Manual UMETA(DisplayName = "Constant"),
};

USTRUCT(BlueprintType)
struct FSoundSourceBusSendInfo
{
	GENERATED_USTRUCT_BODY()

	// Changes the method we use to determine the send level - see enum value tooltips for more information
	UPROPERTY(EditAnywhere, Category = BusSend, meta = (DisplayName = "Send Level Control Method"))
	ESourceBusSendLevelControlMethod SourceBusSendLevelControlMethod;

	// The Source Bus to send the audio to
	UPROPERTY(EditAnywhere, Category = BusSend)
	TObjectPtr<USoundSourceBus> SoundSourceBus;

	// The Audio Bus to send the audio to
	UPROPERTY(EditAnywhere, Category = BusSend)
	TObjectPtr<UAudioBus> AudioBus;

	// Constant send level to use. Doesn't change as a function of distance.
	UPROPERTY(EditAnywhere, Category = BusSend, meta = (DisplayName = "Send Level", EditCondition = "SourceBusSendLevelControlMethod == ESourceBusSendLevelControlMethod::Manual", EditConditionHides))
	float SendLevel;

	// The amount to send to the bus when sound is located at a distance less than or equal to value specified in the Send Distance Min
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = BusSend, meta = (DisplayName = "Send Level Min", EditCondition = "SourceBusSendLevelControlMethod == ESourceBusSendLevelControlMethod::Linear", EditConditionHides))
	float MinSendLevel;

	// The amount to send to the bus when sound is located at a distance greater than or equal to value specified in the Send Distance Max
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = BusSend, meta = (DisplayName = "Send Level Max", EditCondition = "SourceBusSendLevelControlMethod == ESourceBusSendLevelControlMethod::Linear", EditConditionHides))
	float MaxSendLevel;

	/** The distance at which to start mapping between to Send Level Min/Max 
	 *  Distances LESS than this will result in a clamped Send Level Min
	 */ 
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = BusSend, meta = (DisplayName = "Send Distance Min", EditCondition = "SourceBusSendLevelControlMethod != ESourceBusSendLevelControlMethod::Manual", EditConditionHides))
	float MinSendDistance;

	/** The distance at which to stop mapping between Send Level Min/Max 
	 *  Distances GREATER than this will result in a clamped Send Level Max
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = BusSend, meta = (DisplayName = "Send Distance Max", EditCondition = "SourceBusSendLevelControlMethod != ESourceBusSendLevelControlMethod::Manual", EditConditionHides))
	float MaxSendDistance;

	// The custom send curve to use for distance-based send level. (0.0-1.0 on the curve's X-axis maps to Min/Max Send Distance)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = BusSend, meta = (EditCondition = "SourceBusSendLevelControlMethod == ESourceBusSendLevelControlMethod::CustomCurve", EditConditionHides))
	FRuntimeFloatCurve CustomSendLevelCurve;

	/** When enabled, applies a one-pole lowpass filter to this send at LPFCutoffFrequency Hz. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="HPF/LPF", meta=(InlineEditConditionToggle))
	uint8 bEnableLPFCutoff : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="HPF/LPF", meta=(ClampMin="20.0", ClampMax="20000.0", UIMin="20.0", UIMax="20000.0", EditCondition="bEnableLPFCutoff"))
	float LPFCutoffFrequency;

	/** When enabled, applies a one-pole highpass filter to this send at HPFCutoffFrequency Hz. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="HPF/LPF", meta=(InlineEditConditionToggle))
	uint8 bEnableHPFCutoff : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="HPF/LPF", meta=(ClampMin="20.0", ClampMax="20000.0", UIMin="20.0", UIMax="20000.0", EditCondition="bEnableHPFCutoff"))
	float HPFCutoffFrequency;

	FSoundSourceBusSendInfo()
		: SourceBusSendLevelControlMethod(ESourceBusSendLevelControlMethod::Manual)
		, SoundSourceBus(nullptr)
		, AudioBus(nullptr)
		, SendLevel(1.0f)
		, MinSendLevel(0.0f)
		, MaxSendLevel(1.0f)
		, MinSendDistance(100.0f)
		, MaxSendDistance(1000.0f)
		, bEnableLPFCutoff(0)
		, LPFCutoffFrequency(20000.0f)
		, bEnableHPFCutoff(0)
		, HPFCutoffFrequency(20.0f)
	{
	}
};
