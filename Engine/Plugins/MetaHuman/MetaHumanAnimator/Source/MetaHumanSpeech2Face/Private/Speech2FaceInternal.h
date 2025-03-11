// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Speech2Face.h"
#include "Containers/ArrayView.h"
#include "AudioResampler.h"
#include "NNERuntimeCPU.h"

class UNNEModelData;

DECLARE_LOG_CATEGORY_EXTERN(LogSpeech2FaceSolver, Log, All);

#if WITH_EDITOR
class FSpeech2FaceInternal final {
public:
	static TUniquePtr<FSpeech2FaceInternal> Create(const FAudioDrivenAnimationModels& InAudioDrivenAnimationModels);

	bool GenerateFaceAnimation(const FSpeech2Face::FAudioParams& InAudioParams,
							   float InOutputAnimationFps,
							   bool bInGenerateBlinks,
							   TFunction<bool()> InShouldCancelCallback,
							   TArray<FSpeech2Face::FAnimationFrame>& OutAnimation) const;

public:
	/** Predictor generates animation at 50fps*/
	static constexpr float RigLogicPredictorOutputFps = 50.0f;
	
private:
	using FloatSamples = Audio::VectorOps::FAlignedFloatBuffer;

	FSpeech2FaceInternal();
	bool Init(const FAudioDrivenAnimationModels& InAudioDrivenAnimationModels);
	TSharedPtr<UE::NNE::IModelInstanceCPU> TryLoadModelData(const FSoftObjectPath& InModelAssetPath);

	static bool GetFloatSamples(const TWeakObjectPtr<const USoundWave>& SoundWave, const TArray<uint8>& PcmData, uint32 SampleRate, bool bDownmixChannels, uint32 ChannelToUse, float SecondsToSkip, FloatSamples& OutSamples);
	static bool ResampleAudio(FloatSamples InSamples, int32 InSampleRate, int32 InResampleRate, FloatSamples& OutResampledSamples);
	static bool ExtractAudioFeatures(const FloatSamples& Samples, const TSharedPtr<UE::NNE::IModelInstanceCPU>& AudioExtractor, TArray<float>& OutAudioData);
	static bool RunPredictor(const TSharedPtr<UE::NNE::IModelInstanceCPU>& RigLogicPredictor, uint32 ControlNum, uint32 BlinkControlNum, uint32 SamplesNum, const TArray<float>& AudioData, TArray<float>& OutRigLogicValues, TArray<float>& OutRigLogicBlinkValues);
	static TArray<FSpeech2Face::FAnimationFrame> ResampleAnimation(TArrayView<const float> InRawAnimation, TArrayView<const FString> InRigControlNames, uint32 ControlNum, float InOutputFps);

private:
	/** The model is expecting to process audio sampled at 16kHz */
	static constexpr uint32 AudioEncoderSampleRateHz = 16000;
	/** The model does not allow processing of more than 30 seconds of audio */
	static constexpr float RigLogicPredictorMaxAudioSamples = AudioEncoderSampleRateHz * 30;
	static constexpr float RigLogicPredictorFrameDuration = 1.f / RigLogicPredictorOutputFps;
	static constexpr float SamplesPerFrame = AudioEncoderSampleRateHz * RigLogicPredictorFrameDuration;

	TSharedPtr<UE::NNE::IModelInstanceCPU> AudioExtractor;
	TSharedPtr<UE::NNE::IModelInstanceCPU> RigLogicPredictor;
};

#endif //WITH_EDITOR