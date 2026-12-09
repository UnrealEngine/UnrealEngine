// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Android/ElectraCpuYuvOutput.h"
#include "common_video/VideoDecoderCommon_JavaWrapper_Android.h"

class FElectraAndroidCpuYuvOutput final : public IElectraCpuYuvOutput
{
public:
	using FJavaDecoder = IElectraVideoDecoderCommonAndroidJava;

	static TSharedPtr<IElectraCpuYuvOutput, ESPMode::ThreadSafe> Create(
		TSharedRef<FJavaDecoder, ESPMode::ThreadSafe> InDecoder, const FJavaDecoder::FOutputBufferInfo& InInfo,
		TSharedRef<FElectraCpuYuvGeneration, ESPMode::ThreadSafe> InGeneration, uint64 InGenerationValue,
		FJavaDecoder::FOutputFormatInfo& OutFormat)
	{
		if (InGeneration->Value.load() != InGenerationValue ||
			InDecoder->RetainOutputImage(InInfo, OutFormat) != FJavaDecoder::EOutputImageResult::Succeeded)
		{
			return nullptr;
		}
		return MakeShared<FElectraAndroidCpuYuvOutput, ESPMode::ThreadSafe>(MoveTemp(InDecoder), InInfo, OutFormat, MoveTemp(InGeneration), InGenerationValue);
	}

	FElectraAndroidCpuYuvOutput(TSharedRef<FJavaDecoder, ESPMode::ThreadSafe> InDecoder,
		const FJavaDecoder::FOutputBufferInfo& InInfo, const FJavaDecoder::FOutputFormatInfo& InFormat,
		TSharedRef<FElectraCpuYuvGeneration, ESPMode::ThreadSafe> InGeneration, uint64 InGenerationValue)
		: Decoder(MoveTemp(InDecoder))
		, Info(InInfo)
		, Format(InFormat)
		, Generation(MoveTemp(InGeneration))
		, GenerationValue(InGenerationValue)
	{
	}

	~FElectraAndroidCpuYuvOutput() override
	{
		Discard();
	}

	FIntPoint GetDim() const override
	{
		return FIntPoint(Format.CropRight - Format.CropLeft + 1, Format.CropBottom - Format.CropTop + 1);
	}

	bool IsValid() const override
	{
		return Generation->Value.load() == GenerationValue;
	}

	ECopyResult CopyTo(const FPlaneDestination (&Destinations)[3]) override
	{
		if (!IsValid())
		{
			Discard();
			return ECopyResult::Cancelled;
		}
		FJavaDecoder::FOutputPlaneDestination Planes[3];
		for (int32 PlaneIndex = 0; PlaneIndex < 3; ++PlaneIndex)
		{
			Planes[PlaneIndex] = {Destinations[PlaneIndex].Data, Destinations[PlaneIndex].ByteCount, Destinations[PlaneIndex].Stride};
		}
		switch (Decoder->CopyOutputImage(Info, Format, Planes))
		{
			case FJavaDecoder::EOutputImageResult::Succeeded:
			{
				return ECopyResult::Succeeded;
			}
			case FJavaDecoder::EOutputImageResult::Cancelled:
			{
				return ECopyResult::Cancelled;
			}
			default:
			{
				return ECopyResult::Failed;
			}
		}
	}

	void Discard() override
	{
		Decoder->ReleaseRetainedOutputBuffer(Info);
	}

	void Fail(const TCHAR* Message) override
	{
		Decoder->ReleaseRetainedOutputBuffer(Info, Message);
	}

private:
	const TSharedRef<FJavaDecoder, ESPMode::ThreadSafe> Decoder;
	// Copy and release consume this descriptor under the decoder lock by clearing its buffer index.
	FJavaDecoder::FOutputBufferInfo Info;
	const FJavaDecoder::FOutputFormatInfo Format;
	const TSharedRef<FElectraCpuYuvGeneration, ESPMode::ThreadSafe> Generation;
	const uint64 GenerationValue;
};
