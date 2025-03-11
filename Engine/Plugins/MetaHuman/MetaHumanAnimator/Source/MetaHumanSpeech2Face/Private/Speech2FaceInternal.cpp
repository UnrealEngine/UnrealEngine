// Copyright Epic Games, Inc. All Rights Reserved.

#include "Speech2FaceInternal.h"
#include "MetaHumanAuthoringObjects.h"
#include "UObject/Package.h"
#include "DataDefs.h"
#include "Sound/SoundWave.h"
#include "Misc/AssertionMacros.h"
#include "HAL/UnrealMemory.h"
#include "Math/UnrealMathUtility.h"
#include "NNE.h"
#include "NNEModelData.h"
#include "SampleBuffer.h"

DEFINE_LOG_CATEGORY(LogSpeech2FaceSolver)

#if WITH_EDITOR

FSpeech2FaceInternal::FSpeech2FaceInternal() = default;

TUniquePtr<FSpeech2FaceInternal> FSpeech2FaceInternal::Create(const FAudioDrivenAnimationModels& InAudioDrivenAnimationModels)
{
	TUniquePtr<FSpeech2FaceInternal> Result = TUniquePtr<FSpeech2FaceInternal>(new FSpeech2FaceInternal());

	if (!Result->Init(InAudioDrivenAnimationModels))
	{
		return nullptr;
	}
	return Result;
}

bool FSpeech2FaceInternal::Init(const FAudioDrivenAnimationModels& InAudioDrivenAnimationModels)
{
	check(IsInGameThread());

	AudioExtractor = TryLoadModelData(InAudioDrivenAnimationModels.AudioEncoder);
	RigLogicPredictor = TryLoadModelData(InAudioDrivenAnimationModels.AnimationDecoder);

	return AudioExtractor && RigLogicPredictor;
}

TSharedPtr<UE::NNE::IModelInstanceCPU> FSpeech2FaceInternal::TryLoadModelData(const FSoftObjectPath& InModelAssetPath)
{
	const FSoftObjectPtr ModelAsset(InModelAssetPath);
	UNNEModelData* ModelData = Cast<UNNEModelData>(ModelAsset.LoadSynchronous());

	if (!IsValid(ModelData))
	{
		check(false);
		UE_LOG(LogSpeech2FaceSolver, Error, TEXT("Failed to load model, it is invalid (nullptr)"));
		return nullptr;
	}

	if (!FModuleManager::Get().LoadModule(TEXT("NNERuntimeORT")))
	{
		UE_LOG(LogSpeech2FaceSolver, Error, TEXT("Failed to load model, could not load NNE Runtime module (NNERuntimeORT): %s"), *ModelData->GetPathName());
		return nullptr;
	}

	const TWeakInterfacePtr<INNERuntimeCPU> NNERuntimeCPU = UE::NNE::GetRuntime<INNERuntimeCPU>(TEXT("NNERuntimeORTCpu"));

	if (!NNERuntimeCPU.IsValid())
	{
		UE_LOG(LogSpeech2FaceSolver, Error, TEXT("Failed to load model, could not load NNE Runtime: %s"), *ModelData->GetPathName());
		return nullptr;
	}

	TSharedPtr<UE::NNE::IModelCPU> ModelCpu = NNERuntimeCPU->CreateModelCPU(ModelData);

	if (!ModelCpu.IsValid())
	{
		UE_LOG(LogSpeech2FaceSolver, Error, TEXT("Failed to load model, could not create model CPU: %s"), *ModelData->GetPathName());
		return nullptr;
	}

	TSharedPtr<UE::NNE::IModelInstanceCPU> ModelInstance = ModelCpu->CreateModelInstanceCPU();

	if (ModelInstance.IsValid())
	{
		UE_LOG(LogSpeech2FaceSolver, Display, TEXT("Loaded model: %s"), *ModelData->GetPathName());
	}
	else
	{
		UE_LOG(LogSpeech2FaceSolver, Error, TEXT("Failed to load model, could not create model instance: %s"), *ModelData->GetPathName());
	}

	return ModelInstance;
}

