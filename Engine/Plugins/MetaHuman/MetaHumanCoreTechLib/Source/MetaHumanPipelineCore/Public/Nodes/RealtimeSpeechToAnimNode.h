// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Pipeline/Node.h"
#include "Pipeline/PipelineData.h"

#include "RealtimeSpeechToAnimNode.generated.h"

#define UE_API METAHUMANPIPELINECORE_API

namespace UE::NNE
{
	class IModelInstanceGPU;
}

// Thes ERealtimeAudioDrivenAnimationMood and FRealtimeAudioDrivenAnimationSolveOverrides classes
// for setting the emotion are essentially copies of the offline EAudioDrivenAnimationMood and FAudioDrivenAnimationSolveOverrides.
// There are some minor differences, like realtime version not have an auto-detect mood, but the main reason
// for having a separate copy is that while at the moment they are very similar, they are expect to
// diverge soon.

UENUM()
enum class ERealtimeAudioDrivenAnimationMood : uint8
{
	Neutral = 0,
	Happiness = 1,
	Sadness = 2,
	Disgust = 3,
	Anger = 4,
	Surprise = 5,
	Fear = 6,
	Love = 7,
	Calm = 8,
	Embarrassment = 9,
	Confidence = 10,
	Envy = 11,
	Empathy = 12,
	Regret = 13,
	Excitement = 14,
	Boredom = 15,
	Contempt = 16,
	Playfulness = 17,
	Sulking = 18,
	Confusion = 19,
	Concern = 20,
};

USTRUCT()
struct FRealtimeAudioDrivenAnimationSolveOverrides
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = Properties)
	ERealtimeAudioDrivenAnimationMood Mood = ERealtimeAudioDrivenAnimationMood::Neutral;

	UPROPERTY(EditAnywhere, Category = Properties, Meta = (UIMin = 0.0, ClampMin = 0.0, UIMax = 1.0, ClampMax = 1.0, Delta = 0.01))
	float MoodIntensity = 1.0;

	/* The amount of time, in milliseconds, that the audio solver looks ahead into the audio stream to produce the current frame of animation. A larger value will produce higher quality animation but will come at the cost of increased latency. */
	UPROPERTY(EditAnywhere, Category = Properties, Meta = (UIMin = 80.0, ClampMin = 80.0, UIMax = 240.0, ClampMax = 240.0, Delta = 20.0))
	int32 Lookahead = 80.0;
};

namespace UE::MetaHuman::Pipeline
{

class FRealtimeSpeechToAnimNode : public FNode
{
public:

	UE_API FRealtimeSpeechToAnimNode(const FString& InName);

	UE_API virtual bool Start(const TSharedPtr<FPipelineData>& InPipelineData) override;
	UE_API virtual bool Process(const TSharedPtr<FPipelineData>& InPipelineData) override;
	UE_API virtual bool End(const TSharedPtr<FPipelineData>& InPipelineData) override;

	UE_API bool LoadModels();

	UE_API void SetMood(ERealtimeAudioDrivenAnimationMood InMood);
	UE_API ERealtimeAudioDrivenAnimationMood GetMood(void);

	UE_API void SetMoodIntensity(float InMoodIntensity);
	UE_API float GetMoodIntensity(void);

	UE_API void SetLookahead(int32 InLookahead);
	UE_API int32 GetLookahead(void);

	enum ErrorCode
	{
		FailedToInitialize = 0,
		UnsupportedNumberOfChannels,
		UnsupportedSampleRate,
		FailedToRun,
	};

private:

	TSharedPtr<UE::NNE::IModelInstanceGPU> Model = nullptr;

	TArray<float> AudioBuffer;
	TArray<float> CurveValues;
	TArray<int64> Step;

	ERealtimeAudioDrivenAnimationMood Mood = ERealtimeAudioDrivenAnimationMood::Neutral;
	float MoodIntensity = 1.0;
	FCriticalSection MoodMutex;

	int32 Lookahead = 80;
	FCriticalSection LookaheadMutex;

	TArray<float> InputBuffer;
	TArray<float> FrameBuffer;

	FFrameAnimationData AnimOut;
};

}

#undef UE_API