bool FSpeech2FaceInternal::GenerateFaceAnimation(const FSpeech2Face::FAudioParams& InAudioParams,
												 float InOutputAnimationFps,
												 bool bInGenerateBlinks,
												 TFunction<bool()> InShouldCancelCallback,
												 TArray<FSpeech2Face::FAnimationFrame>& OutAnimation) const
{
	check(InAudioParams.SpeechRecording.IsValid());
	check(InAudioParams.AudioStartOffsetSec >= 0);
	check(InAudioParams.AudioChannelIndex < InAudioParams.SpeechRecording->NumChannels && InAudioParams.AudioChannelIndex >= 0);
	check(InOutputAnimationFps > 0);
	
	TArray<uint8> PcmData;
	uint16 ChannelNum;
	uint32 SampleRate;
	if (!InAudioParams.SpeechRecording->GetImportedSoundWaveData(PcmData, SampleRate, ChannelNum))
	{
		UE_LOG(LogSpeech2FaceSolver, Error, TEXT("Could not get imported PCM data for SoundWave %s"), *InAudioParams.SpeechRecording->GetName())
		return false;
	}

	if (InShouldCancelCallback())
	{
		return false;
	}
	
	// Prepare audio
	UE_LOG(LogSpeech2FaceSolver, Log, TEXT("Preparing samples for solve"))
	FloatSamples Samples;
	if (!GetFloatSamples(InAudioParams.SpeechRecording, PcmData, SampleRate, InAudioParams.bDownmixChannels, InAudioParams.AudioChannelIndex, InAudioParams.AudioStartOffsetSec, Samples))
	{
		return false;
	}

	if (InShouldCancelCallback())
	{
		return false;
	}
	
	UE_LOG(LogSpeech2FaceSolver, Log, TEXT("Extracting audio features"))
	TArray<float> ExtractedAudioData;
	if (!ExtractAudioFeatures(Samples, AudioExtractor, ExtractedAudioData))
	{
		return false;
	}

	if (InShouldCancelCallback())
	{
		return false;
	}
	
	TArray<float> RigLogicValues;
	TArray<float> RigLogicBlinkValues;
	UE_LOG(LogSpeech2FaceSolver, Log, TEXT("Running predictor"))
	if (!RunPredictor(RigLogicPredictor, RigControlNames.Num(), BlinkRigControlNames.Num(), Samples.Num(), ExtractedAudioData, RigLogicValues, RigLogicBlinkValues))
	{
		return false;
	}

	if (InShouldCancelCallback())
	{
		return false;
	}

	// Copy rig logic values to structured frame by frame rig control values
	if (InOutputAnimationFps == RigLogicPredictorOutputFps)
	{
		UE_LOG(LogSpeech2FaceSolver, Log, TEXT("Copying samples"))
		const int32 NumFrames = RigLogicValues.Num() / RigControlNames.Num();
		
		OutAnimation.Empty(NumFrames);
		for (int32 FrameIndex = 0; FrameIndex < NumFrames; FrameIndex++)
		{
			OutAnimation.AddDefaulted();
			OutAnimation.Last().Reserve(RigControlNames.Num());
			for (int32 ControlIndex = 0; ControlIndex < RigControlNames.Num(); ControlIndex++)
			{
				OutAnimation.Last().Add(RigControlNames[ControlIndex], RigLogicValues[FrameIndex * RigControlNames.Num() + ControlIndex]);
			}
			
			if (bInGenerateBlinks)
			{
				for (int32 BlinkControlIndex = 0; BlinkControlIndex < BlinkRigControlNames.Num(); BlinkControlIndex++)
				{
					OutAnimation.Last()[BlinkRigControlNames[BlinkControlIndex]] = RigLogicBlinkValues[FrameIndex * BlinkRigControlNames.Num() + BlinkControlIndex];
				}
			}			
		}
	}
	else
	{
		UE_LOG(LogSpeech2FaceSolver, Log, TEXT("Resampling"))
		// Resample output animation
		OutAnimation = ResampleAnimation(RigLogicValues, RigControlNames, RigControlNames.Num(), InOutputAnimationFps);

		if (bInGenerateBlinks)
		{
			TArray<FSpeech2Face::FAnimationFrame> BlinkAnimation = ResampleAnimation(RigLogicBlinkValues, BlinkRigControlNames, BlinkRigControlNames.Num(), InOutputAnimationFps);
			for (int32 FrameIndex = 0; FrameIndex < BlinkAnimation.Num(); FrameIndex++)
			{
				for (const FString& BlinkControlName : BlinkRigControlNames)
				{
					OutAnimation[FrameIndex][BlinkControlName] += BlinkAnimation[FrameIndex][BlinkControlName];
				}
			}
		}
	}

	UE_LOG(LogSpeech2FaceSolver, Log, TEXT("Sound Wave Processing Complete"))
	
	return true;
}

bool FSpeech2FaceInternal::ExtractAudioFeatures(const FloatSamples& Samples, const TSharedPtr<UE::NNE::IModelInstanceCPU>& AudioExtractor, TArray<float>& OutAudioData)
{
	using namespace UE::NNE;

	OutAudioData.Empty((Samples.Num() / SamplesPerFrame) * 512);
	
	// Restrict extracting of audio features to 30 second chunks as the model does not support more
	for (int32 SampleIndex = 0; SampleIndex < Samples.Num(); SampleIndex += RigLogicPredictorMaxAudioSamples)
	{
		const uint32 SamplesCount = FMath::Clamp(Samples.Num() - SampleIndex, 0, RigLogicPredictorMaxAudioSamples);
		
		TArray<uint32, TInlineAllocator<2>> ExtractorInputShapesData = { 1, SamplesCount };
		TArray<FTensorShape, TInlineAllocator<1>> ExtractorInputShapes = {FTensorShape::Make(ExtractorInputShapesData) };
		if (AudioExtractor->SetInputTensorShapes(ExtractorInputShapes) != IModelInstanceCPU::ESetInputTensorShapesStatus::Ok)
		{
			UE_LOG(LogSpeech2FaceSolver, Error, TEXT("Could not set the audio extractor input tensor shapes"))
			return false;
		}

		// Todo: last frame of the last chunk will not be complete (if not multiple of SamplesPerFrame). Should we ceil/pad/0-fill? 
		const uint32 NumFrames = static_cast<uint32>(SamplesCount / SamplesPerFrame);
		TArray<uint32, TInlineAllocator<3>> ExtractorOutputShapeData = { 1, NumFrames, 512 };
		FTensorShape ExtractorOutputShape = FTensorShape::Make(ExtractorOutputShapeData);
		TArray<float> ExtractorOutputData;
		ExtractorOutputData.SetNumUninitialized(ExtractorOutputShape.Volume());

		TArray<FTensorBindingCPU, TInlineAllocator<1>> ExtractorInputBindings = { {(void*)(Samples.GetData() + SampleIndex), SamplesCount * sizeof(float)} };
		TArray<FTensorBindingCPU, TInlineAllocator<1>> ExtractorOutputBindings = { {(void*)ExtractorOutputData.GetData(), ExtractorOutputData.Num() * sizeof(float)} };
		if (AudioExtractor->RunSync(ExtractorInputBindings, ExtractorOutputBindings) != IModelInstanceCPU::ESetInputTensorShapesStatus::Ok)
		{
			UE_LOG(LogSpeech2FaceSolver, Error, TEXT("The audio extractor NNE model failed to execute"))
			return false;
		}
		
		OutAudioData.Append(ExtractorOutputData.GetData(), ExtractorOutputData.Num());
	}
	return true;
}

bool FSpeech2FaceInternal::RunPredictor(const TSharedPtr<UE::NNE::IModelInstanceCPU>& RigLogicPredictor, uint32 ControlNum, uint32 BlinkControlNum, uint32 SamplesNum, const TArray<float>& AudioData, TArray<float>& OutRigLogicValues, TArray<float>& OutRigLogicBlinkValues)
{
	using namespace UE::NNE;

	const uint32 NumFrames = static_cast<uint32>(SamplesNum / SamplesPerFrame);

	TArray<uint32, TInlineAllocator<2>> PredictorInputShapesData = { 1, NumFrames, 512 };
	TArray<FTensorShape, TInlineAllocator<1>> PredictorInputShapes = { FTensorShape::Make(PredictorInputShapesData) };
	if (RigLogicPredictor->SetInputTensorShapes(PredictorInputShapes) != IModelInstanceCPU::ESetInputTensorShapesStatus::Ok)
	{
		return false;
	}

	TArray<uint32, TInlineAllocator<3>> PredictorOutputShapesData = { 1, NumFrames,  ControlNum };
	TArray<FTensorShape, TInlineAllocator<1>> PredictorOutputShapes = { FTensorShape::Make(PredictorOutputShapesData) };
	TArray<uint32, TInlineAllocator<3>> PredictorBlinksOutputShapesData = { 1, NumFrames,  BlinkControlNum };
	TArray<FTensorShape, TInlineAllocator<1>> PredictorBlinksOutputShapes = { FTensorShape::Make(PredictorBlinksOutputShapesData) };
		
	TArray<float> PredictorOutputData;
	TArray<float> PredictorBlinksOutputData;
	PredictorOutputData.SetNumUninitialized(PredictorOutputShapes[0].Volume());
	PredictorBlinksOutputData.SetNumUninitialized(PredictorBlinksOutputShapes[0].Volume());

	TArray<FTensorBindingCPU, TInlineAllocator<1>> PredictorInputBindings = { {(void*)AudioData.GetData(), AudioData.Num() * sizeof(float)} };
	TArray<FTensorBindingCPU, TInlineAllocator<2>> PredictorOutputBindings = { {(void*)PredictorOutputData.GetData(), PredictorOutputData.Num() * sizeof(float)}, {(void*)PredictorBlinksOutputData.GetData(), PredictorBlinksOutputData.Num() * sizeof(float)} };
	if (RigLogicPredictor->RunSync(PredictorInputBindings, PredictorOutputBindings) != IModelInstanceCPU::ESetInputTensorShapesStatus::Ok)
	{
		UE_LOG(LogSpeech2FaceSolver, Error, TEXT("The rig logic model failed to execute"))
		return false;
	}
	
	OutRigLogicValues = MoveTemp(PredictorOutputData);
	OutRigLogicBlinkValues = MoveTemp(PredictorBlinksOutputData);
	return true;
}

bool FSpeech2FaceInternal::GetFloatSamples(const TWeakObjectPtr<const USoundWave>& SoundWave, const TArray<uint8>& PcmData, uint32 SampleRate, bool bDownmixChannels, uint32 ChannelToUse, float SecondsToSkip, FloatSamples& OutSamples)
{
	int16 Sample;
	const uint32 TotalSampleCount = PcmData.Num() / sizeof(Sample);
	const uint32 TotalSamplesToSkip = SecondsToSkip * SampleRate * SoundWave->NumChannels;
	if (TotalSamplesToSkip >= TotalSampleCount)
	{
		UE_LOG(LogSpeech2FaceSolver, Error, TEXT("Could not get float samples with %d skipped samples from %d samples for SoundWave %s"), TotalSamplesToSkip, TotalSampleCount, *SoundWave->GetName())
		return false;
	}

	// Audio data is stored as 16 bit signed samples with channels interleaved so that must be taken into account
	const uint8* PcmDataPtr = PcmData.GetData() + TotalSamplesToSkip * sizeof(Sample);

	const uint32 SamplesToSkipPerChannel = SecondsToSkip * SampleRate;
	const uint32 SampleCountPerChannel = PcmData.Num() / (sizeof(Sample) * SoundWave->NumChannels) - SamplesToSkipPerChannel;
	OutSamples.SetNumUninitialized(SampleCountPerChannel);

	if (bDownmixChannels && SoundWave->NumChannels > 1)
	{
		const int32 SampleCount = TotalSampleCount - TotalSamplesToSkip;

		Audio::FAlignedFloatBuffer Buffer;
		Buffer.SetNumUninitialized(SampleCount);
		Audio::ArrayPcm16ToFloat(MakeArrayView((int16*)PcmDataPtr, SampleCount), Buffer);

		Audio::TSampleBuffer<float> FloatSampleBuffer(Buffer, SoundWave->NumChannels, SampleRate);
		FloatSampleBuffer.MixBufferToChannels(1);
		Audio::FAlignedFloatBuffer MonoBuffer;
		MonoBuffer.SetNumUninitialized(FloatSampleBuffer.GetNumSamples());
		MonoBuffer = FloatSampleBuffer.GetArrayView();
		const float MaxValue = Audio::ArrayMaxAbsValue(MonoBuffer);
		if (MaxValue > 1.f)
		{
			Audio::ArrayMultiplyByConstantInPlace(MonoBuffer, 1.f / MaxValue);
		}

		OutSamples = MonoBuffer;
	}
	else
	{
		for (uint32 SampleIndex = 0; SampleIndex < SampleCountPerChannel; SampleIndex++)
		{
			// Position ourselves at the sample of appropriate channel, taking into account the channel layout
			const uint8* SampleData = PcmDataPtr + ChannelToUse * sizeof(uint16);
			FMemory::Memcpy(&Sample, SampleData, sizeof(Sample));
			// Convert to range [-1.0, 1.0)
			OutSamples[SampleIndex] = Sample / 32768.0f;

			PcmDataPtr += sizeof(Sample) * SoundWave->NumChannels;
		}
	}

	if (SampleRate != AudioEncoderSampleRateHz)
	{
		FloatSamples ResampledAudio;
		if (!ResampleAudio(MoveTemp(OutSamples), SampleRate, AudioEncoderSampleRateHz, ResampledAudio))
		{
			UE_LOG(LogSpeech2FaceSolver, Error, TEXT("Could not resample audio from %d to %d for SoundWave %s"), SampleRate, AudioEncoderSampleRateHz, *SoundWave->GetName())
			return false;
		}
		OutSamples = MoveTemp(ResampledAudio);
	}

	return true;
}

bool FSpeech2FaceInternal::ResampleAudio(FloatSamples InSamples, int32 InSampleRate, int32 InResampleRate, FloatSamples& OutResampledSamples)
{
	const Audio::FResamplingParameters Params = {
		Audio::EResamplingMethod::Linear,
		1, // NumChannels
		static_cast<float>(InSampleRate),
		static_cast<float>(InResampleRate),
		InSamples
	};

	const int32 ExpectedSampleCount = GetOutputBufferSize(Params);
	OutResampledSamples.SetNumUninitialized(ExpectedSampleCount);

	Audio::FResamplerResults Result;
	Result.OutBuffer = &OutResampledSamples;

	const bool bIsSuccess = Audio::Resample(Params, Result);
	if (!bIsSuccess)
	{
		return false;
	}

	if (Result.OutputFramesGenerated != ExpectedSampleCount)
	{
		OutResampledSamples.SetNum(Result.OutputFramesGenerated, EAllowShrinking::No);
	}

	return true;
}

TArray<FSpeech2Face::FAnimationFrame> FSpeech2FaceInternal::ResampleAnimation(TArrayView<const float> InRawAnimation, TArrayView<const FString> InRigControlNames, uint32 ControlNum, float InOutputFps)
{
	const uint32 RawFrameCount = InRawAnimation.Num() / ControlNum;
	const float AnimationLengthSec = RawFrameCount * RigLogicPredictorFrameDuration;
	const uint32 ResampledFrameCount = FMath::FloorToInt32(AnimationLengthSec * InOutputFps);

	// Resample using linear interpolation
	TArray<FSpeech2Face::FAnimationFrame> ResampledAnimation;
	ResampledAnimation.AddDefaulted(ResampledFrameCount);

	for (uint32 ResampledFrameIndex = 0; ResampledFrameIndex < ResampledFrameCount; ++ResampledFrameIndex)
	{
		// Get corresponding raw frame time
		const float FrameStartSec = ResampledFrameIndex / InOutputFps;
		const float RawFrameIndex = FMath::Clamp(FrameStartSec * RigLogicPredictorOutputFps, 0, RawFrameCount - 1);

		// Get nearest full frames and distance between the two
		const uint32 PrevRawFrameIndex = FMath::FloorToInt32(RawFrameIndex);
		const uint32 NextRawFrameIndex = FMath::CeilToInt32(RawFrameIndex);
		const float RawFramesDelta = RawFrameIndex - PrevRawFrameIndex;

		// Add interpolated control values for the given frames
		ResampledAnimation[ResampledFrameIndex].Reserve(ControlNum);
		for (uint32 ControlIndex = 0; ControlIndex < ControlNum; ++ControlIndex)
		{
			const float PrevRawControlValue = InRawAnimation[PrevRawFrameIndex * ControlNum + ControlIndex];
			const float NextRawControlValue = InRawAnimation[NextRawFrameIndex * ControlNum + ControlIndex];
			const float ResampledValue = FMath::Lerp(PrevRawControlValue, NextRawControlValue, RawFramesDelta);
			
			ResampledAnimation[ResampledFrameIndex].Add(InRigControlNames[ControlIndex], ResampledValue);
		}
	}

	return ResampledAnimation;
}

#endif //WITH_EDITOR